# Hex Tactics

Тактическая стратегия на гексагональной карте: реальное время с тактической
паузой, бой в духе Arknights (оборона точки от волн), data-driven контент.
Этот репозиторий содержит **Этап 1 (прототип)** из ТЗ: hex grid + movement +
basic combat — как headless C++17 ядро, отделённое от рендеринга.

> Графического слоя (SFML/SDL2) пока нет намеренно: ядро — чистая Model,
> которую потом отрисует View. Так прототип собирается в CI без графических
> зависимостей, а боевая логика проверяется тестами.

## Что уже работает

| Механика ТЗ | Где |
|---|---|
| Hex-сетка (axial/cube), distance, LOS, range | `include/hextactics/hex.hpp` |
| Terrain: cost, passable, cover, blocks-LOS | `grid.hpp` / `src/grid.cpp` |
| A* pathfinding по hex с учётом стоимости | `pathfinding.hpp` / `.cpp` |
| Типы урона (моддируемые), armor/resist/pen/crit/dodge/block/cover | `damage.hpp` / `.cpp` |
| Юниты: роли, статы, шаблон↔рантайм | `unit.hpp` |
| Реальное время + пауза + скорость (x0.25…x4) | `battle.hpp` / `.cpp` |
| Deployment с бюджетом очков | `Battle::deploy` |
| Волны врагов, blocking/aggro, цель «защита точки» | `battle.cpp` |
| Загрузка контента из JSON (units/maps/damage) | `data.hpp` / `.cpp`, `json.hpp` |

## Сборка и запуск

Нужен только компилятор C++17 и CMake (≥3.16). Никаких внешних зависимостей.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure   # юнит-тесты ядра
./build/hextactics_demo data                 # headless-демка одной миссии
```

Демка загружает `data/`, расставляет отряд, запускает симуляцию на x2 и печатает
ASCII-срез поля каждые 3 секунды. Легенда: `G` Guardian, `R` Ranger,
`P` Pyromancer (заглавные — защитники), строчные — враги, `#` стена, `^` гора,
`,` лес, `~` вода, `*` цель.

## Архитектура

Model/View разделены (ТЗ §4.2). Ядро — статическая библиотека
`hextactics_core`, ничего не знающая о выводе:

```
include/hextactics/   публичные заголовки ядра
src/                  реализация ядра (.cpp)
apps/demo/            консольный драйвер (временный «View»)
tests/                бездепендентный тест-харнесс (CHECK-макрос)
data/                 весь игровой контент в JSON
```

Симуляция шагает фиксированными слайсами (1/30 c) — поведение не зависит от
частоты кадров и от множителя скорости. RNG детерминирован от сида: один сид →
один и тот же исход боя (проверяется тестом).

## Data-driven контент и моддинг (ТЗ §4.1, §7)

Весь контент — во внешних JSON; чтобы добавить юнит, карту или **новый тип
урона**, перекомпилировать ядро не нужно.

### `data/damage_types.json`
```json
{ "damageTypes": [
  { "id": "piercing", "physical": true,  "display": "Piercing" },
  { "id": "fire",     "physical": false, "display": "Fire" }
] }
```
`physical: true` — урон режется бронёй (flat, с учётом `penetration`);
`false` — режется сопротивлением `resist[<id>]` (доля 0..1; отрицательное =
уязвимость). Новый тип (`acid`, `holy`, …) добавляется одной строкой.

### `data/units/<id>.json`
```json
{
  "id": "ranger", "name": "Ranger", "role": "dps",
  "maxHp": 140, "attack": 46, "damageType": "piercing", "penetration": 4,
  "critChance": 0.2, "critMultiplier": 1.7,
  "armor": 2, "resist": { "fire": 0.1 },
  "dodgeChance": 0.0, "blockChance": 0.0, "blockAmount": 0.0,
  "attackRange": 4, "attackInterval": 0.9,
  "moveSpeed": 0.0, "blockCount": 0, "deployCost": 7
}
```
Роли: `tank` / `dps` / `support` / `special`. `moveSpeed: 0` — стационарный
защитник; `> 0` — наступающий враг (тайлы в секунду по стоимости движения).
`blockCount` — сколько врагов юнит держит в ближнем бою (танкование чока).

### `data/maps/<name>.json`
Карта + миссия в одном документе: список тайлов (`q,r,terrain,elevation,
deployable`), необязательные переопределения параметров terrain, и блок
`mission` (цель, жизни, бюджет деплоя, расписание спавнов). См.
`data/maps/verge_pass.json`.

## Дальше по ТЗ

Следующие этапы (не в этом прототипе): навыки/способности с cooldown и SP,
баффы/дебаффы со стеками, боссы с фазами, графический слой (SFML/SDL2),
сюжет/Visual Novel и база, порт на Android. Ядро спроектировано так, чтобы
эти системы наращивались поверх без переписывания (data-driven, Model/View).
