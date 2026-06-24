# GODOT_BUILD_RU.md — демо-игра Worldforge: сборка .exe и запуск на Godot 4.6

## Что это за демо

Полноценная мини-игра на Godot 4 поверх детерминированного C++-движка
(`worldsim/godot_port/`). Поток ровно как вы просили:

**Меню настроек мира** -> выбрать глобальную карту (те же `.world`, что в HTML),
ввести **сид** или нажать **Случайный**, задать **лет симуляции 0-10000**, включить/
выключить **режиссёра истории**, нажать **«Сгенерировать мир»**.

**Мировой вид (энциклопедия):**
- **карта стран** — ч/б рельеф, каждая держава своим цветом, города/столицы точками;
- **скраббер лет** вверху (0..N) + **play/pause** — остановитесь в любом году, границы
  держав перерисуются на этот год (по кадрам эпох);
- **текстовая история справа** — эпохи, легенды, угрозы, список держав; названия
  **стран и правителей кликабельны** (url-ссылки): клик открывает карточку их истории
  (основание, династия, правители, вера, столица, деяния, конец);
- **клик по стране прямо на карте** — тоже открывает её карточку;
- **«Сохранить историю»** — пишет `chronicle_*.json` (с секцией `map`), который
  открывается и во вкладке «Страны» HTML-вьюера.

Один сид + те же настройки -> один и тот же мир (детерминизм C++-ядра сохранён;
галочка «Режиссёр» переключает его рантайм-флагом `directorEnabled`).

---

## Что подготовлено в C++ (чтобы демо это умела)

- `src/hexengine.hpp` — добавлен рантайм-флаг `directorEnabled` (галочка меню;
  off => нейтральная директива, как `-DNO_DIRECTOR`). Детерминизм обоих режимов проверен.
- `godot_port/gdextension/src/worldforge_node.*` — биндинг расширен:
  `generate(map, seed, years, use_director)` теперь возвращает, кроме нарратива,
  ещё `map` (terrain/realmColors/cities/frames/routes/tribes — как в `chronicle.json`)
  и `states` (каждая со списком правителей) — это данные для карты по годам и
  кликабельной энциклопедии.

> Биндинг компилируется против godot-cpp на вашей машине шагом `scons` (см. ниже) —
> в этой среде godot-cpp не разворачивался. Все обращения к движку выверены по `src/`,
> godot-типы повторяют рабочий паттерн исходного модуля 09.

---

## Сборка (Godot 4.6)

Нужно: **Godot 4.6** (редактор + шаблоны экспорта той же версии), **SCons**,
компилятор C++17 (gcc/clang или MSVC на Windows).

```bash
cd worldsim/godot_port

# 1) биндинги godot-cpp под вашу версию редактора:
./fetch_godot_cpp.sh 4.6

# 2) собрать расширение (.so/.dll/.framework кладётся в worldforge/bin/):
cd gdextension
scons platform=linux   target=template_debug      # для запуска из редактора
scons platform=linux   target=template_release     # для экспортированного билда
#   platform=windows  -> .dll   ·   platform=macos -> .framework
```

---

## Запуск проекта на Godot 4.6 (из консоли)

```bash
# открыть в редакторе:
godot --path worldsim/godot_port/worldforge -e

# или сразу запустить игру (главная сцена res://main.tscn):
godot --path worldsim/godot_port/worldforge
```
(`godot` — путь к бинарю Godot 4.6; на Windows это `Godot_v4.6-stable_win64.exe`.)
Если класс `Worldforge` «не загружен» — соберите шаг 2 под `template_debug` и
проверьте, что либа в `worldforge/bin/` совпадает с именем в `worldforge.gdextension`.

---

## Команда для создания .exe (Windows-лаунчер)

Один раз создайте пресет экспорта (через GUI — надёжнее всего):
`Project -> Export... -> Add... -> Windows Desktop` (шаблоны Godot 4.6 должны быть
установлены: `Editor -> Manage Export Templates...`). Затем — из консоли:

```bash
# release-либа расширения уже собрана (шаг 2, target=template_release)
godot --headless --path worldsim/godot_port/worldforge \
      --export-release "Windows Desktop" build/Worldforge.exe
```
Для других ОС:
```bash
godot --headless --path worldsim/godot_port/worldforge --export-release "Linux/X11" build/Worldforge.x86_64
godot --headless --path worldsim/godot_port/worldforge --export-release "macOS"     build/Worldforge.zip
```
Карты `res://map/*.world` копируются в `user://` при первом запуске, поэтому
экспортированный `.exe` работает без доп. шагов. Свои карты — положите в `worldforge/map/`.

---

## Сводка команд

```bash
cd worldsim/godot_port
./fetch_godot_cpp.sh 4.6
cd gdextension && scons platform=windows target=template_release   # .dll в worldforge/bin/

# запуск на Godot 4.6:
godot --path ../worldforge

# сборка .exe (после создания пресета "Windows Desktop"):
godot --headless --path ../worldforge --export-release "Windows Desktop" build/Worldforge.exe
```

## Альтернатива без Godot (если нужен только файл истории)
```bash
cd worldsim && bash build.sh
./chronicle map/world_large.world $RANDOM --years 10000 --export-json history.json
#   -> открыть viewer/worldforge_mod.html, вкладка «Страны», загрузить history.json
```
