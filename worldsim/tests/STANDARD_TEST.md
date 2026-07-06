# STANDARD_TEST.md — «Стандартный тест мира» (Block STD-TEST)

Этот файл описывает повторяемый тест движка истории, чтобы его не нужно было
расписывать заново. Любой ассистент/разработчик, открыв этот файл, сразу поймёт,
что делать.

## Цель

Прогнать мир на 10 000 лет на **полностью случайном сиде И случайной карте** и
ответить на три блока вопросов — по пяти датам и по всей истории — так, будто
рассказываешь историю мира. Один сид воспроизводит и карту, и историю целиком.

## Шаги

### Шаг 0. Сборка
```bash
cd worldsim
bash build.sh                                   # ./chronicle, ./hs, tests/rt
g++ -std=c++17 -O2 -Wno-unused-variable -Wno-sign-compare \
    tools/worldreport.cpp -Isrc -o tools/worldreport
```

### Шаг 1. Случайная карта + случайный сид (базовая функция)
Карта генерируется **родным генератором проекта** (Tectonic Worldforge из
`viewer/worldforge_mod.html`), запускаемым без браузера через `tools/genworld.js`
(Node). Тот же сид задаёт и карту, и историю.
```bash
# одной командой: случайный сид → карта → 5 дат → полная летопись
bash tests/run_standard_test.sh            # сид/даты выбираются случайно и печатаются
# либо вручную:
SEED=$(node -e 'process.stdout.write(String((BigInt(Math.floor(Math.random()*2**31))<<32n)|BigInt(Math.floor(Math.random()*2**32))))')
node tools/genworld.js "$SEED" large world_$SEED.world      # ← карта из генератора
./chronicle world_$SEED.world $SEED --years 10000 --random 0 --export-json world10k.json
```
`genworld.js <seed> <small|medium|large> <out.world>` — это тот же алгоритм
(плиты, тектоника, эрозия, реки, биомы v5.2), что печёт штатные карты; мы лишь
гоняем его headless. `large` = 500×300 = 150 000 гексов, прогон ~13 c.
**Карта и сид случайны при каждом запуске; зафиксируй напечатанный сид, чтобы мир воспроизвести.**

### Шаг 2. Анализ ПЯТИ ДАТ
Пользователь присылает пять дат (годы 1..10000). Если дат нет — взять пять
репрезентативных, разнесённых по эпохам. Выгрузить срез по датам тем же сидом:
```bash
./tools/worldreport world_$SEED.world $SEED --years 10000 \
     --dates Y1,Y2,Y3,Y4,Y5 --out report.json
```

**ДВОЙНОЕ ЛЕТОИСЧИСЛЕНИЕ (обязательно).** Каждую дату называть в ДВУХ системах:
- **год от Сотворения** (абсолютный, `yearFromCreation` = сам год);
- **год Эпохи** — какая из пяти макро-эпох идёт и какой это её год
  (`macroEra` + `yearOfEra`), плюс текущий **подпериод** и его год
  (`subPeriod` + `yearOfSubPeriod`).
Пример: «3650 год от Сотворения — это 331-й год Эпохи Героев, подпериод „Век Крови“».

По каждой дате ответить (всё есть в `report.json`):
- **датировка** в обеих системах (см. выше);
- **сколько держав** в мире (живых), разбивка empire/feudal/settled/tribal/colony;
- **кто доминирует и кто ими правит** — топ-державы: имя, форма правления, раса,
  правитель + архетип + династия + срок, вера, война/мир;
- **расовый состав империй** — `racialComposition` (доля гексов/населения по расам,
  отметка savage для орков/троллинов и т.п.);
- **что происходит в мире сейчас** — эпоха/подпериод, войны, угрозы, вера, экономика
  (инфляция, купцы, голод) — рассказать как историю;
- **какие континенты и острова открыты** — `discoveredLands` (родные земли
  `exp@-1`; открытые экспедициями — с годом; заселённые vs пустые);
- **какие протяжённые торговые пути есть и чем торгуют** — `tradeRoutes`
  (море/суша, товар, концы, длина, транзит) + `goodsTraded`.

## Система эпох (летоисчисление)

Хронология двухуровневая (см. `src/eras.hpp`):

**Уровень 1 — пять МАКРО-эпох, строго в этом порядке (одностороннее течение):**
Эпоха Сотворения → Эпоха Богов → Эпоха Мифов → Эпоха Героев → Эпоха Железа.
- Длительность каждой: **1000–3500 лет** (Эпоха Железа — терминальная, идёт до конца мира).
- Переход — через **значимое глобальное событие**: явление/уход богов, убийство
  великого зверя мифа, исчерпание чудовищ. Если к 3500 году знакового деяния не
  случилось — эпоху завершает **придуманное мировое событие** из тематического пула
  (катаклизм, Великая Война, война богов, исполнившееся пророчество и т.п.).

**Уровень 2 — ПОДПЕРИОДЫ (3–5 на эпоху, по состоянию мира):**
Золотой век ▸ Серебряный/Стабильный ▸ Тёмный век ▸ Век Крови ▸ Век Открытий ▸
Век Забвения ▸ Век Возрождения. Имя подпериода тематично для своей макро-эпохи
(Тёмный век — это «Ночь Чудовищ» в Эпохе Мифов, но «Долгая Ночь» в Эпохе Железа).
Полный список — поле `history.subPeriods[]`; срез на дату — поля `subPeriod*`.

### Шаг 3. Вся история за 10 000 лет
Из блока `history` в `report.json` (и/или текстового вывода `chronicle`):
макро-эпохи (5) с дат-границами и подпериоды (`subPeriods`), сколько держав
поднялось/пало, войны, экспедиции/колонии/кругосветки, мировые угрозы (тёмные
владыки) и их исход, веры, легендарные фигуры, величайшие державы по пиковой
территории, «режиссёр» (стиль и ритм).
Рассказать связную историю мира от Сотворения до финального года.

### Шаг 3b. Худшая мировая угроза (самая тяжёлая по последствиям)
Из блока `history.worstThreat` (выбирается по: исход → держав погублено →
потери смертных → длительность). Сообщить:
- **в каком году угроза атаковала мир** (`attackYear`);
- **сколько лет шла война** с ней (`warYears` = endYear − attackYear);
- **какой герой её победил** (`champion`, + раса `championRace`);
- последствия: `outcome`, держав погублено, размер/потери тёмного воинства,
  размер коалиции.
- **бестиарий** (`docs/WORLD_THREATS.md` §4–5): темперамент владыки (`temperament`),
  манера поражения (`defeatMode`), пышность (`pageantry`), год возможного возврата
  (`returnYear`), именные генералы (`generals[]` — имя + «эффект, пока жив»),
  число лейтенантов (`lieutenants`), состав воинства по тирам/апексу (`host[]`).
Полный реестр угроз сида — поле `history.threats[]`. См. также `docs/WORLD_THREATS.md`.

### Итог
Свести в PDF (см. `tests/make_report_pdf.py`).

## Воспроизводимость
Один и тот же `(map, seed)` → побайтово один и тот же мир. `worldreport` —
вывод-онли (без ГСЧ, не трогает движок), поэтому даёт тот же мир, что `chronicle`.
Сверка: поле `meta.director` в обоих выводах обязано совпадать.

## Заметка о картах
В поставляемых картах слой `landReg` пуст, поэтому `worldreport` сам строит
принадлежность гексов к материкам заливкой связных компонент суши и привязкой к
ближайшей фиче-материку (детерминированно, чистое чтение карты).

---

---

## Приложение: ПОЛНАЯ ЛЕТОПИСЬ (пример случайного мира со всей информацией)

Случайный прогон: **сид `213813983654934438`**, карта сгенерирована родным генератором проекта (`node tools/genworld.js 213813983654934438 large`), 10 000 лет, режиссёр — **the Tide**. Один этот сид воспроизводит и карту, и историю целиком.

### Пять макро-эпох (случайные, нераунд-границы)

| Эпоха | Годы от Сотворения | Длит. | Чем открыта |
|---|---|---|---|
| The Age of Creation | 0–1385 | 1386 | the world is shaped and the first peoples stir |
| The Age of the Gods | 1386–2649 | 1264 | the gods enter the young world |
| The Age of Myth | 2650–4360 | 1711 | the gods withdraw behind the veil; monsters and legends walk the world |
| The Age of Heroes | 4361–5841 | 1481 | the great beast Nau the Elder Dragon is slain by a champion |
| The Age of Iron | 5842–10000 | 4159 | the great beasts are spent; an age of iron, trade and mortal kingdoms dawns |

### Подпериоды

- **The Age of Creation:** the Rekindling of the World (0–119), the Formless Dark (120–170), the Primordial Chaos (171–951), the Shaping Years (952–1071), the Dawn Flourishing (1072–1191), the Shaping Years (1192–1371), the Rekindling of the World (1372–1385)
- **The Age of the Gods:** the Temple Peace (1386–1422), the Wrath of the Gods (1423–2176), the Divine Radiance of Bilwinri (2177–2296), the Temple Peace (2297–2649)
- **The Age of Myth:** the Age of Legends (2650–2980), the Beast-Wars (2981–3100), the Age of Legends (3101–3487), the Age of Marvels (3488–3607), the Age of Legends (3608–3795), the Beast-Wars (3796–4002), the Age of Legends (4003–4122), the Beast-Wars (4123–4242), the Age of Legends (4243–4360)
- **The Age of Heroes:** the Age of Champions (4361–4492), the Age of Blood (4493–4690), the Age of Champions (4691–4810), the Age of Blood (4811–4930), the Age of Champions (4931–5050), the Age of Blood (5051–5170), the Age of Champions (5171–5373), the Age of Blood (5374–5511), the Age of Champions (5512–5583), the Fall of Heroes (5584–5703), the Age of Champions (5704–5823), the Age of Blood (5824–5841)
- **The Age of Iron:** the Age of Concord (5842–5993), the Age of War (5994–6113), the Age of Concord (6114–6252), the Age of Discovery (6253–6372), the Age of Concord (6373–6561), the Age of War (6562–6681), the Age of Concord (6682–6801), the Age of War (6802–6940), the Age of Concord (6941–7092), the Age of War (7093–7154), the Long Night (7155–7274), the Age of Concord (7275–7431), the Age of War (7432–7551), the Age of Concord (7552–7727), the Age of Discovery (7728–7847), the Age of War (7848–7967), the Age of Concord (7968–8114), the Age of Discovery (8115–8234), the Age of Concord (8235–8398), the Age of War (8399–8518), the Age of Concord (8519–8701), the Age of War (8702–8821), the Age of Concord (8822–9038), the Age of War (9039–9158), the Age of Concord (9159–9438), the Age of War (9439–9601), the Age of Concord (9602–9741), the Age of War (9742–9861), the Age of Concord (9862–9992), the Age of War (9993–10000)

### Мировые угрозы и бестиарий

**Zugru the Deathless Lich** (нежить, 61–171, **catastrophic**) — погублено держав 34; победитель Hanwe the Lichbane (Halflings).
  - темперамент patient; гибель UNMADE; пышность 3/4; возврат —; генералов 3, лейтенантов 8.
  - воинство 122,925; союз выставил ~151,738, потерял ~68,282.

**Rugogh the Hungering Void** (бездна, 1319–1423, **catastrophic**) — погублено держав 36; победитель Kahsu the Sealbearer (Lizardfolk).
  - темперамент patient; гибель SEALED; пышность 3/4; возврат 2262; генералов 4, лейтенантов 9.
  - воинство 11,955; союз выставил ~3,255,874, потерял ~1,465,143.

**Nau the Elder Dragon** (дракон, 4348–4361, **triumphant**) — погублено держав 0; победитель Hanhocki the Dragonslayer (Halflings).
  - темперамент reckless; гибель SCATTERED; пышность 2/4; возврат 4632; генералов 2, лейтенантов 3.
  - воинство 9,959; союз выставил ~11,881,331, потерял ~950,506.

**Zodu the Hungering Void** (бездна, 4596–4601, **triumphant**) — погублено держав 0; победитель Dikuttu the Sealbearer (Gnomes).
  - темперамент patient; гибель UNMADE; пышность 2/4; возврат —; генералов 2, лейтенантов 3.
  - воинство 21,938; союз выставил ~3,377,550, потерял ~270,204.

**Gor the Elder Dragon** (дракон, 5011–5019, **triumphant**) — погублено держав 0; победитель Tobe the Dragonslayer (Halflings).
  - темперамент reckless; гибель SLAIN; пышность 2/4; возврат —; генералов 3, лейтенантов 3.
  - воинство 11,692; союз выставил ~4,993,103, потерял ~399,448.

**Mubau the Worldfire Drake** (дракон, 5164–5170, **triumphant**) — погублено держав 0; победитель Hanraren the Dragonslayer (Halflings).
  - темперамент proud; гибель SCATTERED; пышность 2/4; возврат 5734; генералов 2, лейтенантов 2.
  - воинство 13,691; союз выставил ~3,864,772, потерял ~309,181.

**Ghazgu the Hungering Void** (бездна, 5571–5584, **pyrrhic**) — погублено держав 3; победитель Bicacka the Sealbearer (Halflings).
  - темперамент proud; гибель SEALED; пышность 2/4; возврат 6411; генералов 2, лейтенантов 3.
  - воинство 20,454; союз выставил ~8,234,391, потерял ~2,470,317.

**Bozo the Stoneborn Devourer** (титан, 6900–6907, **triumphant**) — погублено держав 0; победитель Babe the Titanbane (Halflings).
  - темперамент wrathful; гибель CAST_DOWN; пышность 3/4; возврат 7588; генералов 4, лейтенантов 8.
  - воинство 3,308; союз выставил ~1,715,821, потерял ~137,265.

**Bamo the Colossus** (титан, 7133–7155, **costly**) — погублено держав 2; победитель Mihaheby the Titanbane (Halflings).
  - темперамент cruel; гибель SLAIN; пышность 2/4; возврат —; генералов 2, лейтенантов 3.
  - воинство 2,188; союз выставил ~3,698,462, потерял ~591,753.

**Mokgoz the Mountain-Walker** (титан, 7289–7295, **triumphant**) — погублено держав 0; победитель Rihuto the Titanbane (Halflings).
  - темперамент proud; гибель BOUND; пышность 3/4; возврат 8579; генералов 3, лейтенантов 7.
  - воинство 2,458; союз выставил ~2,235,573, потерял ~178,845.

**Ghazdak the Colossus** (титан, 7632–7645, **triumphant**) — погублено держав 0; победитель Bilrenpo the Titanbane (Halflings).
  - темперамент proud; гибель BOUND; пышность 2/4; возврат 8765; генералов 2, лейтенантов 3.
  - воинство 2,029; союз выставил ~6,778,766, потерял ~542,301.

**Krugork the Maw Between Worlds** (бездна, 8107–8114, **triumphant**) — погублено держав 1; победитель Mucu the Sealbearer (Halflings).
  - темперамент cunning; гибель UNMADE; пышность 2/4; возврат —; генералов 2, лейтенантов 2.
  - воинство 14,198; союз выставил ~1,361,380, потерял ~108,910.

**Narmo the Demon King** (демон, 9070–9076, **triumphant**) — погублено держав 0; победитель Hantu the Demonbane (Halflings).
  - темперамент cunning; гибель BANISHED; пышность 2/4; возврат 9534; генералов 3, лейтенантов 6.
  - воинство 57,690; союз выставил ~2,964,930, потерял ~237,194.

**Zug the Lord of the Pit** (демон, 9952–9961, **triumphant**) — погублено держав 0; победитель Tobpi the Demonbane (Halflings).
  - темперамент wrathful; гибель BANISHED; пышность 2/4; возврат 10446; генералов 2, лейтенантов 3.
  - воинство 79,858; союз выставил ~3,053,547, потерял ~244,283.

### Худшая угроза (двойная датировка)

**Rugogh the Hungering Void** — атака в **1319 от Сотворения** (= 1320-й год эпохи «The Age of Creation»); война **104 лет**; победитель **Kahsu the Sealbearer** (Lizardfolk). Исход **catastrophic**: 36 держав погублено. Тёмное воинство 11,955; союз (8 держав) выставил ~3,255,874, потерял ~1,465,143.

### Величайшие державы (пик территории)

| # | Держава | Раса | Пик | Годы |
|---|---|---|---|---|
| 1 | Rapiweby | Halflings | 890 | 5606–7167 |
| 2 | Crimson Sovereignty of Cumohe | Halflings | 685 | 7745–ныне |
| 3 | Cawean Empire | Halflings | 646 | 5356–6921 |
| 4 | Tobmewig | Halflings | 574 | 7728–9543 |
| 5 | Iron Empire of Towitu | Halflings | 520 | 8372–9946 |
| 6 | Imperium of Bilweck | Halflings | 486 | 8008–ныне |
| 7 | Sovereignty of the Burning Coin | Halflings | 424 | 4499–5101 |
| 8 | Mopuby | Halflings | 408 | 8965–9933 |

### Полная текстовая летопись движка (`chronicle`)

Полный нарратив за все 10 000 лет этого случайного мира:

```text
PROCEDURAL CHRONICLE TEST — 10000 years
map: /tmp/wf_std/world_213813983654934438.world (500x300)   seed: 213813983654934438
snapshot dates: (none)


########################################################
 THE AGES OF THE WORLD — 10000 YEARS OF HISTORY
########################################################

Named eras, as the chroniclers would reckon them:
      0-1385   The Age of Creation            (the world is shaped and the first peoples stir)
   1386-2649   The Age of the Gods            (the gods enter the young world)
   2650-4360   The Age of Myth                (the gods withdraw behind the veil; monsters and legends walk the world)
   4361-5841   The Age of Heroes              (the great beast Nau the Elder Dragon is slain by a champion)
   5842-10000  The Age of Iron                (the great beasts are spent; an age of iron, trade and mortal kingdoms dawns)

Statistical timeline (per 250 years): A=realms W=avg-wars C=cities T=routes D=darkage !=threat
      0-249    A= 7.5 W= 0.0 C=   11 T= 0.0 D= 3.6 !=0.4  dark-lord risen  
    250-499    A=10.2 W= 0.0 C=   29 T= 0.1 D=10.2 !=0.0  dark age         
    500-749    A=10.2 W= 0.0 C=   55 T= 0.0 D=10.2 !=0.0  dark age         
    750-999    A=10.4 W= 0.0 C=   72 T= 0.1 D= 8.2 !=0.0  dark age         
   1000-1249   A=10.7 W= 0.1 C=   94 T= 0.0 D= 0.0 !=0.0  long peace       
   1250-1499   A= 8.7 W= 0.1 C=  129 T= 0.9 D= 3.2 !=0.4  dark-lord risen  
   1500-1749   A=10.5 W= 0.0 C=  148 T= 1.0 D=10.5 !=0.0  dark age         
   1750-1999   A=10.5 W= 0.1 C=  165 T= 1.0 D=10.5 !=0.0  dark age         
   2000-2249   A=11.0 W= 0.0 C=  184 T= 1.0 D= 7.6 !=0.0  dark age         
   2250-2499   A=11.6 W= 0.7 C=  220 T= 0.1 D= 0.0 !=0.0  long peace       ##
   2500-2749   A=15.0 W= 3.3 C=  281 T= 2.3 D= 0.0 !=0.0  balance          ########
   2750-2999   A=14.3 W= 3.0 C=  337 T= 4.1 D= 0.0 !=0.0  balance          ########
   3000-3249   A=13.4 W= 3.4 C=  386 T= 1.6 D= 0.0 !=0.0  balance          ##########
   3250-3499   A=14.2 W= 3.3 C=  450 T= 2.0 D= 0.0 !=0.0  balance          #########
   3500-3749   A=15.7 W= 5.5 C=  499 T= 2.3 D= 0.0 !=0.0  balance          ##############
   3750-3999   A=16.1 W= 7.1 C=  556 T= 2.8 D= 0.0 !=0.0  strife           #################
   4000-4249   A=15.5 W= 6.8 C=  602 T= 2.8 D= 0.0 !=0.0  strife           #################
   4250-4499   A=15.8 W= 6.8 C=  656 T= 3.6 D= 0.0 !=0.1  strife           #################
   4500-4749   A=15.7 W= 9.0 C=  689 T= 3.4 D= 0.0 !=0.0  strife           ######################
   4750-4999   A=15.9 W= 8.5 C=  733 T= 2.4 D= 0.0 !=0.0  strife           #####################
   5000-5249   A=15.9 W= 7.4 C=  785 T= 2.1 D= 0.0 !=0.1  strife           ##################
   5250-5499   A=15.7 W= 5.9 C=  868 T= 4.3 D= 0.1 !=0.0  balance          ###############
   5500-5749   A=15.6 W= 5.6 C=  934 T= 2.5 D= 4.5 !=0.1  balance          ##############
   5750-5999   A=16.0 W= 6.6 C= 1003 T= 2.5 D= 0.0 !=0.0  strife           ################
   6000-6249   A=16.0 W= 5.1 C= 1086 T= 2.5 D= 0.0 !=0.0  balance          ############
   6250-6499   A=16.2 W= 5.7 C= 1196 T= 1.4 D= 0.0 !=0.0  balance          ##############
   6500-6749   A=16.1 W= 5.6 C= 1282 T= 2.4 D= 0.0 !=0.0  balance          #############
   6750-6999   A=16.1 W= 8.0 C= 1355 T= 5.3 D= 0.1 !=0.0  strife           ###################
   7000-7249   A=15.4 W= 5.9 C= 1444 T= 3.2 D= 2.5 !=0.1  balance          ###############
   7250-7499   A=15.6 W= 5.4 C= 1518 T= 0.0 D= 0.1 !=0.0  balance          #############
   7500-7749   A=15.3 W= 4.7 C= 1584 T= 1.4 D= 0.2 !=0.1  balance          ############
   7750-7999   A=15.6 W= 5.5 C= 1659 T= 1.9 D= 0.2 !=0.0  balance          #############
   8000-8249   A=15.8 W= 4.7 C= 1718 T= 3.6 D= 0.1 !=0.0  balance          ###########
   8250-8499   A=15.4 W= 4.6 C= 1776 T= 2.6 D= 0.1 !=0.0  balance          ###########
   8500-8749   A=15.6 W= 6.2 C= 1828 T= 0.8 D= 0.0 !=0.0  balance          ###############
   8750-8999   A=15.2 W= 5.4 C= 1888 T= 3.1 D= 0.0 !=0.0  balance          ##############
   9000-9249   A=15.9 W= 4.5 C= 1967 T= 4.5 D= 0.1 !=0.0  balance          ###########
   9250-9499   A=16.0 W= 5.1 C= 2053 T= 4.5 D= 0.0 !=0.0  balance          ############
   9500-9749   A=16.3 W= 7.2 C= 2116 T= 3.4 D= 0.1 !=0.0  strife           #################
   9750-9999   A=15.8 W= 5.8 C= 2216 T= 6.3 D= 0.1 !=0.0  balance          ##############

OVER 10000 YEARS:
  563 realms rose and 547 of them fell. 16 stand at the end.
  1051 wars were fought; 367 lasted over 40 years (longest: 146 years).
  250 cities were sacked and 622 razed to ruins across the ages.
  498 expeditions set out: 7 founded colonies, 12 circumnavigated the world.
  221 trade routes were established; 67 treaties were betrayed.
  transit tolls: 22436 levies skimmed 1242 wealth from passing trade across the ages (richest on transit: [Rapiweby], 103).
  6 wars were fought over control of a toll-rich trade node.
  1221 noble houses held the realms' provinces; 588 times the magnates rose and cast down a throne (most rebellious court: [Crimson Sovereignty of Cumohe], loyalty 0).

  HARSH FRONTIER over the ages (ice/desert/peaks settled by peaceful expansion):
    1108 harsh tiles were claimed — 1101 by developed realms, 7 by tribes/chiefdoms.
    of them 948 were resource-rich tiles taken for their wealth (avg deposit value 2.9).
    7 of the harsh claims were prized lodes (gold/gems/rare ore) seized by tribes reaching beyond their easy lands.
    2 harsh tiles were seized to command trade corridors — passes, fords and oases astride the caravan roads, held for their tolls.

  RESILIENCE OF REALMS (after deep slumps from war/famine):
    62 realms slumped below half their peak and recovered past 80%.
    92 lingered in the slump for 50+ years and never recovered.
    145 were finished off (conquered/devoured) within 50 years of slumping.
    recovery rate among realms given the chance (not soon conquered): 40%.
    of those slumps: 195 were bled white (lost their people to war), 77 were dispossessed (lost their lands).

  WHY THE WARS WERE FOUGHT (casus belli, drawn from the map):
    resource wars 234  (gold/ore 95, fertile valleys 112, river trade 21, trade nodes 6)
    wars of faith 62 | race wars (raid/purge) 0 | vengeance 253 | betrayal 19 | reclamation 0 | plain conquest 483

  THE GREATEST WARS OF THE AGE:
   2747-2883  [Bilpirian Empire] vs [Mugmiwo] to avenge old wrongs
        136 yrs, 55 battles, 55 lands taken, 4 cities sacked/3 razed; exhausted peace (flared up 4x)
   5708-5854  [Tobreckan Empire] vs [Burning Imperium of Bilrimin] of naked conquest
        146 yrs, 42 battles, 42 lands taken, 7 cities sacked/0 razed; exhausted peace (flared up 4x)
   9244-9374  [Imperium of the Burning Coin] vs [Rospian Empire] in a sudden treacherous strike
        130 yrs, 60 battles, 60 lands taken, 5 cities sacked/0 razed; exhausted peace (flared up 4x)
   3021-3160  [Kitazfu] vs [Free Empire of Tiktife] of naked conquest
        139 yrs, 40 battles, 40 lands taken, 10 cities sacked/3 razed; exhausted peace (flared up 3x)
   3579-3698  [Bilpirian Empire] vs [Imperium of the Iron Caravan] to avenge old wrongs
        119 yrs, 64 battles, 57 lands taken, 7 cities sacked/1 razed; attacker prevails (flared up 4x)
   9511-9653  [Hanrawig] vs [Crimson Sovereignty of Cumohe] as a war of faith
        142 yrs, 42 battles, 42 lands taken, 1 cities sacked/2 razed; exhausted peace (flared up 4x)
   6635-6772  [Cawean Empire] vs [Hegemony of the Conquering Bazaar] for the fertile valleys of the frontier
        137 yrs, 45 battles, 42 lands taken, 2 cities sacked/3 razed; exhausted peace (flared up 4x)
   5789-5928  [Cewean Empire] vs [Unyielding Hegemony of Puruhi] of naked conquest
        139 yrs, 45 battles, 45 lands taken, 2 cities sacked/0 razed; exhausted peace (flared up 4x)
  ECONOMY: 4309 famines, 9 price-revolutions, 112 embargoes, 522 mines exhausted; 2 world economic collapses.
  10 merchant princes rose to fortune; 0 merchants still ply the roads (avg inflation now 1.00).
  418 cataclysms struck (231 natural, 187 otherworldly).
  14 rose to WORLD THREATS led by dark lords (10 triumphant, 1 costly, 1 pyrrhic, 2 catastrophic, 0 apocalyptic; 76 realms devoured).
  28 faiths were founded (2 still living, 25 forgotten; 13 were dark creeds).
  5 people(s) were wiped from the world entirely:
       the Lizardfolk of Zizazi — lost in year 4354
       the Catfolk of Kimupiki — lost in year 246
       the Orcs of Gornaghon — lost in year 88
       the Kobolds of Nizikeen — lost in year 133
       the Orcs of Moknoshan — lost in year 93

The great world-threats and their fates:
  Zugru the Deathless Lich (61-171, catastrophic): 34 realms fell; slain by Hanwe the Lichbane.
       dark host: 122925 strong (58519 skeleton legions, 44878 shambling dead, 12310 ghouls, 3401 grave-knights, 1646 death-knights, 2171 savage hordes flocking to the banner); 3 named lieutenants.
       in the war: 122806 of the host destroyed, 3 lieutenants cut down, 68282 of the alliance's own fell.
  Rugogh the Hungering Void (1319-1423, catastrophic): 36 realms fell; slain by Kahsu the Sealbearer.
       dark host: 11955 strong (8320 mind-thralls, 2327 star-spawn, 1300 stalkers, 8 the core entities); 4 named lieutenants.
       in the war: 11954 of the host destroyed, 4 lieutenants cut down, 1465143 of the alliance's own fell.
  Nau the Elder Dragon (4348-4361, triumphant): 0 realms fell; slain by Hanhocki the Dragonslayer.
       dark host: 9959 strong (9007 dragon-cultists, 556 the dragon-brood, 331 wyverns and drakes, 65 great dragons); 2 named lieutenants.
       in the war: 8632 of the host destroyed, 2 lieutenants cut down, 950506 of the alliance's own fell.
  Zodu the Hungering Void (4596-4601, triumphant): 0 realms fell; slain by Dikuttu the Sealbearer.
       dark host: 21938 strong (19313 mind-thralls, 826 star-spawn, 1789 stalkers, 10 the core entities); 2 named lieutenants.
       in the war: 20136 of the host destroyed, 2 lieutenants cut down, 270204 of the alliance's own fell.
  Gor the Elder Dragon (5011-5019, triumphant): 0 realms fell; slain by Tobe the Dragonslayer.
       dark host: 11692 strong (10333 dragon-cultists, 1123 the dragon-brood, 209 wyverns and drakes, 27 great dragons); 3 named lieutenants.
       in the war: 10682 of the host destroyed, 3 lieutenants cut down, 399448 of the alliance's own fell.
  Mubau the Worldfire Drake (5164-5170, triumphant): 0 realms fell; slain by Hanraren the Dragonslayer.
       dark host: 13691 strong (13018 dragon-cultists, 411 the dragon-brood, 237 wyverns and drakes, 25 great dragons); 2 named lieutenants.
       in the war: 13294 of the host destroyed, 2 lieutenants cut down, 309181 of the alliance's own fell.
  Ghazgu the Hungering Void (5571-5584, pyrrhic): 3 realms fell; slain by Bicacka the Sealbearer.
       dark host: 20454 strong (16198 mind-thralls, 2513 star-spawn, 1736 stalkers, 7 the core entities); 2 named lieutenants.
       in the war: 18366 of the host destroyed, 2 lieutenants cut down, 2470317 of the alliance's own fell.
  Bozo the Stoneborn Devourer (6900-6907, triumphant): 0 realms fell; slain by Babe the Titanbane.
       dark host: 3308 strong (127 titan-spawn, 841 stone giants, 2335 earth-elementals, 5 living colossi); 4 named lieutenants.
       in the war: 3245 of the host destroyed, 4 lieutenants cut down, 137265 of the alliance's own fell.
  Bamo the Colossus (7133-7155, costly): 2 realms fell; slain by Mihaheby the Titanbane.
       dark host: 2188 strong (215 titan-spawn, 844 stone giants, 1116 earth-elementals, 13 living colossi); 2 named lieutenants.
       in the war: 1854 of the host destroyed, 2 lieutenants cut down, 591753 of the alliance's own fell.
  Mokgoz the Mountain-Walker (7289-7295, triumphant): 0 realms fell; slain by Rihuto the Titanbane.
       dark host: 2458 strong (239 titan-spawn, 795 stone giants, 1410 earth-elementals, 14 living colossi); 3 named lieutenants.
       in the war: 2268 of the host destroyed, 3 lieutenants cut down, 178845 of the alliance's own fell.
  Ghazdak the Colossus (7632-7645, triumphant): 0 realms fell; slain by Bilrenpo the Titanbane.
       dark host: 2029 strong (237 titan-spawn, 534 stone giants, 1238 earth-elementals, 20 living colossi); 2 named lieutenants.
       in the war: 1945 of the host destroyed, 2 lieutenants cut down, 542301 of the alliance's own fell.
  Krugork the Maw Between Worlds (8107-8114, triumphant): 1 realms fell; slain by Mucu the Sealbearer.
       dark host: 14198 strong (11391 mind-thralls, 2177 star-spawn, 626 stalkers, 4 the core entities); 2 named lieutenants.
       in the war: 10655 of the host destroyed, 2 lieutenants cut down, 108910 of the alliance's own fell.
  Narmo the Demon King (9070-9076, triumphant): 0 realms fell; slain by Hantu the Demonbane.
       dark host: 57690 strong (31600 imps and lesser fiends, 4913 hell-hounds, 10373 blood-legionaries, 1631 pit-brutes, 9173 enslaved orcs and goblins); 3 named lieutenants.
       in the war: 53660 of the host destroyed, 3 lieutenants cut down, 237194 of the alliance's own fell.
  Zug the Lord of the Pit (9952-9961, triumphant): 0 realms fell; slain by Tobpi the Demonbane.
       dark host: 79858 strong (37317 imps and lesser fiends, 11678 hell-hounds, 15583 blood-legionaries, 2128 pit-brutes, 13152 enslaved orcs and goblins); 2 named lieutenants.
       in the war: 66779 of the host destroyed, 2 lieutenants cut down, 244283 of the alliance's own fell.
  Across all the ages, the dark hosts numbered 374343 monsters and slaves; 346276 were destroyed and 36 of their captains slain by the free realms.

The toll of catastrophe and the long recovery:
  Disasters and dark hosts claimed some 8726855 souls across the ages; 1975438 fled their ruined homes as refugees to kinder lands.
  199 lands were scorched or blighted and 2 cities cast down into ruin; in time, 140 of those ruins were resettled and rebuilt.

The unseen hand that paced this age — the Tide:
  This world's chronicle was shaped by a director who moves the world in tides — storms, then long mending calms.
  Over the years it granted 403 reliefs after great upheavals, stayed 403 catastrophes, stirred 0 sleeping calms toward conflict, and reined in 0 runaway wars.

The principal faiths of the world:
  the Faith of Mug               polytheist, founded 6671 (dark) — 10 realm(s) keep it now.
  the Faith of Han               polytheist, founded 5632 (dark) — 6 realm(s) keep it now.
  the Faith of Gobit             polytheist, founded 4382 (forgotten 6259) — 0 realm(s) keep it now.
  the Faith of Bil               polytheist, founded 9664 (forgotten 9785) — 0 realm(s) keep it now.
  the Faith of Ros               polytheist, founded 8099 (forgotten 8315) — 0 realm(s) keep it now.
  the Church of Han              monotheist, founded 6934 (forgotten 7146) — 0 realm(s) keep it now.
  the Faith of Hanmuwig          polytheist, founded 6901 (forgotten 7041) — 0 realm(s) keep it now.
  the Church of Tuwu             monotheist, founded 6778 (forgotten 6916) — 0 realm(s) keep it now.

The mightiest realms ever to exist (peak power):
  1. Rapiweby                           peak power 329 around year 7136 — fell year 7167
  2. Cawean Empire                      peak power 245 around year 6769 — fell year 6921
  3. Hegemony of Pebe                   peak power 222 around year 5312 — fell year 5345
  4. Iron Empire of Towitu              peak power 196 around year 9892 — fell year 9946
  5. Crimson Sovereignty of Cumohe      peak power 192 around year 9968 — endures

  WHAT THE GREAT REALMS LIVE ON (population, trade and arms at the close):
    [Imperium of Bilweck] — 124.4 million souls. lives by livestock, salt, grain. It sells its surplus grain, livestock, timber abroad, yet must buy in stone, iron, copper.
        Treasury 720, 2 trade partner(s); lifetime tolls 2. Army: 3.7 million — a war-host kept ever ready.
    [Crimson Sovereignty of Cumohe] — 103.2 million souls. lives by grain, livestock, timber. It sells its surplus grain, livestock, timber abroad, yet must buy in stone, iron, copper (spices and exotica from overseas).
        Treasury 19, 2 trade partner(s); lifetime tolls 50. Army: 5.7 million — a war-host kept ever ready, now swollen by the press of war.
    [Crimson Hegemony of Hiwe] — 30.0 million souls. lives by livestock, salt, timber. It sells its surplus timber, stone, iron abroad, yet must buy in grain, copper, silver (grain from its neighbours, for its soil is poor), and spices from overseas.
        Treasury 47, 0 trade partner(s); lifetime tolls 0. Army: 899 thousand — a war-host kept ever ready, now swollen by the press of war.
    [Imperium of Hanhuto] — 82.3 million souls. lives by the sea — fishing fleets and whalers — and fish, grain, timber. It sells its surplus grain, livestock, timber abroad, yet must buy in stone, copper, silver (spices and exotica from overseas).
        Treasury 1216, 5 trade partner(s); lifetime tolls 18. Army: 4.5 million — a war-host kept ever ready, now swollen by the press of war.
    [Imperium of the Burning Bazaar] — 73.0 million souls. lives by livestock, spices, salt. It sells its surplus livestock, spices abroad, yet must buy in grain, timber, stone (grain from its neighbours, for its soil is poor).
        Treasury 1732, 2 trade partner(s); lifetime tolls 2. Army: 4.0 million — a war-host kept ever ready, now swollen by the press of war.
    [Roshian Empire] — 53.8 million souls. lives by grain, livestock, salt. It sells its surplus grain, livestock, timber abroad, yet must buy in stone, copper, silver (spices and exotica from overseas).
        Treasury 581, 3 trade partner(s); lifetime tolls 4. Army: 1.6 million — a war-host kept ever ready, now swollen by the press of war.


########################################################
 GENEALOGY — the royal line of House Mugpi
########################################################
The house that holds Rosrubo. 21 sovereigns of the blood across the ages.

  Pocebywi               the Innovator  [9640-9663] founder (2 heirs) m. Bilmepo of House Hanmu of the Vale
  Bilma                  the Pragmatist  [9663-9703] son of the last (4 heirs) m. Rosbeba of House Hanmu of the Vale
  Mugmobo                the Pragmatist  [9703-9751] son of the last (0 heirs) m. Paru of House Hanmu of the Vale
  Tobbecke               the Pragmatist  [9751-9768] aunt of the last (2 heirs) m. Hancoby of House Hanmu of the Vale
  Wecicki                the Pragmatist  [9768-9777] niece of the last (1 heirs) m. Rostoby of House Roswu of the Marches
  Mugri                  the Pragmatist  [9777-9781] brother of the last (0 heirs) m. Cobuwig
  Mugbu                  the Pragmatist  [9781-9819] brother of the last (2 heirs) m. Tipo of House Roswu of the Marches
  Hanmo                  the Pragmatist  [9819-9842] distant kin of the last (4 heirs) m. Wowon of House Roswu of the Marches
  Mugci                  the Pragmatist  [9842-9872] son of the last (3 heirs) m. Beromiby of House Ruhe of the Marches
       ... 6 sovereigns omitted ...
  Mocowig                the Pragmatist  [9973-9977] distant kin of the last (0 heirs) m. Rosho
  Mugcon                 the Pragmatist  [9977-9986] sister of the last (0 heirs) m. Bacan
  Bilbebe                the Pragmatist  [9986-9987] brother of the last (0 heirs) m. Mugri of House Mugce
  Were                   the Pragmatist  [9987-9989] nephew of the last (0 heirs) m. Bilti of House Mugce
  Hewo                   the Pragmatist  [9989-9998] brother of the last (0 heirs) m. Pawu of House Mugce
  Hanwa                  the Pragmatist  [9998-now] niece of the last (0 heirs) m. Momeckun of House Mugce


########################################################
 A CHRONICLE OF THE AGE — "The Record of Puce"
########################################################
Kept across 687 years (4857-5544) by 22 successive hands.
   scribe: Biltu                  (4857-4883)
   scribe: Tetepe                 (4883-4914)
   scribe: Woroby                 (4914-4945)
   scribe: Hantepo                (4945-4967)
   ... and 18 more hands ...

   — entries across the years —
   4857  [Empire of the Radiant Hold] and [Hegemony of Pebe] are joined by the marriage of Biwo to Gizzoz of House Duti-deep.
   4894  The same year saw how [Sovereignty of Coro]: with Tobwu dead without direct heir, the throne passes to Bilcucka, sister of the late king, keeping House Rosbu of the Marches on the throne.
   4930  A GREAT FAMINE grips [Hegemony of the Conquering Bazaar] — fields lie barren and the people starve.
   4986  The same year saw how the line of House Gizgizstone ends with Tikbuwiz; House Gebit-hammer seizes the throne of [Empire of the Radiant Hold].
   5034  The same year saw how the line of House Picuck ends with Ciwe; House Powe seizes the throne of [Iron Empire of Bilwan].
   5081  [Empire of the Burning Harbor]: with Rosco dead without direct heir, the throne passes to Hobick, sister of the late king, keeping House Hanri on the throne.
   5119  That year also, [Hanpi] declares war on [Dominion of the Unyielding Bazaar] of conquest.
   5173  That year also, the Expedition of Ceco charts the wild frontiers beyond [Hanpi], mapping rivers, ranges and peoples.
   5246  The war between [Tobwa] and [Empire of the Burning Harbor] ends after 92 years (exhausted peace; 26 battles, 26 lands changed hands, 0 sacked, 0 razed).
   5289  That year also, [Hanpi]: with Rosteru dead without direct heir, the throne passes to Tobca, sister of the late king, keeping House Bewu of the Vale on the throne.
   5320  No less did men mark how the сера of [Empire of the Burning Harbor] runs dry — the old mines fall silent.
   5353  It is further written that a GREAT FAMINE grips [Towinan Empire] — fields lie barren and the people starve.
   5397  [Bupahebyan Empire] fractures — its distant provinces break away as the [Wamun].
   5452  The same year saw how [Cawean Empire] declares war on [Unyielding Empire of Cepubon] of conquest.
   5499  [Bupahebyan Empire] and [Burning Imperium of Bilrimin] are joined by the marriage of Caru to Bihe of House Tobroby of the Marches.
   5544  ...and here the chronicle falls silent.


########################################################
 LEGENDS & WONDERS OF THE AGE
########################################################
Across the years, the world remembers 1722 figures and 1265 deeds carved into 3400 places; 477 notable events were recorded.

  Tipe the Conqueror, warlord (Halflings, b. 9023)
       (9071) won a great war against [Unyielding Sovereignty of Wutewo]
       (9073) ruled as the realm was bled white by war
       (9076) by the 20th year of their reign, the realm endured famine and want

  Zeppit the Conqueror, warlord (Gnomes, b. 2496)
       (2547) won a great war against [Zepwente]
       (2548) ruled as the realm was bled white by war
       (2551) saw the capital Zepzuzgu fall and burn to [Tedodu]

  Bilta the Conqueror, warlord (Halflings, b. 8572)
       (8629) won a great war against [Imperium of the Burning Harbor]
       (8636) by the 40th year of their reign, the realm held its course
       (8650) fought a long war with [Imperium of the Burning Bazaar] that ended in an uneasy peace

  Caru the Conqueror, warlord (Halflings, b. 5474)
       (5514) won the decades-long war against [Pepicuan Empire]
       (5519) by the 20th year of their reign, the realm held its course
       (5522) fought a long war with [Sovereignty of Coro] that ended in an uneasy peace

  Mugton the Conqueror, warlord (Halflings, b. 6563)
       (6590) won a great war against [Empire of Hanmepe]
       (6597) by the 20th year of their reign, the realm endured famine and want
       (6616) fought a long war with [Hanhumu] that ended in an uneasy peace

  Pepinpi the Deliverer, sovereign (Halflings, b. 140)
       (171) led the realm that broke Zugru the Deathless Lich
       (172) ruled as the realm was bled white by war
       (178) by the 20th year of their reign, the realm lay under a shadow

  Mugtawu the Conqueror, warlord (Halflings, b. 4377)
       (4412) won the decades-long war against [Powatoan Empire]
       (4413) fought a long war with [Hanmupuan Empire] that ended in an uneasy peace
       (4422) ruled as the realm was bled white by war

  Temabu the Conqueror, warlord (Halflings, b. 6031)
       (6059) won a great war against [Imperium of the Iron Caravan]
       (6074) fought a long war with [Unyielding Dominion of Bicarin] that ended in an uneasy peace
       (6075) by the 20th year of their reign, the realm endured famine and want

  Bilbari the Conqueror, warlord (Halflings, b. 7123)
       (7155) won a great war against [Dominion of Roshimen]
       (7155) led the realm that broke Bamo the Colossus
       (7156) prevailed in the war against [Tobpuwig]

  Teme the Conqueror, warlord (Halflings, b. 7578)
       (7607) won a great war against [Sovereignty of Wahacack]
       (7625) by the 20th year of their reign, the realm held its course
       (7625) prevailed in the war against [Iron Sovereignty of Bilmeby]

  WHAT HISTORY REMEMBERS AT FAMOUS PLACES:
    Puce (ruins) — 28 layers of history:
       [the 23rd of Emberfall, 2822, engraving] The city Puce was founded by [Bilpirian Empire].
       [the 19th of Duskmoon, 2845, engraving] The city of Puce was put to the torch by [Mugmiwo] in year 2845.
       [the 18th of Goldreap, 3199, monument] Puce was resettled and rebuilt after long lying in ruin.
       [the 26th of Emberfall, 3754, engraving] the Expedition of Roswinwo scaled г. Haelvik, a great peak, for [Sovereignty of Coro].
    Pihewo (city) — 27 layers of history:
       [the 17th of Hollowtide, 2660, engraving] The city Pihewo was founded by [Bilpirian Empire].
       [the 9th of Highsun, 3439, monument] the Expedition of Wati scaled г. Qelenaan, a great peak, for [Unyielding Empire of Roca].
       [the 19th of Frostwane, 3439, oral saga] the Expedition of Wati great ascent in year 3439.
       [the 26th of Duskmoon, 3588, carved bone] the Expedition of Beme lands charted in year 3588.
    Hanro (city) — 27 layers of history:
       [the 7th of Snowbind, 7283, monument] The city Hanro was founded by [Iron Imperium of Hanron].
       [the 26th of Thawmoon, 7891, fresco] Mahun the Blessed arose in [Crimson Sovereignty of Cumohe]; preached the Faith of Han and worked wonders in Crimson Sovereignty of Cumohe.
       [the 5th of Hollowtide, 7912, oral saga] the Expedition of Muwore lands charted in year 7912.
       [the 3rd of Snowbind, 7993, monument] the Expedition of Rebubyca scaled г. Valduness, a great peak, for [Crimson Sovereignty of Cumohe].
    Bilruti (city) — 23 layers of history:
       [the 10th of Seedfall, 7481, monument] The city Bilruti was founded by [Rospewig].
       [the 4th of Snowbind, 7923, carved bone] Maho the Iron slew a giant of the wastes that plagued [Tobmewig].
       [the 22nd of Goldreap, 7941, monument] the Expedition of Rosboby scaled г. Caelaia, a great peak, for [Tobmewig].
       [the 13th of Goldreap, 7941, carved bone] the Expedition of Rosboby great ascent in year 7941.
    Rosbu (city) — 20 layers of history:
       [the 22nd of Seedfall, 2267, monument] The city Rosbu was founded by [Mugmiwo].
       [the 7th of Snowbind, 2841, fresco] A great pestilence swept the world; near 500 were lost in this realm.
       [the 24th of Yearsend, 2880, oral lament] the moon turned the colour of blood, seen in every realm.
       [the 21st of Duskmoon, 3205, oral saga] the Expedition of Pecohe route too costly in year 3205.
    Rosce (city) — 20 layers of history:
       [the 13th of Hollowtide, 3875, monument] The city Rosce was founded by [Sovereignty of Roshecku].
       [the 1st of Bloomtide, 5161, oral saga] the Expedition of Bocapa lands charted in year 5161.
       [the 3rd of Goldreap, 5292, stone tablet] [Bupahebyan Empire] met and broke a fell wyrm and its drakes — some 2400 strong; 1452 of the brutes were slain, at the cost of 325 of the realm's own.
       [the 14th of Highsun, 5484, carved bone] the Expedition of Hanmo lands charted in year 5484.
```
