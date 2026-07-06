// worldmap.hpp — загрузчик формата .world v1 для движка истории.
// C++17, без внешних зависимостей. Парсит бинарный файл, отдаёт плотные
// per-hex слои и features. Встраивается рядом с world.hpp/generators.hpp.
//
// Совместимо со спецификацией WORLD_FORMAT.md и экспортёром world_export.js.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <fstream>
#include <stdexcept>
#include <cmath>

namespace hist {

// hex-флаги (layer 4)
enum HexFlag : uint8_t { HF_OCEAN = 1, HF_LAKE = 2, HF_RIVER = 4, HF_COAST = 8 };

struct MapFeature {
    int id;
    std::string type;   // continent/sea/range/river/...
    std::string name;
    int cx, cy;
    int area;
};

struct MapPeak     { int i; std::string name; int m; };
struct MapVolcano  { int i; std::string name; std::string status; int m; };

// fauna-флаги (layer 12), запекаются экспортёром — движку ГСЧ не нужен
enum FaunaFlag : uint8_t {
    FF_DENSITY = 3,   // маска bit0-1: 0 скудная..3 обильная
    FF_BIGGAME = 4,   // bit2: крупная дичь присутствует
    FF_RARE    = 8,   // bit3: редкое/магическое существо
    FF_MARINE  = 16,  // bit4: морской промысел (киты/моржи/тюлени)
    FF_OCEAN   = 32   // bit5: океан/озеро
};

// профиль фауны биома (из JSON-каталога "resources")
struct BiomeFauna {
    std::string common, livestock, wild, magical;
    std::vector<int> products;   // id в WorldMap::resourceProducts
};

// реконструированный итог по гексу (без ГСЧ)
struct HexFauna {
    int densityBucket = 0;          // 0..3
    bool bigGame = false, rareMagical = false, marineHarvest = false, oceanHex = false;
    const BiomeFauna* profile = nullptr;   // species-строки биома (может быть nullptr)
    std::vector<int> products;             // продукты этого гекса
};

// событие (subsystem #3): каталог из JSON "events"
struct EventDef {
    int id = 0;
    std::string name;
    int polarity = 0;       // -1 негативное, +1 позитивное
    double base = 0.0;      // базовый шанс
};

// долгосрочное климат-событие (вшито в сид)
struct ClimateEvent {
    int id = 0;
    std::string type, name;
    int start = 0, dur = 0;
    double dT = 0, dP = 0, dMag = 0;
    std::string profile;   // "trap" | "spike"
};

// логово существа (карта сеет, история оживляет); хуки для связи модулей
struct Lair {
    int id = 0;
    std::string hookId;            // стабильный id для перекрёстных ссылок
    std::string kind, kindName, name;
    int i = -1;                    // гекс
    int biome = -1;
    double alignment = 0.0;
    int tier = 1;
    std::string role;              // ancient / remnant / dormant
    std::string catastropheClass;  // класс прошлого события для истории
    int suggestedAgeYears = 0;     // подсказка «N лет назад»
    int remnantOf = -1;            // ЗАПОЛНЯЕТ история (id события); -1 = ещё нет
    std::string boundFaction;      // ЗАПОЛНЯЕТ история
};

// племя (subsystem #2): отдельная локальная зона, НЕ покрытие всей карты
struct Tribe {
    int id = 0;
    std::string name;
    int anchor = -1;            // якорный гекс
    int biome = -1;            // биом якоря
    bool marine = false;       // владеет морским промыслом (киты/моржи)
    bool mammoth = false;      // владеет добычей мамонтов
    std::vector<int> supplies; // product id, которые племя может поставлять
    std::vector<int> cells;    // idx гексов зоны влияния
};

class WorldMap {
public:
    int W = 0, H = 0;
    bool wrap = false;
    uint64_t masterSeed = 0;
    float seaLevelElev = 0.5f, minAlt = -8000.f, maxAlt = 6000.f;

    // плотные слои (по idx = r*W + c)
    std::vector<float>   elev, tempC, moist, fertility, stress, accum;
    std::vector<uint8_t> biome, flags, distVolcano;
    std::vector<int16_t> plateId;
    std::vector<int32_t> flowto;

    // ресурсы и животные (subsystem #1, опциональны)
    std::vector<uint8_t> resRichness;   // layer 11 (0..255)
    std::vector<uint8_t> faunaFlags;    // layer 12 (бит-упаковка, см. FaunaFlag)

    // события (subsystem #3, опциональны)
    std::vector<uint16_t> eventMask;    // layer 13: маска возможных событий (биты = id)
    std::vector<uint8_t>  eventChance;  // layer 14: агрегатный шанс 0..255

    // выравнивание / гидрология (опциональны)
    std::vector<float>   alignment;     // layer 15: магия −1..+1
    std::vector<uint8_t> aquifer;       // layer 16: 0 нет,1 лёгкий,2 тяжёлый
    std::vector<uint8_t> savagery;      // layer 17: дикость 0..255

    // опциональные регионы (если экспортированы)
    std::vector<int32_t> landReg, waterReg, rangeReg, riverReg;

    // доп. поля генератора для инспектора гекса (паритет с HTML; опциональны)
    std::vector<float>   tempMin, tempMax;   // сезонные крайности, °C
    std::vector<uint8_t> coastType;          // 0 нет·1 утёс·2 пляж·3 дельта·4 фьорд
    std::vector<float>   settle;             // пригодность для поселений 0..1
    std::vector<uint8_t> riverOrder;         // порядок реки (Strahler) 1..7
    std::vector<float>   curAnom;            // океан. течение: аномалия T (тёпл/холод)

    // разреженные
    std::vector<MapFeature> features;
    std::vector<MapPeak>    peaks;
    std::vector<MapVolcano> volcanoes;
    std::vector<std::string> biomeNames;

    // каталог ресурсов (JSON "resources")
    std::vector<std::string> resourceProducts;          // id = индекс
    std::unordered_map<int, BiomeFauna> biomeFauna;     // ключ = biome id

    // племена (JSON "tribes", subsystem #2) — разрежены, локальные зоны
    std::vector<Tribe> tribes;
    std::vector<int>   tribeIndexByHex;   // hex -> позиция в tribes (-1 если ничей)

    // каталог событий (JSON "events", subsystem #3)
    std::vector<EventDef> eventCatalog;   // индекс != id; ищи по id при необходимости

    // названия по магии (JSON "naming")
    std::vector<float>       alignThresholds;   // 6 порогов по |alignment|
    std::vector<std::string> goodForms, evilForms; // 24 формы каждая (6 ур.×4 рода)
    std::vector<int>         biomeGender;        // род на biome id (0 м,1 ж,2 с,3 мн)

    // гидрология (JSON "hydrology")
    std::vector<uint8_t> waterfallAt, salineLakeAt;  // флаги по hex (0/1)
    long rcBrook = 4, rcStream = 20, rcRiver = 120;   // пороги классов рек по accum

    // логова (JSON "lairs")
    std::vector<Lair> lairs;
    std::unordered_map<int,int> lairByHex;   // hex -> индекс в lairs

    // долгосрочный климат (JSON "climate")
    std::vector<ClimateEvent> climateEvents;
    int   worldSpan = 10000;
    int   currentYear = 0;
    double latSensitivity = 0.6;

    // окружение (JSON "surroundings")
    std::vector<float>       savageryThresholds;   // 2 порога → 3 уровня
    double                   spiritNeutral = 0.12;
    std::vector<std::string> surrNames;            // 9 шт, row-major [дикость*3+дух]

    int idx(int c, int r) const { return r * W + c; }
    int N() const { return W * H; }

    bool isOcean(int i) const { return flags[i] & HF_OCEAN; }
    bool isLake (int i) const { return flags[i] & HF_LAKE; }
    bool isRiver(int i) const { return flags[i] & HF_RIVER; }
    bool isCoast(int i) const { return flags[i] & HF_COAST; }
    bool isLand (int i) const { return !(flags[i] & HF_OCEAN); }

    // высота в метрах (тот же мапинг, что elevToM в worldgen)
    double meters(int i) const {
        double e = elev[i];
        return e >= seaLevelElev
            ? (e - seaLevelElev) / (1.0 - seaLevelElev) * maxAlt
            : -(seaLevelElev - e) / seaLevelElev * (-minAlt);
    }
    double elevToM(double e) const {
        return e >= seaLevelElev
            ? (e - seaLevelElev) / (1.0 - seaLevelElev) * maxAlt
            : -(seaLevelElev - e) / seaLevelElev * (-minAlt);
    }

    // соседи по odd-r offset (та же таблица ODDR, что в worldgen)
    std::vector<int> neigh(int c, int r) const {
        static const int ODD[2][6][2] = {
            {{+1,0},{0,-1},{-1,-1},{-1,0},{-1,+1},{0,+1}},
            {{+1,0},{+1,-1},{0,-1},{-1,0},{0,+1},{+1,+1}}
        };
        const auto& t = ODD[r & 1];
        std::vector<int> out;
        for (int k = 0; k < 6; ++k) {
            int nc = c + t[k][0], nr = r + t[k][1];
            if (nr < 0 || nr >= H) continue;
            if (nc < 0 || nc >= W) { if (wrap) nc = (nc % W + W) % W; else continue; }
            out.push_back(idx(nc, nr));
        }
        return out;
    }
    std::vector<int> neigh(int i) const { return neigh(i % W, i / W); }

    // Безаллокационный вариант соседей: пишет до 6 индексов в out[], возвращает
    // количество. Та же таблица ODDR, что у neigh(). Используется в горячих
    // проходах (кэш границ, экспансия, война) — без heap-аллокации vector на хекс.
    int neighInto(int i, int out[6]) const {
        int c = i % W, r = i / W;
        static const int ODD[2][6][2] = {
            {{+1,0},{0,-1},{-1,-1},{-1,0},{-1,+1},{0,+1}},
            {{+1,0},{+1,-1},{0,-1},{-1,0},{0,+1},{+1,+1}}
        };
        const auto& t = ODD[r & 1];
        int n = 0;
        for (int k = 0; k < 6; ++k) {
            int nc = c + t[k][0], nr = r + t[k][1];
            if (nr < 0 || nr >= H) continue;
            if (nc < 0 || nc >= W) { if (wrap) nc = (nc % W + W) % W; else continue; }
            out[n++] = idx(nc, nr);
        }
        return n;
    }

    // агрегатный шанс события на гексе (layer 14), 0..1
    double eventChanceAt(int i) const {
        return eventChance.empty() ? 0.0 : eventChance[i] / 255.0;
    }
    // список возможных событий гекса (из маски layer 13 + каталог)
    std::vector<const EventDef*> eventsPossible(int i) const {
        std::vector<const EventDef*> out;
        if (eventMask.empty()) return out;
        uint16_t mk = eventMask[i];
        for (const auto& e : eventCatalog)
            if (e.id >= 0 && e.id < 16 && (mk & (1u << e.id))) out.push_back(&e);
        return out;
    }

    // ресурсоёмкость гекса (layer 11); 0 если слой не экспортирован
    int richness(int i) const { return resRichness.empty() ? 0 : resRichness[i]; }

    // магия/выравнивание гекса (layer 15), −1..+1
    double alignmentAt(int i) const { return alignment.empty() ? 0.0 : alignment[i]; }

    // имя биома с приставкой по магии («Освящённая Саванна», «Адский лес» …)
    std::string alignedBiomeName(int i) const {
        std::string base = (biome[i] < (int)biomeNames.size()) ? biomeNames[biome[i]] : "";
        if (alignment.empty() || alignThresholds.size() < 6 || base.empty()) return base;
        double a = alignment[i], aa = a < 0 ? -a : a;
        if (aa < alignThresholds[0]) return base;
        int lvl = 0; for (double t : alignThresholds) if (aa >= t) ++lvl;   // 1..6
        const auto& forms = (a > 0) ? goodForms : evilForms;
        int g = (biome[i] < (int)biomeGender.size()) ? biomeGender[biome[i]] : 0;
        int idx = (lvl - 1) * 4 + g;
        if (idx < 0 || idx >= (int)forms.size()) return base;
        return forms[idx] + " " + base;
    }

    // дикость гекса (layer 17), 0..1
    double savageryAt(int i) const { return savagery.empty() ? 0.0 : savagery[i] / 255.0; }
    // «окружение» = дух × дикость; имя из каталога surrNames (или "")
    std::string surroundingsName(int i) const {
        if (surrNames.size() < 9 || savageryThresholds.size() < 2) return "";
        if ((flags[i] & 1) || (flags[i] & 2)) return "";   // океан/озеро
        double s = savageryAt(i);
        int sl = s >= savageryThresholds[1] ? 2 : s >= savageryThresholds[0] ? 1 : 0;
        double m = alignmentAt(i);
        int sp = (m < 0 ? -m : m) < spiritNeutral ? 1 : (m > 0 ? 2 : 0);
        return surrNames[sl * 3 + sp];
    }

    // гидрология
    int aquiferAt(int i) const { return aquifer.empty() ? 0 : aquifer[i]; }
    bool isWaterfall(int i) const { return !waterfallAt.empty() && waterfallAt[i]; }
    bool isSalineLake(int i) const { return !salineLakeAt.empty() && salineLakeAt[i]; }
    int riverClass(int i) const {   // 0 нет,1 ручей,2 река,3 большая
        if (!isRiver(i) || accum.empty()) return 0;
        double a = accum[i];
        return a >= rcRiver ? 3 : a >= rcStream ? 2 : 1;
    }

    // логово на гексе (или nullptr)
    const Lair* lairAt(int i) const {
        auto it = lairByHex.find(i);
        return it == lairByHex.end() ? nullptr : &lairs[it->second];
    }

    // ---- климат ----
    struct ClimShift { double dT = 0, dP = 0, dMag = 0; };
    static double climWeight(const ClimateEvent& e, int year) {
        if (year < e.start) return 0;
        if (e.profile == "spike") {
            if (year - e.start > e.dur * 1.6) return 0;
            return std::exp(-(double)(year - e.start) / (e.dur * 0.40));
        }
        int t = year - e.start; if (t > e.dur) return 0;
        double ramp = e.dur * 0.25;
        if (t < ramp) return t / ramp;
        if (t > e.dur - ramp) return (e.dur - t) / ramp;
        return 1.0;
    }
    ClimShift climateAt(int year) const {
        ClimShift s;
        for (const auto& e : climateEvents) {
            double w = climWeight(e, year);
            if (w > 0) { s.dT += e.dT * w; s.dP += e.dP * w; s.dMag += e.dMag * w; }
        }
        return s;
    }
    // классификаторы генератора (порт; чистые функции)
    int oceanBiomeAt(double e, double t) const {
        double d = -elevToM(e);
        if (t < -1.7) return 0;
        if (d < 70) { if (t >= 21 && t < 33) return 1; if (t <= 12) return 2; return 3; }
        if (d < 200) return 4;
        if (d < 1000) return 5;
        if (d < 3000) return 6;
        if (d < 6000) return 7;
        return 8;
    }
    int landBiomeAt(double t, double m, double el, double lat) const {
        double meters = std::max(0.0, elevToM(el));
        double P = std::pow(m, 1.15) * 3000 + 40;
        double alat = lat < 0 ? -lat : lat;
        if (t >= 19) { double sez = std::exp(-std::pow((alat - 0.27) / 0.16, 2)); P *= 1 - 0.38 * sez; }
        P = std::max(0.0, P - std::max(0.0, t - 27) * 34);
        if (t > 44) return 34;
        double snow = 4900 - alat * 3600;
        if (meters > snow && t < 3) return 11;
        if (meters > snow - 650 && t < 6) return 16;
        if (meters > 2900 && t > 0 && t < 8) return 15;
        if (meters > 1500 && meters < 2900 && t >= 12 && t < 22 && P > 1700) return 37;
        if (t < -13) return P > 230 ? 11 : P < 100 ? 12 : 13;
        if (t < -7)  return P < 110 ? 12 : 13;
        if (t < 0)   return P < 110 ? 18 : (t > -2.5 && P > 340 ? 35 : 14);
        if (t < 7)   return P < 110 ? 18 : P < 380 ? 19 : (t < 1.5 ? 35 : 17);
        if (t < 15)  return P < 115 ? 18 : P < 380 ? 19 : P < 560 ? 36 : P < 1100 ? 20 : 21;
        if (t < 22)  return P < 150 ? 23 : P < 420 ? 22 : P < 1050 ? 20 : 21;
        if (P < 150) return 23;
        if (P < 700) return 24;
        if (P < 1000) return 25;
        if (P < 1500) return 26;
        if (P < 2300) return 27;
        return 28;
    }
    // биом гекса на заданный год эпохи (переразбор по сдвинутому климату)
    int biomeAtYear(int i, int year) const {
        if (year <= 0 || climateEvents.empty()) return biome[i];
        ClimShift s = climateAt(year);
        int r = i / W;
        double lat = (double)r / (H - 1) * 2 - 1, alat = lat < 0 ? -lat : lat;
        double t = tempC[i] + s.dT * (0.7 + 0.6 * alat);
        double m = std::max(0.0, std::min(1.0, (double)moist[i] + s.dP));
        if (flags[i] & 1) return oceanBiomeAt(elev[i], t);  // ocean
        if (flags[i] & 2) return biome[i];                   // lake
        return landBiomeAt(t, m, elev[i], lat);
    }

    // племя-владелец гекса: указатель на Tribe или nullptr (ничейный гекс)
    const Tribe* tribeOf(int i) const {
        if (tribeIndexByHex.empty()) return nullptr;
        int t = tribeIndexByHex[i];
        return (t >= 0 && t < (int)tribes.size()) ? &tribes[t] : nullptr;
    }

    // полный итог фауны/ресурсов гекса — реконструкция без ГСЧ из faunaFlags+каталог
    HexFauna faunaAt(int i) const {
        HexFauna h;
        uint8_t f = faunaFlags.empty() ? 0 : faunaFlags[i];
        h.densityBucket = f & FF_DENSITY;
        h.bigGame       = f & FF_BIGGAME;
        h.rareMagical   = f & FF_RARE;
        h.marineHarvest = f & FF_MARINE;
        h.oceanHex      = f & FF_OCEAN;
        if (!biome.empty()) {
            auto it = biomeFauna.find(biome[i]);
            if (it != biomeFauna.end()) { h.profile = &it->second; h.products = it->second.products; }
        }
        return h;
    }

    static WorldMap load(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) throw std::runtime_error("WorldMap: cannot open " + path);
        std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)),
                                  std::istreambuf_iterator<char>());
        return parse(buf);
    }

    static WorldMap parse(const std::vector<uint8_t>& b) {
        WorldMap m;
        if (b.size() < 64) throw std::runtime_error("WorldMap: file too small");
        auto u16 = [&](size_t o){ uint16_t v; std::memcpy(&v,&b[o],2); return v; };
        auto u32 = [&](size_t o){ uint32_t v; std::memcpy(&v,&b[o],4); return v; };
        auto u64 = [&](size_t o){ uint64_t v; std::memcpy(&v,&b[o],8); return v; };
        auto f32 = [&](size_t o){ float v; std::memcpy(&v,&b[o],4); return v; };

        if (std::memcmp(&b[0], "WRLD", 4) != 0)
            throw std::runtime_error("WorldMap: bad magic");
        uint16_t ver = u16(4);
        if (ver != 1) throw std::runtime_error("WorldMap: unsupported version");
        uint16_t fl = u16(6);
        m.wrap = fl & 1;
        m.W = (int)u32(8); m.H = (int)u32(12);
        m.masterSeed = u64(16);
        uint32_t layerCount = u32(24);
        m.seaLevelElev = f32(28); m.minAlt = f32(32); m.maxAlt = f32(36);
        uint32_t jsonOffset = u32(40), jsonLength = u32(44);

        const int N = m.W * m.H;
        size_t off = 64;
        for (uint32_t L = 0; L < layerCount; ++L) {
            if (off + 8 > b.size()) throw std::runtime_error("WorldMap: truncated layer header");
            uint8_t id = b[off], dt = b[off+1];
            uint32_t byteLen = u32(off+4);
            off += 8;
            if (off + byteLen > b.size()) throw std::runtime_error("WorldMap: truncated layer data");
            const uint8_t* p = &b[off];
            m.assignLayer(id, dt, p, N);
            off += byteLen;
        }
        if (jsonLength && jsonOffset + jsonLength <= b.size()) {
            std::string json((const char*)&b[jsonOffset], jsonLength);
            m.parseJsonTail(json);
        }
        return m;
    }

private:
    template <class T>
    static std::vector<T> readArr(const uint8_t* p, int N) {
        std::vector<T> v(N);
        std::memcpy(v.data(), p, (size_t)N * sizeof(T));
        return v;
    }

    void assignLayer(uint8_t id, uint8_t dt, const uint8_t* p, int N) {
        switch (id) {
            case 0:  elev        = readArr<float>(p, N); break;
            case 1:  tempC       = readArr<float>(p, N); break;
            case 2:  moist       = readArr<float>(p, N); break;
            case 3:  biome       = readArr<uint8_t>(p, N); break;
            case 4:  flags       = readArr<uint8_t>(p, N); break;
            case 5:  fertility   = readArr<float>(p, N); break;
            case 6:  plateId     = readArr<int16_t>(p, N); break;
            case 7:  stress      = readArr<float>(p, N); break;
            case 8:  distVolcano = readArr<uint8_t>(p, N); break;
            case 9:  flowto      = readArr<int32_t>(p, N); break;
            case 10: accum       = readArr<float>(p, N); break;
            case 11: resRichness = readArr<uint8_t>(p, N); break;
            case 12: faunaFlags  = readArr<uint8_t>(p, N); break;
            case 13: eventMask   = readArr<uint16_t>(p, N); break;
            case 14: eventChance = readArr<uint8_t>(p, N); break;
            case 15: alignment   = readArr<float>(p, N); break;
            case 16: aquifer     = readArr<uint8_t>(p, N); break;
            case 17: savagery    = readArr<uint8_t>(p, N); break;
            case 20: landReg     = readArr<int32_t>(p, N); break;
            case 21: waterReg    = readArr<int32_t>(p, N); break;
            case 22: rangeReg    = readArr<int32_t>(p, N); break;
            case 23: riverReg    = readArr<int32_t>(p, N); break;
            default: (void)dt; break; // неизвестный слой — пропускаем
        }
    }

    // Минимальный JSON-парсер для хвоста. Достаточен для нашего фиксированного
    // формата (features/peaks/volcanoes/biomeNames). Не общего назначения.
    void parseJsonTail(const std::string& s) {
        biomeNames = extractStringArray(s, "\"biomeNames\"");
        parseFeatureArray(s);
        parsePeaks(s);
        parseVolcanoes(s);
        parseResources(s);
        parseTribes(s);
        parseEvents(s);
        parseNaming(s);
        parseHydrology(s);
        parseLairs(s);
        parseClimate(s);
        parseSurroundings(s);
    }

    static std::string slice(const std::string& s, size_t open, char oc, char cc) {
        int depth = 0; size_t i = open;
        for (; i < s.size(); ++i) {
            if (s[i] == oc) ++depth;
            else if (s[i] == cc) { if (--depth == 0) return s.substr(open, i - open + 1); }
        }
        return {};
    }

    static std::vector<std::string> extractStringArray(const std::string& s, const std::string& key) {
        std::vector<std::string> out;
        auto k = s.find(key); if (k == std::string::npos) return out;
        auto lb = s.find('[', k); if (lb == std::string::npos) return out;
        std::string arr = slice(s, lb, '[', ']');
        size_t i = 0;
        while ((i = arr.find('"', i)) != std::string::npos) {
            size_t j = arr.find('"', i + 1);
            if (j == std::string::npos) break;
            out.push_back(arr.substr(i + 1, j - i - 1));
            i = j + 1;
        }
        return out;
    }

    static std::vector<int> extractIntArray(const std::string& s, const std::string& key) {
        std::vector<int> out;
        auto k = s.find(key); if (k == std::string::npos) return out;
        auto lb = s.find('[', k); if (lb == std::string::npos) return out;
        std::string arr = slice(s, lb, '[', ']');
        size_t i = 1;
        while (i < arr.size()) {
            while (i < arr.size() && (arr[i] == ' ' || arr[i] == ',')) ++i;
            if (i >= arr.size() || arr[i] == ']') break;
            char* end = nullptr;
            long v = std::strtol(arr.c_str() + i, &end, 10);
            if (end == arr.c_str() + i) break;
            out.push_back((int)v);
            i = (size_t)(end - arr.c_str());
        }
        return out;
    }

    static std::vector<float> extractFloatArray(const std::string& s, const std::string& key) {
        std::vector<float> out;
        auto k = s.find(key); if (k == std::string::npos) return out;
        auto lb = s.find('[', k); if (lb == std::string::npos) return out;
        std::string arr = slice(s, lb, '[', ']');
        size_t i = 1;
        while (i < arr.size()) {
            while (i < arr.size() && (arr[i] == ' ' || arr[i] == ',')) ++i;
            if (i >= arr.size() || arr[i] == ']') break;
            char* end = nullptr;
            double v = std::strtod(arr.c_str() + i, &end);
            if (end == arr.c_str() + i) break;
            out.push_back((float)v);
            i = (size_t)(end - arr.c_str());
        }
        return out;
    }

    static std::string jstr(const std::string& obj, const std::string& key) {
        auto k = obj.find("\"" + key + "\""); if (k == std::string::npos) return {};
        auto col = obj.find(':', k); auto q1 = obj.find('"', col);
        if (q1 == std::string::npos) return {};
        auto q2 = obj.find('"', q1 + 1);
        return obj.substr(q1 + 1, q2 - q1 - 1);
    }
    static long jnum(const std::string& obj, const std::string& key, long def = 0) {
        auto k = obj.find("\"" + key + "\""); if (k == std::string::npos) return def;
        auto col = obj.find(':', k);
        size_t i = col + 1; while (i < obj.size() && (obj[i] == ' ')) ++i;
        if (i < obj.size() && (obj[i] == 'n' || obj[i] == '"')) return def;  // null / строка
        return std::strtol(obj.c_str() + i, nullptr, 10);
    }
    static double jdbl(const std::string& obj, const std::string& key, double def = 0.0) {
        auto k = obj.find("\"" + key + "\""); if (k == std::string::npos) return def;
        auto col = obj.find(':', k);
        size_t i = col + 1; while (i < obj.size() && (obj[i] == ' ')) ++i;
        if (i < obj.size() && (obj[i] == 'n' || obj[i] == '"')) return def;  // null / строка
        return std::strtod(obj.c_str() + i, nullptr);
    }

    void parseFeatureArray(const std::string& s) {
        auto k = s.find("\"features\""); if (k == std::string::npos) return;
        auto lb = s.find('[', k); std::string arr = slice(s, lb, '[', ']');
        size_t i = 0;
        while ((i = arr.find('{', i)) != std::string::npos) {
            std::string obj = slice(arr, i, '{', '}');
            MapFeature f;
            f.id = (int)jnum(obj, "id"); f.type = jstr(obj, "type");
            f.name = jstr(obj, "name"); f.cx = (int)jnum(obj, "cx");
            f.cy = (int)jnum(obj, "cy"); f.area = (int)jnum(obj, "area");
            features.push_back(f);
            i += obj.size();
        }
    }
    void parsePeaks(const std::string& s) {
        auto k = s.find("\"peaks\""); if (k == std::string::npos) return;
        auto lb = s.find('[', k); std::string arr = slice(s, lb, '[', ']');
        size_t i = 0;
        while ((i = arr.find('{', i)) != std::string::npos) {
            std::string obj = slice(arr, i, '{', '}');
            peaks.push_back({ (int)jnum(obj,"i"), jstr(obj,"name"), (int)jnum(obj,"m") });
            i += obj.size();
        }
    }
    void parseVolcanoes(const std::string& s) {
        auto k = s.find("\"volcanoes\""); if (k == std::string::npos) return;
        auto lb = s.find('[', k); std::string arr = slice(s, lb, '[', ']');
        size_t i = 0;
        while ((i = arr.find('{', i)) != std::string::npos) {
            std::string obj = slice(arr, i, '{', '}');
            volcanoes.push_back({ (int)jnum(obj,"i"), jstr(obj,"name"),
                                  jstr(obj,"status"), (int)jnum(obj,"m") });
            i += obj.size();
        }
    }

    // Каталог ресурсов: "resources":{ "products":[...], "biomes":{ "<id>":{...} } }
    void parseResources(const std::string& s) {
        auto rk = s.find("\"resources\""); if (rk == std::string::npos) return;
        auto rb = s.find('{', rk); if (rb == std::string::npos) return;
        std::string res = slice(s, rb, '{', '}');
        resourceProducts = extractStringArray(res, "\"products\"");   // первый products = верхний каталог

        auto bk = res.find("\"biomes\""); if (bk == std::string::npos) return;
        auto bb = res.find('{', bk); if (bb == std::string::npos) return;
        std::string bj = slice(res, bb, '{', '}');

        // итерируем записи "<biomeId>":{ ... }
        size_t i = 1;  // пропускаем внешнюю '{'
        while ((i = bj.find('{', i)) != std::string::npos) {
            std::string obj = slice(bj, i, '{', '}');
            // id биома — числовой ключ непосредственно перед этим '{'
            size_t colon = bj.rfind(':', i);
            int id = -1;
            if (colon != std::string::npos) {
                size_t q2 = bj.rfind('"', colon);
                if (q2 != std::string::npos) {
                    size_t q1 = bj.rfind('"', q2 - 1);
                    if (q1 != std::string::npos)
                        id = std::atoi(bj.substr(q1 + 1, q2 - q1 - 1).c_str());
                }
            }
            if (id >= 0) {
                BiomeFauna bf;
                bf.common    = jstr(obj, "common");
                bf.livestock = jstr(obj, "livestock");
                bf.wild      = jstr(obj, "wild");
                bf.magical   = jstr(obj, "magical");
                bf.products  = extractIntArray(obj, "\"products\"");
                biomeFauna[id] = bf;
            }
            i += obj.size();
        }
    }

    // Племена: "tribes":[ {id,name,anchor,biome,supplies:[...],cells:[...]} ]
    void parseTribes(const std::string& s) {
        auto k = s.find("\"tribes\""); if (k == std::string::npos) return;
        auto lb = s.find('[', k); if (lb == std::string::npos) return;
        std::string arr = slice(s, lb, '[', ']');
        size_t i = 0;
        while ((i = arr.find('{', i)) != std::string::npos) {
            std::string obj = slice(arr, i, '{', '}');
            Tribe t;
            t.id      = (int)jnum(obj, "id");
            t.name    = jstr(obj, "name");
            t.anchor  = (int)jnum(obj, "anchor");
            t.biome   = (int)jnum(obj, "biome");
            t.marine  = jnum(obj, "marine") != 0;
            t.mammoth = jnum(obj, "mammoth") != 0;
            t.supplies = extractIntArray(obj, "\"supplies\"");
            t.cells    = extractIntArray(obj, "\"cells\"");
            tribes.push_back(std::move(t));
            i += obj.size();
        }
        // индекс hex -> племя
        tribeIndexByHex.assign((size_t)N(), -1);
        for (int ti = 0; ti < (int)tribes.size(); ++ti)
            for (int c : tribes[ti].cells)
                if (c >= 0 && c < N()) tribeIndexByHex[c] = ti;
    }

    // События: "events":{ "maskLayer":13,"chanceLayer":14,"events":[{...}] }
    void parseEvents(const std::string& s) {
        auto k = s.find("\"events\""); if (k == std::string::npos) return;
        auto ob = s.find('{', k); if (ob == std::string::npos) return;
        std::string obj = slice(s, ob, '{', '}');
        auto ak = obj.find("\"events\""); if (ak == std::string::npos) return;  // вложенный массив
        auto lb = obj.find('[', ak); if (lb == std::string::npos) return;
        std::string arr = slice(obj, lb, '[', ']');
        size_t i = 0;
        while ((i = arr.find('{', i)) != std::string::npos) {
            std::string o = slice(arr, i, '{', '}');
            EventDef e;
            e.id       = (int)jnum(o, "id");
            e.name     = jstr(o, "name");
            e.polarity = (int)jnum(o, "polarity");
            e.base     = jdbl(o, "base");
            eventCatalog.push_back(e);
            i += o.size();
        }
    }

    void parseNaming(const std::string& s) {
        auto k = s.find("\"naming\""); if (k == std::string::npos) return;
        auto ob = s.find('{', k); if (ob == std::string::npos) return;
        std::string obj = slice(s, ob, '{', '}');
        alignThresholds = extractFloatArray(obj, "\"thresholds\"");
        goodForms = extractStringArray(obj, "\"goodForms\"");
        evilForms = extractStringArray(obj, "\"evilForms\"");
        biomeGender = extractIntArray(obj, "\"biomeGender\"");
    }

    void parseHydrology(const std::string& s) {
        auto k = s.find("\"hydrology\""); if (k == std::string::npos) return;
        auto ob = s.find('{', k); if (ob == std::string::npos) return;
        std::string obj = slice(s, ob, '{', '}');
        auto thr = obj.find("\"riverClassThresholds\"");
        if (thr != std::string::npos) {
            std::string t = slice(obj, obj.find('{', thr), '{', '}');
            rcBrook  = jnum(t, "brook", rcBrook);
            rcStream = jnum(t, "stream", rcStream);
            rcRiver  = jnum(t, "river", rcRiver);
        }
        auto wf = extractIntArray(obj, "\"waterfalls\"");
        auto sl = extractIntArray(obj, "\"salineLakes\"");
        if (!wf.empty()) { waterfallAt.assign((size_t)N(), 0);
            for (int i : wf) if (i >= 0 && i < N()) waterfallAt[i] = 1; }
        if (!sl.empty()) { salineLakeAt.assign((size_t)N(), 0);
            for (int i : sl) if (i >= 0 && i < N()) salineLakeAt[i] = 1; }
    }

    void parseLairs(const std::string& s) {
        auto k = s.find("\"lairs\""); if (k == std::string::npos) return;
        auto lb = s.find('[', k); if (lb == std::string::npos) return;
        std::string arr = slice(s, lb, '[', ']');
        size_t i = 0;
        while ((i = arr.find('{', i)) != std::string::npos) {
            std::string o = slice(arr, i, '{', '}');
            Lair L;
            L.id = (int)jnum(o, "id");
            L.hookId = jstr(o, "hookId");
            L.kind = jstr(o, "kind"); L.kindName = jstr(o, "kindName"); L.name = jstr(o, "name");
            L.i = (int)jnum(o, "i"); L.biome = (int)jnum(o, "biome");
            L.alignment = jdbl(o, "alignment");
            L.tier = (int)jnum(o, "tier", 1);
            L.role = jstr(o, "role");
            L.catastropheClass = jstr(o, "catastropheClass");
            L.suggestedAgeYears = (int)jnum(o, "suggestedAgeYears");
            L.remnantOf = (int)jnum(o, "remnantOf", -1);   // null → -1
            L.boundFaction = jstr(o, "boundFaction");
            lairs.push_back(std::move(L));
            i += o.size();
        }
        for (int li = 0; li < (int)lairs.size(); ++li)
            if (lairs[li].i >= 0 && lairs[li].i < N()) lairByHex[lairs[li].i] = li;
    }

    void parseClimate(const std::string& s) {
        auto k = s.find("\"climate\""); if (k == std::string::npos) return;
        auto ob = s.find('{', k); if (ob == std::string::npos) return;
        std::string obj = slice(s, ob, '{', '}');
        worldSpan     = (int)jnum(obj, "worldSpan", 10000);
        currentYear   = (int)jnum(obj, "currentYear", 0);
        latSensitivity= jdbl(obj, "latSensitivity", 0.6);
        auto ak = obj.find("\"events\""); if (ak == std::string::npos) return;
        auto lb = obj.find('[', ak); if (lb == std::string::npos) return;
        std::string arr = slice(obj, lb, '[', ']');
        size_t i = 0;
        while ((i = arr.find('{', i)) != std::string::npos) {
            std::string o = slice(arr, i, '{', '}');
            ClimateEvent e;
            e.id = (int)jnum(o, "id");
            e.type = jstr(o, "type"); e.name = jstr(o, "name");
            e.start = (int)jnum(o, "start"); e.dur = (int)jnum(o, "dur");
            e.dT = jdbl(o, "dT"); e.dP = jdbl(o, "dP"); e.dMag = jdbl(o, "dMag");
            e.profile = jstr(o, "profile");
            climateEvents.push_back(std::move(e));
            i += o.size();
        }
    }

    void parseSurroundings(const std::string& s) {
        auto k = s.find("\"surroundings\""); if (k == std::string::npos) return;
        auto ob = s.find('{', k); if (ob == std::string::npos) return;
        std::string obj = slice(s, ob, '{', '}');
        savageryThresholds = extractFloatArray(obj, "\"savageryThresholds\"");
        spiritNeutral = jdbl(obj, "spiritNeutral", 0.12);
        surrNames = extractStringArray(obj, "\"names\"");
    }
};

} // namespace hist
