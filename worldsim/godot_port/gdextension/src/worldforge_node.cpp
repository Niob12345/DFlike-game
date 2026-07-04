#include "worldforge_node.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <cstdint>

// The deterministic simulation engine (header-only domain + systems).
#include "hexengine.hpp"
#include "worldgen.hpp"    // C++ port of the terrain generator (HTML parity)

#include <string>
#include <vector>
#include <set>
#include <unordered_map>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>

using namespace godot;

// ---- helpers --------------------------------------------------------------
static inline String S(const std::string &s) { return String::utf8(s.c_str()); }

// Deterministic realm colour (port of mapout::realmColorHex in chronicle.cpp).
static std::string realmColorHex(int id) {
    double hue = std::fmod((double)id * 137.508, 360.0); if (hue < 0) hue += 360.0;
    double s = 0.56, l = 0.56 + (double)(((id * 73) % 7) - 3) * 0.016, h = hue / 360.0;
    auto h2 = [](double p, double q, double t) {
        if (t < 0) t += 1; if (t > 1) t -= 1;
        if (t < 1.0/6) return p + (q - p) * 6 * t;
        if (t < 1.0/2) return q;
        if (t < 2.0/3) return p + (q - p) * (2.0/3 - t) * 6;
        return p; };
    double q2 = (l < 0.5) ? l * (1 + s) : l + s - l * s, p2 = 2 * l - q2;
    int r = (int)std::lround(h2(p2, q2, h + 1.0/3) * 255);
    int g = (int)std::lround(h2(p2, q2, h) * 255);
    int b = (int)std::lround(h2(p2, q2, h - 1.0/3) * 255);
    char buf[8]; std::snprintf(buf, sizeof buf, "#%02x%02x%02x", r, g, b);
    return std::string(buf);
}

// Display-only smoothing: erase thin 1-hex tendrils ("lines") from an OWNER map
// so the rendered political map shows compact territories. Does NOT touch the
// simulation (balance is untouched). Iterates a few passes; protects city hexes.
static void pruneThinOwner(std::vector<int> &own, const hist::WorldMap &m,
                           const std::vector<uint8_t> &cityHex) {
    // Морфологическое «открытие»: гекс державы остаётся, только если в радиусе 2
    // (по сетке) достаточно её же гексов. Тонкие 1-широкие «нити»/перешейки
    // (мало соседей в радиусе 2) исчезают, компактные блобы остаются. Глобальный
    // критерий — ловит даже диагональные нити, которые локально похожи на угол.
    const int N = m.N(); const int THR = 7;       // порог соседей-своих в радиусе 2
    for (int pass = 0; pass < 4; ++pass) {
        std::vector<int> rel;
        for (int i = 0; i < N; ++i) {
            int o = own[i]; if (o < 0) continue;
            if (i < (int)cityHex.size() && cityHex[i]) continue;   // не трогаем города
            int r1[6]; int n1 = m.neighInto(i, r1);
            int seen[20]; int ns = 0, cnt = 0;
            auto add = [&](int h){ for (int q = 0; q < ns; ++q) if (seen[q] == h) return;
                                   seen[ns++] = h; if (own[h] == o) ++cnt; };
            for (int k = 0; k < n1; ++k) add(r1[k]);
            for (int k = 0; k < n1; ++k) { int r2[6]; int n2 = m.neighInto(r1[k], r2);
                for (int j = 0; j < n2; ++j) if (r2[j] != i) add(r2[j]); }
            if (cnt < THR) rel.push_back(i);
        }
        if (rel.empty()) break;
        for (int i : rel) own[i] = -1;
    }
}

// Display-only: drop micro-realms (tribal specks) from a frame so the political
// map shows substantial countries, not a churn of tiny states. minHexes ≈ 5.
static void dropTinyOwners(std::vector<int> &own, int minHexes) {
    std::unordered_map<int,int> cnt;
    for (int o : own) if (o >= 0) ++cnt[o];
    for (int &o : own) if (o >= 0 && cnt[o] < minHexes) o = -1;
}

// RLE encode any integer vector -> flat Godot Array [val,count,val,count,...]
template <class Vec>
static Array rleArray(const Vec &v) {
    Array a; size_t i = 0, n = v.size();
    while (i < n) { long val = (long)v[i]; size_t j = i + 1;
        while (j < n && (long)v[j] == val) ++j;
        a.push_back((int)val); a.push_back((int)(j - i)); i = j; }
    return a;
}

void Worldforge::_bind_methods() {
    ClassDB::bind_method(D_METHOD("generate", "map_path", "seed", "years", "use_director"),
                         &Worldforge::generate);
    ClassDB::bind_method(D_METHOD("generate_world", "settings"), &Worldforge::generate_world);
    ClassDB::bind_method(D_METHOD("world_bytes"), &Worldforge::world_bytes);
    ClassDB::bind_method(D_METHOD("hex_info", "x", "y"), &Worldforge::hex_info);
    ClassDB::bind_method(D_METHOD("local_map", "x", "y", "size"), &Worldforge::local_map);
    ClassDB::bind_method(D_METHOD("engine_version"), &Worldforge::engine_version);
}

Worldforge::Worldforge() {}
Worldforge::~Worldforge() { if (m_map) { delete m_map; m_map = nullptr; } }

String Worldforge::engine_version() const {
    return String("Worldforge demo (deterministic C++ engine)");
}

Dictionary Worldforge::generate(const String &map_path, int seed, int years, bool use_director) {
    using namespace hist;
    Dictionary out;
    std::string mp = std::string(map_path.utf8().get_data());
    WorldMap m;
    try { m = WorldMap::load(mp); }
    catch (const std::exception &ex) { out["error"] = String("could not load map: ") + S(ex.what()); return out; }
    if (m.W <= 0 || m.H <= 0) { out["error"] = String("could not load map: ") + map_path; return out; }
    return simulate_and_pack(m, seed, years, use_director);
}

// Build a brand-new world from HTML-parity settings, then simulate it.
Dictionary Worldforge::generate_world(const Dictionary &settings) {
    using namespace hist;
    GenConfig cfg;
    auto getS=[&](const char*k,const String&dv){ return settings.has(k)? String(settings[k]) : dv; };
    auto getD=[&](const char*k,double dv){ return settings.has(k)? (double)settings[k] : dv; };
    cfg.seed = std::string(getS("seed", String("aurora-7")).utf8().get_data());
    String size = getS("size", String("medium"));
    if (settings.has("w") && settings.has("h")) { cfg.W=(int)settings["w"]; cfg.H=(int)settings["h"]; }
    else if (size=="small")  { cfg.W=160; cfg.H=96; }
    else if (size=="large")  { cfg.W=500; cfg.H=300; }
    else                      { cfg.W=280; cfg.H=168; }
    cfg.wrap        = settings.has("wrap") ? (bool)settings["wrap"] : true;
    cfg.continents  = (int)getD("continents", 4);
    cfg.minAlt      = getD("minAlt", -11000);
    cfg.maxAlt      = getD("maxAlt", 8849);
    cfg.seaLevel    = getD("seaLevel", 50);
    cfg.coastline   = getD("coastline", 55);
    cfg.oceanDepth  = getD("oceanDepth", 50);
    cfg.tectonics   = getD("tectonics", 50);
    cfg.mountains   = getD("mountains", 60);
    cfg.volcanism   = getD("volcanism", 40);
    cfg.erosion     = getD("erosion", 45);
    cfg.peaks       = getD("peaks", 10);
    cfg.volcanoes   = getD("volcanoes", 35);
    cfg.islands     = getD("islands", 45);
    cfg.archipelago = getD("archipelago", 50);
    cfg.coastIslets = getD("coastIslets", 45);
    cfg.temperature = getD("temperature", 0);
    cfg.humidity    = getD("humidity", 50);
    cfg.rivers      = getD("rivers", 50);
    cfg.lakes       = getD("lakes", 50);
    cfg.magic       = getD("magic", 35);
    cfg.alignment   = getD("alignment", 50);
    int years = (int)getD("years", 5000);
    cfg.worldSpan   = years;
    auto getB = [&](const char* k, bool dv){ return settings.has(k) ? (bool)settings[k] : dv; };
    cfg.climIceAge     = getB("clim_ice_age", true);
    cfg.climWarming    = getB("clim_warming", true);
    cfg.climImpact     = getB("clim_impact_winter", true);
    cfg.climVolcanic   = getB("clim_volcanic_winter", true);
    cfg.climDrought    = getB("clim_megadrought", true);
    cfg.climPluvial    = getB("clim_pluvial", true);
    cfg.climMana       = getB("clim_mana_surge", true);
    cfg.climGrandWinter= getB("clim_grand_winter", true);
    bool use_director = settings.has("director") ? (bool)settings["director"] : true;
    // history seed: derive from world seed unless explicitly given.
    int histSeed = settings.has("histSeed") ? (int)settings["histSeed"]
                                            : (int)(uint32_t)wg::seedToU64(cfg.seed);
    WorldMap m = generateWorld(cfg);
    return simulate_and_pack(m, histSeed, years, use_director);
}

PackedByteArray Worldforge::world_bytes() const {
    PackedByteArray pba;
    if (!m_map) return pba;
    std::vector<uint8_t> b = hist::serializeWorld(*m_map);
    pba.resize((int64_t)b.size());
    if (!b.empty()) std::memcpy(pba.ptrw(), b.data(), b.size());
    return pba;
}

Dictionary Worldforge::simulate_and_pack(hist::WorldMap &m, int seed, int years, bool use_director) {
    using namespace hist;
    Dictionary out;

    if (years < 1) years = 1;
    if (years > 200000) years = 200000;

    const int W = m.W, H = m.H, N = m.N();

    HexEngine e((uint64_t)(uint32_t)seed, &m);
    e.directorEnabled = use_director;     // R: menu toggle
    e.mapSnapInterval = 50;               // регулярные кадры границ + построение дорог
    e.seedPeoples();
    for (int y = 0; y < years; ++y) e.tick();

    // HOOK: снимок мира для hex_info() (после симуляции) — карта + финальное владение.
    if (m_map) { delete m_map; m_map = nullptr; }
    m_map = new WorldMap(m);
    m_owner.assign(e.hexOwner.begin(), e.hexOwner.end());
    m_w = W; m_h = H; m_years = years; m_seed = seed;
    // снимок городов (имя/основание/гибель/столица) для hex_info()
    m_cities.clear();
    for (auto &c : e.cities) {
        if (c.hex < 0 || c.hex >= N) continue;
        int life = (c.razed ? c.razedYear : years) - c.founded; if (life < 0) life = 0;
        bool real = (!c.razed) || life >= 40;   // руины показываем лишь долгие (≥40 лет)  // не показываем мимолётные станы
        if (!real) continue;
        CitySnap cs; cs.hex = c.hex; cs.founded = c.founded;
        cs.razed = c.razed ? c.razedYear : -1; cs.capital = c.capital; cs.province = c.provinceCenter;
        cs.name = c.name;
        cs.state = (c.stateId >= 0 && c.stateId < (int)e.states.size()) ? e.states[c.stateId].name : std::string();
        m_cities.push_back(cs);
    }

    // ---- meta ----
    Dictionary meta;
    meta["seed"] = seed; meta["years"] = years;
    meta["map"] = String::num_int64(W) + String("x") + String::num_int64(H);
    meta["width"] = W; meta["height"] = H;
    meta["figures"] = (int)e.figures.size();
    meta["sites"] = (int)e.sites.size();
    meta["records"] = (int)e.records.size();
    meta["states"] = (int)e.states.size();
    meta["worldEvents"] = (int64_t)e.worldEventsTotal;
    meta["disasterDeaths"] = (int64_t)e.disasterDeaths;
    meta["refugeesMoved"] = (int64_t)e.refugeesMoved;
    meta["landsScorched"] = (int64_t)e.landsScorched;
    meta["citiesScorched"] = (int64_t)e.citiesScorched;
    meta["ruinsResettled"] = (int64_t)e.ruinsResettled;
    meta["darkHostRaised"] = (int64_t)e.darkHostRaised;
    meta["darkHostSlain"] = (int64_t)e.darkHostSlain;
    meta["director"] = use_director;
    meta["directorStyle"] = use_director ? S(std::string(directorStyleName(e.director.style))) : String("off");
    out["meta"] = meta;

    // ---- eras ----
    Array eras;
    for (size_t i = 0; i < e.eras.size(); ++i) {
        Dictionary d;
        d["start"] = e.eras[i].startYear;
        d["end"] = (i + 1 < e.eras.size()) ? e.eras[i + 1].startYear - 1 : years;
        d["name"] = S(e.eras[i].name);
        d["trigger"] = S(e.eras[i].trigger);
        d["tone"] = S(e.eras[i].tone.empty() ? std::string("neutral") : e.eras[i].tone);
        eras.push_back(d);
    }
    out["eras"] = eras;

    // ---- threats ----
    Array threats;
    for (auto &g : e.globalThreats) {
        Dictionary d;
        d["name"] = S(g.name); d["kind"] = S(g.kind);
        d["start"] = g.startYear; d["end"] = g.endYear;
        d["defeated"] = g.defeated; d["outcome"] = S(g.outcome);
        d["realmsDestroyed"] = g.statesDestroyed;
        d["hostInitial"] = (int64_t)g.hostInitial; d["hostSlain"] = (int64_t)g.hostSlain;
        d["lieutenantsSlain"] = g.generalsSlain; d["allianceFell"] = (int64_t)g.coalitionFell;
        Array host;
        for (auto &u : g.host) { Dictionary ud; ud["kind"] = S(u.kind); ud["count"] = (int64_t)u.count; ud["slain"] = (int64_t)u.slain; host.push_back(ud); }
        d["host"] = host;
        threats.push_back(d);
    }
    out["threats"] = threats;

    // ---- климат-события (ледниковые периоды, засухи, плювиалы, ...) ----
    Array climate;
    for (auto &c : m.climateEvents) {
        Dictionary d; d["type"] = S(c.type); d["name"] = S(c.name);
        d["start"] = c.start; d["end"] = c.start + c.dur; d["dur"] = c.dur;
        d["dT"] = c.dT; d["dP"] = c.dP; d["dMag"] = c.dMag;
        climate.push_back(d);
    }
    out["climate"] = climate;

    // ---- крупные войны (затяжные/кровопролитные) — для ленты событий ----
    Array wars;
    for (auto &w : e.wars) {
        int end = (w.endYear >= 0) ? w.endYear : years;
        int dur = end - w.startYear;
        bool notable = dur >= 30 || w.citiesRazed > 0 || w.citiesSacked > 0 || w.battles >= 8;
        if (!notable) continue;
        Dictionary d;
        d["a"] = (w.attacker >= 0 && w.attacker < (int)e.states.size()) ? S(e.states[w.attacker].name) : String();
        d["b"] = (w.defender >= 0 && w.defender < (int)e.states.size()) ? S(e.states[w.defender].name) : String();
        d["start"] = w.startYear; d["end"] = end; d["dur"] = dur;
        d["casus"] = S(w.casus); d["battles"] = w.battles;
        d["razed"] = w.citiesRazed; d["sacked"] = w.citiesSacked;
        d["outcome"] = S(w.outcome);
        wars.push_back(d);
    }
    out["wars"] = wars;

    // ---- летопись (хроника событий по годам) для вкладки истории ----
    Array chronicle;
    for (auto &en : e.chron.entries) {
        Dictionary d; d["y"] = en.year; d["tag"] = S(en.tag); d["text"] = S(en.text);
        chronicle.push_back(d);
    }
    out["chronicle"] = chronicle;

    // ---- legends (figures with deeds; clickable in the demo) ----
    Array legends;
    for (auto &f : e.figures) {
        if (!f.legendary || f.deeds.empty()) continue;
        Dictionary d;
        d["id"] = f.id; d["name"] = S(f.name); d["title"] = S(f.title); d["role"] = S(f.role);
        d["people"] = (f.peopleId >= 0 && f.peopleId < (int)e.peoples.size()) ? S(e.peoples[f.peopleId].race) : String();
        d["birth"] = f.birthYear; d["death"] = f.deathYear;
        d["state"] = f.allegianceState;
        Array deeds; for (auto &dd : f.deeds) deeds.push_back(S(dd));
        d["deeds"] = deeds;
        legends.push_back(d);
    }
    out["legends"] = legends;

    // ---- faiths ----
    Array faiths;
    for (auto &r : e.religions) {
        Dictionary d; d["name"] = S(r.name); d["founded"] = r.birthYear; d["forgotten"] = r.deathYear;
        d["dark"] = r.evil; d["monotheist"] = r.monotheist; faiths.push_back(d);
    }
    out["faiths"] = faiths;

    // ---- states (with rulers) — the encyclopedia backbone ----
    Array states;
    for (auto &s : e.states) {
        Dictionary d;
        d["id"] = s.id; d["name"] = S(s.name);
        d["founded"] = s.founded; d["ended"] = s.ended; d["endCause"] = S(s.endCause);
        d["color"] = S(realmColorHex(s.id));
        d["people"] = (s.dominantPeople >= 0 && s.dominantPeople < (int)e.peoples.size()) ? S(e.peoples[s.dominantPeople].race) : String();
        if (s.religionId >= 0 && s.religionId < (int)e.religions.size()) d["religion"] = S(e.religions[s.religionId].name);
        if (s.capitalCity >= 0 && s.capitalCity < (int)e.cities.size()) {
            const auto &c = e.cities[s.capitalCity];
            Array cap; cap.push_back(c.hex % W); cap.push_back(c.hex / W); d["capital"] = cap;
            d["capitalName"] = S(c.name);
        }
        // rulers from the royal dynasty
        Array rulers;
        if (s.royalDynastyId >= 0) {
            for (auto &dn : e.dynasties) if (dn.id == s.royalDynastyId) {
                d["dynasty"] = S(dn.name);
                for (auto &rl : dn.members) {
                    Dictionary rd; rd["name"] = S(rl.name); rd["reignStart"] = rl.reignStart;
                    rd["birth"] = rl.birthYear; rd["death"] = rl.deathYear; rd["archetype"] = S(rl.archetype);
                    rulers.push_back(rd);
                }
                break;
            }
        }
        d["rulers"] = rulers;
        states.push_back(d);
    }
    out["states"] = states;

    // ---- map section (terrain / realmColors / cities / frames / routes / tribes) ----
    Dictionary mp2;
    mp2["w"] = W; mp2["h"] = H;
    { std::vector<uint8_t> land((size_t)N, 0); for (int i = 0; i < N; ++i) land[i] = m.isOcean(i) ? 0 : 1; mp2["terrain"] = rleArray(land); }
    // realm palette
    std::set<int> ids;
    for (auto &snap : e.ownerSnapshots) for (int16_t v : snap.owner) if (v >= 0) ids.insert((int)v);
    for (int v : e.hexOwner) if (v >= 0) ids.insert(v);
    Dictionary realmColors;
    for (int id : ids) realmColors[String::num_int64(id)] = S(realmColorHex(id));
    mp2["realmColors"] = realmColors;
    // cities
    // Только «настоящие» города: живые, либо центры областей, либо простоявшие
    // достаточно долго (≥40 лет). Мимолётные племенные станы (возникли и сгинули
    // за считанные годы) не засоряют карту и не выглядят «павшими в год основания».
    Array cities;
    for (auto &c : e.cities) { if (c.hex < 0 || c.hex >= N) continue;
        int life = (c.razed ? c.razedYear : years) - c.founded; if (life < 0) life = 0;
        bool real = (!c.razed) || life >= 40;   // руины показываем лишь долгие (≥40 лет)
        if (!real) continue;
        Dictionary d; d["x"] = c.hex % W; d["y"] = c.hex / W; d["f"] = c.founded;
        d["r"] = c.razed ? c.razedYear : -1; d["cap"] = c.capital ? 1 : 0; d["pc"] = c.provinceCenter ? 1 : 0;
        d["s"] = c.stateId; d["n"] = S(c.name); cities.push_back(d); }
    mp2["cities"] = cities;
    // hex с живым городом — защитить от обрезки тонких выступов
    std::vector<uint8_t> cityHex((size_t)N, 0);
    for (auto &c : e.cities) if (!c.razed && c.hex >= 0 && c.hex < N) cityHex[c.hex] = 1;
    // frames (+ present) — тонкие «нити» территорий срезаются ТОЛЬКО для рисунка
    Array frames;
    for (auto &snap : e.ownerSnapshots) {
        std::vector<int> own(snap.owner.begin(), snap.owner.end());
        pruneThinOwner(own, m, cityHex); dropTinyOwners(own, 5);
        Dictionary d; d["y"] = snap.year; d["rle"] = rleArray(own); frames.push_back(d);
    }
    { std::vector<int> own(e.hexOwner.begin(), e.hexOwner.end());
      pruneThinOwner(own, m, cityHex); dropTinyOwners(own, 5);
      Dictionary d; d["y"] = years; d["rle"] = rleArray(own); frames.push_back(d); }
    mp2["frames"] = frames;
    // routes — ТОЛЬКО действующие (исторические разорванные не засоряют карту:
    // «один маршрут, а не тысячи»).
    Array routes;
    for (auto &r : e.routes) { if (!r.active || r.path.size() < 2) continue;
        int aHex = r.path.front(), bHex = r.path.back();
        if (aHex < 0 || aHex >= N || bHex < 0 || bHex >= N) continue;
        Dictionary d; Array a, b; a.push_back(aHex % W); a.push_back(aHex / W); b.push_back(bHex % W); b.push_back(bHex / W);
        d["a"] = a; d["b"] = b; d["sea"] = r.maritime ? 1 : 0; d["est"] = r.established; d["sev"] = r.active ? -1 : r.severedYear;
        Array path; size_t pn = r.path.size(), stride = (pn > 24) ? (pn / 24) : 1;
        for (size_t k = 0; k < pn; k += stride) { int h = r.path[k]; if (h < 0 || h >= N) continue; path.push_back(h % W); path.push_back(h / W); }
        d["path"] = path; routes.push_back(d); }
    mp2["routes"] = routes;
    // tribes
    Dictionary tribes; Array tlist;
    for (size_t ti = 0; ti < m.tribes.size(); ++ti) { const auto &t = m.tribes[ti]; if (t.anchor < 0 || t.anchor >= N) continue;
        Dictionary d; d["id"] = (int)ti; d["x"] = t.anchor % W; d["y"] = t.anchor / W; d["name"] = S(t.name);
        d["marine"] = t.marine ? 1 : 0; d["mammoth"] = t.mammoth ? 1 : 0;
        Array sup; for (int g : t.supplies) sup.push_back(g); d["supplies"] = sup; tlist.push_back(d); }
    tribes["list"] = tlist;
    { std::vector<int16_t> terr((size_t)N, -1); if (!m.tribeIndexByHex.empty()) for (int i = 0; i < N; ++i) terr[i] = (int16_t)m.tribeIndexByHex[i]; tribes["territory"] = rleArray(terr); }
    mp2["tribes"] = tribes;

    // roads (инфраструктурный слой) — только действующие (оба города целы).
    Array roads;
    for (auto &rd : e.roads) { if (rd.path.size() < 2) continue;
        bool aDead = rd.cityA < 0 || rd.cityA >= (int)e.cities.size() || e.cities[rd.cityA].razed;
        bool bDead = rd.cityB < 0 || rd.cityB >= (int)e.cities.size() || e.cities[rd.cityB].razed;
        if (aDead || bDead) continue;
        Dictionary d; d["sea"] = rd.sea ? 1 : 0; d["int"] = rd.internal ? 1 : 0;
        Array path; size_t pn = rd.path.size(), stride = (pn > 24) ? (pn / 24) : 1;
        for (size_t k = 0; k < pn; k += stride) { int h = rd.path[k]; if (h < 0 || h >= N) continue; path.push_back(h % W); path.push_back(h / W); }
        d["path"] = path; roads.push_back(d); }
    mp2["roads"] = roads;

    // РЕЛЬЕФ для HTML-подобной карты: биомы + высота + реки + имена биомов.
    { std::vector<uint8_t> bm((size_t)N, 0); for (int i = 0; i < N; ++i) bm[i] = (uint8_t)m.biome[i]; mp2["biome"] = rleArray(bm); }
    { PackedByteArray el; el.resize(N); for (int i = 0; i < N; ++i) {
        double mt = m.meters(i); double t = (mt + 8000.0) / 14000.0; if (t < 0) t = 0; if (t > 1) t = 1;
        el[i] = (uint8_t)(t * 255.0); } mp2["elev"] = el; }
    { std::vector<uint8_t> rv((size_t)N, 0); for (int i = 0; i < N; ++i) { int rc = m.riverClass(i); rv[i] = (uint8_t)(rc < 0 ? 0 : (rc > 3 ? 3 : rc)); } mp2["rivers"] = rleArray(rv); }
    { Array bn; for (auto &s : m.biomeNames) bn.push_back(S(s)); mp2["biomeNames"] = bn; }
    // ПОДПИСИ КАРТЫ (как в HTML drawLabels/drawPeaksVolc): именованные объекты
    { Array feats;
      for (auto &f : m.features) {
          Dictionary d; d["type"] = S(f.type); d["name"] = S(f.name);
          d["cx"] = f.cx; d["cy"] = f.cy; d["area"] = f.area; feats.push_back(d); }
      mp2["features"] = feats; }
    { Array pk; for (auto &p : m.peaks) { Dictionary d; d["i"] = p.i; d["name"] = S(p.name); d["m"] = p.m; pk.push_back(d); }
      mp2["peaks"] = pk; }
    { Array vl; for (auto &v : m.volcanoes) { Dictionary d; d["i"] = v.i; d["name"] = S(v.name); d["status"] = S(v.status); d["m"] = v.m; vl.push_back(d); }
      mp2["volcanoes"] = vl; }
    // СЛОИ КАРТЫ (как в HTML): температура / влажность / плодородие / магия (u8, квант.)
    auto q8 = [&](double v){ if (v < 0) v = 0; if (v > 1) v = 1; return (uint8_t)(v * 255.0); };
    { PackedByteArray a; a.resize(N); for (int i = 0; i < N; ++i) a[i] = q8((m.tempC[i] + 30.0) / 70.0); mp2["temp"] = a; }
    { PackedByteArray a; a.resize(N); for (int i = 0; i < N; ++i) a[i] = q8((double)m.moist[i]); mp2["moist"] = a; }
    { PackedByteArray a; a.resize(N); for (int i = 0; i < N; ++i) a[i] = q8((double)m.fertility[i]); mp2["fert"] = a; }
    { PackedByteArray a; a.resize(N); for (int i = 0; i < N; ++i) a[i] = q8((m.alignmentAt(i) + 1.0) / 2.0); mp2["magic"] = a; }

    out["map"] = mp2;
    return out;
}

// HOOK для будущего генератора ЛОКАЛЬНОЙ карты: вся информация гекса глобальной
// карты по (x,y). Задействует «спящие» аксессоры WorldMap (richness/faunaAt/
// aquiferAt/riverClass/isWaterfall/isSalineLake/alignedBiomeName/surroundingsName) —
// чтобы локальный генератор мог строить сцену высадки со всем контекстом гекса.
Dictionary Worldforge::hex_info(int x, int y) const {
    using namespace hist;
    Dictionary d;
    if (!m_map || x < 0 || y < 0 || x >= m_w || y >= m_h) {
        d["error"] = "no world generated yet, or coords out of range"; return d;
    }
    const WorldMap &M = *m_map;
    const int i = y * m_w + x;
    d["x"] = x; d["y"] = y; d["hex"] = i; d["w"] = m_w; d["h"] = m_h; d["worldSeed"] = m_seed; d["worldYears"] = m_years;
    const bool ocean = M.isOcean(i);
    d["ocean"] = ocean;
    d["biome"] = (int)M.biome[i];
    d["biomeName"] = String(M.alignedBiomeName(i).c_str());
    d["surroundings"] = String(M.surroundingsName(i).c_str());
    d["elevation_m"] = M.meters(i);
    d["tempC"] = (double)M.tempC[i];
    d["moisture"] = (double)M.moist[i];
    d["fertility"] = (double)M.fertility[i];
    d["resourceRichness"] = M.richness(i);
    d["aquifer"] = M.aquiferAt(i);
    d["riverClass"] = M.riverClass(i);   // 0 нет · 1 ручей · 2 река · 3 большая
    d["waterfall"] = M.isWaterfall(i);
    d["salineLake"] = M.isSalineLake(i);
    // широта (°), тип клетки
    int lat = (int)std::lround(((((double)y / (m_h - 1)) * 2 - 1)) * -90);
    d["lat"] = lat;
    d["kind"] = ocean ? String("океан/море") : (M.isLake(i) ? String("озеро") : (M.isRiver(i) ? String("река") : String("суша")));
    // сезоны (лето/зима)
    if (!M.tempMax.empty()) d["tempMax"] = (double)M.tempMax[i];
    if (!M.tempMin.empty()) d["tempMin"] = (double)M.tempMin[i];
    // осадки (как в HTML): мм/год, дни, дождь/снег
    if (!ocean) {
        double annual = std::pow(M.moist[i], 1.05) * 2800 + 30;
        double tmin = M.tempMin.empty() ? M.tempC[i] : M.tempMin[i];
        double latA = std::fabs(((double)y / (m_h - 1)) * 2 - 1);
        double snowFrac = (tmin < -2) ? std::min(0.92, (0.3 + latA * 0.7) * (1 - M.moist[i] * 0.25)) : 0.0;
        Dictionary pr; pr["annual"] = (int)std::lround(annual);
        pr["days"] = (int)std::min(300.0, (double)std::lround(M.moist[i] * 185 + 8));
        pr["rain"] = (int)std::lround(annual * (1 - snowFrac));
        pr["snow"] = (int)std::lround(annual * snowFrac);
        d["precip"] = pr;
    }
    // тип берега
    if (!M.coastType.empty() && M.coastType[i] > 0) d["coastType"] = (int)M.coastType[i];
    // пригодность для поселений
    if (!M.settle.empty()) d["settle"] = (double)M.settle[i];
    // магия/выравнивание (−1 зло … +1 добро)
    d["magic"] = M.alignmentAt(i);
    // океанское течение (тёплое/холодное)
    if (ocean && !M.curAnom.empty()) d["current"] = (double)M.curAnom[i];
    // литоплита и её граница
    if (!M.plateId.empty()) { d["plate"] = (int)M.plateId[i];
        double st = M.stress.empty() ? 0.0 : M.stress[i];
        d["plateEdge"] = (st > 0.2) ? String("конвергентная") : (st < -0.2 ? String("дивергентная") : String("")); }
    // регионы: суша / акватория / горы / река (+ порядок реки)
    auto fname = [&](int rid) -> String { return (rid >= 0 && rid < (int)M.features.size()) ? S(M.features[rid].name) : String(); };
    if (!M.landReg.empty()  && M.landReg[i]  >= 0) d["landName"]  = fname(M.landReg[i]);
    if (!M.waterReg.empty() && M.waterReg[i] >= 0) d["waterName"] = fname(M.waterReg[i]);
    if (!M.rangeReg.empty() && M.rangeReg[i] >= 0) d["rangeName"] = fname(M.rangeReg[i]);
    if (!M.riverReg.empty() && M.riverReg[i] >= 0) {
        d["riverName"] = fname(M.riverReg[i]);
        if (!M.riverOrder.empty()) d["riverOrder"] = (int)M.riverOrder[i];
    }
    // именованный пик / вулкан на гексе
    for (auto &p : M.peaks)    if (p.i == i) { d["peakName"] = S(p.name); break; }
    for (auto &v : M.volcanoes) if (v.i == i) { d["volcanoName"] = S(v.name); d["volcanoStatus"] = S(v.status); break; }
    // недра (минералы) — движок считает их детерминированно из сида
    if (!ocean) {
        HexMinerals mm = mineralsAtHex(M.masterSeed, M, i);
        Array mins;
        auto addm = [&](const char* nm, bool present, int lv){ if (present) { Dictionary md; md["n"] = String::utf8(nm); md["lv"] = lv; mins.push_back(md); } };
        addm("Редкий металл", mm.rareMetal, 3); addm("Золото", mm.gold, 2); addm("Самоцветы", mm.gems, 2);
        addm("Железо", mm.iron, 1); addm("Уголь", mm.coal, 1);
        d["minerals"] = mins;
        d["mineralValue"] = mm.value;
    }
    // фауна/промыслы гекса
    HexFauna f = M.faunaAt(i);
    Dictionary fa;
    fa["densityBucket"] = f.densityBucket; fa["bigGame"] = f.bigGame;
    fa["rareMagical"] = f.rareMagical; fa["marineHarvest"] = f.marineHarvest;
    Array prods; for (int p : f.products) prods.push_back(p); fa["products"] = prods;
    d["fauna"] = fa;
    // владелец-держава и племя
    d["owner"] = (i < (int)m_owner.size()) ? m_owner[i] : -1;
    const Tribe *tr = M.tribeOf(i);
    if (tr) { d["tribe"] = String(tr->name.c_str()); }
    // ГОРОД на этом гексе: имя (с приставкой «Древний» при возрасте >1000 лет),
    // возраст, годы основания/разрушения, столица/центр области. Если на гексе
    // сменялись города, показываем действующий (а из руин — самый долговечный).
    const CitySnap *pick = nullptr;
    for (const auto &c : m_cities) {
        if (c.hex != i) continue;
        if (!pick) { pick = &c; continue; }
        bool cLive = c.razed < 0, pLive = pick->razed < 0;
        if (cLive != pLive) { if (cLive) pick = &c; continue; }   // живой важнее руин
        int cLife = (c.razed < 0 ? m_years : c.razed) - c.founded;
        int pLife = (pick->razed < 0 ? m_years : pick->razed) - pick->founded;
        if (cLife > pLife) pick = &c;                             // иначе — самый долговечный
    }
    if (pick) {
        const CitySnap &c = *pick;
        Dictionary cd;
        int endYear = (c.razed >= 0) ? c.razed : m_years;   // возраст до гибели либо до «сейчас»
        int age = endYear - c.founded; if (age < 0) age = 0;
        bool ancient = age > 1000;
        std::string disp = (ancient ? std::string("Древний ") : std::string()) + c.name;
        cd["name"] = S(disp);
        cd["baseName"] = S(c.name);
        cd["founded"] = c.founded;
        cd["razed"] = c.razed;            // -1 если цел
        cd["age"] = age;
        cd["ancient"] = ancient;
        cd["capital"] = c.capital;
        cd["province"] = c.province;
        cd["state"] = S(c.state);
        d["city"] = cd;
    }
    return d;
}

// ---- ЛОКАЛЬНАЯ карта высадки -------------------------------------------------
// Материалы (mat): 0 почва/трава · 1 вода · 2 песок · 3 камень · 4 лес ·
//                  5 снег/лёд · 6 топь · 7 руда(на камне) · 8 степь.
// z (0..255) — высота поверхности; задел под РАСКОПКИ/3D (пока рисуем плоскость).
Dictionary Worldforge::local_map(int gx, int gy, int size) const {
    using namespace hist;
    Dictionary out;
    if (!m_map || gx < 0 || gy < 0 || gx >= m_w || gy >= m_h) {
        out["error"] = "no world / out of range"; return out;
    }
    if (size < 8) size = 8; if (size > 64) size = 64;
    const WorldMap &M = *m_map; const int gi = gy * m_w + gx;
    const bool ocean = M.isOcean(gi);
    const double meters = M.meters(gi);
    const double tempC  = (double)M.tempC[gi];
    const double moist  = (double)M.moist[gi];
    const double fert   = (double)M.fertility[gi];
    const int    river  = M.riverClass(gi);
    const int    rich   = M.richness(gi);
    const bool   saline = M.isSalineLake(gi);

    auto mix = [](uint64_t a) {
        a += 0x9E3779B97F4A7C15ULL; a = (a ^ (a >> 30)) * 0xBF58476D1CE4E5B9ULL;
        a = (a ^ (a >> 27)) * 0x94D049BB133111EBULL; return a ^ (a >> 31);
    };
    const uint64_t base = mix(((uint64_t)(uint32_t)m_seed << 1) ^ ((uint64_t)gx * 73856093ull) ^ ((uint64_t)gy * 19349663ull));
    // сглаженный value-noise (бикубически-сглаженная решётка)
    auto lattice = [&](int xi, int yi, uint64_t salt) -> double {
        uint64_t h = mix(base ^ salt ^ ((uint64_t)(uint32_t)xi * 374761393ull) ^ ((uint64_t)(uint32_t)yi * 668265263ull));
        return (double)(h & 0xFFFFFF) / 16777215.0;
    };
    auto vnoise = [&](double x, double y, uint64_t salt) -> double {
        int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
        double fx = x - x0, fy = y - y0;
        double a = lattice(x0, y0, salt),     b = lattice(x0 + 1, y0, salt);
        double c = lattice(x0, y0 + 1, salt), d = lattice(x0 + 1, y0 + 1, salt);
        double sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
        double ab = a + (b - a) * sx, cd = c + (d - c) * sx;
        return ab + (cd - ab) * sy;
    };

    // амплитуда рельефа локали по «суровости» глобального гекса
    double amp = 26.0;
    if (meters > 2500) amp = 120.0;        // горы — резкий рельеф
    else if (meters > 1200) amp = 70.0;
    else if (meters < 50) amp = 14.0;      // низины — почти плоско
    const bool cold = tempC < -2.0;
    const bool hotDry = tempC > 22.0 && moist < 0.30;
    const bool wet = moist > 0.62;
    const bool forested = (moist > 0.45 && tempC > 2.0 && fert > 0.30);

    PackedByteArray mat, zb, res; mat.resize(size * size); zb.resize(size * size); res.resize(size * size);
    // русло реки — синусоидальная полоса поперёк локали
    const double riverAmpl = size * 0.16;
    const double riverPhase = (double)(base & 0xFFFF) / 65535.0 * 6.2831853;

    for (int ly = 0; ly < size; ++ly) {
        for (int lx = 0; lx < size; ++lx) {
            const int k = ly * size + lx;
            double e = 0.62 * vnoise(lx / 8.0, ly / 8.0, 1) + 0.38 * vnoise(lx / 3.0, ly / 3.0, 2);
            double m2 = vnoise(lx / 6.0 + 11.0, ly / 6.0 + 7.0, 3);
            int z = (int)std::round(128.0 + (e - 0.5) * 2.0 * amp);
            if (z < 0) z = 0; if (z > 255) z = 255;
            int material = 0; // почва/трава по умолчанию
            bool isOre = false;

            if (ocean) {
                material = 1; z = 40 + (int)(e * 30);          // морское дно
            } else {
                if (meters > 2500) material = (e > 0.45) ? 3 : 0;        // горы → камень
                else if (cold)     material = (e > 0.5) ? 5 : 3;        // холод → снег/камень
                else if (hotDry)   material = 2;                        // жарко/сухо → песок
                else if (forested) material = (m2 > 0.42) ? 4 : 8;      // лес/трава
                else if (wet)      material = (e < 0.4) ? 6 : 8;        // топь/степь
                else               material = (m2 > 0.5) ? 0 : 8;       // почва/степь
                // солёное озеро — водяное пятно по центру
                if (saline) { double dx = lx - size * 0.5, dy = ly - size * 0.5;
                    if (dx * dx + dy * dy < (size * 0.22) * (size * 0.22)) { material = 1; z = 110; } }
                // река — водный канал
                if (river > 0) {
                    double cx = size * 0.5 + std::sin(ly * 0.4 + riverPhase) * riverAmpl;
                    double halfW = 0.6 + river * 0.7 + vnoise(lx / 5.0, ly / 5.0, 9) * 1.2;
                    if (std::abs(lx - cx) <= halfW) { material = 1; z = 96; }
                }
                // руда в камне (вероятность ∝ богатству недр гекса)
                if (material == 3 && rich > 0) {
                    double p = std::min(0.18, 0.03 + rich * 0.02);
                    if (((double)((mix(base ^ (uint64_t)k * 2654435761ull)) & 0xFFFF) / 65535.0) < p) { material = 7; isOre = true; }
                }
            }
            mat[k] = (uint8_t)material; zb[k] = (uint8_t)z; res[k] = isOre ? 1 : 0;
        }
    }

    out["w"] = size; out["h"] = size; out["gx"] = gx; out["gy"] = gy;
    out["ocean"] = ocean; out["biomeName"] = String(M.alignedBiomeName(gi).c_str());
    out["elevation_m"] = meters; out["river"] = river; out["resourceRichness"] = rich;
    out["mat"] = mat; out["z"] = zb; out["res"] = res;
    // примечание для будущих раскопок: глубина/слои страт пока не генерируются
    out["depthLayersReady"] = false;
    return out;
}
