#include "hextactics/battle.hpp"
#include "hextactics/pathfinding.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>

namespace ht {

// Fixed simulation slice — the "1-second base tick" is the unit cooldowns/SP are
// measured in; we integrate it in small slices so behaviour is frame-rate and
// speed independent.
static constexpr double kFixedStep = 1.0 / 30.0;
static constexpr double kAuraRefresh = 0.25;

// Facing model (TЗ): how well a defender resists depends on where the hit lands
// relative to where it looks — front full, near flank reduced, rear little,
// back none — and flank/rear strikes deal bonus damage.
static const double kDefenseByFacing[4] = {1.00, 0.70, 0.30, 0.00};
static const double kFlankDamageByFacing[4] = {1.00, 1.00, 1.15, 1.30};

// Fill the facing-derived fields of an attack/defence pair for `atk` striking
// `tgt`, from the direction the attacker actually stands in.
static void applyFacing(const Unit& atk, const Unit& tgt, Attack& a, Defense& d) {
    int fromDir = hexDirectionIndexTo(tgt.pos, atk.pos);
    int diff = hexFacingDiff(tgt.facing, fromDir); // 0 front .. 3 back
    d.defenseFactor = kDefenseByFacing[diff];
    a.flankMultiplier = kFlankDamageByFacing[diff];
}

// ---- Mission helpers -------------------------------------------------------
Objective objectiveFromString(const std::string& s) {
    if (s == "survive") return Objective::Survive;
    if (s == "hold")    return Objective::Hold;
    if (s == "reach")   return Objective::Reach;
    return Objective::DefendBase;
}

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

Battle::Battle(HexGrid grid, Mission mission, Content content,
               std::unordered_map<std::string, UnitTemplate> templates,
               uint32_t seed)
    : grid_(std::move(grid)), mission_(std::move(mission)), content_(std::move(content)),
      templates_(std::move(templates)),
      lives_(mission_.lives), dp_(mission_.startDP), rng_(seed) {}

// ---- Spatial index ---------------------------------------------------------
void Battle::rebuildIndex() {
    occ_.clear();
    idIndex_.clear();
    for (size_t i = 0; i < units_.size(); ++i) {
        idIndex_[units_[i].id] = i;
        if (units_[i].alive) occ_[units_[i].pos] = units_[i].id;
    }
}
void Battle::indexAdd(size_t idx) {
    const Unit& u = units_[idx];
    idIndex_[u.id] = idx;
    if (u.alive) occ_[u.pos] = u.id;
}
void Battle::moveUnit(Unit& u, const Hex& to) {
    auto it = occ_.find(u.pos);
    if (it != occ_.end() && it->second == u.id) occ_.erase(it);
    u.pos = to;
    if (u.alive) occ_[to] = u.id;
}
void Battle::unindexOcc(const Unit& u) {
    auto it = occ_.find(u.pos);
    if (it != occ_.end() && it->second == u.id) occ_.erase(it);
}

// ---- Lookups (O(1) via the index; a linear fallback covers rare drift) ------
Unit* Battle::findUnit(int id) {
    auto it = idIndex_.find(id);
    if (it != idIndex_.end() && it->second < units_.size() && units_[it->second].id == id)
        return &units_[it->second];
    for (auto& u : units_) if (u.id == id) return &u;
    return nullptr;
}
const Unit* Battle::findUnit(int id) const {
    auto it = idIndex_.find(id);
    if (it != idIndex_.end() && it->second < units_.size() && units_[it->second].id == id)
        return &units_[it->second];
    for (auto& u : units_) if (u.id == id) return &u;
    return nullptr;
}

const Unit* Battle::unitAt(const Hex& h) const {
    auto it = occ_.find(h);
    if (it == occ_.end()) return nullptr;
    const Unit* u = findUnit(it->second);
    return (u && u->alive) ? u : nullptr;
}
Unit* Battle::occupantAt(const Hex& h, int excludeId) {
    auto it = occ_.find(h);
    if (it == occ_.end() || it->second == excludeId) return nullptr;
    Unit* u = findUnit(it->second);
    return (u && u->alive) ? u : nullptr;
}
const Unit* Battle::occupantAt(const Hex& h, int excludeId) const {
    auto it = occ_.find(h);
    if (it == occ_.end() || it->second == excludeId) return nullptr;
    const Unit* u = findUnit(it->second);
    return (u && u->alive) ? u : nullptr;
}

const std::vector<TempHexEffect>* Battle::hexEffectsAt(const Hex& h) const {
    auto it = hexEffects_.find(h);
    return it == hexEffects_.end() ? nullptr : &it->second;
}

// ---- Summon / DP -----------------------------------------------------------
int Battle::defenderCount() const {
    int n = 0;
    for (const auto& u : units_) if (u.alive && u.faction == Faction::Defender) ++n;
    return n;
}

double Battle::redeployLeft(const std::string& templateId) const {
    auto it = redeployCd_.find(templateId);
    return it == redeployCd_.end() ? 0.0 : std::max(0.0, it->second);
}

bool Battle::canSummon(const std::string& templateId, const Hex& at) const {
    auto it = templates_.find(templateId);
    if (it == templates_.end()) return false;
    if (dp_ < it->second.deployCost) return false;
    if (defenderCount() >= mission_.deployLimit) return false;   // unit cap
    if (redeployLeft(templateId) > 0.0) return false;            // cooling down
    if (!grid_.contains(at)) return false;
    // A unit may be summoned on a player base or any deployable hex whose
    // slot kind (melee/ranged, TЗ + Arknights) accepts the unit's class.
    const Tile& tile = grid_.at(at);
    if (!tile.deployable && !mission_.isBase(at)) return false;
    if (!mission_.isBase(at) && tile.deploy != DeployKind::Any &&
        it->second.deployAs != DeployKind::Any &&
        tile.deploy != it->second.deployAs) return false;
    if (!grid_.passable(at)) return false;
    if (unitAt(at)) return false; // one unit per hex
    return true;
}

int Battle::summon(const std::string& templateId, const Hex& at) {
    if (!canSummon(templateId, at)) return -1;
    const UnitTemplate& t = templates_.at(templateId);
    Unit u;
    u.id = nextUnitId_++;
    u.tmpl = &templates_.at(templateId);
    u.faction = Faction::Defender;
    u.pos = at;
    u.level = t.level;
    u.maxHp = t.maxHp * u.levelMult();
    u.hp = u.maxHp;
    u.sp = t.spStart;
    u.alive = true;
    units_.push_back(u);
    indexAdd(units_.size() - 1);
    firePassives(units_.back(), units_.back(), PassiveTrigger::OnCreate);
    dp_ -= t.deployCost;
    std::ostringstream os;
    os << "summon " << t.name << " at (" << at.q << "," << at.r << ") [DP " << (int)dp_ << "]";
    log(os.str());
    return u.id;
}

// Free every attacker a dying/retreating blocker was holding.
void Battle::releaseBlockedBy(int blockerId) {
    for (auto& a : units_)
        if (a.blockedBy == blockerId) a.blockedBy = -1;
}

bool Battle::retreat(int unitId) {
    Unit* u = findUnit(unitId);
    if (!u || !u->alive || u->faction != Faction::Defender) return false;
    const UnitTemplate& t = *u->tmpl;
    dp_ = std::min(mission_.dpMax, dp_ + t.deployCost * 0.5); // partial DP back
    redeployCd_[t.id] = t.redeployTime;
    releaseBlockedBy(u->id);
    unindexOcc(*u);
    u->alive = false;
    std::ostringstream os;
    os << t.name << " retreats [DP " << (int)dp_ << ", redeploy " << (int)t.redeployTime << "s]";
    log(os.str());
    units_.erase(std::remove_if(units_.begin(), units_.end(),
                 [](const Unit& x) { return !x.alive; }), units_.end());
    rebuildIndex();
    return true;
}

// ---- Routing ---------------------------------------------------------------
void Battle::recomputePath(Unit& u, const Hex& goal) {
    // The base route ignores other units: occupancy (one unit per hex) is
    // enforced at move time instead, so a unit walks right up to a blocker and
    // waits/fights rather than refusing to move when a corridor is occupied.
    // Flyers route over any terrain.
    u.path = findPath(grid_, u.pos, goal, nullptr, u.tmpl->flying);
    u.pathIndex = 0;
}

Hex Battle::routeGoal(const Unit& u) {
    if (u.faction == Faction::Attacker) {
        if (u.ai == AIState::Aggro) {
            const Unit* tgt = findUnit(u.aggroTarget);
            if (tgt && tgt->alive) {
                // Head for the nearest routable hex adjacent to the target.
                int best = std::numeric_limits<int>::max();
                Hex goal = u.pos;
                for (const Hex& n : hexNeighbors(tgt->pos)) {
                    if (!grid_.routable(n) && !u.tmpl->flying) continue;
                    int d = hexDistance(u.pos, n);
                    if (d < best) { best = d; goal = n; }
                }
                return goal;
            }
        }
        // Fixed TD route: head for the next waypoint, then on to the base.
        if (!u.waypoints.empty() && u.wpCursor < u.waypoints.size())
            return u.waypoints[u.wpCursor];
        return mission_.nearestBase(u.pos);
    }
    // Player unit: follow its waypoints; the goal is the final one.
    if (!u.waypoints.empty()) return u.waypoints.back();
    return u.pos; // no route → hold position
}

bool Battle::setWaypoints(int unitId, const std::vector<Hex>& points) {
    Unit* u = findUnit(unitId);
    if (!u || u->faction != Faction::Defender) return false;
    u->waypoints.clear();
    for (const Hex& p : points) {
        if ((int)u->waypoints.size() >= mission_.maxWaypoints) break;
        if (grid_.routable(p)) u->waypoints.push_back(p);
    }
    // Build a concrete route threading current pos → wp1 → wp2 → … with
    // occupancy avoidance; the legs are stitched together into one path.
    std::vector<Hex> full;
    Hex from = u->pos;
    for (const Hex& wp : u->waypoints) {
        // Legs ignore occupancy — the concrete route is stable; per-step movement
        // handles waiting/detouring around other units.
        std::vector<Hex> leg = findPath(grid_, from, wp);
        if (leg.empty()) { u->waypoints.clear(); u->path.clear(); u->pathIndex = 0; return false; }
        if (!full.empty()) leg.erase(leg.begin()); // avoid duplicating the joint
        full.insert(full.end(), leg.begin(), leg.end());
        from = wp;
    }
    u->path = full;
    u->pathIndex = 0;
    return true;
}

// ---- Skills ----------------------------------------------------------------
std::vector<SkillTargetCell> Battle::previewSkill(int unitId, const std::string& skillId, int dir) const {
    const Unit* u = findUnit(unitId);
    const SkillDef* def = content_.skills.find(skillId);
    if (!u || !def) return {};
    return resolveSkillArea(*def, u->pos, dir);
}

bool Battle::queueSkill(int unitId, const std::string& skillId, const Hex& at, int dir) {
    Unit* u = findUnit(unitId);
    if (!u || u->faction != Faction::Defender || !content_.skills.has(skillId)) return false;
    u->skillOrders.push_back(SkillOrder{skillId, at, ((dir % 6) + 6) % 6, false, false});
    return true;
}

// True if a unit is ready to start this skill (SP, cooldown, not already casting).
bool Battle::skillReady(const Unit& u, const SkillDef& def) const {
    if (u.casting()) return false;
    if (u.sp < def.spCost) return false;
    // Charge stacks: ready while at least one banked charge remains; the
    // cooldown refills spent charges one at a time (regenResources).
    auto it = u.skillChargeUsed.find(def.id);
    int used = it == u.skillChargeUsed.end() ? 0 : it->second;
    return used < std::max(1, def.charges);
}

// Begin a skill: pay SP, then either resolve instantly or wind up a telegraphed
// cast that resolves after castTime (interruptible by a stun).
void Battle::beginCast(Unit& u, const SkillDef& def, int dir) {
    dir = ((dir % 6) + 6) % 6;
    u.sp -= def.spCost;
    u.facing = dir;
    if (def.castTime <= 0.0) { executeSkill(u, def, dir); return; }
    u.castingSkill = def.id;
    u.castRemaining = def.castTime;
    u.castDir = dir;
    u.castCells.clear();
    for (const auto& c : resolveSkillArea(def, u.pos, dir)) u.castCells.push_back(c.hex);
    std::ostringstream os;
    os << u.tmpl->name << " begins casting " << def.name << " (" << def.castTime << "s)";
    log(os.str());
}

bool Battle::castSkill(int unitId, const std::string& skillId, int dir) {
    Unit* u = findUnit(unitId);
    const SkillDef* def = content_.skills.find(skillId);
    if (!u || u->faction != Faction::Defender || !def || !skillReady(*u, *def)) return false;
    beginCast(*u, *def, dir);
    return true;
}

void Battle::executeSkill(Unit& caster, const SkillDef& def, int dir) {
    if (def.cooldown > 0.0) {                  // cooldown-less skills stay ready
        caster.skillChargeUsed[def.id] += 1;
        if (caster.skillCooldown[def.id] <= 0.0)   // timer already refilling? keep it
            caster.skillCooldown[def.id] = def.cooldown;
    }
    caster.facing = ((dir % 6) + 6) % 6; // the unit turns to aim the skill
    // Self-buff (taunt / stealth / rally): applied to the caster on cast.
    if (!def.selfEffect.empty())
        applyStatus(caster.statuses, content_.statuses.find(def.selfEffect),
                    def.selfEffectDuration > 0.0 ? def.selfEffectDuration : kUseDefDuration);
    // Toggled aura: switch on, or off if the same aura is already running.
    if (!def.auraEffect.empty()) {
        if (caster.auraEffect == def.auraEffect) { caster.auraEffect.clear();
            std::ostringstream o; o << caster.tmpl->name << "'s aura fades"; log(o.str()); }
        else { caster.auraEffect = def.auraEffect; caster.auraRadius = def.auraRadius;
            caster.auraFaction = (int)def.auraFaction;
            std::ostringstream o; o << caster.tmpl->name << "'s " << def.name << " aura is active"; log(o.str()); }
    }
    std::string dtype = def.damageType.empty() ? caster.tmpl->damageType : def.damageType;

    // Skill level (1..10) rises with use and scales the skill's damage (TЗ §5).
    int& lvl = caster.skillLevel[def.id];
    if (lvl < 1) lvl = 1;
    double skillMult = 1.0 + (lvl - 1) * def.levelScale;
    if (lvl < 10) ++lvl; // level up from use

    std::ostringstream os;
    os << caster.tmpl->name << " casts " << def.name << " (Lv" << (lvl > 1 ? lvl - 1 : 1) << ")";
    log(os.str());

    for (const auto& cell : resolveSkillArea(def, caster.pos, dir)) {
        // Optional lingering ground hazard / element on every struck cell.
        if (!def.groundEffect.empty() && def.groundDuration > 0.0)
            applyHexEffect(cell.hex, def.groundEffect, def.groundDuration);
        if (!def.groundElement.empty())
            applyHexElement(cell.hex, def.groundElement, def.groundAmount, def.groundRadius);

        Unit* target = occupantAt(cell.hex, caster.id);
        if (!target || target->faction == caster.faction) continue;

        Attack a;
        a.amount = caster.effAttack() * cell.multiplier * skillMult * elevationMult(caster.pos, target->pos);
        a.type = cell.damageType.empty() ? dtype : cell.damageType; // multi-element skills
        a.penetration = caster.tmpl->penetration;
        a.critChance = caster.tmpl->critChance;
        a.critMultiplier = caster.tmpl->critMultiplier;
        if (target->tmpl->flying) a.amount *= caster.tmpl->bonusVsFlying;
        Defense d = target->makeDefense(grid_.cover(target->pos));
        applyFacing(caster, *target, a, d);
        // Multi-hit skills strike the cell several times; every strike rolls
        // crit/dodge on its own (MGQ-style flurries).
        double dealt = 0.0;
        bool absorbed = false;
        for (int strike = 0; strike < std::max(1, def.hits); ++strike) {
            HitResult hit = resolveAttack(content_.damage, a, d, rng_);
            if (hit.absorbed) { // element absorbed: this strike heals the target
                double heal = -hit.damage;
                target->hp = std::min(target->maxHp, target->hp + heal);
                if (onHit) onHit(target->pos, hit.damage, false);
                absorbed = true;
                continue;
            }
            double dmg = hit.damage * target->damageTakenMult();
            target->hp -= dmg;
            dealt += dmg;
            target->threatFrom[caster.id] += dmg;
            if (dmg > 0.0) {
                const DamageType& dts = content_.damage.get(a.type);
                if (!dts.element.empty())
                    applyHexElement(target->pos, dts.element, dts.elementAmount, 0);
            }
            if (onHit) onHit(target->pos, dmg, hit.crit);
            if (target->reflectFraction() > 0.0) caster.hp -= dmg * target->reflectFraction();
        }
        // Drain: the caster feeds on a share of the damage dealt (lifesteal).
        if (def.drainFraction > 0.0 && dealt > 0.0)
            caster.hp = std::min(caster.maxHp, caster.hp + dealt * def.drainFraction);
        // Displacement: shove away from / pull toward the caster.
        if (def.push != SkillDef::Push::None && def.pushDistance > 0) {
            int pdir = def.push == SkillDef::Push::Away
                     ? hexDirectionIndexTo(caster.pos, target->pos)
                     : hexDirectionIndexTo(target->pos, caster.pos);
            pushUnit(target->id, pdir, def.pushDistance);
        }
        if (!def.applyEffect.empty())
            tryApplyStatus(*target, def.applyEffect,
                           def.effectDuration > 0.0 ? def.effectDuration : kUseDefDuration,
                           def.effectChance);
        if (!cell.effect.empty()) // per-cell buff/debuff authored in the editor
            tryApplyStatus(*target, cell.effect, kUseDefDuration);
        if (target->faction == Faction::Attacker) damageEnemyFromPlayer(*target, caster.id);

        std::ostringstream os2;
        os2 << "  " << def.name << (absorbed && dealt <= 0.0 ? " is absorbed by " : " hits ")
            << target->tmpl->name;
        if (dealt > 0.0) os2 << " for " << (int)std::lround(dealt)
                             << (def.hits > 1 ? " (x" + std::to_string(def.hits) + " hits)" : "");
        log(os2.str());
    }
}

void Battle::updateSkills(double dt) {
    for (auto& u : units_) {
        if (!u.alive) continue;

        // Progress an in-flight cast; a stun interrupts it (SP already spent).
        if (u.casting()) {
            if (u.stunned()) {
                std::ostringstream os; os << u.tmpl->name << "'s cast is interrupted"; log(os.str());
                u.castingSkill.clear(); u.castRemaining = 0.0; u.castCells.clear();
                continue;
            }
            u.castRemaining -= dt;
            if (u.castRemaining <= 0.0) {
                const SkillDef* def = content_.skills.find(u.castingSkill);
                int dir = u.castDir;
                u.castingSkill.clear(); u.castCells.clear();
                if (def) executeSkill(u, *def, dir);
            }
            continue;
        }
        if (u.stunned()) continue;

        if (u.faction == Faction::Defender) {
            // Player-scheduled skill orders (fire when the unit reaches the hex).
            bool acted = false;
            for (auto& ord : u.skillOrders) {
                if (ord.fired) continue;
                const SkillDef* def = content_.skills.find(ord.skillId);
                if (!def) { ord.fired = true; continue; }
                if (!(ord.immediate || u.pos == ord.at)) continue;
                if (!skillReady(u, *def)) continue;
                beginCast(u, *def, ord.dir);
                ord.fired = true; acted = true;
                break;
            }
            // Autobattle: auto-cast a ready offensive skill at the nearest enemy.
            if (!acted && autoSkills_ && !u.casting()) {
                const Unit* tgt = nullptr; int bd = std::numeric_limits<int>::max();
                for (const auto& o : units_)
                    if (o.alive && o.faction == Faction::Attacker) {
                        int d = hexDistance(u.pos, o.pos);
                        if (d < bd) { bd = d; tgt = &o; }
                    }
                if (tgt) {
                    int dir = hexDirectionIndexTo(u.pos, tgt->pos);
                    for (const auto& sid : u.tmpl->skills) {
                        const SkillDef* def = content_.skills.find(sid);
                        if (!def || def->shape.empty() || !skillReady(u, *def)) continue;
                        for (const auto& c : resolveSkillArea(*def, u.pos, dir)) {
                            const Unit* occ = occupantAt(c.hex, u.id);
                            if (occ && occ->faction == Faction::Attacker) { beginCast(u, *def, dir); break; }
                        }
                        if (u.casting()) break;
                    }
                }
            }
        } else {
            // Enemy / boss skill AI: cast the first ready skill that would hit a
            // player unit, aimed at the nearest one (telegraphed via castTime).
            const Unit* tgt = nullptr; int bd = std::numeric_limits<int>::max();
            for (const auto& o : units_)
                if (o.alive && o.faction == Faction::Defender) {
                    int d = hexDistance(u.pos, o.pos);
                    if (d < bd) { bd = d; tgt = &o; }
                }
            if (!tgt) continue;
            int dir = hexDirectionIndexTo(u.pos, tgt->pos);
            for (const auto& sid : u.tmpl->skills) {
                const SkillDef* def = content_.skills.find(sid);
                if (!def || !skillReady(u, *def)) continue;
                bool wouldHit = false;
                for (const auto& c : resolveSkillArea(*def, u.pos, dir)) {
                    const Unit* occ = occupantAt(c.hex, u.id);
                    if (occ && occ->faction == Faction::Defender) { wouldHit = true; break; }
                }
                if (wouldHit || !def->selfEffect.empty()) { beginCast(u, *def, dir); break; }
            }
        }
    }
}

// ---- Hex effects -----------------------------------------------------------
void Battle::applyHexEffect(const Hex& at, const std::string& effectId, double duration) {
    if (!content_.statuses.has(effectId)) return;
    auto& list = hexEffects_[at];
    for (auto& e : list)
        if (e.effectId == effectId) { e.remaining = std::max(e.remaining, duration); return; }
    list.push_back(TempHexEffect{effectId, duration});
}

const std::vector<ActiveElement>* Battle::hexElementsAt(const Hex& h) const {
    auto it = hexElements_.find(h);
    return it == hexElements_.end() ? nullptr : &it->second;
}

// Apply an element to one hex's list, resolving a reaction if it meets another.
void Battle::reactHexElement(std::vector<ActiveElement>& list, const Hex& at,
                             const std::string& elementId, double amount) {
    const HexElementDef* def = content_.hexfx.element(elementId);
    if (!def) return;

    // A reaction fires if any element already present pairs with the incoming one.
    for (auto& e : list) {
        const HexReactionDef* rx = content_.hexfx.reaction(e.id, elementId);
        if (!rx) continue;
        std::string existing = e.id;
        if (Unit* occ = occupantAt(at, -1)) {
            if (!rx->applyStatus.empty())
                tryApplyStatus(*occ, rx->applyStatus,
                               rx->statusDuration > 0.0 ? rx->statusDuration : kUseDefDuration);
            if (rx->burstDamage > 0.0) { // one-off reaction burst (respects resist)
                double dmg = rx->burstDamage;
                if (content_.damage.has(rx->burstType) && !content_.damage.get(rx->burstType).physical) {
                    double r = 0.0; auto rit = occ->tmpl->resist.find(rx->burstType);
                    if (rit != occ->tmpl->resist.end()) r = rit->second;
                    dmg *= (1.0 - std::min(0.95, std::max(-1.0, r)));
                }
                occ->hp -= dmg * occ->damageTakenMult();
            }
        }
        // Consume reagents as the reaction dictates.
        bool dropExisting = (rx->existing == existing) ? rx->consumeExisting : rx->consumeIncoming;
        bool dropIncoming = (rx->existing == existing) ? rx->consumeIncoming : rx->consumeExisting;
        if (dropExisting)
            list.erase(std::remove_if(list.begin(), list.end(),
                       [&](const ActiveElement& x){ return x.id == existing; }), list.end());
        std::ostringstream os;
        os << existing << " + " << elementId << " react at (" << at.q << "," << at.r << ")";
        log(os.str());
        if (!rx->produce.empty()) reactHexElement(list, at, rx->produce, rx->produceIntensity);
        else if (!dropIncoming) reactHexElement(list, at, elementId, amount);
        return;
    }

    // No reaction: build up the element's intensity, capped.
    for (auto& e : list)
        if (e.id == elementId) { e.intensity = std::min(def->maxIntensity, e.intensity + amount); return; }
    list.push_back(ActiveElement{elementId, std::min(def->maxIntensity, amount)});
}

void Battle::applyHexElement(const Hex& center, const std::string& elementId,
                             double amount, int radius) {
    const HexElementDef* def = content_.hexfx.element(elementId);
    if (!def) return;
    for (const Hex& h : hexRange(center, std::max(0, radius))) {
        if (!grid_.contains(h)) continue;
        // Falloff: full at the centre, halved per ring out.
        double a = amount;
        int d = hexDistance(center, h);
        for (int i = 0; i < d; ++i) a *= 0.5;
        if (a <= 0.01) continue;
        reactHexElement(hexElements_[h], h, elementId, a * def->buildPerHit);
    }
}

void Battle::updateHexElements(double dt) {
    for (auto it = hexElements_.begin(); it != hexElements_.end(); ) {
        const Hex& h = it->first;
        auto& list = it->second;
        Unit* occ = occupantAt(h, -1);
        for (auto& e : list) {
            const HexElementDef* def = content_.hexfx.element(e.id);
            if (!def) continue;
            if (const ElementTier* t = activeTier(*def, e.intensity)) {
                if (occ) {
                    if (t->tickDamage > 0.0) {
                        double dmg = t->tickDamage * dt;
                        if (content_.damage.has(t->damageType) && !content_.damage.get(t->damageType).physical) {
                            double r = 0.0;
                            auto rit = occ->tmpl->resist.find(t->damageType);
                            if (rit != occ->tmpl->resist.end()) r = rit->second;
                            dmg *= (1.0 - std::min(0.95, std::max(-1.0, r)));
                        }
                        occ->hp -= dmg;
                    }
                    if (!t->status.empty())
                        tryApplyStatus(*occ, t->status,
                                       t->statusDuration > 0.0 ? t->statusDuration : kAuraRefresh);
                }
            }
            if (def->decayPerSec > 0.0) e.intensity -= def->decayPerSec * dt;
        }
        list.erase(std::remove_if(list.begin(), list.end(),
                   [](const ActiveElement& e){ return e.intensity <= 0.01; }), list.end());
        if (list.empty()) it = hexElements_.erase(it); else ++it;
    }
}

// ---- Displacement ----------------------------------------------------------
int Battle::pushUnit(int unitId, int dir, int dist) {
    Unit* u = findUnit(unitId);
    if (!u || !u->alive || dist <= 0) return 0;
    // Weight resists displacement: heavier units travel fewer hexes (TЗ §1).
    dist = (int)std::llround(dist / std::max(0.1, u->tmpl->weight));
    if (dist <= 0) return 0;
    int moved = 0;
    for (int i = 0; i < dist; ++i) {
        Hex nxt = hexNeighbor(u->pos, dir);
        if (!grid_.contains(nxt)) break;                       // off the map edge
        if (!u->tmpl->flying && !grid_.passable(nxt)) break;    // into a wall
        if (occupantAt(nxt, u->id)) break;                      // into another unit
        moveUnit(*u, nxt);
        ++moved;
        if (grid_.instantDeath(nxt) && !u->tmpl->flying) {      // shoved into a hole
            u->hp = 0.0;
            std::ostringstream os;
            os << u->tmpl->name << " is shoved into the void at (" << nxt.q << "," << nxt.r << ")";
            log(os.str());
            break;
        }
    }
    if (moved) { u->path.clear(); u->pathIndex = 0; u->moveProgress = 0.0; }
    return moved;
}

// Opportunity attacks: leaving a hex adjacent to a melee enemy (without staying
// in its reach) provokes one free basic hit — a zone of control (TЗ §2.1).
void Battle::provokeZoC(Unit& mover, const Hex& from, const Hex& to) {
    if (mover.tmpl->flying) return; // flyers slip past
    for (auto& e : units_) {
        if (!e.alive || e.faction == mover.faction || e.stunned()) continue;
        if (e.tmpl->attackRange > 1) continue;               // only melee threats
        if (hexDistance(e.pos, from) != 1) continue;         // wasn't guarding `from`
        if (hexDistance(e.pos, to) <= 1) continue;           // still in reach → no provoke
        e.facing = hexDirectionIndexTo(e.pos, mover.pos);
        resolveHit(e, mover, 1.0, "");
        if (mover.hp <= 0.0) return;
    }
}

// ---- Main loop -------------------------------------------------------------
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
    rebuildIndex();   // authoritative snapshot; kept in sync incrementally below
    spawnDue();
    regenResources(dt);
    applyEnvironment(dt);
    updateAuras(dt);
    tickStatuses(dt);
    updateAI(dt);
    updateSkills(dt);
    updateMovement(dt);
    updateCombat(dt);
    updateHexElements(dt);
    decayHexEffects(dt);
    updatePhases();
    updateObjective(dt);
    reapDead();
    checkOutcome();
}

// Toggled auras: a unit with an active aura continuously refreshes its effect on
// units within radius (allies/enemies/all) — an infinite-duration buff field.
void Battle::updateAuras(double /*dt*/) {
    for (auto& src : units_) {
        if (!src.alive || src.auraEffect.empty()) continue;
        const StatusEffectDef* def = content_.statuses.find(src.auraEffect);
        if (!def) continue;
        for (auto& o : units_) {
            if (!o.alive) continue;
            bool same = o.faction == src.faction;
            bool match = src.auraFaction == 2 || (src.auraFaction == 0 && same) ||
                         (src.auraFaction == 1 && !same);
            if (!match) continue;
            if (hexDistance(src.pos, o.pos) <= src.auraRadius)
                tryApplyStatus(o, def, kAuraRefresh);
        }
    }
}

// Boss phases: as HP crosses each threshold (descending), apply the phase's
// status to the boss (enrage / reflect / …), once each.
void Battle::updatePhases() {
    for (auto& u : units_) {
        if (!u.alive || u.tmpl->phases.empty()) continue;
        double frac = u.hp / std::max(1.0, u.maxHp);
        while (u.phaseIndex < u.tmpl->phases.size() &&
               frac <= u.tmpl->phases[u.phaseIndex].atHpFraction) {
            const auto& ph = u.tmpl->phases[u.phaseIndex];
            if (!ph.applyStatus.empty())
                applyStatus(u.statuses, content_.statuses.find(ph.applyStatus), kUseDefDuration);
            std::ostringstream os; os << u.tmpl->name << " enters a new phase";
            log(os.str());
            ++u.phaseIndex;
        }
    }
}

// Hold objective: accrue control time while a defender (and no attacker) sits on
// the objective hex.
void Battle::updateObjective(double dt) {
    if (mission_.objective != Objective::Hold) return;
    const Unit* occ = unitAt(mission_.holdAt);
    if (occ && occ->faction == Faction::Defender)
        holdProgress_ += dt;
}

void Battle::regenResources(double dt) {
    dp_ = std::min(mission_.dpMax, dp_ + mission_.dpRegen * dt);
    for (auto& kv : redeployCd_)
        if (kv.second > 0.0) kv.second = std::max(0.0, kv.second - dt);
    for (auto& u : units_) {
        if (!u.alive) continue;
        // Only auto-charge units gain SP with time; offensive/defensive kinds
        // charge from their attacks / from being hit instead (Arknights).
        if (u.tmpl->spMax > 0.0 && u.tmpl->spCharge == SpCharge::Auto)
            u.sp = std::min(u.tmpl->spMax, u.sp + u.tmpl->spRegen * dt);
        if (u.tmpl->hpRegen > 0.0) // regenerating archetype
            u.hp = std::min(u.maxHp, u.hp + u.tmpl->hpRegen * dt);
        for (auto& kv : u.skillCooldown) {
            if (kv.second <= 0.0) continue;
            kv.second = std::max(0.0, kv.second - dt);
            if (kv.second <= 0.0) {            // one charge refilled
                int& used = u.skillChargeUsed[kv.first];
                if (used > 0) --used;
                if (used > 0) {                // still short → keep refilling
                    const SkillDef* d = content_.skills.find(kv.first);
                    kv.second = d ? d->cooldown : 0.0;
                }
            }
        }
    }
}

void Battle::spawnDue() {
    auto& spawns = mission_.spawns;
    while (spawnCursor_ < spawns.size() && spawns[spawnCursor_].time <= clock_) {
        const SpawnEvent& ev = spawns[spawnCursor_];
        auto it = templates_.find(ev.unitId);
        // Respect one-unit-per-hex: hold the spawn until the entry tile clears.
        if (it != templates_.end() && !unitAt(ev.spawn)) {
            const UnitTemplate& t = it->second;
            Unit u;
            u.id = nextUnitId_++;
            u.tmpl = &it->second;
            u.faction = Faction::Attacker;
            u.pos = ev.spawn;
            u.level = t.level;
            u.maxHp = t.maxHp * u.levelMult();
            u.hp = u.maxHp;
            u.alive = true;
            u.waypoints = ev.path; // optional fixed TD route (empty = A* to base)
            u.wpCursor = 0;
            recomputePath(u, routeGoal(u));
            units_.push_back(u);
            indexAdd(units_.size() - 1);
            firePassives(units_.back(), units_.back(), PassiveTrigger::OnCreate);
            ++spawnedTotal_;
            std::ostringstream os;
            os << "spawn " << t.name << " at (" << ev.spawn.q << "," << ev.spawn.r << ")";
            log(os.str());
        } else if (it != templates_.end()) {
            break; // entry blocked; try again next step
        }
        ++spawnCursor_;
    }
}

// ---- Environment / statuses (unchanged behaviour) --------------------------
bool Battle::tryApplyStatus(Unit& u, const StatusEffectDef* def, double durationOverride,
                            double chance) {
    if (!def) return false;
    double res = 0.0;
    auto it = u.tmpl->statusResist.find(def->id);
    if (it != u.tmpl->statusResist.end()) res = it->second;
    if (res >= 1.0) return false;                          // immune
    double p = chance * (1.0 - std::max(0.0, res));
    // Only roll when the outcome is uncertain, so content without resists
    // keeps its exact deterministic behaviour.
    if (p < 1.0 && std::uniform_real_distribution<double>(0.0, 1.0)(rng_) >= p) return false;
    applyStatus(u.statuses, def, durationOverride);
    return true;
}
bool Battle::tryApplyStatus(Unit& u, const std::string& effectId, double durationOverride,
                            double chance) {
    return tryApplyStatus(u, content_.statuses.find(effectId), durationOverride, chance);
}

void Battle::applyEffectList(Unit& u, const std::vector<std::string>& ids, double durationOverride) {
    for (const auto& id : ids) tryApplyStatus(u, id, durationOverride);
}
void Battle::onEnterTile(Unit& u) {
    applyEffectList(u, grid_.terrainAt(u.pos).enterEffects, kUseDefDuration);
}

void Battle::applyEnvironment(double dt) {
    (void)dt;
    for (auto& u : units_) {
        if (!u.alive) continue;
        if (grid_.instantDeath(u.pos) && !u.tmpl->flying) { // flyers pass over holes
            u.hp = 0.0;
            std::ostringstream os;
            os << u.tmpl->name << " plunges into the void at (" << u.pos.q << "," << u.pos.r << ")";
            log(os.str());
            continue;
        }
        applyEffectList(u, grid_.terrainAt(u.pos).auraEffects, kAuraRefresh);
        if (auto it = hexEffects_.find(u.pos); it != hexEffects_.end())
            for (const auto& e : it->second)
                tryApplyStatus(u, e.effectId, kAuraRefresh);
        for (const auto& ge : mission_.globalEffects) {
            bool match = ge.target == GlobalEffect::All
                      || (ge.target == GlobalEffect::Attackers && u.faction == Faction::Attacker)
                      || (ge.target == GlobalEffect::Defenders && u.faction == Faction::Defender);
            if (match) tryApplyStatus(u, ge.effectId, kAuraRefresh);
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
                if (content_.damage.has(s.def->damageType) && !content_.damage.get(s.def->damageType).physical) {
                    double r = 0.0;
                    auto rit = u.tmpl->resist.find(s.def->damageType);
                    if (rit != u.tmpl->resist.end()) r = rit->second;
                    dmg *= (1.0 - std::min(0.95, std::max(-1.0, r)));
                }
                u.hp -= dmg;
            } else if (s.def->kind == EffectKind::HealOverTime) {
                u.hp = std::min(u.maxHp, u.hp + s.def->magnitude * s.stacks * dt);
            }
            if (s.remaining >= 0.0) { s.remaining -= dt; if (s.remaining <= 0.0) continue; }
            keep.push_back(s);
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

// ---- Enemy AI: detection & aggro -------------------------------------------
void Battle::damageEnemyFromPlayer(Unit& target, int playerId) {
    (void)playerId;
    // Arknights rule: damage alone never diverts an advancing enemy — ranged
    // fire plinks at the lane while the enemy keeps walking. Only a BLOCKED
    // enemy turns to fight (its blocker); dedicated hunters use detectionRadius.
    if (target.faction != Faction::Attacker) return;
    if (target.blockedBy < 0) return;
    if (target.ai != AIState::Aggro) {
        target.ai = AIState::Aggro;
        target.aggroTarget = target.blockedBy;
        target.path.clear();
        std::ostringstream os;
        os << target.tmpl->name << " turns to fight its blocker";
        log(os.str());
    }
}

void Battle::updateAI(double dt) {
    (void)dt;
    for (auto& u : units_) {
        if (!u.alive || u.faction != Faction::Attacker) continue;

        if (u.ai == AIState::Aggro) {
            const Unit* tgt = findUnit(u.aggroTarget);
            if (!tgt || !tgt->alive) {            // target gone → resume advance
                u.ai = AIState::Advance;
                u.aggroTarget = -1;
                u.path.clear();
            }
            continue;
        }
        // Advancing: detect player units within the (hidden) detection radius.
        if (u.tmpl->detectionRadius <= 0) continue;
        int best = std::numeric_limits<int>::max();
        int found = -1;
        for (const auto& o : units_) {
            if (!o.alive || o.faction != Faction::Defender) continue;
            int d = hexDistance(u.pos, o.pos);
            if (d <= u.tmpl->detectionRadius && d < best) { best = d; found = o.id; }
        }
        if (found >= 0) {
            u.ai = AIState::Aggro;
            u.aggroTarget = found;
            u.path.clear();
            std::ostringstream os;
            os << u.tmpl->name << " spots a target and gives chase";
            log(os.str());
        }
    }
}

// ---- Movement (all units, occupancy-aware) ---------------------------------
bool Battle::tryStep(Unit& u, double dt) {
    Hex goal = routeGoal(u);
    if (goal == u.pos) { u.path.clear(); return false; }

    // (Re)plan when the route is empty/exhausted or its tail no longer matches.
    if (u.path.size() < 2 || u.pathIndex + 1 >= u.path.size() || u.path.back() != goal)
        recomputePath(u, goal);
    if (u.path.size() < 2) return false;

    Hex next = u.path[u.pathIndex + 1];

    // One unit per hex: if the next tile is taken, try to route around it (open
    // ground); if there is no way around (a corridor), wait — the unit ends up
    // adjacent to the blocker and combat resolves it. Units queued on the same
    // route simply follow one another.
    if (occupantAt(next, u.id)) {
        int self = u.id;
        auto blocked = [&](const Hex& h) {
            if (h == goal) return false;
            return occupantAt(h, self) != nullptr;
        };
        std::vector<Hex> detour = findPath(grid_, u.pos, goal, blocked, u.tmpl->flying);
        if (detour.size() >= 2 && !occupantAt(detour[1], u.id)) {
            u.path = detour; u.pathIndex = 0; next = u.path[1];
        } else {
            return false; // no way around → wait here (adjacent to the blocker)
        }
    }

    // Climbing costs extra for ground units (elevation, TЗ §2.1).
    double cost = u.tmpl->flying ? 1.0 : grid_.moveCost(next);
    if (!u.tmpl->flying) cost += 0.5 * std::max(0, grid_.elevation(next) - grid_.elevation(u.pos));
    u.moveProgress += u.effMoveSpeed() * dt;
    if (u.moveProgress < cost) return false;
    if (occupantAt(next, u.id)) { u.moveProgress = cost; return false; } // taken this step

    Hex from = u.pos;
    provokeZoC(u, from, next);          // leaving melee reach may draw a free hit
    if (!u.alive || u.hp <= 0.0) return false;

    u.moveProgress -= cost;
    int dir = hexNeighborDir(from, next);
    if (dir >= 0) u.facing = dir;
    moveUnit(u, next);
    u.pathIndex += 1;
    onEnterTile(u);
    return true;
}

// Arknights-style blocking: a ground attacker standing next to a defender with
// a free block slot is engaged and held in melee until the blocker dies or
// retreats. Flyers are never blocked; a full blocker lets the rest stream past.
void Battle::updateBlocking(Unit& attacker) {
    if (attacker.blockedBy >= 0) { // still held? blocker must be alive & adjacent
        Unit* b = findUnit(attacker.blockedBy);
        if (b && b->alive && hexDistance(b->pos, attacker.pos) == 1) return;
        if (b) b->blocking = std::max(0, b->blocking - 1);
        attacker.blockedBy = -1;
    }
    for (const Hex& n : hexNeighbors(attacker.pos)) {
        Unit* b = occupantAt(n, attacker.id);
        if (!b || b->faction != Faction::Defender || !b->alive) continue;
        if (b->stealthed()) continue;                      // can't block from hiding
        if (b->blocking >= b->tmpl->blockCount) continue;  // all slots taken
        attacker.blockedBy = b->id;
        b->blocking += 1;
        std::ostringstream os;
        os << b->tmpl->name << " blocks " << attacker.tmpl->name
           << " (" << b->blocking << "/" << b->tmpl->blockCount << ")";
        log(os.str());
        return;
    }
}

void Battle::updateMovement(double dt) {
    for (auto& u : units_) {
        if (!u.alive || u.stunned() || u.casting()) continue; // casting locks movement
        if (u.faction == Faction::Defender && u.waypoints.empty()) continue; // holding
        if (u.faction == Faction::Defender) {
            // A planned skill at this hex pins the unit until it fires (so a
            // queued order is never skipped for lack of SP / cooldown).
            bool pinned = false;
            for (const auto& o : u.skillOrders)
                if (!o.fired && !o.immediate && o.at == u.pos) { pinned = true; break; }
            if (pinned) continue;
        }
        if (u.faction == Faction::Attacker && !u.tmpl->flying) {
            updateBlocking(u);
            if (u.blockedBy >= 0) continue; // held in melee — stand and fight
        }
        tryStep(u, dt);

        // Advance along a fixed TD route as each waypoint is reached.
        if (u.faction == Faction::Attacker && u.ai == AIState::Advance &&
            u.wpCursor < u.waypoints.size() && u.pos == u.waypoints[u.wpCursor])
            u.wpCursor++;

        // An attacker that reaches a player base breaches it.
        if (u.faction == Faction::Attacker && mission_.isBase(u.pos)) {
            lives_ = std::max(0, lives_ - 1);
            u.alive = false;
            unindexOcc(u);
            std::ostringstream os;
            os << u.tmpl->name << " breached the base (lives left: " << lives_ << ")";
            log(os.str());
        }
    }
}

// ---- Combat: every unit auto-attacks enemies in range ----------------------
int Battle::attackRangeOf(const Unit& u) const {
    int r = u.tmpl->attackRange;
    if (r > 1 && grid_.highGround(u.pos)) r += 1;
    return r;
}
bool Battle::canSee(const Unit& shooter, const Unit& target) const {
    if (shooter.tmpl->attackRange <= 1) return true;
    if (grid_.highGround(shooter.pos)) return true;
    return grid_.lineOfSight(shooter.pos, target.pos);
}
int Battle::nearestEnemyInRange(const Unit& u) const {
    int best = -1, bestDist = std::numeric_limits<int>::max();
    int range = attackRangeOf(u);
    Faction enemy = (u.faction == Faction::Defender) ? Faction::Attacker : Faction::Defender;
    for (const auto& o : units_) {
        if (!o.alive || o.faction != enemy) continue;
        int d = hexDistance(u.pos, o.pos);
        if (d > range || !canSee(u, o)) continue;
        if (d < bestDist || (d == bestDist && o.id < best)) { bestDist = d; best = o.id; }
    }
    return best;
}

// Choose a target among the enemies this unit can hit, honouring stealth
// (untargetable), taunt (forced) and the unit's targeting policy (TЗ §4).
int Battle::selectTarget(const Unit& u) const {
    int range = attackRangeOf(u);
    Faction enemy = (u.faction == Faction::Defender) ? Faction::Attacker : Faction::Defender;

    std::vector<const Unit*> cand;
    bool anyTaunt = false;
    for (const auto& o : units_) {
        if (!o.alive || o.faction != enemy || o.stealthed()) continue;
        if (hexDistance(u.pos, o.pos) > range || !canSee(u, o)) continue;
        cand.push_back(&o);
        if (o.taunting()) anyTaunt = true;
    }
    if (cand.empty()) return -1;
    // A taunter in reach forces the choice down to taunters.
    if (anyTaunt) {
        std::vector<const Unit*> t;
        for (auto* o : cand) if (o->taunting()) t.push_back(o);
        cand.swap(t);
    }

    auto threatOf = [&](const Unit* o) {
        auto it = u.threatFrom.find(o->id);
        return it == u.threatFrom.end() ? 0.0 : it->second;
    };
    auto better = [&](const Unit* a, const Unit* b) {
        switch (u.tmpl->targetPolicy) {
            case TargetPolicy::LowestHp:    return a->hp < b->hp;
            case TargetPolicy::HighestHp:   return a->hp > b->hp;
            case TargetPolicy::MostThreat:  return threatOf(a) > threatOf(b);
            case TargetPolicy::LowestArmor: return a->effArmor() < b->effArmor();
            case TargetPolicy::HighestArmor:return a->effArmor() > b->effArmor();
            case TargetPolicy::Fastest:     return a->tmpl->moveSpeed > b->tmpl->moveSpeed;
            case TargetPolicy::PreferRole: {
                bool ar = a->tmpl->role == u.tmpl->preferRole, br = b->tmpl->role == u.tmpl->preferRole;
                if (ar != br) return ar;                       // preferred role wins
                return hexDistance(u.pos, a->pos) < hexDistance(u.pos, b->pos);
            }
            case TargetPolicy::Nearest: default:
                return hexDistance(u.pos, a->pos) < hexDistance(u.pos, b->pos);
        }
        return false;
    };
    const Unit* best = cand.front();
    for (auto* o : cand) if (o != best && (better(o, best) ||
        (!better(best, o) && o->id < best->id))) best = o;
    return best->id;
}

void Battle::updateCombat(double dt) {
    for (auto& u : units_) {
        if (!u.alive || u.stunned() || u.casting()) continue; // casting locks attacks
        if (u.attackCooldown > 0.0) u.attackCooldown -= dt;

        // Medic class: "attacks" heal the most wounded ally in range.
        if (u.tmpl->healer) {
            if (u.attackCooldown > 0.0) continue;
            Unit* best = nullptr; double worst = 0.999;
            for (auto& o : units_) {
                if (!o.alive || o.id == u.id || o.faction != u.faction || o.maxHp <= 0) continue;
                if (hexDistance(u.pos, o.pos) > attackRangeOf(u)) continue;
                double f = o.hp / o.maxHp;
                if (f < worst) { worst = f; best = &o; }
            }
            if (best) {
                double amt = u.effAttack();
                best->hp = std::min(best->maxHp, best->hp + amt);
                if (onHit) onHit(best->pos, -amt, false);
                u.attackCooldown = u.tmpl->attackInterval;
                if (u.tmpl->spCharge == SpCharge::Offensive && u.tmpl->spMax > 0.0)
                    u.sp = std::min(u.tmpl->spMax, u.sp + u.tmpl->spRegen);
            }
            continue;
        }

        int targetId = selectTarget(u);
        if (targetId < 0) continue;
        Unit* target = findUnit(targetId);
        if (!target) continue;

        // Turn to face what we fight (so incoming hits read from our front).
        u.facing = hexDirectionIndexTo(u.pos, target->pos);
        if (u.attackCooldown > 0.0) continue;

        resolveHit(u, *target, 1.0, "");
        // Ranged splash: the shot bursts around the target (fireball, TЗ §2).
        if (u.tmpl->attackSplashRadius > 0.0) {
            Hex center = target->pos;
            for (const Hex& h : hexRange(center, (int)u.tmpl->attackSplashRadius)) {
                if (h == center) continue;
                Unit* o = occupantAt(h, u.id);
                if (o && o->faction != u.faction) resolveHit(u, *o, u.tmpl->attackSplashMult, "");
            }
        }
        u.attackCooldown = u.tmpl->attackInterval;
        // Offensive SP charge: each basic attack landed feeds the skill gauge.
        if (u.tmpl->spCharge == SpCharge::Offensive && u.tmpl->spMax > 0.0)
            u.sp = std::min(u.tmpl->spMax, u.sp + u.tmpl->spRegen);
        // Acting breaks stealth.
        if (u.stealthed())
            u.statuses.erase(std::remove_if(u.statuses.begin(), u.statuses.end(),
                [](const ActiveStatus& s){ return s.def && s.def->kind == EffectKind::Stealth; }),
                u.statuses.end());
    }
}

// High ground hits harder; low ground hits softer. Multiplier from the
// attacker-vs-target elevation delta, clamped to a sane range.
double Battle::elevationMult(const Hex& from, const Hex& to) const {
    int delta = grid_.elevation(from) - grid_.elevation(to);
    return std::min(1.30, std::max(0.70, 1.0 + 0.10 * delta));
}

// Fire a unit's passives of a given trigger, applying their status to the
// recipient (self for OnCreate, the other unit for OnHit / OnHitTaken).
void Battle::firePassives(Unit& src, Unit& recipient, PassiveTrigger trigger) {
    if (src.tmpl->passives.empty()) return;
    for (const auto& id : src.tmpl->passives) {
        const PassiveDef* def = content_.passives.find(id);
        if (!def || def->trigger != trigger || def->applyStatus.empty()) continue;
        if (def->chance < 1.0 &&
            std::uniform_real_distribution<double>(0.0, 1.0)(rng_) >= def->chance) continue;
        double durOverride = def->duration > 0.0 ? def->duration
                           : (trigger == PassiveTrigger::OnCreate ? 0.0 : kUseDefDuration);
        tryApplyStatus(recipient, def->applyStatus, durOverride);
    }
}

// One basic hit from `attacker` on `target` (used by auto-attacks and by
// opportunity attacks). Honours facing and elevation, and feeds aggro/threat.
void Battle::resolveHit(Unit& attacker, Unit& target, double amountMult,
                        const std::string& typeOverride) {
    Attack a = attacker.makeAttack();
    a.amount *= amountMult * elevationMult(attacker.pos, target.pos);
    if (target.tmpl->flying) a.amount *= attacker.tmpl->bonusVsFlying;
    if (!typeOverride.empty()) a.type = typeOverride;
    Defense d = target.makeDefense(grid_.cover(target.pos));
    applyFacing(attacker, target, a, d);
    HitResult hit = resolveAttack(content_.damage, a, d, rng_);
    if (hit.absorbed) { // element absorbed (resist > 1): the hit heals instead
        double heal = -hit.damage;
        target.hp = std::min(target.maxHp, target.hp + heal);
        if (onHit) onHit(target.pos, hit.damage, false);
        std::ostringstream oa;
        oa << target.tmpl->name << " absorbs " << a.type << " (+" << (int)std::lround(heal) << ")";
        log(oa.str());
        return;
    }
    double dmg = hit.damage * target.damageTakenMult(); // armor break / stagger
    target.hp -= dmg;
    target.threatFrom[attacker.id] += dmg;              // remember who hurt us
    // Elemental coating: the hit deposits its element on the target's tile,
    // feeding hex tiers and reactions (fire ignites oil, shock conducts wet).
    if (dmg > 0.0) {
        const DamageType& dts = content_.damage.get(a.type);
        if (!dts.element.empty())
            applyHexElement(target.pos, dts.element, dts.elementAmount, 0);
    }
    // Defensive SP charge: taking a hit feeds the target's skill gauge.
    if (target.tmpl->spCharge == SpCharge::Defensive && target.tmpl->spMax > 0.0)
        target.sp = std::min(target.tmpl->spMax, target.sp + target.tmpl->spRegen);
    if (onHit) onHit(target.pos, dmg, hit.crit);
    if (attacker.faction == Faction::Defender && target.faction == Faction::Attacker)
        damageEnemyFromPlayer(target, attacker.id);
    // Reflect: some damage bounces back to the attacker.
    double refl = target.reflectFraction();
    if (refl > 0.0) attacker.hp -= dmg * refl;
    // On-hit passives (attacker riders) and on-hit-taken passives (defender).
    firePassives(attacker, target, PassiveTrigger::OnHit);
    firePassives(target, attacker, PassiveTrigger::OnHitTaken);
    std::ostringstream os;
    os << attacker.tmpl->name << " hits " << target.tmpl->name << " for "
       << (int)std::lround(dmg) << (hit.crit ? " (crit)" : "");
    log(os.str());
}

// Award XP to a player unit and level it up (capped) when the threshold is met.
void Battle::gainXp(Unit& u, double amount) {
    if (u.faction != Faction::Defender) return; // enemies use a fixed level
    u.xp += amount;
    while (u.level < u.tmpl->levelCap && u.xp >= u.level * 50.0) {
        u.xp -= u.level * 50.0;
        ++u.level;
        double newMax = u.tmpl->maxHp * u.levelMult();
        u.hp += (newMax - u.maxHp); // grow current HP by the gain
        u.maxHp = newMax;
        std::ostringstream os; os << u.tmpl->name << " reaches level " << u.level;
        log(os.str());
    }
}

void Battle::reapDead() {
    for (auto& u : units_) {
        if (u.alive && u.hp <= 0.0) {
            u.alive = false;
            unindexOcc(u);
            if (u.faction == Faction::Defender) {
                releaseBlockedBy(u.id);        // everyone it held resumes advancing
                redeployCd_[u.tmpl->id] = u.tmpl->redeployTime; // death starts redeploy cd
            } else if (u.blockedBy >= 0) {     // free its blocker's slot
                if (Unit* b = findUnit(u.blockedBy)) b->blocking = std::max(0, b->blocking - 1);
            }
            // XP: reward the player unit that dealt this enemy the most damage.
            if (u.faction == Faction::Attacker && !u.threatFrom.empty()) {
                int best = -1; double bestDmg = -1;
                for (const auto& kv : u.threatFrom)
                    if (kv.second > bestDmg) { bestDmg = kv.second; best = kv.first; }
                if (Unit* killer = findUnit(best)) gainXp(*killer, u.maxHp * 0.5);
            }
            std::ostringstream os;
            os << (u.faction == Faction::Defender ? "defender " : "attacker ")
               << u.tmpl->name << " defeated";
            log(os.str());
        }
    }
    units_.erase(std::remove_if(units_.begin(), units_.end(),
                 [](const Unit& u) { return !u.alive; }), units_.end());
}

void Battle::checkOutcome() {
    if (lives_ <= 0) { outcome_ = BattleOutcome::Defeat; return; }
    switch (mission_.objective) {
        case Objective::Survive:
            if (clock_ >= mission_.surviveTime) outcome_ = BattleOutcome::Victory;
            break;
        case Objective::Hold:
            if (holdProgress_ >= mission_.holdTime) outcome_ = BattleOutcome::Victory;
            break;
        case Objective::Reach: {
            const Unit* occ = unitAt(mission_.holdAt);
            if (occ && occ->faction == Faction::Defender) outcome_ = BattleOutcome::Victory;
            break;
        }
        case Objective::DefendBase: default: {
            bool allSpawned = spawnCursor_ >= mission_.spawns.size();
            bool anyAttackers = std::any_of(units_.begin(), units_.end(),
                [](const Unit& u) { return u.alive && u.faction == Faction::Attacker; });
            if (allSpawned && !anyAttackers && spawnedTotal_ > 0)
                outcome_ = BattleOutcome::Victory;
            break;
        }
    }
}

} // namespace ht
