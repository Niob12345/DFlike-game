// battle.hpp — the real-time-with-pause tactical simulation (TЗ §2.2–2.5).
//
// The simulation is a pure model: it advances by fixed time steps, knows
// nothing about rendering, and is fully driven by data (map, units, waves).
// A renderer or a console demo observes it through read-only accessors —
// the Model/View separation the TЗ asks for (§4.2).
#pragma once
#include "grid.hpp"
#include "unit.hpp"
#include "damage.hpp"
#include <vector>
#include <string>
#include <random>
#include <functional>

namespace ht {

// One scheduled enemy spawn.
struct SpawnEvent {
    double time = 0.0;          // mission time (seconds) when it appears
    std::string unitId;         // template to instantiate
    Hex spawn;                  // entry hex
};

// Mission definition (data-driven; loaded alongside the map).
struct Mission {
    std::string name;
    Hex goal;                   // attackers win the round by reaching here
    int lives = 3;              // defender loses when this hits zero
    int deployPoints = 20;      // budget for placing operators
    std::vector<SpawnEvent> spawns;
};

enum class BattleOutcome { Ongoing, Victory, Defeat };

// Time controls (TЗ §2.2). Pause plus discrete speed multipliers.
struct TimeControl {
    bool paused = false;
    double speed = 1.0;         // 0.25 / 0.5 / 1 / 2 / 4
};

class Battle {
public:
    Battle(HexGrid grid, Mission mission, DamageCatalog catalog,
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
    // Place a defender from a template at a deployable hex. Costs deploy points.
    // Returns the new unit id, or -1 if it could not be placed.
    int deploy(const std::string& templateId, const Hex& at);
    bool canDeploy(const std::string& templateId, const Hex& at) const;
    int deployPointsRemaining() const { return deployRemaining_; }

    // --- State queries (read-only view) ------------------------------------
    const HexGrid& grid() const { return grid_; }
    const Mission& mission() const { return mission_; }
    const std::vector<Unit>& units() const { return units_; }
    double clock() const { return clock_; }
    int lives() const { return lives_; }
    BattleOutcome outcome() const { return outcome_; }
    const Unit* unitAt(const Hex& h) const;

    // Optional sink for battle log lines (hits, deaths, leaks). Lets the demo
    // and tests observe events without the model knowing about output.
    std::function<void(const std::string&)> onEvent;

private:
    void step(double dt);               // one fixed slice
    void spawnDue();                    // emit any spawns whose time has come
    void updateAttackers(double dt);
    void updateDefenders(double dt);
    void releaseBlocks(int deadDefenderId);
    void checkOutcome();
    void log(const std::string& s) { if (onEvent) onEvent(s); }

    Unit* findUnit(int id);
    const Unit* findUnit(int id) const;
    int nearestEnemyInRange(const Unit& u) const;

    HexGrid grid_;
    Mission mission_;
    DamageCatalog catalog_;
    std::unordered_map<std::string, UnitTemplate> templates_;

    std::vector<Unit> units_;
    int nextUnitId_ = 0;
    size_t spawnCursor_ = 0;            // index into mission_.spawns

    TimeControl time_;
    double clock_ = 0.0;
    int lives_ = 0;
    int deployRemaining_ = 0;
    int spawnedTotal_ = 0;
    BattleOutcome outcome_ = BattleOutcome::Ongoing;

    std::mt19937 rng_;
};

} // namespace ht
