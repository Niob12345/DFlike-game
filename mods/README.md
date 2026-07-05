# Моддинг HexGuard

Самый быстрый способ создать контент — **встроенные редакторы** (меню игры):
юниты, навыки и карты сохраняются в мод `mods/custom/`, файлы которого
устроены ровно так, как описано ниже, и годятся как отправная точка.

Мод — это папка внутри `mods/` с манифестом `mod.json`:

```json
{"id": "my_mod", "name": "Мой мод", "version": "1.0"}
```

Моды загружаются в алфавитном порядке папок; более поздние перекрывают более
ранние и базовые данные.

## 1. Данные (JSON)

Файлы `operators.json`, `enemies.json`, `skills.json` и `maps/*.json` в папке
мода **сливаются** с базовыми (`hexguard/data/`): совпадающий id заменяет
запись, новый id добавляет её. Чтобы «понерфить» базового оператора, достаточно
переопределить только его поля целиком в записи с тем же id.

### Оператор

```json
{
  "my_op": {
    "name": "Имя", "class": "guard", "cost": 12, "block": 2,
    "position": "melee",                  // melee — на дорогу, ranged — на высоту
    "hp": 2000, "atk": 450, "def": 300, "res": 0,
    "attack_interval": 1.2, "redeploy_time": 45,
    "damage_type": "physical",            // или "arts"
    "range": [[0,0],[1,0]],               // зона атаки для направления «восток»
    "range_radius": 2,                    // альтернатива range: круг радиуса N
    "skill": "power_strike",
    "traits": {
      "dp_on_kill": 1,                    // +DP за убийство
      "heal_ally": true,                  // атаки лечат союзников (медик)
      "anti_air_priority": true,          // сначала бьёт летающих
      "slow_on_hit": {"mult": 0.5, "duration": 1.4}
    }
  }
}
```

`range` — список аксиальных смещений (q, r) от своего гекса при развороте на
восток; при развёртывании игрок поворачивает зону в любое из 6 направлений.

### Враг

```json
{
  "my_enemy": {
    "name": "Имя", "hp": 1000, "atk": 250, "def": 100, "res": 20,
    "speed": 0.5,                         // тайлов в секунду
    "attack_interval": 1.5, "attack_range": 0,   // >0 — стреляет по операторам
    "damage_type": "physical", "life_cost": 1,
    "flying": false,                      // летуны не блокируются, летят напрямую
    "reward_dp": 0,
    "tier": 2,                            // 1-5: уровень для автоволн, 0 — не включать
    "wave_cost": 3,                       // цена в бюджете генератора волн
    "abilities": [
      {"type": "regen", "hps": 20},
      {"type": "death_spawn", "enemy": "slime", "count": 2}   // распад при смерти
    ]
  }
}
```

Любой враг с `tier` 1–5 (в том числе созданный в редакторе врагов)
автоматически попадает в волны, которые строит генератор карт.

Поведение врагов: заблокированный бьёт того, кто его блокирует;
дальнобойный без блока выбирает оператора в радиусе, который нанёс больше
всех урона, а при равенстве — выставленного последним.

### Навык

```json
{
  "my_skill": {
    "name": "Имя", "sp_cost": 20,
    "trigger": "manual",                  // или "auto"
    "sp_regen": "time",                   // 1 SP/сек, или "attack" — 1 SP/атаку
    "initial_sp": 5, "duration": 10,
    "effects": [
      {"type": "buff_self", "stat": "atk_mult", "amount": 1.8},
      {"type": "gain_dp", "amount": 7},
      {"type": "heal_burst", "mult": 3.0},
      {"type": "aoe_damage", "mult": 2.0, "dtype": "arts"},
      {"type": "stun_in_range", "duration": 2.5},
      {"type": "heal_self", "fraction": 0.3}
    ]
  }
}
```

Статы для `buff_self`: `atk`, `def`, `res`, `block` (прибавка) и `atk_mult`,
`def_mult`, `aspd_mult`, `speed_mult` (множитель).

**Зональные эффекты** (их создаёт редактор навыков) действуют в явно заданных
гексах `tiles` — смещениях от юнита при взгляде на восток, поворачиваемых
вместе с ним:

```json
{"type": "zone_damage", "tiles": [[1,0],[2,0]], "dtype": "arts",
 "mult": 2.0, "hits": 3, "max_targets": 4},
{"type": "zone_heal",   "tiles": [[0,0],[1,0]], "mult": 1.5, "max_targets": 2},
{"type": "zone_stun",   "tiles": [[2,0]], "duration": 2.5},
{"type": "zone_slow",   "tiles": [[1,0]], "mult": 0.5, "duration": 3},
{"type": "zone_debuff", "tiles": [[1,0]], "stat": "atk_mult", "amount": 0.7,
 "duration": 5},
{"type": "zone_buff_allies", "tiles": [[0,0],[1,0]], "stat": "aspd_mult",
 "amount": 1.4, "duration": 10}
```

Без поля `tiles` зональный эффект действует по зоне атаки юнита.

**Призыв юнитов** — эффект `summon`: выставляет операторов с
`"summon_only": true` (не занимают карточки, лимит отряда и DP) в свободные
подходящие гексы зоны; `duration` 0 — насовсем, иначе исчезают через N секунд:

```json
{"type": "summon", "unit": "summon_marionetka", "count": 2,
 "tiles": [[1,0],[1,-1]], "duration": 25}
```

**Бесконечные навыки** — `"duration": -1` у навыка: после активации баффы
не спадают, SP не перезаряжается (одноразовое необратимое усиление,
как «Вечная ярость» у Ярости).

### Карта

`maps/имя.json` — новая карта появится в меню (или заменит базовую с тем же id):

```json
{
  "id": "z01", "name": "Моя карта",
  "layout": [
    "#########",
    "#1..H...#",
    "#####..B#",
    "#########"
  ],
  "initial_dp": 12, "dp_regen": 1.0, "life": 3, "max_deployed": 6,
  "waves": [
    {"delay": 5, "spawns": [
      {"enemy": "slime", "count": 4, "interval": 2.0, "spawn": "1",
       "route": [[4, 1]], "delay": 0}
    ]}
  ]
}
```

Символы раскладки (offset-сетка odd-r, нечётные ряды сдвинуты вправо):
`#` пусто, `.` дорога, `H` возвышенность, `O` пропасть, `B` база,
цифры `1`–`9` — точки спавна. `route` — контрольные точки (столбец, ряд);
между ними враги идут кратчайшим путём (A*), летуны — по прямой.

## 2. Скрипты (Python)

`script.py` в папке мода с функцией `setup(api)` выполняется при загрузке:

```python
def setup(api):
    # новый тип эффекта навыка — можно ссылаться из skills.json
    api.register_skill_effect("my_effect", my_handler)   # fn(game, op, fx)

    # подписка на события каждой партии
    api.on("enemy_killed", lambda game, enemy, killer: game.gain_dp(1))

    # сырые данные до парсинга — можно править программно
    api.raw["operators"]["vanguard_verny"]["cost"] = 6
```

События: `game_start`, `game_end`, `wave_start`, `enemy_spawned`,
`enemy_killed`, `enemy_leaked`, `operator_deployed`, `operator_retreated`,
`operator_died`, `skill_used`, `damage_dealt`, `tick`.

В обработчиках доступен весь `Game`: `game.enemies`, `game.operators`,
`game.deal_damage(...)`, `game.heal(...)`, `game.gain_dp(...)`,
`game.log.append("...")` и т.д. Полный пример — `mods/example_mod/`.
