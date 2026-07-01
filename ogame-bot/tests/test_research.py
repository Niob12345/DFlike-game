from ogame_bot.models import GameState, PlanetState
from ogame_bot.research import ResearchPlanner


def _state(**research):
    p = PlanetState(id="home", name="H", coords="1:1:1", is_homeworld=True)
    return GameState(planets=[p], research=dict(research))


def test_first_research_is_energy():
    key, level, _ = ResearchPlanner().next(_state())
    assert key == "energy"
    assert level == 1


def test_prereqs_resolved_before_astrophysics():
    # Астрофизика требует espionage 4 и impulse_drive 3.
    st = _state(energy=3, combustion_drive=2, espionage=4, computer=2, impulse_drive=3)
    key, level, _ = ResearchPlanner().next(st)
    assert key == "astrophysics"


def test_impulse_prereq_pulled_in():
    # Дошли до астрофизики в плане, но impulse_drive ещё не готов.
    st = _state(energy=3, combustion_drive=2, espionage=4, computer=2)
    key, level, _ = ResearchPlanner().next(st)
    assert key == "impulse_drive"


def test_target_astrophysics_scales_with_colonies():
    assert ResearchPlanner(target_colonies=8).target_astrophysics == 15
    assert ResearchPlanner(target_colonies=1).target_astrophysics == 1


def test_plan_completes_eventually():
    planner = ResearchPlanner(target_colonies=1)
    st = _state()
    for _ in range(500):
        nxt = planner.next(st)
        if nxt is None:
            break
        st.research[nxt[0]] = nxt[1]
    assert planner.next(st) is None
