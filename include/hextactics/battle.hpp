// battle.hpp — the real-time-with-pause tactical simulation (TЗ §2.2–2.5).
//
// The simulation is a pure model: it advances by fixed time steps, knows
// nothing about rendering, and is fully driven by data (map, units, waves,
// tile/global effects). A renderer or the console demo observes it through
// read-only accessors — the Model/View split the TЗ asks for (§4.2).
#pragma once
#include "grid.hpp"
#include "unit.hpp"
#include "damage.hpp"
#include "effects.hpp"
#include <vector>
#include <string>
#include <random>
#include <functional>

namespace ht {

// One scheduled enemy spawn (typically from an enemy-base tile).
struct SpawnEvent {
    double time = 0.0;          // mission time (seconds) when it appears
    std::string unitId;         // template to instantiate
    Hex spawn;                  // entry hex
};

// A map-wide effect (weather): the named status is continuously refreshed on
// every matching unit (TЗ — global map effects like deep cold / scorching heat).
struct GlobalEffect {
    std::string effectId;
    enum Target { All, Attackers, Defenders } target = All;
};

// Mission definition (data-driven; loaded alongside the map).
struct Mission {
    std::string name;
    std::vector<Hex> playerBases;   // attackers reaching any of these cost a life
    int lives = 3;                  // defender loses when this hits zero
    int deployPoints = 20;          // budget for placing operators
    std::vector<SpawnEvent> spawns;
    std::vector<GlobalEffect> globalEffects;

    // Nearest player base to `from` (the attacker's objective).
    Hex nearestBase(const Hex& from) const;
    // True if `h` is one of the player bases (reaching it costs a life).
    bool isBase(const Hex& h) const;
};

enum class BattleOutcome { Ongoing, Victory, Defeat };

// Time controls (TЗ §2.2). Pause plus discrete speed multipliers.
struct TimeControl {
    bool paused = false;
    double speed = 1.0;         // 0.25 / 0.5 / 1 / 2 / 4
};

// A temporary, tile-local hazard (e.g. a patch left by a fire spell). While it
// lives it refreshes its status on whatever stands on the tile.
struct TempHexEffect {
    std::string effectId;
    double remaining = 0.0;
};

class Battle {
public:
    Battle(HexGrid grid, Mission mission, DamageCatalog catalog,
           StatusCatalog statuses,
           std::unordered_map<std::string, UnitTemplate> templates,
           uint32_t seed = 12345);

    // --- Time control -------------------------------------------------------
    TimeControl& time() { return time_; }
    const TimeControl& time() const { return time_; }
    void setPaused(bool p) { time_.paused = p; }
    void setSpeed(double s) { time_.speed = s; }

    // Advance the simulation by `realDt` seconds of wall time. Honours pause
    // and speed; internally steps in small fixed slices for stability.
    void update(double realDt);

    // --- Deployment (TЗ §2.3) ----------------------------------------------
    int deploy(const std::string& templateId, const Hex& at);
    bool canDeploy(const std::string& templateId, const Hex& at) const;
    int deployPointsRemaining() const { return deployRemaining_; }

    // --- Player / event actions on tiles (TЗ — temporary hex effects) -------
    // Stamp a temporary status-bearing hazard onto a tile (e.g. a fire spell).
    void applyHexEffect(const Hex& at, const std::string& effectId, double duration);

    // --- State queries (read-only view) ------------------------------------
    const HexGrid& grid() const { return grid_; }
    const Mission& mission() const { return mission_; }
    const std::vector<Unit>& units() const { return units_; }
    double clock() const { return clock_; }
    int lives() const { return lives_; }
    BattleOutcome outcome() const { return outcome_; }
    const Unit* unitAt(const Hex& h) const;
    const std::vector<TempHexEffect>* hexEffectsAt(const Hex& h) const;
    // Owner of a neutral objective tile: -1 none, 0 defender, 1 attacker.
    int objectiveOwner(const Hex& h) const;

    std::function<void(const std::string&)> onEvent;

private:
    void step(double dt);
    void spawnDue();
    void applyEnvironment(double dt);   // tile auras, temp hazards, global weather
    void tickStatuses(double dt);       // DoT / HoT + expiry
    void updateAttackers(double dt);
    void updateDefenders(double dt);
    void decayHexEffects(double dt);
    void reapDead();
    void releaseBlocks(int deadDefenderId);
    void checkOutcome();
    void log(const std::string& s) { if (onEvent) onEvent(s); }

    void applyEffectList(Unit& u, const std::vector<std::string>& ids, double durationOverride);
    void onEnterTile(Unit& u);          // enter effects + instant-death check
    int attackRangeOf(const Unit& u) const;
    bool canSee(const Unit& shooter, const Unit& target) const;

    Unit* findUnit(int id);
    const Unit* findUnit(int id) const;
    int nearestEnemyInRange(const Unit& u) const;

    HexGrid grid_;
    Mission mission_;
    DamageCatalog catalog_;
    StatusCatalog statuses_;
    std::unordered_map<std::string, UnitTemplate> templates_;

    std::vector<Unit> units_;
    std::unordered_map<Hex, std::vector<TempHexEffect>, HexHash> hexEffects_;
    std::unordered_map<Hex, int, HexHash> objectiveOwner_;
    int nextUnitId_ = 0;
    size_t spawnCursor_ = 0;

    TimeControl time_;
    double clock_ = 0.0;
    int lives_ = 0;
    int deployRemaining_ = 0;
    int spawnedTotal_ = 0;
    BattleOutcome outcome_ = BattleOutcome::Ongoing;

    std::mt19937 rng_;
};

} // namespace ht
