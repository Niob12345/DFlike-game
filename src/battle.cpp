#include "hextactics/battle.hpp"
#include "hextactics/pathfinding.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace ht {

// Fixed simulation slice. Real time is divided into steps no larger than this
// so movement and cooldowns stay stable regardless of frame rate or speed.
static constexpr double kFixedStep = 1.0 / 30.0;

Battle::Battle(HexGrid grid, Mission mission, DamageCatalog catalog,
               std::unordered_map<std::string, UnitTemplate> templates,
               uint32_t seed)
    : grid_(std::move(grid)),
      mission_(std::move(mission)),
      catalog_(std::move(catalog)),
      templates_(std::move(templates)),
      lives_(mission_.lives),
      deployRemaining_(mission_.deployPoints),
      rng_(seed) {}

Unit* Battle::findUnit(int id) {
    for (auto& u : units_) if (u.id == id) return &u;
    return nullptr;
}
const Unit* Battle::findUnit(int id) const {
    for (auto& u : units_) if (u.id == id) return &u;
    return nullptr;
}

const Unit* Battle::unitAt(const Hex& h) const {
    for (auto& u : units_) if (u.alive && u.pos == h) return &u;
    return nullptr;
}

bool Battle::canDeploy(const std::string& templateId, const Hex& at) const {
    auto it = templates_.find(templateId);
    if (it == templates_.end()) return false;
    if (deployRemaining_ < it->second.deployCost) return false;
    if (!grid_.contains(at) || !grid_.at(at).deployable) return false;
    if (!grid_.passable(at)) return false;
    if (unitAt(at)) return false;
    return true;
}

int Battle::deploy(const std::string& templateId, const Hex& at) {
    if (!canDeploy(templateId, at)) return -1;
    const UnitTemplate& t = templates_.at(templateId);

    Unit u;
    u.id = nextUnitId_++;
    u.tmpl = &templates_.at(templateId);
    u.faction = Faction::Defender;
    u.pos = at;
    u.hp = t.maxHp;
    u.alive = true;
    units_.push_back(u);

    deployRemaining_ -= t.deployCost;
    std::ostringstream os;
    os << "deploy " << t.name << " at (" << at.q << "," << at.r << ")";
    log(os.str());
    return u.id;
}

void Battle::update(double realDt) {
    if (outcome_ != BattleOutcome::Ongoing) return;
    if (time_.paused) return;

    double simDt = realDt * time_.speed;
    // Step in fixed slices so behaviour is frame-rate independent.
    while (simDt > 1e-9 && outcome_ == BattleOutcome::Ongoing) {
        double dt = std::min(kFixedStep, simDt);
        step(dt);
        simDt -= dt;
    }
}

void Battle::step(double dt) {
    clock_ += dt;
    spawnDue();
    updateDefenders(dt);
    updateAttackers(dt);

    // Reap the dead and release any blocks they held.
    for (auto& u : units_) {
        if (!u.alive) continue;
        if (u.hp <= 0.0) {
            u.alive = false;
            std::ostringstream os;
            os << (u.faction == Faction::Defender ? "defender " : "attacker ")
               << u.tmpl->name << " defeated";
            log(os.str());
            if (u.faction == Faction::Defender) releaseBlocks(u.id);
        }
    }
    units_.erase(std::remove_if(units_.begin(), units_.end(),
                 [](const Unit& u) { return !u.alive; }), units_.end());

    checkOutcome();
}

void Battle::releaseBlocks(int deadDefenderId) {
    for (auto& u : units_)
        if (u.faction == Faction::Attacker && u.blockedBy == deadDefenderId)
            u.blockedBy = -1;
}

void Battle::spawnDue() {
    auto& spawns = mission_.spawns;
    while (spawnCursor_ < spawns.size() && spawns[spawnCursor_].time <= clock_) {
        const SpawnEvent& ev = spawns[spawnCursor_];
        auto it = templates_.find(ev.unitId);
        if (it != templates_.end()) {
            const UnitTemplate& t = it->second;
            Unit u;
            u.id = nextUnitId_++;
            u.tmpl = &it->second;
            u.faction = Faction::Attacker;
            u.pos = ev.spawn;
            u.hp = t.maxHp;
            u.alive = true;
            // Plan a route to the goal up front; recomputed if it's invalidated.
            u.path = findPath(grid_, ev.spawn, mission_.goal);
            u.pathIndex = 0;
            units_.push_back(u);
            ++spawnedTotal_;
            std::ostringstream os;
            os << "spawn " << t.name << " at (" << ev.spawn.q << "," << ev.spawn.r << ")";
            log(os.str());
        }
        ++spawnCursor_;
    }
}

int Battle::nearestEnemyInRange(const Unit& u) const {
    int best = -1;
    int bestDist = std::numeric_limits<int>::max();
    Faction enemy = (u.faction == Faction::Defender) ? Faction::Attacker : Faction::Defender;
    for (const auto& o : units_) {
        if (!o.alive || o.faction != enemy) continue;
        int d = hexDistance(u.pos, o.pos);
        if (d > u.tmpl->attackRange) continue;
        if (d < bestDist || (d == bestDist && o.id < best)) {
            // Ranged attackers need line of sight; melee (range 1) never blocked.
            if (u.tmpl->attackRange > 1 && !grid_.lineOfSight(u.pos, o.pos)) continue;
            bestDist = d;
            best = o.id;
        }
    }
    return best;
}

void Battle::updateDefenders(double dt) {
    for (auto& u : units_) {
        if (!u.alive || u.faction != Faction::Defender) continue;
        if (u.attackCooldown > 0.0) u.attackCooldown -= dt;
        if (u.attackCooldown > 0.0) continue;

        int targetId = nearestEnemyInRange(u);
        if (targetId < 0) continue;
        Unit* target = findUnit(targetId);
        if (!target) continue;

        double cover = grid_.cover(target->pos);
        HitResult hit = resolveAttack(catalog_, u.makeAttack(), target->makeDefense(cover), rng_);
        target->hp -= hit.damage;
        u.attackCooldown = u.tmpl->attackInterval;

        std::ostringstream os;
        os << u.tmpl->name << " hits " << target->tmpl->name << " for "
           << (int)std::lround(hit.damage)
           << (hit.crit ? " (crit)" : "") << (hit.dodged ? " (dodged)" : "");
        log(os.str());
    }
}

void Battle::updateAttackers(double dt) {
    for (auto& u : units_) {
        if (!u.alive || u.faction != Faction::Attacker) continue;

        // Attack timer always ticks.
        if (u.attackCooldown > 0.0) u.attackCooldown -= dt;

        // If currently blocked by a defender, fight it instead of moving.
        if (u.blockedBy >= 0) {
            Unit* blocker = findUnit(u.blockedBy);
            if (!blocker || !blocker->alive) {
                u.blockedBy = -1;
            } else {
                if (u.attackCooldown <= 0.0) {
                    double cover = grid_.cover(blocker->pos);
                    HitResult hit = resolveAttack(catalog_, u.makeAttack(),
                                                  blocker->makeDefense(cover), rng_);
                    blocker->hp -= hit.damage;
                    u.attackCooldown = u.tmpl->attackInterval;
                    std::ostringstream os;
                    os << u.tmpl->name << " strikes " << blocker->tmpl->name
                       << " for " << (int)std::lround(hit.damage);
                    log(os.str());
                }
                continue; // blocked → no movement this step
            }
        }

        // Move along the path toward the goal.
        if (u.pathIndex + 1 >= u.path.size()) {
            // No remaining path — either at goal or path was lost; try to (re)plan.
            if (u.pos == mission_.goal) {
                lives_ = std::max(0, lives_ - 1);
                u.alive = false;
                std::ostringstream os;
                os << u.tmpl->name << " reached the goal (lives left: " << lives_ << ")";
                log(os.str());
                continue;
            }
            u.path = findPath(grid_, u.pos, mission_.goal);
            u.pathIndex = 0;
            if (u.path.size() < 2) continue; // stuck
        }

        Hex next = u.path[u.pathIndex + 1];

        // A defender standing on the next hex blocks this attacker if it still
        // has free block slots (TЗ §2.4 aggro/blocking, Arknights-style).
        const Unit* occupant = unitAt(next);
        if (occupant && occupant->faction == Faction::Defender) {
            Unit* def = findUnit(occupant->id);
            if (def && def->blockingCount < def->tmpl->blockCount) {
                def->blockingCount += 1;
                u.blockedBy = def->id;
                continue;
            }
            // Block slots full: route around the obstruction.
            int self = u.id;
            u.path = findPath(grid_, u.pos, mission_.goal,
                              [&](const Hex& h) {
                                  const Unit* o = unitAt(h);
                                  return o && o->faction == Faction::Defender && o->id != self
                                         && o->blockingCount >= o->tmpl->blockCount;
                              });
            u.pathIndex = 0;
            continue;
        }

        // Accumulate movement; cross into the next tile once its cost is paid.
        u.moveProgress += u.tmpl->moveSpeed * dt;
        double cost = grid_.moveCost(next);
        if (u.moveProgress >= cost) {
            u.moveProgress -= cost;
            u.pos = next;
            u.pathIndex += 1;
            if (u.pos == mission_.goal) {
                lives_ = std::max(0, lives_ - 1);
                u.alive = false;
                std::ostringstream os;
                os << u.tmpl->name << " reached the goal (lives left: " << lives_ << ")";
                log(os.str());
            }
        }
    }
}

void Battle::checkOutcome() {
    if (lives_ <= 0) {
        outcome_ = BattleOutcome::Defeat;
        return;
    }
    // Victory: every scheduled spawn has been emitted and no attackers remain.
    bool allSpawned = spawnCursor_ >= mission_.spawns.size();
    bool anyAttackers = std::any_of(units_.begin(), units_.end(),
        [](const Unit& u) { return u.alive && u.faction == Faction::Attacker; });
    if (allSpawned && !anyAttackers && spawnedTotal_ > 0)
        outcome_ = BattleOutcome::Victory;
}

} // namespace ht
