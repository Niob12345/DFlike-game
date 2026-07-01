"""Планировщик активности (анти-бан).

Моделирует «день игрока»: бот активен только в дневном окне (ночью офлайн),
а внутри окна чередует короткие сессии и перерывы случайной длины. Границы
окна каждый день слегка «плавают». Работает и на реальном, и на виртуальном
времени симулятора (время передаётся в секундах-эпохи).

Ключевой метод: poll(now) -> (active, seconds_until_change).
"""
from __future__ import annotations

import random
from typing import Tuple

from .config import ScheduleConfig


class ActivityScheduler:
    def __init__(self, cfg: ScheduleConfig, seed: int | None = None):
        self.cfg = cfg
        base = cfg.seed if cfg.seed else (seed if seed is not None else random.randrange(1 << 30))
        self._seed = base
        self._rng = random.Random(base)
        self._active = False
        self._phase_until = float("-inf")  # заставит пересчитать при первом poll

    # --- перевод между «эпохой» и «местными часами» ------------------------
    def _local_hours(self, now: float) -> float:
        return now / 3600.0 + self.cfg.tz_offset_hours

    def _to_now(self, local_hours: float) -> float:
        return (local_hours - self.cfg.tz_offset_hours) * 3600.0

    def _window(self, day: int) -> Tuple[float, float]:
        """Границы дневного окна (в местных часах) для конкретного дня + джиттер."""
        r = random.Random(f"{self._seed}-{day}")
        j = self.cfg.daily_jitter_hours
        start = self.cfg.active_start_hour + r.uniform(-j, j)
        end = self.cfg.active_end_hour + r.uniform(-j, j)
        start = max(0.0, start)
        end = min(24.0, max(start + 0.5, end))
        return start, end

    # --- основной опрос ----------------------------------------------------
    def poll(self, now: float) -> Tuple[bool, float]:
        if now < self._phase_until:
            return self._active, self._phase_until - now
        self._advance(now)
        return self._active, max(1.0, self._phase_until - now)

    def is_active(self, now: float) -> bool:
        return self.poll(now)[0]

    def _advance(self, now: float) -> None:
        lh = self._local_hours(now)
        day = int(lh // 24)
        hour = lh - day * 24
        start, end = self._window(day)
        window_end_now = self._to_now(day * 24 + end)

        if hour < start:
            # Ещё не наступило дневное окно.
            self._active = False
            self._phase_until = self._to_now(day * 24 + start)
        elif hour >= end:
            # Ночь: ждём начала следующего дня.
            nstart, _ = self._window(day + 1)
            self._active = False
            self._phase_until = self._to_now((day + 1) * 24 + nstart)
        elif self.cfg.adaptive:
            # Адаптивный режим: весь день «доступны», ритм задаёт сам бот
            # (спит до момента, когда накопятся ресурсы). Границы — конец окна.
            self._active = True
            self._phase_until = window_end_now
        else:
            # Внутри дневного окна: чередуем сессию и перерыв.
            if not self._active:
                dur = self._rng.uniform(self.cfg.session_min_minutes,
                                        self.cfg.session_max_minutes) * 60.0
                self._active = True
                self._phase_until = min(now + dur, window_end_now)
            else:
                dur = self._rng.uniform(self.cfg.break_min_minutes,
                                        self.cfg.break_max_minutes) * 60.0
                self._active = False
                self._phase_until = min(now + dur, window_end_now)
