// hexworld.hpp — доменные структуры для хекс-территории, городов, войн,
// договоров. Расширяет world.hpp. Плюс детерминированный порт mineralsAt из
// worldgen (тот же результат, что в JS, из masterSeed).
#pragma once
#include "world.hpp"
#include "worldmap.hpp"
#include <map>

namespace hist {

// ---------------------------------------------------------------------------
// City — поселение на хексе. Растёт с государством; цель войн (грабёж/сожжение).
// ---------------------------------------------------------------------------
struct City {
    int id = -1;
    int hex = -1;              // idx в WorldMap
    std::string name;
    int stateId = -1;          // владелец (меняется при завоевании)
    int siteId = -1;           // привязка к Site (Records/руины)
    int founded = 0;
    double population = 0;     // тыс.
    bool capital = false;
    bool provinceCenter = false;
    bool sacked = false;  int sackedYear = -1;   // разграблен, восстановим
    bool razed  = false;  int razedYear  = -1;   // сожжён → руины
};

// ---------------------------------------------------------------------------
// War — длительный процесс (год..век). Битвы, грабёж, истощение, мир.
// ---------------------------------------------------------------------------
struct War {
    int id = -1;
    int attacker = -1, defender = -1;
    std::vector<int> attackerSide, defenderSide; // союзники
    std::string casus;             // fertile-valley/gold/river/religious/conquest/revenge/reclaim/betrayal
    int targetHex = -1;            // спорный ресурс
    int startYear = 0;
    int endYear = -1;
    int intensity = 50;            // 0..100
    double exhaustA = 0, exhaustB = 0;
    int battles = 0;
    int hexesTaken = 0;
    int citiesSacked = 0, citiesRazed = 0;
    int lullUntil = -1;            // пауза (серия конфликтов, «столетняя война»)
    int lullCount = 0;             // сколько раз война затухала и вспыхивала
    bool active = true;
    std::string outcome;
};

// ---------------------------------------------------------------------------
// Treaty — формальный договор. Влияет на войну, может быть нарушен (предательство)
// ---------------------------------------------------------------------------
struct Treaty {
    enum Kind { Alliance, NonAggression, Tribute, Trade, Vassalage };
    int id = -1;
    Kind kind = NonAggression;
    int a = -1, b = -1;
    int signedYear = 0;
    int expiresYear = -1;          // -1 = бессрочный
    bool broken = false;
    int brokenYear = -1, brokenBy = -1;
    bool active = true;
};

inline const char* treatyName(Treaty::Kind k){
    switch(k){case Treaty::Alliance:return "alliance";
              case Treaty::NonAggression:return "non-aggression pact";
              case Treaty::Tribute:return "tributary treaty";
              case Treaty::Trade:return "trade pact";
              default:return "vassalage";}
}

// ---------------------------------------------------------------------------
// Уровень развития государства — определяет асимметрию племя vs держава.
// Растёт с населением/городами/возрастом/стабильностью, но с инерцией.
// ---------------------------------------------------------------------------
enum DevLevel { DEV_TRIBAL=0, DEV_CHIEFDOM=1, DEV_SETTLED=2, DEV_FEUDAL=3, DEV_IMPERIAL=4 };
inline const char* devName(int d){
    switch(d){case DEV_TRIBAL:return "tribal";case DEV_CHIEFDOM:return "chiefdom";
              case DEV_SETTLED:return "settled";case DEV_FEUDAL:return "feudal";
              default:return "imperial";}
}

// ---------------------------------------------------------------------------
// Торговый товар хекса — что регион может предложить. Из минералов/биома/почвы.
// ---------------------------------------------------------------------------
enum GoodKind { G_NONE=0, G_GRAIN, G_LIVESTOCK, G_TIMBER, G_STONE, G_IRON, G_COPPER,
                G_SILVER, G_GOLD, G_GEMS, G_SALT, G_FUR, G_SPICE, G_FISH, G_RARE };
inline const char* goodName(int g){
    static const char* N[]={"none","grain","livestock","timber","stone","iron","copper",
        "silver","gold","gems","salt","furs","spices","fish","rare metals"};
    return N[g];
}

// ---------------------------------------------------------------------------
// Expedition — историческое путешествие/поход с именной фигурой.
// ---------------------------------------------------------------------------
struct Expedition {
    enum Kind { LandExplore, SeaVoyage, Colonize, Circumnavigate, TradeMission };
    int id = -1;
    Kind kind = LandExplore;
    int originState = -1;
    int leaderFigure = -1;       // именная фигура
    std::string name;            // «Экспедиция <имя>»
    int startYear = 0;
    int endYear = -1;
    int fromHex = -1, reachedHex = -1;
    bool success = false;
    int discoveredFeature = -1;  // id фичи карты (континент/остров/архипелаг)
    int foundedColony = -1;      // state id колонии, если основана
    std::string outcome;
};

// ---------------------------------------------------------------------------
// TradeRoute — связь двух городов/стран по суше или морю.
// ---------------------------------------------------------------------------
struct TradeRoute {
    int id = -1;
    int cityA = -1, cityB = -1;  // города-концы
    int stateA = -1, stateB = -1;
    bool maritime = false;       // морской путь (через порты) vs сухопутный
    int good = G_NONE;           // основной товар, текущий по маршруту
    std::vector<int> goods;      // [TRADE] реально провозимые товары (top-K) — для показа
    std::string name;            // имя богатого маршрута («Соляная дорога» …), иначе пусто
    int established = 0;
    bool active = true;
    int severedYear = -1;
    double volume = 1.0;         // объём/ценность (динамичен: растёт с прибылью)
    double baseVolume = 1.0;     // [TRADE] базовый объём при основании (якорь динамики)
    double turnover = 0.0;       // [TRADE] оборот прошлого тика (сумма реализованной выгоды)
    double wealth = 0.0;         // [TRADE] накопленное богатство маршрута (для имени/ранга)
    std::vector<int> path;       // хексы маршрута (для отрисовки и пошлин)
    std::vector<int> transit;    // T2: id третьих держав, через чьи земли идёт путь
};

// ---------------------------------------------------------------------------
// Road — сухопутная (или морская-переправа) дорога между городами/державами.
// Инфраструктурный слой: строится у держав выше племенного уровня, сперва
// внутри страны, затем к соседям. Прокладывается по рельефу (обходит пики/океан);
// если суши нет — морская переправа между гаванями (порт-узлами). Чистая
// геометрия (без RNG, без записи в баланс) → слой показа поверх симуляции.
// ---------------------------------------------------------------------------
struct Road {
    int id = -1;
    int cityA = -1, cityB = -1;   // города-концы (idx в cities)
    int stateA = -1, stateB = -1;
    bool internal = true;         // внутри одной державы (true) vs между соседями
    bool sea = false;             // морская переправа (нет сухопутного пути → гавани)
    int portA = -1, portB = -1;   // прибрежные гекс-узлы при морской переправе (иначе -1)
    int established = 0;
    std::vector<int> path;        // хексы пути (суша или море)
};


// ---------------------------------------------------------------------------
// Annal — внутримировая летопись (диегетический документ). Её начинает учёный
// (становится исторической фигурой), после его смерти/ухода свод может
// продолжить преемник. Хранит отобранные значимые события года — это «срез»
// истории, доступный игроку без админ-прав. Длина варьируется от ~века до
// ~1000 лет в зависимости от того, как долго находятся продолжатели.
// ---------------------------------------------------------------------------
struct AnnalEntry {
    int year = 0;
    std::string text;
    int authorFigure = -1;     // кто записал
};
struct AnnalAuthor {
    int figure = -1;           // фигура-летописец
    std::string name;
    int fromYear = 0, toYear = -1;
};
struct Annal {
    int id = -1;
    std::string title;
    int homeSite  = -1;        // где ведётся (библиотека/храм столицы)
    int homeState = -1;        // государство-хранитель на момент основания
    int startYear = 0;
    int endYear = -1;
    bool active = true;
    int curAuthorUntil = -1;   // год, до которого пишет текущий автор
    int curAuthorFigure = -1;
    std::vector<AnnalAuthor> authors;
    std::vector<AnnalEntry>  entries;
    std::string endReason;     // почему свод оборвался
};


struct CataclysmHex {
    int originHex=-1;
    int radius=3;
    double power=0.5;        // текущая сила 0..~2 (растёт при затяжных бедствиях)
    int level=1;             // 1 лёгкое .. 5 почти глобальное (производное от power)
    int spawnedChild=-1;     // индекс порождённого следствия (засуха→голод), чтобы не плодить
    bool fromParent=false;   // само событие — следствие другого
};
struct ThreatHex    { int originHex=-1; double frontier=0; };

// Уровень силы катастрофы по её power.
inline int cataclysmLevel(double power){
    return power>1.6?5 : power>1.2?4 : power>0.8?3 : power>0.45?2 : 1;
}
inline const char* cataclysmLevelName(int lv){
    switch(lv){ case 1:return "minor"; case 2:return "serious"; case 3:return "severe";
                case 4:return "catastrophic"; default:return "near-apocalyptic"; }
}

// металлам/самоцветам + флаг наличия золота и редких металлов (для casus войн).
// Алгоритм соответствует JS-версии по структуре бросков (тот же порядок add()).
// ---------------------------------------------------------------------------
struct HexMinerals {
    double value = 0;   // суммарная экономическая ценность залежей
    bool gold = false;
    bool gems = false;
    bool rareMetal = false; // мифрил/адамантин/звёздный металл
    bool coal = false, iron = false;
    int count = 0;
};

inline HexMinerals mineralsAtHex(uint64_t masterSeed, const WorldMap& m, int i) {
    HexMinerals out;
    if (m.isOcean(i)) return out;
    int c = i % m.W, r = i / m.W;
    // тот же ключ-стиль, что rngFrom(seed+":min:"+i) — но через нашу RNG
    RNG rng(masterSeed ^ (0x6D696EULL << 8) ^ ((uint64_t)i * 0x9E3779B97F4A7C15ULL));
    auto rnd = [&]{ return rng.real(); };
    double meters = std::max(0.0, m.meters(i));
    double st = std::fabs(m.stress[i]); double conv = m.stress[i];
    bool hills = meters>500, mtn = meters>1500, deep = meters>3500, orog = conv>0.3;
    bool volc = m.distVolcano[i]<6, arid = m.moist[i]<0.24, wet = m.moist[i]>0.6;
    // slope
    double sl=0; auto nb=m.neigh(c,r); for(int j:nb) sl+=std::fabs(m.elev[j]-m.elev[i]);
    sl/= std::max<size_t>(1,nb.size());
    bool flatLow = meters<400 && sl<0.02;
    bool sedForest = (m.biome[i]>=17 && m.biome[i]<=21) || m.biome[i]==10
                     || m.biome[i]==35 || m.biome[i]==37 || m.biome[i]==38; // +лесотундра/облачный лес/торфяник (v5.2)
    bool placer=false; for(int j:nb) if(m.isRiver(j)&&meters<900){placer=true;break;}

    auto add=[&](double p,double worth,bool* flag=nullptr){
        if(out.count<7 && rnd()<p){ double q=rnd()*0.55; out.value+=worth*(0.5+q);
            ++out.count; if(flag)*flag=true; }
    };
    add((mtn?0.5:hills?0.3:0.07)+(orog?0.2:0), 1.0, &out.iron);   // железо
    add((mtn?0.3:hills?0.17:0.04)+(orog?0.13:0)+(volc?0.2:0), 1.1); // медь
    add((mtn?0.16:0.03)+(orog?0.08:0), 1.2);                       // олово
    add((mtn?0.14:hills?0.06:0.02), 1.0);                          // свинец/цинк
    add((mtn?0.11:0.02)+(volc?0.13:0), 1.6);                       // серебро
    add((mtn?0.07:0)+(volc?0.12:0)+(placer?0.13:0), 2.5, &out.gold); // золото
    add((mtn&&orog?0.1:0.01)+(volc?0.08:0), 2.8, &out.gems);       // самоцветы
    if(volc){ add(0.55,0.5); add(0.45,0.4); }                      // сера/обсидиан
    add((flatLow&&sedForest?0.4:0.03), 0.9, &out.coal);            // уголь
    add((arid?0.3:0), 0.6);                                        // соль
    add((mtn&&orog?0.12:0.01), 1.4);                               // мрамор
    add((mtn||hills?0.55:0.22), 0.3);                              // стройкамень
    // редкие
    add((deep&&orog?0.02:0)+(volc&&mtn?0.012:0), 6.0, &out.rareMetal);  // мифрил
    add((deep&&orog?0.009:0), 8.0, &out.rareMetal);                     // адамантин
    add((volc?0.006:0.0015), 7.0, &out.rareMetal);                      // звёздный металл
    return out;
}

// Что производит хекс на продажу — по минералам/почве/биому/морю.
inline int hexGood(uint64_t masterSeed, const WorldMap& m, int i) {
    if (m.isOcean(i)) return G_NONE;
    HexMinerals mm = mineralsAtHex(masterSeed, m, i);
    if (mm.rareMetal) return G_RARE;
    if (mm.gold)  return G_GOLD;
    if (mm.gems)  return G_GEMS;
    if (mm.iron && mm.value>2.0) return G_IRON;
    // прибрежный → рыба
    for (int nb : m.neigh(i)) if (m.isOcean(nb)) return G_FISH;
    double fert = m.fertility[i];
    int b = m.biome[i];
    bool arid = m.moist[i] < 0.24;
    if (arid) return G_SALT;
    if (fert > 0.7 || b==33) return G_GRAIN;             // +оазис (v5.2)
    if ((b>=17 && b<=21) || b==37) return G_TIMBER;      // леса (+облачный лес 37)
    if (b==19 || b==25 || b==36 || b==39) return G_LIVESTOCK; // степь/луга (+лесостепь 36, верещатник 39)
    if ((b>=11 && b<=14) || b==35 || b==38) return G_FUR;     // холодные → пушнина (+лесотундра 35, торфяник 38)
    if (b>=26 && b<=28) return G_SPICE;        // тропики → пряности
    if (mm.iron) return G_IRON;
    if (mm.coal) return G_STONE;
    double meters = std::max(0.0, m.meters(i));
    if (meters>800) return G_STONE;
    return G_GRAIN;
}

// Расовая приязнь/антагонизм: −1.0 враждебны … 0 нейтральны … +1.0 дружны.
// Влияет на силу торговли и дрейф доверия, но НЕ принуждает к вечной войне —
// это лишь склонность. Симметрична.
inline double raceAffinity(const std::string& a, const std::string& b) {
    if (a==b) return 0.5;                    // свой народ — приязнь
    auto pair=[&](const char* x,const char* y){ return (a==x&&b==y)||(a==y&&b==x); };
    bool sa=isSavageRace(a), sb=isSavageRace(b);
    // ВЫРАВНИВАНИЕ: дикие и цивилизованные — непримиримые враги; дикие между собой
    // сплочены (орды), цивилизованные — по классическим трениям ниже.
    if (sa!=sb) return -0.9;                  // добро vs зло — глубокая вражда
    if (sa&&sb) return 0.4;                   // дикие сородичи держатся вместе
    // классические трения между цивилизованными
    if (pair("Elves","Dwarves"))      return -0.4;  // древняя прохлада
    if (pair("Lizardfolk","Beastkin"))return -0.3;
    if (pair("Lizardfolk","Catfolk")) return -0.3;
    if (pair("Dwarves","Lizardfolk")) return -0.2;
    if (pair("Elves","Halflings"))    return  0.3;  // дружелюбные народы
    if (pair("Humans","Halflings"))   return  0.3;
    if (pair("Humans","Dwarves"))     return  0.2;
    if (pair("Humans","Elves"))       return  0.1;
    if (pair("Gnomes","Dwarves"))     return  0.4;  // мастеровые-сородичи
    if (pair("Gnomes","Halflings"))   return  0.3;
    if (pair("Gnomes","Elves"))       return  0.2;
    if (pair("Catfolk","Beastkin"))   return  0.3;
    return 0.1;                                  // прочие цивилизованные — слегка дружны
}

} // namespace hist
