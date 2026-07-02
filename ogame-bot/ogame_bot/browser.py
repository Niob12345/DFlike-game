"""Реальная автоматизация OGame через Playwright.

ВНИМАНИЕ: вёрстка OGame отличается между версиями серверов и периодически
меняется. Селекторы вынесены в SELECTORS — при необходимости подправьте их под
свой сервер. Самый надёжный способ авторизации — один раз войти вручную в
открывшемся браузере: сессия сохраняется в user_data_dir и переиспользуется.
"""
from __future__ import annotations

import random
import re
import time
from typing import List, Optional

from .client import GameClient
from .config import BotConfig
from .data import (BUILDINGS, RESEARCH, SHIPS, building_by_tech_id,
                   research_by_tech_id, ship_by_tech_id)
from .fleet import FleetMission
from .logger import get_logger
from .models import Attack, Coords, GameState, PlanetState, Resources

log = get_logger()

# --- Селекторы (правьте под свой сервер при необходимости) ------------------
SELECTORS = {
    "resource_metal": "#resources_metal",
    "resource_crystal": "#resources_crystal",
    "resource_deuterium": "#resources_deuterium",
    "resource_energy": "#resources_energy",
    "planet_list": "#planetList .smallplanet",
    "technology": "li[data-technology='{tech_id}']",
    "technology_level": "li[data-technology='{tech_id}'] .level",
    "upgrade_button": "#technologydetails button.upgrade, #technologydetails .build-it",
    # Верфь: поле количества и кнопка постройки
    "ship_amount_input": "#technologydetails input[name='number'], #build_amount",
    "ship_build_button": "#technologydetails button.upgrade, #technologydetails .build-it",
    # Строка событий (входящие флоты/атаки)
    "event_row": "#eventContent tr.eventFleet",
    "hostile_attr": "data-mission-type",
    # Галактика
    "galaxy_row": "#galaxytable .galaxyRow",
    # Лобби Gameforge
    "lobby_email": "input[type='email'], #email",
    "lobby_password": "input[type='password'], #password",
    "lobby_login_btn": "button[type='submit']",
}

COMPONENT_URL = "{server}/game/index.php?page=ingame&component={component}"


def _parse_amount(text: str) -> float:
    """'12.345.678' / '1,234' / '1.2M' -> число."""
    if not text:
        return 0.0
    text = text.strip()
    m = re.search(r"([\d.,]+)\s*([MmKkBn]?)", text)
    if not m:
        return 0.0
    num = m.group(1).replace(".", "").replace(",", "")
    try:
        value = float(num)
    except ValueError:
        return 0.0
    suffix = m.group(2).lower()
    return value * {"k": 1e3, "m": 1e6, "n": 1e9, "b": 1e9}.get(suffix, 1.0)


class PlaywrightGameClient(GameClient):
    def __init__(self, config: BotConfig, user_data_dir: str = ".ogame_profile"):
        self.cfg = config
        self.user_data_dir = user_data_dir
        self._pw = None
        self._context = None
        self._page = None
        self._server_base = None  # фактический origin игры (узнаём после входа)

    def _srv(self) -> str:
        """Базовый адрес сервера: фактический (после входа) или из конфига."""
        return self._server_base or self.cfg.account.server_url.rstrip("/")

    # --- Жизненный цикл ----------------------------------------------------
    def _ensure_browser(self) -> None:
        if self._page is not None:
            return
        from playwright.sync_api import sync_playwright

        import os
        import sys as _sys
        # Chromium, вшитый в exe (PyInstaller): указать путь до докачки.
        if getattr(_sys, "frozen", False):
            bundled = os.path.join(getattr(_sys, "_MEIPASS", ""), "pw-browsers")
            if os.path.isdir(bundled):
                os.environ.setdefault("PLAYWRIGHT_BROWSERS_PATH", bundled)

        self._pw = sync_playwright().start()
        # Постоянный контекст -> сессия логина переживает перезапуски.
        launch_kwargs = dict(
            headless=self.cfg.headless,
            viewport={"width": 1280, "height": 800},
        )
        # Необязательно: путь к конкретному Chromium (напр. предустановленному).
        exe = os.environ.get("PLAYWRIGHT_CHROMIUM_PATH")
        if exe:
            launch_kwargs["executable_path"] = exe
        # Chromium на Windows падает при кириллице/пробелах в user-data-dir —
        # переносим профиль в ASCII-безопасное место.
        profile = self._ascii_safe_profile(self.user_data_dir)
        self._clear_singleton(profile)
        try:
            self._context = self._pw.chromium.launch_persistent_context(
                profile, **launch_kwargs
            )
        except Exception as exc:
            # Профиль занят «осиротевшим» Chrome (singleton) или повреждён —
            # откатываемся на свежий временный профиль, чтобы всё же запуститься.
            import tempfile
            import time as _t
            log.warning("Не удалось открыть профиль (%s). Свежий профиль...",
                        str(exc).splitlines()[0] if str(exc) else exc)
            fresh = os.path.join(tempfile.gettempdir(), f"ogame_profile_{int(_t.time())}")
            os.makedirs(fresh, exist_ok=True)
            self._context = self._pw.chromium.launch_persistent_context(
                fresh, **launch_kwargs
            )
        self._page = self._context.pages[0] if self._context.pages else self._context.new_page()

    def _clear_singleton(self, profile: str) -> None:
        """Удалить singleton-локи профиля (иначе Chrome «пересылает» и выходит)."""
        import os as _os
        for name in ("SingletonLock", "SingletonCookie", "SingletonSocket"):
            try:
                _os.remove(_os.path.join(profile, name))
            except OSError:
                pass

    def _ascii_safe_profile(self, path: str) -> str:
        """Вернуть путь профиля без не-ASCII символов (иначе Chromium падает)."""
        import os as _os
        import tempfile
        try:
            path.encode("ascii")
            _os.makedirs(path, exist_ok=True)
            return path
        except (UnicodeEncodeError, OSError):
            safe = _os.path.join(tempfile.gettempdir(), "ogame_bot_profile")
            _os.makedirs(safe, exist_ok=True)
            log.warning("Профиль перенесён в ASCII-путь: %s", safe)
            return safe

    def login(self) -> None:
        self._ensure_browser()
        server = self._srv()
        if not server:
            raise RuntimeError("Не задан account.server_url в конфиге.")

        # 1) Пробуем уже сохранённую сессию: открываем игровой сервер.
        try:
            self._page.goto(COMPONENT_URL.format(server=server, component="overview"),
                            wait_until="domcontentloaded")
        except Exception as exc:
            log.warning("Не удалось открыть сервер: %s", exc)
        self._dismiss_popups()
        if self._wait_logged_in(8000):
            log.info("Сессия активна, вход не требуется.")
            return

        # 2) Автологин, если заданы логин/пароль.
        acc = self.cfg.account
        if acc.email and acc.password:
            log.info("Пробую автоматический вход в лобби…")
            self._try_lobby_login()
            if self._wait_logged_in(25000):
                log.info("Автовход выполнен.")
                return

        # 3) Ручной вход: открываем лобби и ЖДЁМ, пока игрок войдёт и откроет
        #    вселенную (игра откроется в новой вкладке — мы её найдём).
        try:
            self._page.goto("https://lobby.ogame.gameforge.com/",
                            wait_until="domcontentloaded")
            self._dismiss_popups()
        except Exception:
            pass
        log.warning("Войдите в игру вручную: логин → выбор вселенной → «Играть». "
                    "Жду входа до 5 минут…")
        if self._wait_logged_in(300000):
            log.info("Вход в игру выполнен, продолжаю.")
        else:
            log.error("Не дождался входа в игру. Проверьте адрес сервера "
                      "(account.server_url) и выполните вход.")

    def _find_game_page(self):
        """Найти вкладку, где мы уже в игре (виден бар ресурсов)."""
        try:
            pages = list(self._context.pages)
        except Exception:
            pages = [self._page] if self._page else []
        for p in pages:
            try:
                if p.is_closed():
                    continue
                if p.query_selector(SELECTORS["resource_metal"]) is not None:
                    return p
            except Exception:
                continue
        return None

    def _wait_logged_in(self, timeout_ms: int, poll_ms: int = 1500) -> bool:
        """Ждать, пока в любой вкладке появится игра; переключиться на неё."""
        deadline = time.time() + timeout_ms / 1000.0
        while time.time() < deadline:
            page = self._find_game_page()
            if page is not None:
                self._page = page
                # Запомнить фактический origin сервера (игрок мог выбрать другую
                # вселенную, чем указано в конфиге).
                try:
                    from urllib.parse import urlparse
                    u = urlparse(page.url)
                    if u.scheme and u.netloc:
                        self._server_base = f"{u.scheme}://{u.netloc}"
                except Exception:
                    pass
                try:
                    page.bring_to_front()
                except Exception:
                    pass
                return True
            self._dismiss_popups()
            time.sleep(poll_ms / 1000.0)
        return False

    def _is_logged_in(self) -> bool:
        return self._find_game_page() is not None

    def _try_lobby_login(self) -> None:
        """Best-effort автозаполнение формы лобби Gameforge (капчу не решаем)."""
        acc = self.cfg.account
        try:
            self._page.goto("https://lobby.ogame.gameforge.com/",
                            wait_until="domcontentloaded")
            self._dismiss_popups()
            if self._page.query_selector(SELECTORS["lobby_email"]):
                self._page.fill(SELECTORS["lobby_email"], acc.email)
                self._page.fill(SELECTORS["lobby_password"], acc.password)
                self._page.click(SELECTORS["lobby_login_btn"])
                self._page.wait_for_timeout(5000)
                self._dismiss_popups()
            # Нажать «Играть» у нужной вселенной, если получится (иначе игрок сам).
            self._click_play_button()
        except Exception as exc:  # pragma: no cover - сетевое
            log.warning("Автовход в лобби не удался: %s", exc)

    def _click_play_button(self) -> None:
        for sel in ["button.button-lobby-play",
                    "a:has-text('Играть')", "a:has-text('Play')",
                    "button:has-text('Играть')", "button:has-text('Play')"]:
            try:
                el = self._page.query_selector(sel)
                if el and el.is_visible():
                    el.click()
                    self._page.wait_for_timeout(3000)
                    return
            except Exception:
                continue

    def _dismiss_popups(self) -> None:
        """Закрыть типовые баннеры GDPR / награды / промо."""
        for sel in [
            "button#init7-cookie-consent-banner-accept",
            ".cookiebanner button",
            "button:has-text('Принять')",
            "button:has-text('Accept')",
            ".openX_int_closeButton",
            "a.dialogClose, .close-dialog, .closeBtn",
        ]:
            try:
                el = self._page.query_selector(sel)
                if el and el.is_visible():
                    el.click()
                    self._page.wait_for_timeout(300)
            except Exception:
                pass

    # --- Чтение состояния --------------------------------------------------
    def get_state(self) -> GameState:
        self._ensure_browser()
        state = GameState(planets=self._read_planets())
        if state.planets:
            state.planets[0].is_homeworld = True
            self.refresh(state.planets[0])
        state.research = self._read_research()
        state.attacks = self._read_attacks(state)
        return state

    def _read_planets(self) -> List[PlanetState]:
        planets: List[PlanetState] = []
        items = self._page.query_selector_all(SELECTORS["planet_list"])
        if not items:
            planets.append(PlanetState(id="p1", name="Планета", coords="",
                                       temperature=self.cfg.sim_temperature))
            return planets
        for idx, item in enumerate(items):
            link = item.query_selector("a.planetlink, a")
            href = link.get_attribute("href") if link else ""
            title = (link.get_attribute("title") if link else "") or ""
            coords = self._extract_coords(title)
            name_el = item.query_selector(".planet-name")
            name = name_el.inner_text().strip() if name_el else f"Планета {idx+1}"
            pid = self._extract_cp(href) or f"p{idx+1}"
            planets.append(PlanetState(id=pid, name=name, coords=coords,
                                       temperature=self.cfg.sim_temperature))
        return planets

    def _read_research(self) -> dict:
        server = self._srv()
        url = COMPONENT_URL.format(server=server, component="research")
        try:
            self._page.goto(url, wait_until="domcontentloaded")
            self._dismiss_popups()
        except Exception:
            return {}
        levels = {}
        for key, r in RESEARCH.items():
            sel = SELECTORS["technology_level"].format(tech_id=r.tech_id)
            el = self._page.query_selector(sel)
            if el:
                val = el.get_attribute("data-value") or el.inner_text()
                try:
                    levels[key] = int(re.sub(r"\D", "", val) or 0)
                except ValueError:
                    pass
        return levels

    def _read_attacks(self, state: GameState) -> List[Attack]:
        """Прочитать входящие враждебные флоты со строки событий."""
        attacks: List[Attack] = []
        try:
            rows = self._page.query_selector_all(SELECTORS["event_row"])
        except Exception:
            return attacks
        for row in rows:
            mtype = row.get_attribute(SELECTORS["hostile_attr"]) or ""
            # mission-type 1 = атака, 2 = ACS-атака в OGame.
            if mtype not in ("1", "2"):
                continue
            arrival = row.get_attribute("data-arrival-time")
            dest = row.query_selector(".destCoords") or row.query_selector(".coordsOrigin")
            coords = self._extract_coords(dest.inner_text() if dest else "")
            pid = next((p.id for p in state.planets if p.coords == coords),
                       state.planets[0].id if state.planets else "p1")
            try:
                attacks.append(Attack(pid, float(arrival)))
            except (TypeError, ValueError):
                pass
        return attacks

    def _extract_coords(self, title: str) -> str:
        m = re.search(r"\[(\d+:\d+:\d+)\]", title)
        return m.group(1) if m else ""

    def _extract_cp(self, href: str) -> str:
        m = re.search(r"cp=(\d+)", href or "")
        return m.group(1) if m else ""

    def _switch_planet(self, planet: PlanetState) -> None:
        if planet.id.startswith("p"):
            return
        server = self._srv()
        url = COMPONENT_URL.format(server=server, component="supplies") + f"&cp={planet.id}"
        self._page.goto(url, wait_until="domcontentloaded")
        self._dismiss_popups()

    def refresh(self, planet: PlanetState) -> PlanetState:
        self._ensure_browser()
        server = self._srv()
        url = COMPONENT_URL.format(server=server, component="supplies")
        if not planet.id.startswith("p"):
            url += f"&cp={planet.id}"
        self._page.goto(url, wait_until="domcontentloaded")
        self._dismiss_popups()
        self._read_resources_into(planet)
        self._read_levels_into(planet, category="supply")

        # Постройки (facilities).
        url_f = COMPONENT_URL.format(server=server, component="facilities")
        if not planet.id.startswith("p"):
            url_f += f"&cp={planet.id}"
        self._page.goto(url_f, wait_until="domcontentloaded")
        self._dismiss_popups()
        self._read_levels_into(planet, category="facility")
        # Флот читаем только при наличии верфи — иначе кораблей быть не может,
        # а лишний заход на fleetdispatch тормозит и «залипает» на ранней игре.
        if planet.level("shipyard") >= 1:
            self._read_ships_into(planet)
        else:
            planet.ships = {}
        planet.is_busy = self._detect_busy()
        return planet

    def _read_ships_into(self, planet: PlanetState) -> None:
        server = self._srv()
        url = COMPONENT_URL.format(server=server, component="fleetdispatch")
        if not planet.id.startswith("p"):
            url += f"&cp={planet.id}"
        try:
            self._page.goto(url, wait_until="domcontentloaded")
            self._dismiss_popups()
        except Exception:
            return
        for key, s in SHIPS.items():
            el = self._page.query_selector(
                SELECTORS["technology_level"].format(tech_id=s.tech_id))
            if not el:
                continue
            val = el.get_attribute("data-value") or el.inner_text()
            try:
                planet.ships[key] = int(re.sub(r"\D", "", val) or 0)
            except ValueError:
                pass

    def _read_resources_into(self, planet: PlanetState) -> None:
        def amount(sel_key: str) -> float:
            el = self._page.query_selector(SELECTORS[sel_key])
            if not el:
                return 0.0
            raw = el.get_attribute("data-raw")
            if raw:
                try:
                    return float(raw)
                except ValueError:
                    pass
            return _parse_amount(el.inner_text())

        planet.resources = Resources(
            metal=amount("resource_metal"),
            crystal=amount("resource_crystal"),
            deuterium=amount("resource_deuterium"),
        )

    def _read_levels_into(self, planet: PlanetState, category: str) -> None:
        for key, b in BUILDINGS.items():
            if b.category != category:
                continue
            sel = SELECTORS["technology_level"].format(tech_id=b.tech_id)
            el = self._page.query_selector(sel)
            if not el:
                continue
            val = el.get_attribute("data-value") or el.inner_text()
            try:
                planet.levels[key] = int(re.sub(r"\D", "", val) or 0)
            except ValueError:
                planet.levels[key] = 0

    def _detect_busy(self) -> bool:
        for sel in [".construction.active", ".buildlistRow", "#productionboxbuildingcomponent .construction"]:
            el = self._page.query_selector(sel)
            if el and el.is_visible():
                return True
        return False

    # --- Действия ----------------------------------------------------------
    def build(self, planet: PlanetState, building_key: str, tech_id: int) -> bool:
        self._ensure_browser()
        b = building_by_tech_id(tech_id)
        component = "facilities" if (b and b.category == "facility") else "supplies"
        server = self._srv()
        url = COMPONENT_URL.format(server=server, component=component)
        if not planet.id.startswith("p"):
            url += f"&cp={planet.id}"
        self._page.goto(url, wait_until="domcontentloaded")
        self._dismiss_popups()
        self._human_pause()
        try:
            tile = self._page.query_selector(SELECTORS["technology"].format(tech_id=tech_id))
            if not tile:
                log.warning("Не найден элемент постройки tech_id=%s", tech_id)
                return False
            tile.click()
            self._page.wait_for_timeout(800)
            btn = self._page.query_selector(SELECTORS["upgrade_button"])
            if not btn or not btn.is_visible() or not btn.is_enabled():
                log.warning("Кнопка апгрейда недоступна для tech_id=%s", tech_id)
                return False
            self._human_pause()
            btn.click(timeout=5000)
            self._page.wait_for_timeout(1200)
            planet.is_busy = True
            return True
        except Exception as exc:  # pragma: no cover - сетевое
            log.warning("Ошибка постройки tech_id=%s: %s", tech_id, exc)
            return False

    def research(self, key: str, tech_id: int) -> bool:
        self._ensure_browser()
        server = self._srv()
        url = COMPONENT_URL.format(server=server, component="research")
        try:
            self._page.goto(url, wait_until="domcontentloaded")
            self._dismiss_popups()
            self._human_pause()
            tile = self._page.query_selector(SELECTORS["technology"].format(tech_id=tech_id))
            if not tile:
                return False
            tile.click()
            self._page.wait_for_timeout(800)
            btn = self._page.query_selector(SELECTORS["upgrade_button"])
            if not btn or not btn.is_visible() or not btn.is_enabled():
                return False
            self._human_pause()
            btn.click(timeout=5000)
            self._page.wait_for_timeout(1200)
            return True
        except Exception as exc:  # pragma: no cover - сетевое
            log.warning("Ошибка исследования tech_id=%s: %s", tech_id, exc)
            return False

    def build_ship(self, planet: PlanetState, key: str, tech_id: int, amount: int = 1) -> bool:
        self._ensure_browser()
        server = self._srv()
        url = COMPONENT_URL.format(server=server, component="shipyard")
        if not planet.id.startswith("p"):
            url += f"&cp={planet.id}"
        try:
            self._page.goto(url, wait_until="domcontentloaded")
            self._dismiss_popups()
            self._human_pause()
            tile = self._page.query_selector(SELECTORS["technology"].format(tech_id=tech_id))
            if not tile:
                return False
            tile.click()
            self._page.wait_for_timeout(600)
            inp = self._page.query_selector(SELECTORS["ship_amount_input"])
            if inp:
                inp.fill(str(amount))
            btn = self._page.query_selector(SELECTORS["ship_build_button"])
            if not btn or not btn.is_visible() or not btn.is_enabled():
                return False
            self._human_pause()
            btn.click(timeout=5000)
            self._page.wait_for_timeout(1200)
            return True
        except Exception as exc:  # pragma: no cover - сетевое
            log.warning("Ошибка постройки корабля tech_id=%s: %s", tech_id, exc)
            return False

    def send_fleet(self, mission: FleetMission) -> bool:
        """Best-effort отправка флота через компонент fleetdispatch.

        Многошаговый мастер OGame (выбор кораблей -> цель -> миссия -> ресурсы)
        сильно зависит от версии; здесь базовая реализация, при необходимости
        подправьте селекторы под свой сервер.
        """
        self._ensure_browser()
        server = self._srv()
        cp = "" if mission.origin_id.startswith("p") else f"&cp={mission.origin_id}"
        url = COMPONENT_URL.format(server=server, component="fleetdispatch") + cp
        try:
            self._page.goto(url, wait_until="domcontentloaded")
            self._dismiss_popups()
            # Шаг 1: выбрать корабли.
            for skey, count in mission.ships.items():
                s = SHIPS[skey]
                inp = self._page.query_selector(f"#ship_{s.tech_id} input, input[name='am{s.tech_id}']")
                if inp:
                    inp.fill(str(count))
            self._click_if_present("#continueToFleet2, #continue")
            # Шаг 2: координаты цели.
            c = Coords.parse(mission.target_coords)
            for field_id, value in (("galaxy", c.galaxy), ("system", c.system), ("position", c.position)):
                el = self._page.query_selector(f"#{field_id}Input, input[name='{field_id}']")
                if el:
                    el.fill(str(value))
            self._click_if_present("#continueToFleet3, #continue")
            # Шаг 3: миссия + ресурсы.
            self._select_mission(mission.mission)
            for res_id, val in (("metal", mission.resources.metal),
                                ("crystal", mission.resources.crystal),
                                ("deuterium", mission.resources.deuterium)):
                el = self._page.query_selector(f"#{res_id}Input, input[name='{res_id}']")
                if el and val > 0:
                    el.fill(str(int(val)))
            self._human_pause()
            self._click_if_present("#sendFleet, .send_fleet, #start")
            self._page.wait_for_timeout(1200)
            return True
        except Exception as exc:  # pragma: no cover - сетевое
            log.warning("Ошибка отправки флота: %s", exc)
            return False

    def _select_mission(self, mission: str) -> None:
        # mission-type: 3 транспорт, 4 развёртывание, 7 колонизация.
        code = {"transport": "3", "deployment": "4",
                "colonization": "7", "fleetsave": "4"}.get(mission, "3")
        self._click_if_present(f"#missionButton{code}, [data-mission='{code}']")

    def _click_if_present(self, selector: str) -> None:
        el = self._page.query_selector(selector)
        if el and el.is_visible():
            el.click()
            self._page.wait_for_timeout(600)

    def scan_empty_slots(self, near: Coords, max_results: int = 20) -> List[Coords]:
        """Просканировать галактику вокруг near и вернуть пустые слоты."""
        self._ensure_browser()
        server = self._srv()
        found: List[Coords] = []
        for ds in range(0, 4):
            for system in {near.system - ds, near.system + ds}:
                if system < 1 or system > 499 or len(found) >= max_results:
                    continue
                url = (COMPONENT_URL.format(server=server, component="galaxy")
                       + f"&galaxy={near.galaxy}&system={system}")
                try:
                    self._page.goto(url, wait_until="domcontentloaded")
                    self._dismiss_popups()
                    rows = self._page.query_selector_all(SELECTORS["galaxy_row"])
                    for pos, row in enumerate(rows, start=1):
                        if row.query_selector(".empty_filter, .empty"):
                            found.append(Coords(near.galaxy, system, pos))
                except Exception:
                    continue
        return found[:max_results]

    def _human_pause(self) -> None:
        time.sleep(random.uniform(self.cfg.min_action_delay, self.cfg.max_action_delay))

    def close(self) -> None:
        try:
            if self._context:
                self._context.close()
            if self._pw:
                self._pw.stop()
        except Exception:
            pass
