#include "worldforge_node.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

// The deterministic simulation engine (header-only domain + systems).
#include "hexengine.hpp"

#include <string>
#include <vector>
#include <set>
#include <cmath>
#include <cstdio>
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
    ClassDB::bind_method(D_METHOD("hex_info", "x", "y"), &Worldforge::hex_info);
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

    if (years < 1) years = 1;
    if (years > 200000) years = 200000;

    std::string mp = std::string(map_path.utf8().get_data());
    WorldMap m = WorldMap::load(mp);
    if (m.W <= 0 || m.H <= 0) { out["error"] = String("could not load map: ") + map_path; return out; }
    const int W = m.W, H = m.H, N = m.N();

    HexEngine e((uint64_t)(uint32_t)seed, &m);
    e.directorEnabled = use_director;     // R: menu toggle
    e.seedPeoples();
    for (int y = 0; y < years; ++y) e.tick();

    // HOOK: снимок мира для hex_info() (после симуляции) — карта + финальное владение.
    if (m_map) { delete m_map; m_map = nullptr; }
    m_map = new WorldMap(m);
    m_owner.assign(e.hexOwner.begin(), e.hexOwner.end());
    m_w = W; m_h = H; m_years = years; m_seed = seed;

    // ---- meta ----
    Dictionary meta;
    meta["seed"] = seed; meta["years"] = years; meta["map"] = map_path;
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
    Array cities;
    for (auto &c : e.cities) { if (c.hex < 0 || c.hex >= N) continue;
        Dictionary d; d["x"] = c.hex % W; d["y"] = c.hex / W; d["f"] = c.founded;
        d["r"] = c.razed ? c.razedYear : -1; d["cap"] = c.capital ? 1 : 0; d["pc"] = c.provinceCenter ? 1 : 0;
        d["s"] = c.stateId; d["n"] = S(c.name); cities.push_back(d); }
    mp2["cities"] = cities;
    // frames (+ present)
    Array frames;
    for (auto &snap : e.ownerSnapshots) { Dictionary d; d["y"] = snap.year; d["rle"] = rleArray(snap.owner); frames.push_back(d); }
    { Dictionary d; d["y"] = years; d["rle"] = rleArray(e.hexOwner); frames.push_back(d); }
    mp2["frames"] = frames;
    // routes
    Array routes;
    for (auto &r : e.routes) { if (r.path.size() < 2) continue;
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
    return d;
}
