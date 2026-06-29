#include "hextactics/battle.hpp"
#include "hextactics/pathfinding.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>

namespace ht {

// Fixed simulation slice. Real time is divided into steps no larger than this
// so movement, cooldowns and effects stay stable regardless of frame rate/speed.
static constexpr double kFixedStep = 1.0 / 30.0;
// How long a continuously-refreshed aura/weather status lingers after its
// source stops touching the unit (long enough to span frames, short enough to
// fade promptly once the unit leaves the tile or the weather lifts).
static constexpr double kAuraRefresh = 0.25;

bool Mission::isBase(const Hex& h) const {
    for (const Hex& b : playerBases) if (b == h) return true;
    return false;
}

Hex Mission::nearestBase(const Hex& from) const {
    if (playerBases.empty()) return from;
    Hex best = playerBases.front();
    int bestD = std::numeric_limits<int>::max();
    for (const Hex& b : playerBases) {
        int d = hexDistance(from, b);
        if (d < bestD) { bestD = d; best = b; }
    }
    return best;
}

Battle::Battle(HexGrid grid, Mission mission, DamageCatalog catalog,
               StatusCatalog statuses,
               std::unordered_map<std::string, UnitTemplate> templates,
               uint32_t seed)
    : grid_(std::move(grid)),
      mission_(std::move(mission)),
      catalog_(std::move(catalog)),
      statuses_(std::move(statuses)),
      templates_(std::move(templates)),
      lives_(mission_.lives),
      deployRemaining_(mission_.deployPoints),
      rng_(seed) {
    // Neutral objectives begin uncontrolled.
    for (const auto& kv : grid_.tiles())
        if (kv.second.site == SiteType::NeutralObjective)
            objectiveOwner_[kv.first] = -1;
}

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

const std::vector<TempHexEffect>* Battle::hexEffectsAt(const Hex& h) const {
    auto it = hexEffects_.find(h);
    return it == hexEffects_.end() ? nullptr : &it->second;
}

int Battle::objectiveOwner(const Hex& h) const {
    auto it = objectiveOwner_.find(h);
    return it == objectiveOwner_.end() ? -1 : it->second;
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

void Battle::applyHexEffect(const Hex& at, const std::string& effectId, double duration) {
    if (!statuses_.has(effectId)) return;
    auto& list = hexEffects_[at];
    for (auto& e : list) {
        if (e.effectId == effectId) { e.remaining = std::max(e.remaining, duration); return; }
    }
    list.push_back(TempHexEffect{effectId, duration});
    std::ostringstream os;
    os << effectId << " spreads across (" << at.q << "," << at.r << ")";
    log(os.str());
}

void Battle::update(double realDt) {
    if (outcome_ != BattleOutcome::Ongoing || time_.paused) return;
    double simDt = realDt * time_.speed;
    while (simDt > 1e-9 && outcome_ == BattleOutcome::Ongoing) {
        double dt = std::min(kFixedStep, simDt);
        step(dt);
        simDt -= dt;
    }
}

void Battle::step(double dt) {
    clock_ += dt;
    spawnDue();
    applyEnvironment(dt);   // tile auras, temporary hazards, global weather, holes
    tickStatuses(dt);       // DoT / HoT + status expiry
    updateDefenders(dt);
    updateAttackers(dt);
    decayHexEffects(dt);
    reapDead();
    checkOutcome();
}

void Battle::applyEffectList(Unit& u, const std::vector<std::string>& ids, double durationOverride) {
    for (const auto& id : ids)
        applyStatus(u.statuses, statuses_.find(id), durationOverride);
}

void Battle::onEnterTile(Unit& u) {
    // One-shot effects that fire the moment a unit steps onto the tile.
    applyEffectList(u, grid_.terrainAt(u.pos).enterEffects, kUseDefDuration);
}

void Battle::applyEnvironment(double dt) {
    (void)dt;
    for (auto& u : units_) {
        if (!u.alive) continue;

        // A hole kills anything standing on it (units are normally routed around
        // holes; they only end up here if spawned or pushed onto one).
        if (grid_.instantDeath(u.pos)) {
            u.hp = 0.0;
            std::ostringstream os;
            os << u.tmpl->name << " plunges into the void at ("
               << u.pos.q << "," << u.pos.r << ")";
            log(os.str());
            continue;
        }

        // Continuous tile auras (healing tile, lava, liquid slow, …).
        applyEffectList(u, grid_.terrainAt(u.pos).auraEffects, kAuraRefresh);

        // Temporary, player/event-stamped hazards on this tile.
        if (auto it = hexEffects_.find(u.pos); it != hexEffects_.end())
            for (const auto& e : it->second)
                applyStatus(u.statuses, statuses_.find(e.effectId), kAuraRefresh);

        // Map-wide weather.
        for (const auto& ge : mission_.globalEffects) {
            bool match = ge.target == GlobalEffect::All
                      || (ge.target == GlobalEffect::Attackers && u.faction == Faction::Attacker)
                      || (ge.target == GlobalEffect::Defenders && u.faction == Faction::Defender);
            if (match) applyStatus(u.statuses, statuses_.find(ge.effectId), kAuraRefresh);
        }

        // Neutral objective: whoever stands on it takes control.
        if (grid_.at(u.pos).site == SiteType::NeutralObjective) {
            int owner = (u.faction == Faction::Defender) ? 0 : 1;
            int& cur = objectiveOwner_[u.pos];
            if (cur != owner) {
                cur = owner;
                std::ostringstream os;
                os << (owner == 0 ? "defenders" : "attackers")
                   << " seize the objective at (" << u.pos.q << "," << u.pos.r << ")";
                log(os.str());
            }
        }
    }
}

void Battle::tickStatuses(double dt) {
    for (auto& u : units_) {
        if (!u.alive) continue;
        std::vector<ActiveStatus> keep;
        keep.reserve(u.statuses.size());
        for (auto& s : u.statuses) {
            if (!s.def) continue;
            if (s.def->kind == EffectKind::DamageOverTime) {
                double dmg = s.def->magnitude * s.stacks * dt;
                // DoT bypasses armour but still respects elemental resistance.
                if (catalog_.has(s.def->damageType) && !catalog_.get(s.def->damageType).physical) {
                    double r = 0.0;
                    auto rit = u.tmpl->resist.find(s.def->damageType);
                    if (rit != u.tmpl->resist.end()) r = rit->second;
                    dmg *= (1.0 - std::min(0.95, std::max(-1.0, r)));
                }
                u.hp -= dmg;
            } else if (s.def->kind == EffectKind::HealOverTime) {
                u.hp = std::min(u.tmpl->maxHp, u.hp + s.def->magnitude * s.stacks * dt);
            }
            if (s.remaining >= 0.0) {       // finite: count down, drop when spent
                s.remaining -= dt;
                if (s.remaining <= 0.0) continue;
            }
            keep.push_back(s);              // permanent (remaining < 0) is always kept
        }
        u.statuses.swap(keep);
    }
}

void Battle::decayHexEffects(double dt) {
    for (auto it = hexEffects_.begin(); it != hexEffects_.end(); ) {
        auto& list = it->second;
        for (auto& e : list) e.remaining -= dt;
        list.erase(std::remove_if(list.begin(), list.end(),
                   [](const TempHexEffect& e) { return e.remaining <= 0.0; }), list.end());
        if (list.empty()) it = hexEffects_.erase(it); else ++it;
    }
}

void Battle::reapDead() {
    for (auto& u : units_) {
        if (u.alive && u.hp <= 0.0) {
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
            u.path = findPath(grid_, ev.spawn, mission_.nearestBase(ev.spawn));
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

int Battle::attackRangeOf(const Unit& u) const {
    int r = u.tmpl->attackRange;
    if (r > 1 && grid_.highGround(u.pos)) r += 1; // high ground extends ranged reach
    return r;
}

bool Battle::canSee(const Unit& shooter, const Unit& target) const {
    if (shooter.tmpl->attackRange <= 1) return true;        // melee: adjacency only
    if (grid_.highGround(shooter.pos)) return true;         // shoots over from a height
    return grid_.lineOfSight(shooter.pos, target.pos);
}

int Battle::nearestEnemyInRange(const Unit& u) const {
    int best = -1;
    int bestDist = std::numeric_limits<int>::max();
    int range = attackRangeOf(u);
    Faction enemy = (u.faction == Faction::Defender) ? Faction::Attacker : Faction::Defender;
    for (const auto& o : units_) {
        if (!o.alive || o.faction != enemy) continue;
        int d = hexDistance(u.pos, o.pos);
        if (d > range) continue;
        if (!canSee(u, o)) continue;
        if (d < bestDist || (d == bestDist && o.id < best)) {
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
        if (u.stunned()) continue;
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
        if (u.attackCooldown > 0.0) u.attackCooldown -= dt;
        if (u.stunned()) continue; // stunned attackers neither move nor strike

        // If blocked by a defender, fight it instead of moving.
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
                continue;
            }
        }

        auto leak = [&](Unit& a) {
            lives_ = std::max(0, lives_ - 1);
            a.alive = false;
            std::ostringstream os;
            os << a.tmpl->name << " breached the base (lives left: " << lives_ << ")";
            log(os.str());
        };

        // Re-plan if the path ran out and we are not yet at a base.
        if (u.pathIndex + 1 >= u.path.size()) {
            if (mission_.isBase(u.pos)) { leak(u); continue; }
            u.path = findPath(grid_, u.pos, mission_.nearestBase(u.pos));
            u.pathIndex = 0;
            if (u.path.size() < 2) continue; // stuck
        }

        Hex next = u.path[u.pathIndex + 1];

        // A defender on the next hex blocks this attacker if it has free slots.
        const Unit* occupant = unitAt(next);
        if (occupant && occupant->faction == Faction::Defender) {
            Unit* def = findUnit(occupant->id);
            if (def && def->blockingCount < def->tmpl->blockCount) {
                def->blockingCount += 1;
                u.blockedBy = def->id;
                continue;
            }
            int self = u.id;
            u.path = findPath(grid_, u.pos, mission_.nearestBase(u.pos),
                              [&](const Hex& h) {
                                  const Unit* o = unitAt(h);
                                  return o && o->faction == Faction::Defender && o->id != self
                                         && o->blockingCount >= o->tmpl->blockCount;
                              });
            u.pathIndex = 0;
            continue;
        }

        // Accumulate movement (slowed by any active Slow status); cross into the
        // next tile once its move cost is paid.
        u.moveProgress += u.effMoveSpeed() * dt;
        double cost = grid_.moveCost(next);
        if (u.moveProgress >= cost) {
            u.moveProgress -= cost;
            u.pos = next;
            u.pathIndex += 1;
            onEnterTile(u);
            if (mission_.isBase(u.pos)) leak(u);
        }
    }
}

void Battle::checkOutcome() {
    if (lives_ <= 0) { outcome_ = BattleOutcome::Defeat; return; }
    bool allSpawned = spawnCursor_ >= mission_.spawns.size();
    bool anyAttackers = std::any_of(units_.begin(), units_.end(),
        [](const Unit& u) { return u.alive && u.faction == Faction::Attacker; });
    if (allSpawned && !anyAttackers && spawnedTotal_ > 0)
        outcome_ = BattleOutcome::Victory;
}

} // namespace ht
