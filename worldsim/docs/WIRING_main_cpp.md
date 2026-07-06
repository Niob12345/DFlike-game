# Подключение к настоящему `main.cpp` (Simulation)

Тестовый хост `HexEngine` доказал, что системы работают на реальной карте.
Чтобы перенести их в боевой движок (`main.cpp::Simulation`), нужно три шага.
Существующие системы (Records/Fidelity, катаклизмы, религия, золотые века,
restorations) **не трогаются** — они продолжают работать через `Site.x,y`.

## Шаг 1. Поля и заголовки

В начало `main.cpp`:
```cpp
#include "worldmap.hpp"
#include "hexworld.hpp"
#include "hexsim.hpp"
```
`State` уже расширен в `world.hpp` (поля `hexes`, `cityIds`, `capitalCity`,
`homelandHex`, `trust`).

В класс `Simulation` добавить:
```cpp
class Simulation : public HexSystems<Simulation> {
public:
    WorldMap map;                  // загруженная карта
    std::vector<int> hexOwner;     // map.N(), -1 = ничьё
    std::vector<City>   cities;
    std::vector<War>    wars;
    std::vector<Treaty> treaties;
    // ...существующие поля...
};
```
`HexSystems` ожидает методы, которые в `Simulation` уже есть:
`makeSite, addRecord, spawnFigure, killState, dynById, currentRuler,
peopleById, aliveCount, chron, rng, year, states, sites, figures, peoples,
styles`. Сигнатуры совпадают — нужен лишь `WorldMap* map` или ссылка; в CRTP
он обращается как `D.map->...`, поэтому держите `map` полем и в методах
`HexSystems` замените `*D.map` на `D.map` если храните по значению (или
заведите `WorldMap* mapPtr = &map;`).

## Шаг 2. Загрузка карты в конструкторе

```cpp
explicit Simulation(uint64_t seed, int years, const std::string& worldFile)
  : rng(seed), endYear(years)
{
    map = WorldMap::load(worldFile);
    hexOwner.assign(map.N(), -1);
}
```
Seed берите из `map.masterSeed`, чтобы карта и история шли от одного зерна.

## Шаг 3. Правки в существующих функциях

### `foundState()` — сажать на карту
Заменить случайные координаты столицы:
```cpp
// было: int cx=rng.range(2,MAPW-3), cy=rng.range(2,MAPH-3);
//       s.capitalSite = makeSite("capital", peopleId, s.id, cx, cy);
int home = findHomeland(9000 + s.id);
s.homelandHex = home;
claimHex(s.id, home);
int cid = foundCity(s.id, home, /*capital=*/true);  // создаёт City + Site
// s.capitalSite уже проставлен внутри foundCity
```
`MAPW/MAPH` больше не нужны (можно оставить как заглушки).

### `tick()` — порядок вызова
Старый мгновенный блок войны (раздел «3) war / expansion» и
«4) rebellion … 5) collapse») **отключить/заменить**. Новый порядок в конце
существующих экономических расчётов:
```cpp
growFrontiers();      // рост территории по карте
updateCities();       // основание/рост/упадок городов
updateWars();         // ведение длительных войн
maybeDeclareWar();    // объявление по casus с учётом договоров
updateDiplomacy2();   // договоры/доверие/предательства (заменяет updateDiplomacy)
// ...существующие: maybeSpawnCataclysm/applyCataclysms/updateGlobalThreats/
//    religion/golden ages/maybeRestoration/checkRacialExtinction...
```
Старую `updateDiplomacy()` удалить (её роль выполняет `updateDiplomacy2`).

### `killState()` — освобождать хексы
Добавить в начало (после установки `s.ended`):
```cpp
for (int h : s.hexes) hexOwner[h] = -1;
s.hexes.clear(); s.territory = 0;
```
Остальное (deposed-династия, руины столицы, разрыв отношений) — без изменений.
`HexSystems::occupyLoser` уже переносит хексы/города победителю ДО вызова
`killState`, так что освобождать будут только то, что не занято.

### Рост населения/экономики
Существующий экономический блок в `tick()` можно оставить, но для привязки к
карте полезно добавить (как в тестовом `economyTick`): стартовые и потолочные
значения из суммы `map.fertility[h]` и `mineralsAtHex(...)` по `s.hexes`.

## Что НЕ менять
- `Record`/`Fidelity`/`queryLocation`/`queryBooks/Legends/NpcAccounts` — работают
  как есть (сайты городов теперь на реальных хексах, лишь точнее).
- Катаклизмы/глобальные угрозы — работают; следующий этап (не сейчас) — сделать
  их пространственными через `map.distVolcano`, плиты и `neigh()`.
- Религия, золотые века, restorations — без изменений.

## Детерминизм
`Simulation(map.masterSeed, years, file)` + форки RNG → карта и хроника
воспроизводимы из одного зерна. `mineralsAtHex` пересчитывается из
`map.masterSeed` тем же алгоритмом, что worldgen.

## Godot-обёртка (следующий слой)
- Загрузка `.world` на стороне Godot (GDScript читает файл в `PackedByteArray`,
  передаёт указатель в C++ через GDExtension), либо C++ читает файл напрямую.
- `Chronicle::Entry` стримить в Godot как сигналы для анимации таймлайна.
- Рендер: worldgen рисует террейн, поверх — слой владения (`hexOwner`),
  города (`cities[].hex`), активные войны (линии между столицами воюющих).
