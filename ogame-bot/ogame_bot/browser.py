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
from .data import BUILDINGS, building_by_tech_id
from .logger import get_logger
from .models import PlanetState, Resources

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

    # --- Жизненный цикл ----------------------------------------------------
    def _ensure_browser(self) -> None:
        if self._page is not None:
            return
        from playwright.sync_api import sync_playwright

        self._pw = sync_playwright().start()
        # Постоянный контекст -> сессия логина переживает перезапуски.
        self._context = self._pw.chromium.launch_persistent_context(
            self.user_data_dir,
            headless=self.cfg.headless,
            viewport={"width": 1280, "height": 800},
        )
        self._page = self._context.pages[0] if self._context.pages else self._context.new_page()

    def login(self) -> None:
        self._ensure_browser()
        server = self.cfg.account.server_url.rstrip("/")
        if not server:
            raise RuntimeError("Не задан account.server_url в конфиге.")
        url = COMPONENT_URL.format(server=server, component="overview")
        self._page.goto(url, wait_until="domcontentloaded")
        self._dismiss_popups()

        if self._is_logged_in():
            log.info("Сессия активна, вход не требуется.")
            return

        if not self._try_lobby_login():
            log.warning(
                "Автологин не удался. Войдите вручную в открытом браузере "
                "(headless=false), затем перезапустите бот — сессия сохранится."
            )
            # Дать время на ручной вход.
            self._page.wait_for_timeout(120_000)

    def _is_logged_in(self) -> bool:
        try:
            return self._page.query_selector(SELECTORS["resource_metal"]) is not None
        except Exception:
            return False

    def _try_lobby_login(self) -> bool:
        acc = self.cfg.account
        if not acc.email or not acc.password:
            return False
        try:
            self._page.goto("https://lobby.ogame.gameforge.com/", wait_until="domcontentloaded")
            self._dismiss_popups()
            self._page.fill(SELECTORS["lobby_email"], acc.email)
            self._page.fill(SELECTORS["lobby_password"], acc.password)
            self._page.click(SELECTORS["lobby_login_btn"])
            self._page.wait_for_timeout(4000)
            # Здесь обычно нужно выбрать вселенную/аккаунт — зависит от лобби.
            # Возвращаемся на игровой сервер.
            url = COMPONENT_URL.format(
                server=acc.server_url.rstrip("/"), component="overview"
            )
            self._page.goto(url, wait_until="domcontentloaded")
            self._dismiss_popups()
            return self._is_logged_in()
        except Exception as exc:  # pragma: no cover - сетевое
            log.warning("Ошибка автологина: %s", exc)
            return False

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
    def get_planets(self) -> List[PlanetState]:
        self._ensure_browser()
        planets: List[PlanetState] = []
        items = self._page.query_selector_all(SELECTORS["planet_list"])
        if not items:
            # Хотя бы текущая планета.
            planets.append(self._read_current_planet("p1", "Планета"))
            return planets
        for idx, item in enumerate(items):
            link = item.query_selector("a.planetlink, a")
            href = link.get_attribute("href") if link else ""
            title = (link.get_attribute("title") if link else "") or ""
            coords = self._extract_coords(title)
            name_el = item.query_selector(".planet-name")
            name = name_el.inner_text().strip() if name_el else f"Планета {idx+1}"
            pid = self._extract_cp(href) or f"p{idx+1}"
            planets.append(
                PlanetState(id=pid, name=name, coords=coords,
                            temperature=self.cfg.sim_temperature)
            )
        # Заполнить состояние первой планеты (открыта по умолчанию).
        if planets:
            self.refresh(planets[0])
        return planets

    def _extract_coords(self, title: str) -> str:
        m = re.search(r"\[(\d+:\d+:\d+)\]", title)
        return m.group(1) if m else ""

    def _extract_cp(self, href: str) -> str:
        m = re.search(r"cp=(\d+)", href or "")
        return m.group(1) if m else ""

    def _switch_planet(self, planet: PlanetState) -> None:
        if planet.id.startswith("p"):
            return
        server = self.cfg.account.server_url.rstrip("/")
        url = COMPONENT_URL.format(server=server, component="supplies") + f"&cp={planet.id}"
        self._page.goto(url, wait_until="domcontentloaded")
        self._dismiss_popups()

    def refresh(self, planet: PlanetState) -> PlanetState:
        self._ensure_browser()
        server = self.cfg.account.server_url.rstrip("/")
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
        planet.is_busy = self._detect_busy()
        return planet

    def _read_current_planet(self, pid: str, name: str) -> PlanetState:
        p = PlanetState(id=pid, name=name, coords="", temperature=self.cfg.sim_temperature)
        self.refresh(p)
        return p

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
        server = self.cfg.account.server_url.rstrip("/")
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
            if not btn or not btn.is_visible():
                log.warning("Кнопка апгрейда недоступна для tech_id=%s", tech_id)
                return False
            self._human_pause()
            btn.click()
            self._page.wait_for_timeout(1200)
            planet.is_busy = True
            return True
        except Exception as exc:  # pragma: no cover - сетевое
            log.warning("Ошибка постройки tech_id=%s: %s", tech_id, exc)
            return False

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
