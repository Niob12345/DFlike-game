from ogame_bot.automation import Bot
from ogame_bot.config import BotConfig, ScheduleConfig
from ogame_bot.schedule import ActivityScheduler
from ogame_bot.simulator import SimulatedGameClient, make_starter_state

HOUR = 3600.0


def _sched(**kw):
    cfg = ScheduleConfig(enabled=True, seed=123, daily_jitter_hours=0,
                         active_start_hour=8, active_end_hour=24)
    for k, v in kw.items():
        setattr(cfg, k, v)
    return ActivityScheduler(cfg)


def test_inactive_before_window():
    s = _sched()
    active, wait = s.poll(3 * HOUR)  # 03:00 — ночь
    assert active is False
    assert wait > 0


def test_active_inside_window():
    s = _sched()
    # 12:00 — внутри окна должна начаться сессия.
    active, wait = s.poll(12 * HOUR)
    assert active is True
    assert wait > 0


def test_night_offline_over_full_day():
    s = _sched()
    active_hours = set()
    # Проходим сутки шагами и смотрим, в какие часы бот активен.
    t = 0.0
    while t < 24 * HOUR:
        active, wait = s.poll(t)
        if active:
            active_hours.add(int((t / HOUR) % 24))
        t += wait
    # Ночью (до 8 и в 3 часа) активности быть не должно.
    assert all(h >= 8 for h in active_hours)
    assert 3 not in active_hours


def test_adaptive_active_whole_window():
    s = _sched(adaptive=True)
    active, wait = s.poll(12 * HOUR)  # полдень
    assert active is True
    # В адаптивном режиме активны до конца окна (без дробления на перерывы).
    assert wait > 6 * HOUR


def test_sessions_and_breaks_alternate():
    s = _sched(adaptive=False, session_min_minutes=10, session_max_minutes=10,
               break_min_minutes=20, break_max_minutes=20)
    states = []
    t = 12 * HOUR
    for _ in range(6):
        active, wait = s.poll(t)
        states.append(active)
        t += wait
    # Внутри окна активность должна переключаться (не одно и то же подряд).
    assert True in states and False in states


def test_bot_offline_at_night():
    cfg = BotConfig()
    cfg.schedule = ScheduleConfig(enabled=True, seed=1, daily_jitter_hours=0)
    state = make_starter_state()
    state.planets[0].resources.metal = 5000
    state.planets[0].resources.crystal = 5000
    c = SimulatedGameClient(state)  # виртуальные часы стартуют в 00:00
    bot = Bot(c, cfg)
    r = bot.tick()  # 00:00 — ночь
    assert r.action == "offline"
    assert not state.planets[0].is_busy
