// battle.hpp — the real-time-with-pause tactical simulation (TЗ §2.2–2.5).
//
// Pure model: it advances by fixed time steps, knows nothing about rendering,
// and is fully driven by data. Units (both sides) move along hex routes built
// from ordered waypoints, never sharing a hex; the player summons units from a
// base for DP, plots their route, and queues skills to fire along it, while
// enemies advance on the base and divert to attack any player unit they detect.
#pragma once
#include "grid.hpp"
#include "unit.hpp"
#include "damage.hpp"
#include "effects.hpp"
#include "skill.hpp"
#include "hexfx.hpp"
#include "passive.hpp"
#include <vector>
#include <string>
#include <random>
#include <functional>

namespace ht {

// All the data catalogues a battle runs on, bundled so the constructor stays
// small as systems are added.
struct Content {
    DamageCatalog damage;
    StatusCatalog statuses;
    SkillCatalog  skills;
    HexFXCatalog  hexfx;
    PassiveCatalog passives = {};
};

struct SpawnEvent {
    double time = 0.0;
    std::string unitId;
    Hex spawn;
    std::vector<Hex> path = {}; // optional fixed TD route to the base (empty = A*)
};

struct GlobalEffect {
    std::string effectId;
    enum Target { All, Attackers, Defenders } target = All;
};

// Win condition of a mission (TЗ §2.5 — varied objectives).
enum class Objective {
    DefendBase, // clear every wave without the base falling (default)
    Survive,    // outlast a timer
    Hold,       // control an objective hex for a duration
    Reach       // get any player unit onto the objective hex
};
Objective objectiveFromString(const std::string& s);

struct Mission {
    std::string name;
    std::vector<Hex> playerBases;
    int lives = 3;

    Objective objective = Objective::DefendBase;
    double surviveTime = 60.0;  // Survive: seconds to outlast
    Hex holdAt;                 // Hold: the objective hex
    double holdTime = 20.0;     // Hold: seconds of control needed

    // DP economy (TЗ §6 flow — accumulate DP, then summon from a base).
    double startDP = 10.0;
    double dpRegen = 1.0;       // DP per second
    double dpMax = 99.0;
    int maxWaypoints = 3;       // route points the player may set (tunable)
    int deployLimit = 99;       // max defenders on the field at once (Arknights unit cap)

    std::vector<SpawnEvent> spawns;
    std::vector<GlobalEffect> globalEffects;

    Hex nearestBase(const Hex& from) const;
    bool isBase(const Hex& h) const;
};

enum class BattleOutcome { Ongoing, Victory, Defeat };

struct TimeControl {
    bool paused = false;
    double speed = 1.0;         // 0.25 / 0.5 / 1 / 2 / 4
};

struct TempHexEffect {
    std::string effectId;
    double remaining = 0.0;
};

class Battle {
public:
    Battle(HexGrid grid, Mission mission, Content content,
           std::unordered_map<std::string, UnitTemplate> templates,
           uint32_t seed = 12345);

    // --- Time control -------------------------------------------------------
    TimeControl& time() { return time_; }
    const TimeControl& time() const { return time_; }
    void setPaused(bool p) { time_.paused = p; }
    void setSpeed(double s) { time_.speed = s; }
    void update(double realDt);

    // Autobattle: when on, player units auto-cast their ready offensive skills at
    // enemies (used by the balance harness and an auto-play mode). TЗ §6.
    void setAutoSkills(bool on) { autoSkills_ = on; }

    // --- Summon / DP (TЗ §6) -----------------------------------------------
    // Summon a unit at a player base (or any deployable hex) for its DP cost.
    int summon(const std::string& templateId, const Hex& at);
    bool canSummon(const std::string& templateId, const Hex& at) const;
    double dp() const { return dp_; }
    // Withdraw a defender: refunds half its DP cost, frees a deploy slot, and
    // starts the template's redeploy cooldown (Arknights retreat).
    bool retreat(int unitId);
    // Seconds before this template may deploy again (0 = ready now).
    double redeployLeft(const std::string& templateId) const;
    int defenderCount() const;   // alive defenders (vs mission().deployLimit)

    // --- Routing (TЗ §1 — up to maxWaypoints, simultaneous, one per hex) ----
    int maxWaypoints() const { return mission_.maxWaypoints; }
    void setMaxWaypoints(int n) { mission_.maxWaypoints = std::max(1, n); }
    // Set a unit's ordered route (truncated to maxWaypoints); recomputes path.
    bool setWaypoints(int unitId, const std::vector<Hex>& points);

    // --- Skills (TЗ §2 — player-only, shaped, directional) ------------------
    // Schedule a skill to fire when the unit reaches `at`, aimed along `dir`.
    bool queueSkill(int unitId, const std::string& skillId, const Hex& at, int dir);
    // Fire a skill immediately from the unit's current hex (mid-move casting).
    bool castSkill(int unitId, const std::string& skillId, int dir);
    // The footprint a skill would hit from a unit's current hex (for previews).
    std::vector<SkillTargetCell> previewSkill(int unitId, const std::string& skillId, int dir) const;
    // Definition lookup (renderer uses it for push arrows, skill lists, etc.).
    const SkillDef* skillDef(const std::string& id) const { return content_.skills.find(id); }

    // --- Displacement (TЗ §2.4) --------------------------------------------
    // Shove a unit up to `dist` hexes in direction `dir` (0..5). Stops at the
    // map edge, a wall or another unit; landing on a hole is lethal. Returns
    // the number of hexes actually moved.
    int pushUnit(int unitId, int dir, int dist);

    // --- Events on tiles ----------------------------------------------------
    // Simple status hazard: apply a named status to occupants for a duration.
    void applyHexEffect(const Hex& at, const std::string& effectId, double duration);
    // Element engine: add `amount` intensity of an element to a hex and the hexes
    // within `radius`, triggering reactions with whatever is already there.
    void applyHexElement(const Hex& center, const std::string& elementId,
                         double amount, int radius = 0);
    // Read the elements sitting on a hex (for the view/tools).
    const std::vector<ActiveElement>* hexElementsAt(const Hex& h) const;

    // --- State queries (read-only view) ------------------------------------
    const HexGrid& grid() const { return grid_; }
    const Mission& mission() const { return mission_; }
    const std::vector<Unit>& units() const { return units_; }
    double clock() const { return clock_; }
    int lives() const { return lives_; }
    double objectiveProgress() const { return holdProgress_; } // Hold: seconds controlled
    BattleOutcome outcome() const { return outcome_; }
    const Unit* unitAt(const Hex& h) const;
    const std::vector<TempHexEffect>* hexEffectsAt(const Hex& h) const;

    std::function<void(const std::string&)> onEvent;
    // Per-hit notification for the view (floating damage numbers, hit flashes):
    // (hex, damage dealt, was-crit). Fires for auto-attacks and skill hits.
    std::function<void(const Hex&, double, bool)> onHit;

private:
    void step(double dt);
    void spawnDue();
    void regenResources(double dt);     // DP, unit SP, skill cooldowns, hp regen
    void applyEnvironment(double dt);
    void updateHexElements(double dt);  // element tiers act, then decay
    void reactHexElement(std::vector<ActiveElement>& list, const Hex& at,
                         const std::string& elementId, double amount);
    void tickStatuses(double dt);
    void updateAI(double dt);           // enemy detection / aggro
    void updateBlocking(Unit& attacker); // engage/release Arknights-style blocks
    void releaseBlockedBy(int blockerId); // free everyone a dying/retreating blocker held
    void updateMovement(double dt);     // all units, occupancy-aware
    void updateCombat(double dt);       // all units auto-attack
    void updateSkills(double dt);       // casts progress; player + enemy skills
    bool skillReady(const Unit& u, const SkillDef& def) const;
    void beginCast(Unit& u, const SkillDef& def, int dir);
    void decayHexEffects(double dt);
    void updatePhases();
    void updateAuras(double dt);
    void updateObjective(double dt);
    void gainXp(Unit& u, double amount); // level up player units from battle
    void reapDead();
    void checkOutcome();
    void log(const std::string& s) { if (onEvent) onEvent(s); }

    void applyEffectList(Unit& u, const std::vector<std::string>& ids, double durationOverride);
    // Status application with MGQ-style gating: the target's statusResist
    // (>= 1 = immune, else scales the chance) times an optional skill chance.
    bool tryApplyStatus(Unit& u, const StatusEffectDef* def, double durationOverride,
                        double chance = 1.0);
    bool tryApplyStatus(Unit& u, const std::string& effectId, double durationOverride,
                        double chance = 1.0);
    void onEnterTile(Unit& u);
    int attackRangeOf(const Unit& u) const;
    bool canSee(const Unit& shooter, const Unit& target) const;
    int nearestEnemyInRange(const Unit& u) const;
    int selectTarget(const Unit& u) const;  // honours stealth, taunt, and policy
    void resolveHit(Unit& attacker, Unit& target, double amountMult, const std::string& typeOverride);
    void firePassives(Unit& src, Unit& recipient, PassiveTrigger trigger);
    void provokeZoC(Unit& mover, const Hex& from, const Hex& to);
    double elevationMult(const Hex& from, const Hex& to) const;

    Unit* findUnit(int id);
    const Unit* findUnit(int id) const;
    Unit* occupantAt(const Hex& h, int excludeId);
    const Unit* occupantAt(const Hex& h, int excludeId) const;

    // Spatial index (TЗ — scale): occ_ maps a hex to its alive occupant's id and
    // idIndex_ maps an id to its slot in units_, so occupantAt/unitAt/findUnit are
    // O(1) instead of scanning every unit. Rebuilt at each step for a clean
    // snapshot, then maintained incrementally as units move, spawn and die.
    void rebuildIndex();
    void indexAdd(size_t idx);              // register the unit at units_[idx]
    void moveUnit(Unit& u, const Hex& to);  // reposition, keeping occ_ in sync
    void unindexOcc(const Unit& u);         // drop from occ_ on death / breach

    Hex routeGoal(const Unit& u);            // where this unit is currently headed
    void recomputePath(Unit& u, const Hex& goal);
    bool tryStep(Unit& u, double dt);        // advance one unit along its path
    void executeSkill(Unit& caster, const SkillDef& def, int dir);
    void damageEnemyFromPlayer(Unit& target, int playerId); // aggro/retaliation

    HexGrid grid_;
    Mission mission_;
    Content content_;
    std::unordered_map<std::string, UnitTemplate> templates_;

    std::vector<Unit> units_;
    std::unordered_map<Hex, int, HexHash> occ_;      // hex → alive occupant id
    std::unordered_map<int, size_t> idIndex_;        // unit id → index into units_
    std::unordered_map<Hex, std::vector<TempHexEffect>, HexHash> hexEffects_;
    std::unordered_map<Hex, std::vector<ActiveElement>, HexHash> hexElements_;
    int nextUnitId_ = 0;
    size_t spawnCursor_ = 0;

    // Per-template redeploy cooldowns (started by retreat or death).
    std::unordered_map<std::string, double> redeployCd_;

    TimeControl time_;
    double clock_ = 0.0;
    int lives_ = 0;
    double dp_ = 0.0;
    double holdProgress_ = 0.0;
    bool autoSkills_ = false;
    int spawnedTotal_ = 0;
    BattleOutcome outcome_ = BattleOutcome::Ongoing;

    std::mt19937 rng_;
};

} // namespace ht
