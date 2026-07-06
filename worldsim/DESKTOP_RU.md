# Запуск Worldforge на ПК — инструкция

Три способа запустить проект как программу на компьютере — от самого быстрого к
самому «настоящему десктопному». Зависимости минимальны.

| Способ | Что это | Нужно |
|---|---|---|
| **A. Движок-CLI** | нативная программа: генерит мир и печатает летопись | `g++` (C++17) |
| **B. Карта в браузере** | политическая карта во времени + дороги/маршруты | `g++`, `python3`, браузер |
| **C. Десктоп-приложение (Godot)** | настоящий нативный GUI (не HTML) | Godot 4.3 + `scons` + `godot-cpp` |

---

## A. Движок как нативная программа (быстрее всего)

Движок уже **является программой для ПК** — это C++-бинарник, никакого HTML.

```bash
cd worldsim
make                 # или: bash build.sh   → ./chronicle, ./hs, tests/rt
# случайный мир на 10 000 лет (печатает выбранный seed):
./chronicle map/world_large.world 0 --years 10000 --random 5
# конкретный seed и даты-срезы:
./chronicle map/world_medium.world 7 1200 2800 4100
```
Windows (MinGW-w64):
```bat
g++ -std=c++17 -O2 src\chronicle.cpp -Isrc -o chronicle.exe
chronicle.exe map\world_large.world 0 --years 10000
```
Полезные ключи: `--years N`, `--range LO HI`, `--random K`, `--export-json FILE`,
`--map-interval N` (шаг кадров политической карты, по умолчанию 50; работает с
`--export-json`).

---

## B. Интерактивная политическая карта в браузере

### Один клик
```bash
cd worldsim
./desktop/play.sh                      # большой мир, 8000 лет (seed случайный)
./desktop/play.sh 271828 10000         # свой seed и срок
```
Windows: `desktop\play.bat 271828 10000`

Скрипт сам соберёт движок, сгенерирует мир (`viewer/out/chronicle.json`), поднимет
локальный сервер и откроет браузер. В продьюсере выберите размер мира **large
(500×300)** (чтобы совпало с large-картой) → вкладка **«Страны»** (история подгрузится
автоматически) → `⏯`. Тумблеры: **Маршруты**, **Дороги**, **Племёна**.

> Локальный сервер нужен, чтобы браузер мог автоматически подгрузить JSON
> (`?chronicle=…`); открытие HTML напрямую (file://) этого не позволяет — тогда
> загрузите `chronicle.json` кнопкой **«⤓ Хроника»** вручную.

### Вручную (полное совпадение карты и истории)
```bash
make
./chronicle map/world_large.world 271828 --years 8000 --map-interval 50 --export-json out.json
# открыть viewer/worldforge_mod.html в браузере → вкладка «Страны» → «⤓ Хроника» → out.json
```

---

## C. Десктоп-приложение (Godot) — настоящий GUI, не HTML

В репозитории есть **порт на Godot** (`godot_port/`): он встраивает тот же движок
(`hexengine.hpp`) как GDExtension и рисует карту нативно — это полноценное приложение
для Windows/Linux/macOS.

### Готовый Windows .exe (без установки Godot)
Самодостаточный `Worldforge.exe` (рантайм встроен) + рядом `libworldforge.windows.
template_release.x86_64.dll` — двойной клик, и всё. Собрать самому (кросс-компиляция
из Linux: нужны `mingw-w64`, `scons`, `curl`):
```bash
./desktop/build_windows_exe.sh     # → godot_port/worldforge/dist/Worldforge.exe (+ .dll)
```
Держите `.exe` и `.dll` в одной папке.

### Сразу запустить — один лаунчер (Linux/macOS)
```bash
cd worldsim
./desktop/run_godot.sh           # найдёт или СКАЧАЕТ Godot 4.3, соберёт расширение, запустит
./desktop/run_godot.sh --editor  # открыть в редакторе Godot (F5)
```
Windows: `desktop\run_godot.bat` (нужны MinGW g++ и `pip install scons`).
Скрипт сам: 1) находит/скачивает Godot 4.3 (офиц. релизы GitHub) в `worldsim/.godot/`,
2) добывает `godot-cpp` (git или тарбол), 3) собирает GDExtension (`scons`), 4) запускает
проект. Свой Godot: `GODOT=/путь/к/godot ./desktop/run_godot.sh`.

### Вручную
```bash
bash godot_port/fetch_godot_cpp.sh 4.3                       # godot-cpp (git→тарбол fallback)
cd godot_port/gdextension && scons platform=linux target=template_debug   # и/или template_release
# открыть godot_port/worldforge в Godot 4.3 (F5); экспорт в .exe/.app/.bin — Project ▸ Export.
```
Нужны: **Godot 4.3** (редактор), **SCons** (`pip install scons`), компилятор C++17.
`fetch_godot_cpp.sh` сам берёт `godot-cpp` через `git`, а если git к GitHub ограничен —
**падает на HTTPS-тарбол** (codeload), так что хватает обычного доступа к https.
Подробности — в `GODOT_BUILD_RU.md`.

> ✅ Проверено: расширение **реально собирается** этим путём — собраны
> `libworldforge.linux.template_{release,debug}.x86_64.so`, экспортируется
> `worldforge_library_init`, манифест `worldforge.gdextension` ссылается верно
> (для редактора нужен debug-вариант, для экспортируемой игры — release).
> В SConstruct включён `-fexceptions` (движок использует исключения в `WorldMap::load`).
> В песочнице нет самого рантайма Godot, чтобы запустить окно, — это делается на ПК
> с установленным редактором Godot 4.3 (открыть `godot_port/worldforge`, F5; экспорт в
> `.exe`/`.app`/`.bin` — Project ▸ Export).

---

## PDF-отчёт (опционально)
```bash
make report
./tools/worldreport map/world_large.world 271828 --years 10000 \
     --dates 600,2500,5000,7500,9500 --out report.json
python3 tests/make_report_pdf.py report.json report.pdf 271828   # нужен reportlab/pdf2image/pypdf
```

## Зависимости по ОС
- **Linux:** `g++`, `python3` (для способа B), опц. `scons`+Godot (C). `sudo apt install g++ python3`.
- **macOS:** Xcode CLT (`xcode-select --install`), `python3`; для C — Godot + `pip install scons`.
- **Windows:** MinGW-w64 (`g++`), Python; для C — Godot 4.3 + `pip install scons`.

## Итог
- Нужна «программа прямо сейчас» → **способ A** (CLI) или **B** (карта в браузере, один клик).
- Нужно **полноценное десктоп-приложение (не HTML)** → **способ C** (Godot-порт),
  собирается на ПК с тулчейном Godot.
