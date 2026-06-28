// ===========================================================================
//  economy.hpp — МОДУЛЬ ЭКОНОМИКИ И ТОРГОВЛИ Worldforge (единый файл).
//  Самодостаточен: зависит только от домена hexworld.hpp (товары/State/RNG/
//  TradeRoute/City) и worldmap.hpp (биомы/племена/климат через утиную типизацию
//  Eng.map). НЕ изменяет модули карты и систем мира — только читает их.
//
//  Внутри (в порядке зависимостей):
//    1) Расширенный товарный каталог по биомам (goodPropsExt / biomeGoods).
//    2) Система сезонных караванов (короткие связи + дальние сезонные походы,
//       племенные летние обозы, климат-окна 12x30).
//    3) EconomyModule<Eng> — оркестратор годового тика.
//
//  Точки расширения ассортимента — см. блок (1): добавь товар в каталог и в
//  biomeGoods нужных биомов, и он сам пойдёт в цены/потоки/караваны/к купцам.
// ===========================================================================
#pragma once
#include "hexworld.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// ===========================================================================
// ЧАСТЬ 1/3 — ТОВАРНЫЙ КАТАЛОГ (бывш. economy_goods.hpp)
// ===========================================================================
// economy_goods.hpp — расширенный товарный каталог Worldforge (НАДСТРОЙКА).
// 15 базовых GoodKind остаются в hexworld.hpp (0..14); здесь добавлены натуральные
// товары биомов с теми же шкалами цен/эластичностей, что goodProps в economy.hpp.
//
// ИНТЕГРАЦИЯ (без правки hexGood):
//   1) #include "economy_goods.hpp" после hexworld.hpp.
//   2) composition(): пополнять e.compo[] товарами биома хекса через biomeGoods(map->biome[h]).
//   3) merchantsStep(): груз купца выбирать из union biomeGoods по биомам родной державы.
//   Предполагается, что GoodKind в hexworld.hpp = 0..14 в порядке NONE,GRAIN,...,RARE.

namespace hist {

// Новые товары продолжают нумерацию с 15 (= G_RARE+1). Базовые НЕ переобъявляем.
enum NaturalGood {
    G_CLAY = G_RARE + 1,   // 15
    G_PEAT,
    G_SAND,
    G_KELP,
    G_BAMBOO,
    G_ROOTS,
    G_REED,
    G_CHARCOAL,
    G_VEG,
    G_COAL,
    G_RICE,
    G_FRUIT,
    G_MARBLE,
    G_CORK,
    G_FLAX,
    G_MILK,
    G_OBSIDIAN,
    G_NUTS,
    G_RESIN,
    G_MUSHROOM,
    G_HORN,
    G_SULFUR,
    G_HARDWOOD,
    G_SPONGE,
    G_GAME,
    G_TIN,
    G_SALTPETER,
    G_DATES,
    G_COTTON,
    G_HIDES,
    G_WOOL,
    G_LEATHER,
    G_HONEY,
    G_SUGAR,
    G_HERBS,
    G_OLIVE,
    G_FEATHER,
    G_WHALEOIL,
    G_TOBACCO,
    G_RUBBER,
    G_TEA,
    G_WINE,
    G_SCALE,
    G_EXOWOOD,
    G_CACAO,
    G_DYE,
    G_VENOM,
    G_CORAL,
    G_AMBER,
    G_INCENSE,
    G_LAPIS,
    G_MYRRH,
    G_SILK,
    G_PEARL,
    G_JADE,
    G_IVORY,
    G_SAFFRON,
    G_AMBERGRIS,
    G_MANA,
    G_COUNT
};

struct GoodPropsExt { double base, elasticity; bool food, money, renewable; const char* ru; };
inline const GoodPropsExt& goodPropsExt(int g){
    static const GoodPropsExt P[] = {
        /* G_NONE */ {0.00,0.00,false,false,true,"—"},
        /* G_GRAIN */ {1.00,1.60,true,false,true,"зерно"},
        /* G_LIVESTOCK */ {1.70,1.20,true,false,true,"скот"},
        /* G_TIMBER */ {0.90,0.80,false,false,true,"древесина"},
        /* G_STONE */ {0.50,0.60,false,false,false,"камень"},
        /* G_IRON */ {1.80,0.90,false,false,false,"железо"},
        /* G_COPPER */ {1.50,0.80,false,false,false,"медь"},
        /* G_SILVER */ {4.00,0.40,false,true,false,"серебро"},
        /* G_GOLD */ {8.00,0.30,false,true,false,"золото"},
        /* G_GEMS */ {6.00,0.40,false,false,false,"самоцветы"},
        /* G_SALT */ {1.20,1.10,false,false,true,"соль"},
        /* G_FUR */ {2.00,0.70,false,false,true,"пушнина"},
        /* G_SPICE */ {3.00,0.60,false,false,true,"пряности"},
        /* G_FISH */ {1.10,1.30,true,false,true,"рыба"},
        /* G_RARE */ {12.00,0.30,false,false,false,"диковины"},
        /* G_CLAY */ {0.40,0.70,false,false,true,"глина"},
        /* G_PEAT */ {0.40,0.70,false,false,true,"торф"},
        /* G_SAND */ {0.50,0.60,false,false,true,"стекольный песок"},
        /* G_KELP */ {0.70,0.80,true,false,true,"ламинария"},
        /* G_BAMBOO */ {0.80,0.70,false,false,true,"бамбук"},
        /* G_ROOTS */ {0.80,1.40,true,false,true,"корнеплоды"},
        /* G_REED */ {0.80,0.80,false,false,true,"тростник и папирус"},
        /* G_CHARCOAL */ {0.90,0.80,false,false,true,"древесный уголь"},
        /* G_VEG */ {0.90,1.40,true,false,true,"овощи и бобы"},
        /* G_COAL */ {1.00,0.80,false,false,false,"каменный уголь"},
        /* G_RICE */ {1.00,1.50,true,false,true,"рис"},
        /* G_FRUIT */ {1.10,1.20,true,false,true,"фрукты"},
        /* G_MARBLE */ {1.20,0.60,false,false,false,"мрамор"},
        /* G_CORK */ {1.20,0.70,false,false,true,"пробка"},
        /* G_FLAX */ {1.30,0.90,false,false,true,"лён и пенька"},
        /* G_MILK */ {1.30,1.10,true,false,true,"молоко и сыр"},
        /* G_OBSIDIAN */ {1.30,0.60,false,false,false,"обсидиан"},
        /* G_NUTS */ {1.30,1.00,true,false,true,"орехи"},
        /* G_RESIN */ {1.30,0.70,false,false,true,"смола и дёготь"},
        /* G_MUSHROOM */ {1.40,0.90,true,false,true,"грибы и трюфели"},
        /* G_HORN */ {1.40,0.80,false,false,true,"рога и кость"},
        /* G_SULFUR */ {1.40,0.70,false,false,false,"сера"},
        /* G_HARDWOOD */ {1.40,0.70,false,false,true,"ценная древесина"},
        /* G_SPONGE */ {1.50,0.60,false,false,true,"губка"},
        /* G_GAME */ {1.60,1.10,true,false,true,"дичь"},
        /* G_TIN */ {1.60,0.80,false,false,false,"олово"},
        /* G_SALTPETER */ {1.60,0.70,false,false,false,"селитра"},
        /* G_DATES */ {1.60,1.00,true,false,true,"финики"},
        /* G_COTTON */ {1.60,0.90,false,false,true,"хлопок"},
        /* G_HIDES */ {1.60,0.90,false,false,true,"шкуры и кожа"},
        /* G_WOOL */ {1.80,0.90,false,false,true,"шерсть"},
        /* G_LEATHER */ {2.00,0.80,false,false,true,"выделанная кожа"},
        /* G_HONEY */ {2.00,0.70,true,false,true,"мёд и воск"},
        /* G_SUGAR */ {2.00,0.90,true,false,true,"сахар (тростник)"},
        /* G_HERBS */ {2.00,0.70,false,false,true,"травы лекарственные"},
        /* G_OLIVE */ {2.20,0.80,true,false,true,"оливковое масло"},
        /* G_FEATHER */ {2.20,0.60,false,false,true,"перья и плюмаж"},
        /* G_WHALEOIL */ {2.40,0.80,false,false,true,"китовый жир"},
        /* G_TOBACCO */ {2.40,0.60,false,false,true,"табак"},
        /* G_RUBBER */ {2.50,0.70,false,false,true,"каучук"},
        /* G_TEA */ {2.60,0.60,false,false,true,"чай"},
        /* G_WINE */ {2.80,0.60,true,false,true,"вино"},
        /* G_SCALE */ {3.00,0.50,false,false,true,"чешуя и панцирь"},
        /* G_EXOWOOD */ {3.00,0.50,false,false,true,"экзотическое дерево"},
        /* G_CACAO */ {3.20,0.60,false,false,true,"какао и кофе"},
        /* G_DYE */ {3.50,0.50,false,false,true,"красители"},
        /* G_VENOM */ {3.50,0.50,false,false,true,"яд и желчь"},
        /* G_CORAL */ {3.80,0.40,false,false,false,"коралл"},
        /* G_AMBER */ {4.00,0.40,false,false,false,"янтарь"},
        /* G_INCENSE */ {4.50,0.40,false,false,true,"благовония (ладан)"},
        /* G_LAPIS */ {4.50,0.40,false,false,false,"лазурит и бирюза"},
        /* G_MYRRH */ {4.50,0.40,false,false,true,"мирра"},
        /* G_SILK */ {4.50,0.50,false,false,true,"шёлк"},
        /* G_PEARL */ {5.00,0.40,false,false,false,"жемчуг"},
        /* G_JADE */ {5.00,0.40,false,false,false,"нефрит"},
        /* G_IVORY */ {5.50,0.40,false,false,false,"бивни (слон. кость)"},
        /* G_SAFFRON */ {6.00,0.40,false,false,true,"шафран"},
        /* G_AMBERGRIS */ {7.00,0.30,false,false,true,"амбра"},
        /* G_MANA */ {10.00,0.30,false,false,false,"эссенция маны"},
    };
    return (g>=0 && g<G_COUNT)? P[g] : P[0];
}
inline const char* goodNameExt(int g){ return goodPropsExt(g).ru; }
inline bool isFoodGood(int g){ return goodPropsExt(g).food; }
inline bool isMoneyGood(int g){ return goodPropsExt(g).money; }


// Натуральные товары биома (biome id 0..39 из worldmap.hpp), отсортированы по убыванию цены.
inline const std::vector<int>& biomeGoods(int biome){
    static const std::vector<std::vector<int>> B = {
        /* 0*/ {G_IVORY, G_WHALEOIL, G_FUR, G_FISH},  // Морской лёд
        /* 1*/ {G_PEARL, G_CORAL, G_SPONGE, G_SALT, G_FISH},  // Коралловый риф
        /* 2*/ {G_PEARL, G_WHALEOIL, G_SALT, G_FISH, G_KELP},  // Ламинариевый лес
        /* 3*/ {G_PEARL, G_SALT, G_FISH, G_KELP},  // Прибрежное мелководье
        /* 4*/ {G_AMBERGRIS, G_WHALEOIL, G_SALT, G_FISH},  // Континентальный шельф
        /* 5*/ {G_AMBERGRIS, G_WHALEOIL, G_FISH},  // Сумеречная зона
        /* 6*/ {G_AMBERGRIS, G_FISH},  // Батиаль
        /* 7*/ {G_MANA},  // Абиссаль
        /* 8*/ {G_RARE, G_MANA},  // Ультраабиссаль
        /* 9*/ {G_SALT, G_FISH, G_REED, G_CLAY},  // Озеро
        /*10*/ {G_VENOM, G_HERBS, G_IRON, G_GAME, G_HIDES, G_HORN, G_FISH, G_REED, G_PEAT, G_CLAY},  // Болото и марши
        /*11*/ {G_RARE, G_MANA, G_FUR},  // Ледник и снега
        /*12*/ {G_MANA, G_FUR, G_GAME, G_HIDES},  // Полярная пустыня
        /*13*/ {G_MANA, G_FUR, G_HERBS, G_WOOL, G_HIDES, G_GAME, G_HORN, G_MILK},  // Арктическая тундра
        /*14*/ {G_MANA, G_IVORY, G_FUR, G_HERBS, G_WOOL, G_HIDES, G_GAME, G_HORN, G_MILK},  // Тундра
        /*15*/ {G_GEMS, G_FEATHER, G_HERBS, G_HONEY, G_WOOL, G_HIDES, G_GAME, G_HORN, G_MILK, G_STONE},  // Альпийские луга
        /*16*/ {G_MANA, G_GEMS, G_IRON, G_TIN, G_COPPER, G_SULFUR, G_HORN, G_OBSIDIAN, G_MARBLE, G_STONE},  // Голые скалы
        /*17*/ {G_AMBER, G_FUR, G_HONEY, G_HERBS, G_GAME, G_HIDES, G_MUSHROOM, G_RESIN, G_TIMBER, G_CHARCOAL},  // Тайга
        /*18*/ {G_HERBS, G_WOOL, G_LIVESTOCK, G_HIDES, G_SALTPETER, G_GAME, G_COPPER, G_MILK, G_SALT, G_STONE},  // Холодная пустыня
        /*19*/ {G_SAFFRON, G_LEATHER, G_HERBS, G_WOOL, G_LIVESTOCK, G_HIDES, G_HORN, G_MILK, G_SALT, G_GRAIN},  // Степь
        /*20*/ {G_HONEY, G_HERBS, G_GAME, G_HIDES, G_HARDWOOD, G_MUSHROOM, G_NUTS, G_FRUIT, G_TIMBER, G_CHARCOAL},  // Широколиственный лес
        /*21*/ {G_FUR, G_HERBS, G_HONEY, G_GAME, G_HIDES, G_HARDWOOD, G_MUSHROOM, G_RESIN, G_TIMBER, G_CHARCOAL},  // Умеренный дождевой лес
        /*22*/ {G_DYE, G_WINE, G_OLIVE, G_HERBS, G_HONEY, G_WOOL, G_HIDES, G_CORK, G_MARBLE, G_FRUIT},  // Маквис (средиземном.)
        /*23*/ {G_INCENSE, G_MYRRH, G_LAPIS, G_VENOM, G_DATES, G_SALTPETER, G_HIDES, G_COPPER, G_SALT, G_SAND},  // Жаркая пустыня
        /*24*/ {G_IVORY, G_INCENSE, G_FEATHER, G_HERBS, G_LEATHER, G_HIDES, G_GAME, G_COTTON, G_HORN, G_GRAIN},  // Саванна
        /*25*/ {G_IVORY, G_FEATHER, G_SUGAR, G_LEATHER, G_HERBS, G_HIDES, G_GAME, G_COTTON, G_HORN, G_GRAIN},  // Тропические луга
        /*26*/ {G_IVORY, G_SILK, G_DYE, G_SPICE, G_EXOWOOD, G_TEA, G_SUGAR, G_COTTON, G_RICE, G_BAMBOO},  // Муссонный лес
        /*27*/ {G_IVORY, G_DYE, G_EXOWOOD, G_SPICE, G_TOBACCO, G_FEATHER, G_HERBS, G_HIDES, G_GAME, G_FRUIT},  // Тропический сезонный лес
        /*28*/ {G_GEMS, G_DYE, G_VENOM, G_CACAO, G_EXOWOOD, G_SPICE, G_RUBBER, G_FEATHER, G_HERBS, G_FRUIT},  // Тропический дождевой лес
        /*29*/ {G_PEARL, G_VENOM, G_SCALE, G_HERBS, G_HIDES, G_SALT, G_FISH, G_CHARCOAL, G_TIMBER},  // Мангры
        /*30*/ {G_MANA, G_VENOM, G_SALTPETER, G_SULFUR, G_SALT, G_STONE},  // Солончак
        /*31*/ {G_MANA, G_VENOM, G_SCALE, G_HIDES, G_SALT, G_SAND},  // Дюнный эрг
        /*32*/ {G_GEMS, G_VENOM, G_IRON, G_SALTPETER, G_COPPER, G_SULFUR, G_HORN, G_STONE},  // Каменистая хамада
        /*33*/ {G_HERBS, G_LIVESTOCK, G_DATES, G_HIDES, G_COTTON, G_MILK, G_SALT, G_FRUIT, G_GRAIN, G_REED},  // Оазис
        /*34*/ {G_RARE, G_MANA, G_SULFUR, G_HORN, G_OBSIDIAN},  // Выжженная пустошь
        /*35*/ {G_IVORY, G_FUR, G_HERBS, G_GAME, G_HIDES, G_HORN, G_MUSHROOM, G_RESIN, G_TIMBER},  // Лесотундра
        /*36*/ {G_HONEY, G_LEATHER, G_HERBS, G_WOOL, G_LIVESTOCK, G_HIDES, G_GAME, G_MILK, G_GRAIN, G_TIMBER},  // Лесостепь
        /*37*/ {G_MANA, G_GEMS, G_JADE, G_DYE, G_CACAO, G_EXOWOOD, G_TEA, G_FEATHER, G_HERBS, G_FRUIT},  // Облачный лес
        /*38*/ {G_MANA, G_FUR, G_HERBS, G_IRON, G_GAME, G_HIDES, G_HORN, G_CHARCOAL, G_REED, G_PEAT},  // Торфяник
        /*39*/ {G_DYE, G_HONEY, G_HERBS, G_FUR, G_WOOL, G_LIVESTOCK, G_GAME, G_HIDES, G_HORN, G_PEAT},  // Верещатник
    };
    static const std::vector<int> EMPTY;
    return (biome>=0 && biome<(int)B.size())? B[biome] : EMPTY;
}

} // namespace hist

// ===========================================================================
// ЧАСТЬ 2/3 — СЕЗОННЫЕ КАРАВАНЫ (бывш. economy_caravans.hpp)
// ===========================================================================
// ===========================================================================
//  economy_caravans.hpp — СЕЗОННОСТЬ КАРАВАНОВ + ПЛЕМЕННЫЕ ЛЕТНИЕ КАРАВАНЫ
// ===========================================================================
//
//  Зачем: торговля в economy.hpp шла КАЖДЫЙ год по каждому маршруту — это
//  нереалистично и «съедает» дисбалансы мгновенно. Здесь она становится
//  ПУЛЬСИРУЮЩЕЙ:
//    • холодные земли и ПЛЕМЕНА — караван доходит «летом», т.е. раз в
//      caravanColdPeriod / tribeCaravanPeriod лет;
//    • засушливые — регулярно, но НЕ каждый год (caravanAridPeriod);
//    • умеренные/тропики/реки — круглый год (период 1).
//  Между караванами товар КОПИТСЯ на складах, цены расходятся, растёт нужда в
//  импорте → приходящий караван разгружает «накопление» большим импульсом
//  (pulse ∝ числу пропущенных лет). Это компенсирует истощение залежей и
//  балансирует торговлю: она перестаёт быть постоянным фоновым ручейком.
//
//  ГОДОВОЙ ТИК. У движка нет месяцев (только eng.year), поэтому «лето» честно
//  моделируется как ОТКРЫТЫЙ ГОД цикла: (year+phase) % period == 0. Фаза
//  детерминирована от сида и id маршрута/племени → сезоны разных регионов
//  разнесены, мир «дышит» вразнобой, а не синхронно.
//
//  ДЕТЕРМИНИЗМ. Свой сид форкается ТОЛЬКО от map->masterSeed. ГСЧ движка не
//  трогается. Память (lastRun) обновляется в детерминированном порядке обхода.
//
//  ЗАВИСИМОСТИ. Только economy_goods.hpp (товары/цены) и утиная типизация Eng
//  (eng.map->biome, eng.map->tribes, eng.routes, eng.states, eng.chron, eng.year).
//  НЕ включает economy.hpp → нет циклической зависимости: методы, которым нужен
//  StateEcon, шаблонны по типу склада (SE) и инстанцируются уже из economy.hpp.
// ===========================================================================

namespace hist {

// Климат назначения каравана → характер сезонности.
enum CaravanClimate { CC_OPEN = 0, CC_COLD = 1, CC_ARID = 2 };

// Классификация по biome id (0..39 из worldmap.hpp).
inline int biomeClimate(int b){
    switch (b){
        // ХОЛОДНЫЕ — летние караваны (зимой путь закрыт льдом/снегом/распутицей)
        case 0:  case 2:                                  // морской лёд, ламинариевый (холодные моря)
        case 11: case 12: case 13: case 14:               // ледник, полярн. пустыня, аркт. тундра, тундра
        case 15: case 16: case 17: case 18:               // альп. луга, голые скалы, тайга, холодная пустыня
        case 35: case 38: case 39:                        // лесотундра, торфяник, верещатник
            return CC_COLD;
        // ЗАСУШЛИВЫЕ — регулярно, но не каждый год (сезон колодцев/затишье песчаных бурь)
        case 19: case 22: case 23: case 24:               // степь, маквис, жаркая пустыня, саванна
        case 25: case 30: case 31: case 32:               // тропич. луга, солончак, эрг, хамада
        case 33: case 34:                                 // оазис, выжженная пустошь
            return CC_ARID;
        // УМЕРЕННЫЕ/ТРОПИКИ/ВОДЫ — торговля круглый год
        default:
            return CC_OPEN;
    }
}

// Продукт племени (id из WorldMap::resourceProducts) → товар каталога.
// 0 мясо,1 шкуры,2 пушнина,3 кость,4 бивни,5 рога,6 шерсть,7 молоко,8 кожа,
// 9 жир,10 рыба,11 моллюски,12 жемчуг,13 перо,14 яд,15 чешуя,16 мана
inline int tribeProductToGood(int pid){
    switch (pid){
        case 0:  return G_GAME;       case 1:  return G_HIDES;   case 2:  return G_FUR;
        case 3:  return G_HORN;       case 4:  return G_IVORY;   case 5:  return G_HORN;
        case 6:  return G_WOOL;       case 7:  return G_MILK;    case 8:  return G_LEATHER;
        case 9:  return G_WHALEOIL;   case 10: return G_FISH;    case 11: return G_HORN;   // моллюски → раковины/поделки
        case 12: return G_PEARL;      case 13: return G_FEATHER; case 14: return G_VENOM;
        case 15: return G_SCALE;      case 16: return G_MANA;    default: return G_NONE;
    }
}

struct CaravanGate {
    bool        open  = true;   // дошёл ли караван в этом году
    double      pulse = 1.0;    // множитель объёма (накопление за пропущенные годы)
    const char* season = nullptr; // "summer"/"dry-season"/nullptr — для летописи
    int         month = 0;      // [CAL] месяц отправки 1..12 (для штампа летописи)
    int         day   = 0;      // [CAL] день 1..30
};

// ---------------------------------------------------------------------------
//  CaravanSystem — состояние и логика сезонности. Хранится в EconomyModule.
// ---------------------------------------------------------------------------
template <class Eng>
struct CaravanSystem {
    uint64_t seed = 0;
    bool     inited = false;

    // [CAL] окна сезонов (месяцы 1..12; диапазон может оборачиваться через год).
    // Подгони под календарь проекта (monthNames()). Дефолт: лето=месяцы 6..8,
    // сухой сезон=прохладные 10..2. Полушарие не учитывается (упрощение).
    int summerLo = 6, summerHi = 8;
    int aridLo   = 10, aridHi  = 2;

    // Детект помесячного клока движка: если есть eng.month (>=1) — помесячный режим,
    // иначе годовой (месяц только штампуется для летописи, как evDate в hexsim).
    template <class E> static auto monthOfImpl(E& e, int) -> decltype((int)e.month) { return (int)e.month; }
    template <class E> static int  monthOfImpl(E&, long) { return -1; }
    template <class E> static int  monthOf(E& e){ return monthOfImpl(e, 0); }

    // Штамп даты в стиле проекта, если у движка есть monthNames(); иначе пусто.
    template <class E> static auto stampImpl(E& e, int mo, int dy, int)
        -> decltype(e.monthNames(), std::string()) {
        auto mn = e.monthNames();
        std::string nm = (mo>=1 && mo<=(int)mn.size()) ? mn[mo-1] : std::to_string(mo);
        return "[" + nm + " " + std::to_string(dy) + "] ";
    }
    template <class E> static std::string stampImpl(E&, int, int, long){ return ""; }
    template <class E> std::string dateStamp(E& e, const CaravanGate& g) const {
        return (g.month>0) ? stampImpl(e, g.month, g.day, 0) : std::string();
    }

    static bool inWindow(int mo, int lo, int hi){
        if (lo <= hi) return mo >= lo && mo <= hi;
        return mo >= lo || mo <= hi;            // окно, обёрнутое через Новый год
    }
    int windowLen(int lo, int hi) const { return (lo<=hi)? (hi-lo+1) : (12-lo+1+hi); }
    int nthMonth(int lo, int hi, int n) const { int len=windowLen(lo,hi); int m=lo+(n%len); return ((m-1)%12)+1; }
    void seasonWindow(int clim, int& lo, int& hi) const {
        if (clim==CC_COLD){ lo=summerLo; hi=summerHi; }
        else if (clim==CC_ARID){ lo=aridLo; hi=aridHi; }
        else { lo=1; hi=12; }
    }

    std::unordered_map<int,int> lastRun;   // route id -> год последнего каравана
    std::vector<int> repBiome;             // state id -> репрезентативный биом (кэш)
    std::vector<int> tribeHost;            // tribe idx -> id державы-хозяина (кэш)
    std::vector<int> tribeLast;            // tribe idx -> год последнего летнего каравана
    int lastStateCountForRep = -1;
    int lastStateCountForHost = -1;

    static uint32_t hash32(uint64_t x){
        x ^= x >> 33; x *= 0xFF51AFD7ED558CCDULL;
        x ^= x >> 33; x *= 0xC4CEB9FE1A85EC53ULL;
        x ^= x >> 33; return (uint32_t)x;
    }
    void ensure(Eng& eng){
        if (!inited){ seed = eng.map->masterSeed ^ 0xCA8A7A11ULL; inited = true; }
    }

    // Репрезентативный биом державы = самый частый среди её хексов (кэш; биом
    // класса cold/arid редко «переключается», поэтому пересчёт нечастый).
    int repBiomeOf(Eng& eng, int sid){
        if ((int)repBiome.size() != (int)eng.states.size() ||
            lastStateCountForRep != (int)eng.states.size()){
            repBiome.assign(eng.states.size(), -1);
            lastStateCountForRep = (int)eng.states.size();
        }
        if (sid < 0 || sid >= (int)repBiome.size()) return -1;
        if (repBiome[sid] >= 0) return repBiome[sid];
        const auto& hx = eng.states[sid].hexes;
        std::unordered_map<int,int> cnt;
        int best = -1, bestN = -1;
        for (int h : hx){
            if (h < 0 || h >= eng.map->N()) continue;
            int b = eng.map->biome[h];
            int v = ++cnt[b];
            if (v > bestN){ bestN = v; best = b; }
        }
        if (best < 0 && eng.states[sid].homelandHex >= 0)
            best = eng.map->biome[eng.states[sid].homelandHex];
        repBiome[sid] = best;
        return best;
    }
    void invalidateRep(){ repBiome.clear(); lastStateCountForRep = -1; }

    int periodFor(int clim, int coldP, int aridP){
        return clim == CC_COLD ? coldP : clim == CC_ARID ? aridP : 1;
    }

    // Ворота каравана для маршрута к державе destState. Обновляет lastRun, когда
    // караван «выходит» (open). pulse растёт с числом пропущенных лет (накопление).
    CaravanGate gate(Eng& eng, int routeId, int destState,
                     int coldP, int aridP, double backlog, double pulseCap){
        ensure(eng);
        int clim = biomeClimate(repBiomeOf(eng, destState));
        int per  = periodFor(clim, coldP, aridP);
        CaravanGate g;
        g.season = clim == CC_COLD ? "summer" : clim == CC_ARID ? "dry-season" : nullptr;
        if (per <= 1){ g.open = true; g.pulse = 1.0; return g; }   // круглогодично
        uint32_t phase = hash32(seed ^ ((uint64_t)routeId * 2654435761u + 17u)) % (uint32_t)per;
        g.open = (((eng.year + (int)phase) % per) == 0);
        if (!g.open){ g.pulse = 0.0; return g; }                   // не сезон — копим
        int last = lastRun.count(routeId) ? lastRun[routeId] : (eng.year - per);
        int gap = eng.year - last; if (gap < 1) gap = 1;
        double pls = 1.0 + backlog * (double)(gap - 1);            // импульс накопления
        if (pls > pulseCap) pls = pulseCap;
        g.pulse = pls;
        lastRun[routeId] = eng.year;
        return g;
    }

    // Лёгкая проверка «сейчас сезон?» без обновления памяти — для решений купцов.
    bool seasonOpen(Eng& eng, int routeId, int destState, int coldP, int aridP){
        ensure(eng);
        int clim = biomeClimate(repBiomeOf(eng, destState));
        int per  = periodFor(clim, coldP, aridP);
        if (per <= 1) return true;
        uint32_t phase = hash32(seed ^ ((uint64_t)routeId * 2654435761u + 17u)) % (uint32_t)per;
        return (((eng.year + (int)phase) % per) == 0);
    }

    // Расстояние хексов в odd-r (для классификации «короткий/дальний»).
    int gridDist(Eng& eng, int a, int b) const {
        int W=eng.map->W; if(W<=0) return 0;
        int ac=a%W, ar=a/W, bc=b%W, br=b/W;
        int ax=ac-(ar-(ar&1))/2, az=ar, ay=-ax-az;
        int bx=bc-(br-(br&1))/2, bz=br, by=-bx-bz;
        int dx=ax-bx, dy=ay-by, dz=az-bz;
        dx=dx<0?-dx:dx; dy=dy<0?-dy:dy; dz=dz<0?-dz:dz;
        return (dx+dy+dz)/2;
    }
    // Длина маршрута: предпочитаем реальный путь r.path, иначе дистанция столиц.
    template<class R> int routeDistance(Eng& eng, R& r){
        if (!r.path.empty()) return (int)r.path.size();
        int ha = eng.states[r.stateA].homelandHex, hb = eng.states[r.stateB].homelandHex;
        if (ha>=0 && hb>=0) return gridDist(eng, ha, hb);
        return 0;
    }
    // Климат маршрута = самый суровый участок пути (cold > arid > open).
    template<class R> int routeClimatePath(Eng& eng, R& r, int sA, int sB){
        bool cold=false, arid=false;
        if (!r.path.empty()){
            for (int h : r.path){
                if (h<0 || h>=eng.map->N()) continue;
                int c=biomeClimate(eng.map->biome[h]);
                if (c==CC_COLD) cold=true; else if (c==CC_ARID) arid=true;
            }
        }
        if (!cold && !arid){   // нет пути или ровная дорога → по концам
            int cA=biomeClimate(repBiomeOf(eng,sA)), cB=biomeClimate(repBiomeOf(eng,sB));
            if (cA==CC_COLD||cB==CC_COLD) cold=true; else if (cA==CC_ARID||cB==CC_ARID) arid=true;
        }
        return cold?CC_COLD : arid?CC_ARID : CC_OPEN;
    }

    // ВОРОТА МАРШРУТА. Ключевое различие:
    //  • КОРОТКАЯ связь между странами (dist < longDist) — торгует ВСЕГДА (база, по
    //    которой ресурсы циркулируют круглый год, давая экономическое развитие);
    //  • ДАЛЬНИЙ поход (dist >= longDist) — только в СЕЗОН своего климата, раз в
    //    период, с импульсом накопления (то, что копилось, увозится большим обозом).
    template<class R>
    CaravanGate gateRoute(Eng& eng, R& r, int coldP, int aridP,
                          int longDist, int farPeriod, double backlog, double pulseCap){
        ensure(eng);
        CaravanGate g;
        int dist = routeDistance(eng, r);
        if (dist < longDist){          // ── связь между странами: всегда ──
            g.open = true; g.pulse = 1.0; g.season = nullptr; return g;
        }
        // ── дальний поход: сезонность по климату пути ──
        int clim = routeClimatePath(eng, r, r.stateA, r.stateB);
        int per  = clim==CC_COLD ? coldP : clim==CC_ARID ? aridP : std::max(1,farPeriod);
        g.season = clim==CC_COLD ? "summer" : clim==CC_ARID ? "dry-season" : "long-haul";
        uint64_t mix = seed ^ ((uint64_t)r.id*2654435761u + 17u);
        uint32_t yphase = per>1 ? hash32(mix) % (uint32_t)per : 0;
        bool yearOpen = (per<=1) || (((eng.year + (int)yphase) % per) == 0);
        int cm = monthOf(eng);
        if (cm >= 1){
            int lo,hi; seasonWindow(clim,lo,hi);
            bool monthOk = (clim==CC_OPEN) ? true : inWindow(cm,lo,hi);
            if (!yearOpen || !monthOk){ g.open=false; g.pulse=0; return g; }
            g.month = cm;
        } else {
            if (!yearOpen){ g.open=false; g.pulse=0; return g; }
            int lo,hi; seasonWindow(clim,lo,hi);
            uint32_t rr = hash32(mix ^ ((uint64_t)eng.year*0x9E3779B1u));
            g.month = nthMonth(lo,hi, (int)(rr % (uint32_t)std::max(1,windowLen(lo,hi))));
            g.day   = 1 + (int)((rr>>8) % 30u);
        }
        int last = lastRun.count(r.id) ? lastRun[r.id] : (eng.year - std::max(1,per));
        int gap = eng.year - last; if (gap < 1) gap = 1;
        double pls = 1.0 + backlog * (double)(gap - 1);
        if (pls > pulseCap) pls = pulseCap;
        g.open = true; g.pulse = pls; lastRun[r.id] = eng.year;
        return g;
    }

    // Для решений купцов: короткие направления открыты всегда; дальние — по сезону.
    bool seasonOpenPair(Eng& eng, int sHome, int sDest, int coldP, int aridP,
                        int longDist, int farPeriod){
        ensure(eng);
        int ha=eng.states[sHome].homelandHex, hb=eng.states[sDest].homelandHex;
        int dist = (ha>=0&&hb>=0)? gridDist(eng,ha,hb) : 0;
        if (dist < longDist) return true;                 // короткая связь — всегда
        int cA=biomeClimate(repBiomeOf(eng,sHome)), cB=biomeClimate(repBiomeOf(eng,sDest));
        int clim = (cA==CC_COLD||cB==CC_COLD)?CC_COLD : (cA==CC_ARID||cB==CC_ARID)?CC_ARID : CC_OPEN;
        int per  = clim==CC_COLD?coldP : clim==CC_ARID?aridP : std::max(1,farPeriod);
        uint64_t mix = seed ^ ((uint64_t)(sHome*131+sDest)*2654435761u + 31u);
        bool yearOpen = (per<=1) || (((eng.year + (int)(hash32(mix)%(uint32_t)std::max(1,per))) % std::max(1,per)) == 0);
        int cm = monthOf(eng);
        if (cm >= 1 && clim!=CC_OPEN){ int lo,hi; seasonWindow(clim,lo,hi); return yearOpen && inWindow(cm,lo,hi); }
        return yearOpen;
    }

    // -------- ПЛЕМЕННЫЕ ЛЕТНИЕ КАРАВАНЫ ------------------------------------
    // Племена (map->tribes) поставляют сырьё (supplies) ближайшей державе РАЗ В
    // tribeCaravanPeriod лет «летом». Между караванами держава обходится своим —
    // это и создаёт нужду в импорте и снимает истощение (выбитый рудниками регион
    // переживает на ввозе мехов/бивней/мяса от племён).
    void buildHosts(Eng& eng){
        int nt = (int)eng.map->tribes.size();
        if ((int)tribeHost.size() == nt && lastStateCountForHost == (int)eng.states.size())
            return;                                  // кэш актуален
        lastStateCountForHost = (int)eng.states.size();
        // владелец гекса
        std::unordered_map<int,int> owner;
        for (auto& s : eng.states){
            if (s.ended >= 0) continue;
            for (int h : s.hexes) owner[h] = s.id;
        }
        tribeHost.assign(nt, -1);
        if ((int)tribeLast.size() != nt) tribeLast.assign(nt, -100000);
        for (int ti = 0; ti < nt; ++ti){
            const auto& tr = eng.map->tribes[ti];
            std::unordered_map<int,int> tally;
            int best = -1, bestN = 0;
            auto consider = [&](int h){
                auto it = owner.find(h);
                if (it == owner.end()) return;
                int v = ++tally[it->second];
                if (v > bestN){ bestN = v; best = it->second; }
            };
            for (int c : tr.cells){
                consider(c);
                for (int nb : eng.map->neigh(c)) consider(nb);
            }
            tribeHost[ti] = best;
        }
    }

    template <class SE>
    void tribalCaravans(Eng& eng, std::vector<SE>& se,
                        int tribePeriod, double yield, double feedback){
        ensure(eng);
        buildHosts(eng);
        if (tribePeriod < 1) tribePeriod = 1;
        int nt = (int)eng.map->tribes.size();
        for (int ti = 0; ti < nt; ++ti){
            int host = (ti < (int)tribeHost.size()) ? tribeHost[ti] : -1;
            if (host < 0 || host >= (int)eng.states.size()) continue;
            if (eng.states[host].ended >= 0) continue;
            uint32_t phase = hash32(seed ^ ((uint64_t)ti * 40503u + 7u)) % (uint32_t)tribePeriod;
            if (((eng.year + (int)phase) % tribePeriod) != 0) continue;   // не этот год цикла
            int cm = monthOf(eng);
            if (cm >= 1 && !inWindow(cm, summerLo, summerHi)) continue;   // помесячно: только летом
            const auto& tr = eng.map->tribes[ti];
            if ((int)host >= (int)se.size()) continue;
            SE& e = se[host];
            double scale = yield * (1.0 + 0.02 * (double)tr.cells.size());
            std::string carried;
            for (int pid : tr.supplies){
                int g = tribeProductToGood(pid);
                if (g <= 0 || g >= G_COUNT) continue;
                double amt = scale;
                e.stock[g] += amt;
                e.netTradeValue += amt * goodPropsExt(g).base * 0.3 * feedback;
                if (carried.size() < 64){
                    if (!carried.empty()) carried += ", ";
                    carried += goodNameExt(g);
                }
            }
            if (!carried.empty() && (eng.year - tribeLast[ti] >= tribePeriod)){
                int mo = monthOf(eng); if (mo<1){ uint32_t r=hash32(seed^((uint64_t)ti*7919u+(uint64_t)eng.year));
                    mo = nthMonth(summerLo,summerHi,(int)(r%(uint32_t)std::max(1,windowLen(summerLo,summerHi)))); }
                int dy = 1 + (int)(hash32(seed^((uint64_t)ti*104729u+(uint64_t)eng.year))%30u);
                CaravanGate gg; gg.month=mo; gg.day=dy;
                eng.chron.log(eng.year, "trade", dateStamp(eng,gg) +
                    "The summer caravan returns to [" + eng.states[host].name +
                    "] from the " + tr.name + " with " + carried + ".");
            }
            tribeLast[ti] = eng.year;
        }
    }
};

} // namespace hist

// ===========================================================================
// ЧАСТЬ 3/3 — EconomyModule (бывш. economy.hpp)
// ===========================================================================
// ===========================================================================
//  economy.hpp — МОДУЛЬ ЭКОНОМИКИ И ТОРГОВЛИ (отдельный экономический генератор)
// ===========================================================================
//
//  «Средний» масштаб симуляции (как обсуждали):
//    • Производство   — что регион добывает/растит, с ИСТОЩЕНИЕМ недр и
//                       годовой урожайностью (аналог сезонности при годовом тике).
//    • Запасы и цены  — склады товаров + цены через грубую кривую спрос/предложение.
//    • Потоки         — торговля по существующим маршрутам движима РАЗНИЦЕЙ ЦЕН;
//                       купцы-агенты (немного, как Figure) возят товар и богатеют.
//    • Кризисы        — ЭНДОГЕННЫЕ: голод (дефицит еды), инфляция (наплыв
//                       золота/серебра), эмбарго (политич. разрыв) + чёрный рынок,
//                       и каскадный экономический КОЛЛАПС мира.
//
//  ПРИНЦИПЫ ИНТЕГРАЦИИ
//  ───────────────────
//   1. ДЕТЕРМИНИЗМ. Свой ГСЧ форкается ТОЛЬКО от map->masterSeed. Модуль НЕ
//      трогает rng движка → не ломает воспроизводимость истории сам по себе.
//      (Его эффекты меняют prosperity/население, и это, разумеется, влияет на
//       дальнейшую историю — это и есть смысл: «войны не живут без ресурсов».)
//   2. БЕЗ ЦИКЛИЧЕСКИХ INCLUDE. Модуль ШАБЛОНЕН по типу движка `Eng` и обращается
//      к его полям утиной типизацией (eng.states, eng.map, eng.year, eng.chron,
//      eng.routes, eng.cities). Поэтому hexengine.hpp может его включать, а он
//      хексэнджин — нет. Зависит лишь от hexworld.hpp (GoodKind/mineralsAtHex).
//   3. ШИНА СОБЫТИЙ. Модуль ничего не знает о нарративе: он «кричит» в
//      eng.chron.log(year, "economy"|"trade"|"crisis", text). Кто угодно ловит.
//   4. КАЛИБРОВКА вынесена в EconTune (см. ниже) — «оптимизировать, когда скажешь».
//
//  Что нужно от движка (минимальный контракт `Eng`):
//      WorldMap* map;  int year;  SomeChronicle chron;   // chron.log(int,str,str)
//      std::vector<State> states;  std::vector<TradeRoute> routes;
//      std::vector<City> cities;                          // (cities опционально)
//
//  Зависимости домена (из hexworld.hpp): GoodKind, goodName, mineralsAtHex,
//  hexGood, State, TradeRoute, City.
// ===========================================================================

namespace hist {

// ---------------------------------------------------------------------------
// Калибровка. Все «ручки» в одном месте — крутим, когда будем оптимизировать.
// ---------------------------------------------------------------------------
struct EconTune {
    // производство
    double foodYield     = 6.0;   // ед. еды на 1.0 плодородия хекса/год
    double mineYield     = 1.4;   // множитель добычи минералов
    double depositLife   = 380.0; // лет полной добычи до исчерпания залежи
    // потребление
    double foodPerCap    = 1.0;   // ед. еды на 1 тыс. населения/год
    double matPerInd     = 0.10;  // материалы на единицу industry
    double luxPerWealth  = 0.05;  // роскошь на единицу wealth
    // склады
    double granaryYears  = 2.5;   // буфер запасов (в годах потребления)
    double perishDecay   = 0.34;  // годовая порча скоропортящегося сверх буфера
    // цены
    double priceLerp     = 0.30;  // скорость подхода цены к целевой
    double priceFloor    = 0.20, priceCeil = 12.0; // относит. границы цены
    // инфляция
    double infFromMoney  = 0.018; // вклад прироста денег в инфляцию
    double infRevert     = 0.05;  // возврат инфляции к 1.0
    double infShockAt    = 1.35;  // порог «революции цен»
    // голод
    double faminePopHit  = 0.060; // макс. доля населения, теряемая за год (сев.=1)
    double famineProsHit = 26.0;  // удар по prosperity при полном голоде
    // обратная связь в движок (мягко!)
    double feedback      = 1.0;   // общий множитель влияния экономики на state-поля
    double tradeWealth   = 0.020; // wealth за единицу чистой торговой стоимости
    // купцы
    int    merchantCap   = 48;    // максимум активных купцов
    double merchantSpawn = 0.10;  // шанс/год породить купца у годного государства
    double ambushBase    = 0.06;  // базовый риск засады в пути
    double merchantPrince= 2400.0;// состояние, после которого купец — «торговый князь»
    // кризисы мира
    double collapseShare = 0.40;  // доля держав в «спаде» → мировой коллапс
    // частота тяжёлого пересчёта состава производства
    // [CARAVAN] сезонность караванов (годовой тик: «лето» = открытый год цикла)
    int    caravanColdPeriod = 3;  // лет между летними караванами в холодные земли
    int    caravanAridPeriod = 2;  // лет между караванами в засушливые (регулярно, не каждый год)
    double caravanBacklog    = 1.0;// сила импульса накопления (pulse = 1 + backlog*(пропущено-1))
    double caravanPulseCap   = 3.0;// потолок импульса
    int    tribeCaravanPeriod= 3;  // лет между летними караванами к племенам
    double tribeCaravanYield = 0.6;// объём ввоза с племени (×(1+0.02·ячеек зоны))
    int    summerLo = 6, summerHi = 8;  // [CAL] окно «лета» (месяцы) — холодные/племена
    int    aridLo   = 10, aridHi  = 2;  // [CAL] окно сухого сезона — засушливые
    int    caravanLongDist   = 12; // [ROUTE] >= этого (хексов) — ДАЛЬНИЙ поход (сезонный)
    int    caravanFarPeriod  = 1;  // [ROUTE] период дальних маршрутов в умеренном климате
    int    routeGoodsPerYear = 3;  // [TRADE] сколько разных товаров везёт маршрут за тик (циркуляция)
    double coastalYield      = 0.30;// [COAST] добыча морских товаров с соседних вод
    double climSensP         = 0.6; // [CLIMATE] чувствительность урожая к осадкам мира
    double climSensT         = 0.05;// [CLIMATE] вред от резкого сдвига температур
    double climManaBoost     = 0.5; // [CLIMATE] прилив маны при магич. аномалии (dMag)
    double exportBuffer      = 4.0;// [EXT] лет ПРОИЗВОДСТВА можно складировать под экспорт
    int    recalcEvery   = 5;     // лет между пересчётами композиции хексов
};

// [EXT] Свойства товаров, isFoodGood/isMoneyGood и goodPropsExt теперь в
// economy_goods.hpp (расширенный каталог). goodName(...)→goodNameExt(...).

// ---------------------------------------------------------------------------
// Экономика одного государства (региона). Индексируется по state.id.
// ---------------------------------------------------------------------------
struct StateEcon {
    bool   live = false;
    int    lastCompoHexes = -1;     // для инвалидизации кэша состава
    int    lastCompoYear  = -1000000;
    double compo[G_COUNT]   = {0};       // «сырой» состав производства по хексам
    double foodCap     = 0;         // ёмкость по еде (8·fert+4·hex, как у движка)
    double produce[G_COUNT] = {0};       // фактическое производство в этом году
    double consume[G_COUNT] = {0};       // потребность в этом году
    double stock[G_COUNT]   = {0};       // склады
    double price[G_COUNT]   = {0};       // локальный ценовой индекс (отн. base)
    double deplete[G_COUNT] = {0};       // 0..1 истощение невозобновляемых залежей
    int    mainGood = G_NONE;

    // деньги/инфляция (модель ПОТОКА: реагирует на ИЗМЕНЕНИЕ притока монеты,
    // а не на её уровень — иначе инфляция пиннится навсегда. Внезапный наплыв
    // серебра/золота = «революция цен», стабильная добыча → инфляция оседает к 1)
    double inflation = 1.0;
    double mintedYear = 0;          // монета, начеканенная/ввезённая В ЭТОМ ГОДУ
    double lastPerCapMint = 0;      // прошлогодний приток на душу
    int    lastPrinceYear = -100000;// кулдаун на «торгового князя» в этом регионе

    // продовольственная память (для драмы и поведения)
    int    lastFamine = -1, famines = 0;
    double droughtCarry = 0;        // тянущаяся засуха: ухудшает урожай след. лет
    int    boomUntil = -1, bustUntil = -1;

    // торговый итог года (для обратной связи и отчётов)
    double netTradeValue = 0;
    double foodBalance = 0;         // produce-consume по еде (для отчёта)
};

// ---------------------------------------------------------------------------
// Купец — лёгкий псевдо-агент (живёт десятилетия, как Figure). Возит товар по
// разнице цен, богатеет, может застрять при войне и стать контрабандистом,
// сорвать состояние и войти в историю «торговым князем», или сгинуть в засаде.
// ---------------------------------------------------------------------------
struct Merchant {
    int    id = -1;
    int    home = -1;               // государство-база
    int    dest = -1;               // текущая цель
    int    good = G_NONE;
    double cargoValue = 0;
    double fortune = 0;             // накопленное состояние
    int    risk = 50;               // 0 трус .. 100 отчаянный
    int    bornYear = 0;
    int    trips = 0;
    bool   smuggler = false;
    bool   prince = false;          // возведён в «торговые князья» (событие истории)
    bool   active = true;
};

// ---------------------------------------------------------------------------
// Контрабандный путь — рождается, когда легальный маршрут перекрыт, а спрос есть.
// ---------------------------------------------------------------------------
struct SmuggleRoute {
    int a = -1, b = -1, good = G_NONE;
    int since = 0;
    double volume = 0;
    bool active = true;
};

// Запись о кризисе — для памяти мира и финального отчёта.
struct EconCrisis {
    int year = 0;
    std::string kind;               // famine/inflation/embargo/black-market/collapse/depletion
    int state = -1;
    double severity = 0;
    std::string text;
};

// ===========================================================================
//  EconomyModule — оркестратор. Шаблонен по типу движка `Eng` (утиная типизация).
//  Вызывается из tick() движка ОДНОЙ строкой: econ.tick(*this);
// ===========================================================================
template <class Eng>
struct EconomyModule {
    EconTune tune;
    RNG rng{0x9E3779B97F4A7C15ULL};
    bool started = false;
    CaravanSystem<Eng> caravans;   // [CARAVAN] сезонные ворота + племенные караваны

    std::vector<StateEcon> se;                  // по state.id
    std::unordered_map<int,double> hexMineralCache; // hex idx → ценность недр
    std::vector<Merchant> merchants;
    std::vector<SmuggleRoute> smuggle;
    std::vector<EconCrisis> crises;             // летопись кризисов (память мира)
    int worldCollapseUntil = -1;
    int collapseCooldownUntil = -1;
    int worldCollapses = 0;

    // ---- служебное -------------------------------------------------------
    void emit(Eng& eng, const char* tag, const std::string& text){
        eng.chron.log(eng.year, tag, text);
    }
    double mineralAt(Eng& eng, int h){
        auto it = hexMineralCache.find(h);
        if (it != hexMineralCache.end()) return it->second;
        double v = eng.map->isOcean(h)? 0.0 : mineralsAtHex(eng.map->masterSeed,*eng.map,h).value;
        hexMineralCache.emplace(h, v);
        return v;
    }
    void ensure(Eng& eng){
        if (!started){
            rng = RNG(eng.map->masterSeed ^ 0xEC0EC0EC0EC0EC01ULL);
            started = true;
            caravans.ensure(eng);   // [CARAVAN] свой сид от masterSeed
            caravans.summerLo=tune.summerLo; caravans.summerHi=tune.summerHi;
            caravans.aridLo=tune.aridLo;   caravans.aridHi=tune.aridHi;
        }
        if ((int)se.size() < (int)eng.states.size()) se.resize(eng.states.size());
    }

    // =====================================================================
    //  ГЛАВНЫЙ ТИК (год)
    // =====================================================================
    void tick(Eng& eng){
        ensure(eng);
        composition(eng);   // что регион в принципе производит (кэш на recalcEvery лет)
        production(eng);    // фактический выпуск года (истощение + урожай) → на склад
        prices(eng);        // цены спрос/предложение + инфляция
        tradeFlows(eng);    // потоки по маршрутам (по разнице цен), эмбарго, чёрный рынок
        caravans.tribalCaravans(eng, se, tune.tribeCaravanPeriod,
                                tune.tribeCaravanYield, tune.feedback); // [CARAVAN] племена
        consumeAndFamine(eng); // потребление со склада → дефицит еды = голод
        merchantsStep(eng); // купцы-агенты: спавн/решение/путь/риск/возвышение
        macro(eng);         // инфляционные шоки, каскадный коллапс мира
        applyEffects(eng);  // мягкая обратная связь в prosperity/население/wealth
    }

    // =====================================================================
    //  1. СОСТАВ ПРОИЗВОДСТВА — проход по хексам (дорого → кэш)
    // =====================================================================
    void composition(Eng& eng){
        for (auto& s : eng.states){
            if (s.ended >= 0){ se[s.id].live=false; continue; }
            StateEcon& e = se[s.id]; e.live=true;
            // Пересчёт состава дорог (проход по площади) — не каждый +1 гекс при
            // экспансии, а по времени ИЛИ при заметном изменении территории.
            int hn = (int)s.hexes.size();
            bool stale = (e.lastCompoHexes < 0)
                      || (eng.year - e.lastCompoYear >= tune.recalcEvery)
                      || (std::abs(hn - e.lastCompoHexes) > std::max(8, e.lastCompoHexes/6));
            if (!stale) continue;
            for (int g=0; g<G_COUNT; ++g) e.compo[g]=0;
            double fertSum=0; int prodHex=0;
            for (int h : s.hexes){
                double fh=(double)eng.map->fertility[h];
                fertSum += fh; if(fh>0.12) prodHex++;
                int g = eng.hexGoodCached(h);
                if (g<=0 || g>=15) continue;
                if (goodPropsExt(g).renewable){
                    // возобновляемое: вклад от плодородия/площади
                    double f = (double)eng.map->fertility[h];
                    e.compo[g] += isFoodGood(g)? (0.4 + f) : 0.7;
                } else {
                    // невозобновляемое: вклад от ценности недр
                    e.compo[g] += 0.3 + mineralAt(eng,h)*tune.mineYield;
                }
                // [EXT] натуральные товары биома хекса → разнообразие груза караванов
                int bb = eng.map->biome[h];
                for (int bg : biomeGoods(bb)){
                    if (bg<=0 || bg>=G_COUNT) continue;
                    if (bg==G_GRAIN||bg==G_LIVESTOCK||bg==G_FISH) continue; // стапл-еда — через foodCap
                    if (goodPropsExt(bg).renewable) e.compo[bg] += 0.15 + 0.25*fh;
                    else                            e.compo[bg] += 0.20; // известная залежь биома
                }
                // [COAST] прибрежная добыча: товары соседних водных биомов
                // (рыба-стапл пропускается; жемчуг/жир/амбра/коралл/ламинария — на экспорт)
                for (int nb : eng.map->neigh(h)){
                    if (!(eng.map->isOcean(nb) || eng.map->isLake(nb))) continue;
                    int wb = eng.map->biome[nb];
                    for (int wg : biomeGoods(wb)){
                        if (wg<=0 || wg>=G_COUNT || wg==G_FISH) continue;
                        e.compo[wg] += tune.coastalYield * (goodPropsExt(wg).renewable?1.0:0.5);
                    }
                }
            }
            // ёмкость среды по еде — ТА ЖЕ формула, что у движка (8·fert+3·продукт.гекс).
            // Суровые гексы (лёд/пустыня/пики) в державе есть, но еды не дают.
            e.foodCap = 8.0*fertSum + 3.0*(double)prodHex;
            // главный товар = крупнейшая статья (металлы весомее по ценности)
            double bestW=-1; int best=G_NONE;
            for (int g=1; g<G_COUNT; ++g){
                double w = e.compo[g]*goodPropsExt(g).base;
                if (w>bestW){ bestW=w; best=g; }
            }
            e.mainGood = best;
            e.lastCompoHexes = (int)s.hexes.size();
            e.lastCompoYear  = eng.year;
        }
    }

    // =====================================================================
    //  2. ПРОИЗВОДСТВО ГОДА: истощение недр + годовая урожайность (сезонность)
    // =====================================================================
    // [CLIMATE] чтение запечённого климата карты (мегазасухи/похолодания из сида).
    struct ClimTriple { double dT=0, dP=0, dMag=0; };
    template<class M> static auto climOf(M& m,int y,int)->decltype(m.climateAt(y),ClimTriple()){
        auto c=m.climateAt(y); ClimTriple t; t.dT=c.dT; t.dP=c.dP; t.dMag=c.dMag; return t; }
    template<class M> static ClimTriple climOf(M&,int,long){ return ClimTriple(); }

    void production(Eng& eng){
        // [CLIMATE] климат-сдвиг мира этого года (общий; даёт согласованные засухи/голод)
        ClimTriple clim = climOf(*eng.map, eng.year, 0);
        for (auto& s : eng.states){
            if (s.ended>=0) continue;
            StateEcon& e = se[s.id];
            e.mintedYear = 0;   // обнуляем годовой приток монеты
            // труд: еда тянется населением, ремесло/добыча — industry
            double labor = 0.5 + std::min(2.0, s.population/40.0);
            double indl  = 0.4 + std::min(1.8, s.industry/40.0);
            // годовой урожай (аналог сезонности при погодичном тике):
            // ROLL ∈ ~[0.6,1.25], тянущаяся засуха ухудшает и копится
            RNG yr = rng.fork((uint64_t)s.id*1000003u + (uint64_t)eng.year);
            double weather = 0.6 + yr.real()*0.65 - e.droughtCarry;
            weather += tune.climSensP*clim.dP;            // [CLIMATE] меньше осадков → ниже урожай
            weather -= tune.climSensT*std::fabs(clim.dT); // [CLIMATE] резкий сдвиг температур вредит
            if (weather < 0.35) weather = 0.35;
            // фиксируем засуху: плохой год повышает шанс цепочки засух
            if (weather < 0.8 && yr.chance(0.5)) e.droughtCarry = std::min(0.4, e.droughtCarry+0.08);
            else                                 e.droughtCarry = std::max(0.0, e.droughtCarry-0.05);

            // ЕДА: общий выпуск привязан к ёмкости среды × урожай года.
            // При населении≈ёмкость и среднем урожае produce≈consume (само-баланс
            // с моделью роста движка); засуха/перенаселение → дефицит → голод.
            double totalFood = e.foodCap * (0.55 + 0.5*weather);
            double foodShare = e.compo[G_GRAIN]+e.compo[G_LIVESTOCK]+e.compo[G_FISH];
            for (int g : {(int)G_GRAIN,(int)G_LIVESTOCK,(int)G_FISH}){
                double share = foodShare>1e-6 ? e.compo[g]/foodShare
                                              : (g==G_GRAIN?1.0:0.0);
                double out = totalFood*share;
                e.produce[g]=out; e.stock[g]+=out;
            }
            // НЕ-ЕДА: добыча/ремесло по составу хексов (истощение для невозобновляемых)
            for (int g=1; g<G_COUNT; ++g){
                if (g==G_GRAIN||g==G_LIVESTOCK||g==G_FISH) continue; // [EXT] только стапл-еда
                if (e.compo[g] <= 0){ e.produce[g]=0; continue; }
                const GoodPropsExt& gp = goodPropsExt(g);
                double out;
                if (gp.renewable){
                    out = e.compo[g] * tune.foodYield/6.0 * indl * 0.8;
                } else {
                    // добыча истощает залежь; что добыто — то ушло безвозвратно
                    double avail = 1.0 - e.deplete[g];
                    if (avail < 0.0) avail = 0.0;
                    out = e.compo[g] * indl * avail;
                    double extraction = out / std::max(1e-6, e.compo[g]*tune.depositLife);
                    double before = e.deplete[g];
                    e.deplete[g] = std::min(1.0, e.deplete[g] + extraction);
                    if (before<0.5 && e.deplete[g]>=0.5)
                        emit(eng,"economy","The "+std::string(goodNameExt(g))+" lodes of ["+s.name+
                             "] are half spent.");
                    if (before<0.95 && e.deplete[g]>=0.95){
                        emit(eng,"crisis","The "+std::string(goodNameExt(g))+" of ["+s.name+
                             "] runs dry — the old mines fall silent.");
                        crises.push_back({eng.year,"depletion",s.id,0.6,
                             std::string(goodNameExt(g))+" exhausted in "+s.name});
                    }
                }
                e.produce[g] = out;
                e.stock[g]  += out;       // на склад
                if (gp.money) e.mintedYear += out * gp.base; // намытый металл = новая монета
            }
            // [CLIMATE] магическая аномалия года поднимает приток маны/диковин
            if (clim.dMag > 0){
                e.stock[G_MANA] += clim.dMag * tune.climManaBoost;
                e.produce[G_MANA] += clim.dMag * tune.climManaBoost;
            }
        }
    }

    // =====================================================================
    //  3. ЦЕНЫ: грубая кривая спрос/предложение × инфляция, плавный дрейф
    // =====================================================================
    void prices(Eng& eng){
        for (auto& s : eng.states){
            if (s.ended>=0) continue;
            StateEcon& e = se[s.id];
            // потребности года (понадобятся и тут, и при потреблении)
            computeConsume(eng, s, e);
            for (int g=1; g<G_COUNT; ++g){
                const GoodPropsExt& gp = goodPropsExt(g);
                if (e.price[g] <= 0) e.price[g] = gp.base; // инициализация
                double supply = e.produce[g] + e.stock[g]*0.3 + 1e-3;
                double demand = e.consume[g] + 1e-3;
                double ratio  = demand / supply;
                double target = gp.base * std::pow(ratio, gp.elasticity) * e.inflation;
                double lo = gp.base*tune.priceFloor, hi = gp.base*tune.priceCeil;
                if (target<lo) target=lo;
                if (target>hi) target=hi;
                e.price[g] += (target - e.price[g]) * tune.priceLerp;
            }
        }
    }
    void computeConsume(Eng& eng, State& s, StateEcon& e){
        for (int g=0; g<G_COUNT; ++g) e.consume[g]=0;
        // ЕДА: население ест; распределяем по доступным продовольственным товарам
        double foodNeed = s.population * tune.foodPerCap;
        double fsupply = e.produce[G_GRAIN]+e.produce[G_LIVESTOCK]+e.produce[G_FISH]+1e-3;
        e.consume[G_GRAIN]     = foodNeed * (e.produce[G_GRAIN]    +0.3)/fsupply;
        e.consume[G_LIVESTOCK] = foodNeed * (e.produce[G_LIVESTOCK]    )/fsupply;
        e.consume[G_FISH]      = foodNeed * (e.produce[G_FISH]         )/fsupply;
        // если нечего есть локально — давим спрос на зерно (импортная нужда)
        if (e.consume[G_GRAIN]+e.consume[G_LIVESTOCK]+e.consume[G_FISH] < foodNeed*0.9)
            e.consume[G_GRAIN] += foodNeed*0.5;
        // МАТЕРИАЛЫ: ремесло
        double mat = s.industry * tune.matPerInd;
        e.consume[G_TIMBER]+=mat*0.4; e.consume[G_STONE]+=mat*0.3;
        e.consume[G_IRON]+=mat*0.2;   e.consume[G_COPPER]+=mat*0.1;
        e.consume[G_SALT]+=s.population*0.05;
        // РОСКОШЬ: знать/богатство
        double lux = s.wealth * tune.luxPerWealth;
        e.consume[G_SPICE]+=lux*0.3; e.consume[G_FUR]+=lux*0.3;
        e.consume[G_GEMS]+=lux*0.2;  e.consume[G_SILVER]+=lux*0.1; e.consume[G_GOLD]+=lux*0.1;
    }

    // =====================================================================
    //  4. ПОТОКИ ПО МАРШРУТАМ (движимы разницей цен) + ЭМБАРГО + ЧЁРНЫЙ РЫНОК
    // =====================================================================
    void tradeFlows(Eng& eng){
        for (auto& e : se){ e.netTradeValue = 0; }
        // 4a. легальные маршруты: товар течёт из дешёвого региона в дорогой
        for (auto& r : eng.routes){
            if (!r.active) continue;
            if (r.stateA<0||r.stateB<0) continue;
            if (r.stateA>=(int)eng.states.size()||r.stateB>=(int)eng.states.size()) continue;
            State& A = eng.states[r.stateA]; State& B = eng.states[r.stateB];
            if (A.ended>=0||B.ended>=0) continue;
            StateEcon& ea=se[A.id]; StateEcon& eb=se[B.id];
            // ЭМБАРГО: ксенофобный или бедствующий регион перекрывает торговлю
            if (maybeEmbargo(eng, r, A, B, ea, eb)) continue;
            // [CARAVAN] сезонные ворота: вне сезона маршрут «спит» — товар копится
            CaravanGate cg = caravans.gateRoute(eng, r,
                tune.caravanColdPeriod, tune.caravanAridPeriod,
                tune.caravanLongDist, tune.caravanFarPeriod,
                tune.caravanBacklog, tune.caravanPulseCap);
            if (!cg.open) continue;
            if (cg.season && cg.pulse>1.6 &&
                rng.fork(700123u+(uint64_t)r.id*131+(uint64_t)eng.year).chance(0.4))
                emit(eng,"trade", caravans.dateStamp(eng,cg)+std::string("The ")+cg.season+
                     " caravan sets out between ["+A.name+"] and ["+B.name+"].");
            // [TRADE] многотоварный поток в обе стороны — циркулируют все виды ресурсов
            flowRoute(eng, r, A, B, ea, eb, cg.pulse);
            // [TRADE] ДИНАМИКА ПРИБЫЛЬНОСТИ: прибыльный маршрут крепнет, тихий слабеет —
            // но строго в рамках 0.7…1.6× базового объёма (без раскрутки экономики).
            double act = std::min(1.0, r.turnover/40.0);
            double target = r.baseVolume * (0.7 + 0.9*act);
            r.volume += (target - r.volume)*0.08;
            r.wealth += r.turnover;
            // имя для разбогатевшего маршрута (один раз)
            if (r.name.empty() && r.wealth>1200.0) r.name = routeName(r);
        }
        // 4b. контрабанда: обслуживание и риск разоблачения
        for (auto& sm : smuggle){
            if (!sm.active) continue;
            if (sm.a>=(int)eng.states.size()||sm.b>=(int)eng.states.size()){ sm.active=false; continue; }
            State& A=eng.states[sm.a]; State& B=eng.states[sm.b];
            if (A.ended>=0||B.ended>=0){ sm.active=false; continue; }
            StateEcon& eb=se[B.id];
            double moved = std::min(sm.volume, se[A.id].stock[sm.good]);
            if (moved>0){ se[A.id].stock[sm.good]-=moved; eb.stock[sm.good]+=moved;
                double val = moved*eb.price[sm.good];
                se[A.id].netTradeValue+=val*0.5; eb.netTradeValue+=val*0.2; }
            // разоблачение/закрытие
            RNG q=rng.fork(770000u+(uint64_t)sm.a*131+(uint64_t)sm.b);
            if (q.chance(0.12)){
                sm.active=false;
                emit(eng,"crisis","Smugglers running "+std::string(goodNameExt(sm.good))+
                     " between ["+A.name+"] and ["+B.name+"] are caught and hanged.");
            }
        }
    }
    void flowGood(Eng& eng, TradeRoute& r, State& A, State& B,
                  StateEcon& ea, StateEcon& eb, int g, double pulse=1.0){
        double gap = eb.price[g] - ea.price[g];          // выгодно везти A→B?
        if (gap <= 0) return;
        double avail = std::max(0.0, ea.stock[g] - ea.consume[g]*0.5); // оставить себе
        double vol = std::min(avail, r.volume * (0.5 + gap) * pulse) * 0.5; // [CARAVAN] импульс накопления
        if (vol <= 0) return;
        ea.stock[g] -= vol; eb.stock[g] += vol;
        double value = vol * eb.price[g];
        ea.netTradeValue += value*0.5;   // экспортёр зарабатывает
        eb.netTradeValue += value*0.2;   // импортёр выигрывает от насыщения
        if (isMoneyGood(g)) eb.mintedYear += value; // ввоз монеты — приток денег года
    }
    // [TRADE] имя для разбогатевшего маршрута — по главному товару (display-only).
    std::string routeName(const TradeRoute& r){
        int g = r.good>0 ? r.good : (r.goods.empty()? (int)G_NONE : r.goods[0]);
        switch(g){
            case G_SALT:   return "the Salt Road";
            case G_GOLD:   return "the Golden Road";
            case G_SILVER: return "the Silver Way";
            case G_GEMS:   return "the Jewel Road";
            case G_SPICE:  return "the Spice Route";
            case G_IRON:   return "the Iron Road";
            case G_FUR:    return "the Fur Road";
            case G_TIMBER: return "the Timber Way";
            case G_GRAIN:  return "the Grain Road";
            case G_LIVESTOCK: return "the Drovers' Road";
            case G_FISH:   return "the Fish Run";
            case G_STONE:  return "the Stone Road";
            case G_COPPER: return "the Copper Road";
            case G_RARE:   return "the Mithril Road";
            default: break;
        }
        return std::string(r.maritime?"the Sea Route":"the Long Road");
    }
    // [TRADE] перевозит top-K самых выгодных товаров A→B (по value-разрыву цен).
    void flowTopK(Eng& eng, TradeRoute& r, State& A, State& B,
                  StateEcon& ea, StateEcon& eb, double pulse){
        const int KMAX=8; int K=tune.routeGoodsPerYear; if(K<1)K=1; if(K>KMAX)K=KMAX;
        int bestG[KMAX]; double bestV[KMAX]; int n=0;
        for (int g=1; g<G_COUNT; ++g){
            double gap = eb.price[g]-ea.price[g];
            if (gap<=0) continue;
            if (ea.stock[g] <= ea.consume[g]*0.5) continue;  // нечего отдавать
            double v = gap*goodPropsExt(g).base;
            if (n<K){ bestG[n]=g; bestV[n]=v; ++n; }
            else { int mi=0; for(int t=1;t<K;++t) if(bestV[t]<bestV[mi]) mi=t;
                   if(v>bestV[mi]){ bestV[mi]=v; bestG[mi]=g; } }
        }
        for (int t=0;t<n;++t){
            flowGood(eng, r, A, B, ea, eb, bestG[t], pulse);
            // [TRADE] запомнить реально провозимые товары (для показа) + оборот
            if(std::find(r.goods.begin(),r.goods.end(),bestG[t])==r.goods.end()) r.goods.push_back(bestG[t]);
            r.turnover += bestV[t];
        }
    }
    void flowRoute(Eng& eng, TradeRoute& r, State& A, State& B,
                   StateEcon& ea, StateEcon& eb, double pulse){
        r.turnover=0.0; r.goods.clear();         // [TRADE] пересчёт за тик
        flowTopK(eng, r, A, B, ea, eb, pulse);   // A→B
        flowTopK(eng, r, B, A, eb, ea, pulse);   // B→A
    }
    // Политическое эмбарго: возвращает true, если маршрут перекрыт в этом году.
    bool maybeEmbargo(Eng& eng, TradeRoute& r, State& A, State& B,
                      StateEcon& ea, StateEcon& eb){
        // склонность: высокая ксенофобия + кризис дома (голод/инфляция)
        double pA = (A.ethos.xenophobia-55)/600.0 + (ea.inflation>tune.infShockAt?0.02:0)
                  + (ea.lastFamine==eng.year?0.03:0);
        double pB = (B.ethos.xenophobia-55)/600.0 + (eb.inflation>tune.infShockAt?0.02:0);
        double p = std::max(0.0, std::max(pA,pB));
        if (p<=0) return false;
        RNG q = rng.fork(880000u + (uint64_t)r.stateA*131 + (uint64_t)r.stateB);
        if (!q.chance(p)) return false;
        r.active=false; r.severedYear=eng.year;
        emit(eng,"crisis","["+A.name+"] and ["+B.name+"] sever trade — an embargo falls over the "+
             std::string(goodNameExt(r.good>0?r.good:ea.mainGood))+" road.");
        crises.push_back({eng.year,"embargo",A.id,0.4,"embargo "+A.name+"/"+B.name});
        // чёрный рынок, если по перекрытому товару есть спрос
        int g = r.good>0? r.good : ea.mainGood;
        if (g>0 && eb.consume[g] > eb.produce[g]+eb.stock[g]*0.2 && q.chance(0.6)){
            SmuggleRoute sm; sm.a=A.id; sm.b=B.id; sm.good=g; sm.since=eng.year;
            sm.volume=(r.volume*0.4)*(0.5+q.real());
            smuggle.push_back(sm);
            emit(eng,"economy","Smugglers open a black-market route in "+std::string(goodNameExt(g))+
                 " around the ["+A.name+"]–["+B.name+"] embargo.");
        }
        return true;
    }

    // =====================================================================
    //  5. ПОТРЕБЛЕНИЕ → ГОЛОД (дефицит еды как ЭНДОГЕННЫЙ кризис)
    // =====================================================================
    void consumeAndFamine(Eng& eng){
        for (auto& s : eng.states){
            if (s.ended>=0) continue;
            StateEcon& e = se[s.id];
            // потребляем со склада всё, кроме еды (она отдельно для голода)
            for (int g=1; g<G_COUNT; ++g){
                if (isFoodGood(g)) continue;
                e.stock[g] = std::max(0.0, e.stock[g] - e.consume[g]);
            }
            // ЕДА: суммарный баланс
            double foodNeed = s.population*tune.foodPerCap;
            double foodHave = e.stock[G_GRAIN]+e.stock[G_LIVESTOCK]+e.stock[G_FISH];
            e.foodBalance = foodHave - foodNeed;
            // вычитаем съеденное по приоритету зерно→скот→рыба
            double need = foodNeed;
            for (int g : {G_GRAIN,G_LIVESTOCK,G_FISH}){
                double take = std::min(e.stock[g], need);
                e.stock[g]-=take; need-=take; if(need<=0)break;
            }
            // ГОЛОД, если еды не хватило
            if (need > 0){
                double sev = std::min(1.0, need/std::max(1.0,foodNeed));
                e.lastFamine = eng.year; e.famines++;
                // запоминаем и «кричим» при заметном голоде
                if (sev > 0.12){
                    bool great = sev>0.45;
                    emit(eng,"crisis", (great? "A GREAT FAMINE grips [" : "Famine strikes [")
                        + s.name + "] — "
                        + (great? "fields lie barren and the people starve.":"granaries run short."));
                    crises.push_back({eng.year,"famine",s.id,sev,"famine "+s.name});
                }
                e.bustUntil = std::max(e.bustUntil, eng.year + (int)(sev*8));
                e.foodBalance = -need;
            }
            // буфер склада + порча скоропортящегося сверх буфера
            for (int g=1; g<G_COUNT; ++g){
                double cap = std::max(e.consume[g]*tune.granaryYears,
                                      e.produce[g]*tune.exportBuffer) + 1.0; // [EXT] экспортный запас
                if (e.stock[g] > cap){
                    double over = e.stock[g]-cap;
                    e.stock[g] = cap + over*(goodPropsExt(g).renewable? (1.0-tune.perishDecay):0.85);
                }
            }
            // бум: явный избыток еды и торговый плюс
            if (e.foodBalance > foodNeed*0.4 && e.netTradeValue>0)
                e.boomUntil = std::max(e.boomUntil, eng.year+yrSpan(s.id,5,12));
        }
    }
    int yrSpan(int id,int lo,int hi){ RNG q=rng.fork(99000u+(uint64_t)id); return q.range(lo,hi); }

    // =====================================================================
    //  6. КУПЦЫ — псевдо-агенты. Спавн у богатых торговых держав, рейсы по
    //     разнице цен, риск засады, возвышение в «торговые князья».
    // =====================================================================
    void merchantsStep(Eng& eng){
        // спавн
        if ((int)countActive() < tune.merchantCap){
            for (auto& s : eng.states){
                if (s.ended>=0) continue;
                if (s.ethos.mercantile < 52) continue;
                if (s.wealth < 45) continue;
                RNG q=rng.fork(660000u+(uint64_t)s.id*131+(uint64_t)eng.year);
                if (!q.chance(tune.merchantSpawn)) continue;
                Merchant m; m.id=(int)merchants.size(); m.home=s.id; m.bornYear=eng.year;
                m.risk=q.range(20,90); m.good=se[s.id].mainGood;
                merchants.push_back(m);
            }
        }
        // ход каждого активного купца
        for (auto& m : merchants){
            if (!m.active) continue;
            if (m.home>=(int)eng.states.size() || eng.states[m.home].ended>=0){ m.active=false; continue; }
            State& home = eng.states[m.home];
            StateEcon& eh = se[home.id];
            // выбрать прибыльное направление среди торговых партнёров дома
            int best=-1; double bestGap=0; int bestGood=m.good;
            int homeBiome = caravans.repBiomeOf(eng, home.id);   // [EXT] биом дома
            for (int pid : home.tradePartners){
                if (pid<0||pid>=(int)eng.states.size()||eng.states[pid].ended>=0) continue;
                // [CARAVAN] вне сезона купец не идёт в это направление (ждёт каравана)
                if (!caravans.seasonOpenPair(eng, home.id, pid,
                        tune.caravanColdPeriod, tune.caravanAridPeriod,
                        tune.caravanLongDist, tune.caravanFarPeriod)) continue;
                StateEcon& ep=se[pid];
                auto consider=[&](int g){
                    if (g<=0||g>=G_COUNT) return;
                    double gap = ep.price[g]-eh.price[g];
                    if (gap>bestGap){ bestGap=gap; best=pid; bestGood=g; }
                };
                consider((int)eh.mainGood); consider(G_GRAIN); consider(G_SPICE); consider(G_IRON);
                for (int bg : biomeGoods(homeBiome)) consider(bg);  // [EXT] разнообразный груз
            }
            if (best<0){ // нет выгоды — простаивает, изредка уходит из дела
                if (rng.fork(551000u+(uint64_t)m.id).chance(0.05)) retire(eng,m);
                continue;
            }
            m.dest=best; m.good=bestGood;
            // риск пути: засада (выше у труса с большим грузом)
            RNG q=rng.fork(552000u+(uint64_t)m.id*131+(uint64_t)eng.year);
            double risk = tune.ambushBase*(1.0 + (100-m.risk)/120.0);
            double load = std::min(eh.stock[bestGood], 4.0+m.risk*0.1);
            if (q.chance(risk) && load>0){
                emit(eng,"economy","A "+std::string(m.smuggler?"smuggler":"caravan")+
                     " of ["+home.name+"] is lost to bandits on the road to ["+
                     eng.states[best].name+"].");
                m.fortune=std::max(0.0,m.fortune-load*eh.price[bestGood]*0.5);
                if (q.chance(0.25)){ m.active=false; m.fortune=0; } // купец сгинул
                continue;
            }
            // успешный рейс: прибыль = разница цен × груз
            double profit = load*bestGap*0.5;
            m.fortune += profit; m.trips++;
            home.treasury += profit*0.15*tune.feedback;
            // возвышение в «торговые князья» — редкое событие, входит в историю:
            // нужна состоявшаяся карьера (рейсы) + крупное состояние + кулдаун региона
            StateEcon& ehome = se[home.id];
            if (!m.prince && m.fortune > tune.merchantPrince && m.trips >= 10
                && eng.year - ehome.lastPrinceYear >= 50){
                m.prince=true; ehome.lastPrinceYear=eng.year;
                emit(eng,"economy","A merchant prince rises in ["+home.name+
                     "], grown fabulously rich on the "+std::string(goodNameExt(m.good))+" trade.");
                crises.push_back({eng.year,"merchant-prince",home.id,0,"prince of "+home.name});
                tagPrince(eng, home, m);
            }
            // старость/уход
            if (eng.year-m.bornYear > 25 && rng.fork(553000u+(uint64_t)m.id).chance(0.12))
                retire(eng,m);
        }
    }
    size_t countActive(){ size_t n=0; for(auto&m:merchants) if(m.active)n++; return n; }
    void retire(Eng& eng, Merchant& m){
        m.active=false;
        if (m.prince && m.home<(int)eng.states.size())
            emit(eng,"economy","The great merchant house of ["+eng.states[m.home].name+
                 "] passes into legend.");
    }
    // Хук возвышения: если у движка есть spawnMerchantPrince(state,good,fortune) —
    // закрепим князя как историческую фигуру. Иначе (нет метода) — пустышка.
    // Детекция через int/long-ранжирование (без varargs: State/Merchant не-POD).
    template<class E>
    auto tagPrinceImpl(E& eng, State& s, Merchant& m, int)
        -> decltype(eng.spawnMerchantPrince(s, m.good, m.fortune), void()) {
        eng.spawnMerchantPrince(s, m.good, m.fortune);
    }
    template<class E>
    void tagPrinceImpl(E&, State&, Merchant&, long) {}
    void tagPrince(Eng& eng, State& s, Merchant& m){ tagPrinceImpl(eng, s, m, 0); }

    // =====================================================================
    //  7. МАКРО: инфляция (наплыв денег) + каскадный КОЛЛАПС мира
    // =====================================================================
    void macro(Eng& eng){
        // 7a. инфляция: реагирует на ИЗМЕНЕНИЕ притока монеты на душу.
        //     Внезапный наплыв (новая жила, военная добыча, ввоз) → скачок цен;
        //     стабильная добыча → delta≈0 → инфляция оседает обратно к 1.0.
        for (auto& s : eng.states){
            if (s.ended>=0) continue;
            StateEcon& e=se[s.id];
            double perCap = e.mintedYear/std::max(1.0,s.population);
            double delta  = perCap - e.lastPerCapMint;
            e.lastPerCapMint = perCap;
            e.inflation += tune.infFromMoney*delta - tune.infRevert*(e.inflation-1.0);
            if (e.inflation<0.6) e.inflation=0.6;
            if (e.inflation>3.0) e.inflation=3.0;
            // «революция цен» при сильном скачке (только на росте, не каждый год)
            if (e.inflation>tune.infShockAt && delta>0.05 && e.lastFamine!=eng.year){
                RNG q=rng.fork(990000u+(uint64_t)s.id*131+(uint64_t)eng.year);
                if (q.chance(0.06)){
                    emit(eng,"crisis","A price revolution sweeps ["+s.name+
                         "] — coin floods in and the worth of money collapses.");
                    crises.push_back({eng.year,"inflation",s.id,
                         std::min(1.0,(e.inflation-1.0)),"inflation "+s.name});
                    e.bustUntil=std::max(e.bustUntil,eng.year+yrSpan(s.id,4,10));
                }
            }
        }
        // 7b. каскадный коллапс: много держав одновременно в «спаде»
        int alive=0, bust=0;
        for (auto& s : eng.states){ if(s.ended>=0)continue; alive++;
            if (se[s.id].bustUntil>=eng.year) bust++; }
        if (alive>=6 && bust >= (int)(alive*tune.collapseShare)
            && worldCollapseUntil<eng.year && eng.year>collapseCooldownUntil){
            int window = yrSpan(eng.year,15,40);
            worldCollapseUntil = eng.year + window;
            collapseCooldownUntil = worldCollapseUntil + 70; // не чаще, чем раз в ~век
            worldCollapses++;
            emit(eng,"crisis","ECONOMIC COLLAPSE: trade falters across the world, "
                 "famine and ruin spreading from realm to realm.");
            crises.push_back({eng.year,"collapse",-1,
                 (double)bust/std::max(1,alive),"world economic collapse"});
        }
    }

    // =====================================================================
    //  8. МЯГКАЯ ОБРАТНАЯ СВЯЗЬ В ДВИЖОК (бережно, в существующих диапазонах)
    // =====================================================================
    void applyEffects(Eng& eng){
        bool collapse = worldCollapseUntil>=eng.year;
        for (auto& s : eng.states){
            if (s.ended>=0) continue;
            StateEcon& e=se[s.id]; double fb=tune.feedback;
            // голод: удар по населению и благополучию
            if (e.lastFamine==eng.year && e.foodBalance<0){
                double sev=std::min(1.0, -e.foodBalance/std::max(1.0,s.population*tune.foodPerCap));
                s.population *= (1.0 - tune.faminePopHit*sev*fb);
                if (s.population<1) s.population=1;
                s.prosperity -= tune.famineProsHit*sev*fb;
            }
            // инфляция: падение реальных доходов
            if (e.inflation>1.3) s.prosperity -= (e.inflation-1.3)*18.0*fb;
            // торговый плюс: богатство и казна
            if (e.netTradeValue>0){
                s.wealth = std::min(200.0, s.wealth + e.netTradeValue*tune.tradeWealth*fb);
                s.treasury += e.netTradeValue*0.05*fb;
            }
            // бум/спад
            if (e.boomUntil>=eng.year) s.prosperity += 1.5*fb;
            if (e.bustUntil>=eng.year) s.prosperity -= 1.5*fb;
            if (collapse)              s.prosperity -= 2.0*fb;
            // зажимаем в законные границы
            if (s.prosperity<0)   s.prosperity=0;
            if (s.prosperity>100) s.prosperity=100;
        }
    }

    // =====================================================================
    //  ОТЧЁТ — экономический срез мира (для chronicle/Godot).
    // =====================================================================
    struct EconStats {
        int statesTracked=0, activeMerchants=0, princes=0, smuggleRoutes=0;
        int famines=0, inflations=0, embargoes=0, depletions=0, collapses=0;
        double avgInflation=0, totalTradeValue=0;
        int richestState=-1; double richestFortune=0;
    };
    EconStats stats(Eng& eng){
        EconStats st; double inf=0;
        for (auto& s : eng.states){ if(s.ended>=0)continue; st.statesTracked++;
            inf+=se[s.id].inflation; st.totalTradeValue+=se[s.id].netTradeValue; }
        if (st.statesTracked) st.avgInflation=inf/st.statesTracked;
        for (auto& m : merchants){ if(m.active)st.activeMerchants++; if(m.prince)st.princes++; }
        for (auto& sm : smuggle) if(sm.active) st.smuggleRoutes++;
        for (auto& c : crises){
            if (c.kind=="famine") st.famines++;
            else if (c.kind=="inflation") st.inflations++;
            else if (c.kind=="embargo") st.embargoes++;
            else if (c.kind=="depletion") st.depletions++;
            else if (c.kind=="collapse") st.collapses++;
        }
        return st;
    }
};

} // namespace hist
