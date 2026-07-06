// chronicle.cpp — UNIFIED procedural-history test harness.
//
// One reporter for any test. Nothing is hardcoded to a fixed number of years
// or dates: the simulation length is derived from your request, and snapshot
// dates can be given explicitly OR generated from a range + a count.
//
// USAGE:
//   chronicle <map.world> <seed> [DATES...] [--years N] [--random K] [--range LO HI]
//
//   <seed>            integer; 0 = random (the resolved seed is printed, so any
//                     run is reproducible by passing that number back).
//   DATES...          explicit snapshot years, e.g. 1200 2800 4100
//   --years N         total length of history to simulate (default: max date,
//                     or 5000 if none given).
//   --random K        pick K random snapshot dates (reproducible from the seed).
//   --range LO HI     bound the random dates to [LO,HI]; also sets --years HI
//                     if --years is not given.
//
// EXAMPLES:
//   chronicle world_medium.world 7 1200 2800 4100
//   chronicle world_medium.world 0 --years 10000 --random 5
//   chronicle world_medium.world 0 --range 500 8000 --random 6
#include "hexengine.hpp"
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <functional>
#include <map>
#include <random>
#include <fstream>
#include <sstream>
#include <cmath>
#include <set>
#include <cstdint>

using namespace hist;

int g_totalYears = 5000;   // set at runtime; era-timeline binning reads it

// ===========================================================================
// BLOCK H — TEXT/JSON HISTORY OUTPUT (display-only; never touches the engine).
//   H1: exportChronicleJson — serialises eras (with tone), legendary figures,
//       sites with their layered Records, threats and faiths to chronicle.json
//       (the dormant addRecord/recordsAt pipeline finally has a consumer).
//   H3 groundwork: figures/sites carry links (subjectFigure/subjectState), so a
//       later web viewer can cross-reference people↔places↔events.
// ===========================================================================
namespace jsonout {
    // minimal, dependency-free JSON string escaping
    inline std::string esc(const std::string& s){
        std::string o; o.reserve(s.size()+8);
        for(char c: s){
            switch(c){
                case '"': o+="\\\""; break;
                case '\\': o+="\\\\"; break;
                case '\n': o+="\\n"; break;
                case '\r': o+="\\r"; break;
                case '\t': o+="\\t"; break;
                default:
                    if((unsigned char)c < 0x20){ char b[8]; std::snprintf(b,sizeof b,"\\u%04x",c); o+=b; }
                    else o+=c;
            }
        }
        return o;
    }
    inline std::string q(const std::string& s){ return "\""+esc(s)+"\""; }
}

// ===========================================================================
// BLOCK M — DYNAMIC MAP OVER TIME (display-only; a pure dump of hexOwner).
//   M2: emit a compact "map" object into chronicle.json — a per-era ownership
//   frame (RLE-encoded), a one-shot land/ocean terrain mask (RLE), a stable
//   realm-colour palette, and the city network (with founding/razing years so
//   the viewer can show towns appear and fall over time). RLE is mandatory:
//   the large map is 500x300 = 150,000 hexes; raw arrays would bloat the JSON.
// ===========================================================================
namespace mapout {
    // Run-length encode any integer-valued container as a flat [v,len,v,len,...]
    // array. Long oceans and contiguous realm interiors collapse to a few pairs.
    template<class Vec>
    void writeRLE(std::ofstream& f, const Vec& v){
        f << "[";
        size_t i=0, n=v.size(); bool first=true;
        while(i<n){
            long val=(long)v[i]; size_t j=i+1;
            while(j<n && (long)v[j]==val) ++j;
            if(!first) f << ","; first=false;
            f << val << "," << (j-i);
            i=j;
        }
        f << "]";
    }
    // Stable, well-separated realm colour from a state id (golden-ratio hue
    // spacing + fixed S/L tuned for the dark "illuminated" ground). Deterministic.
    inline std::string realmColorHex(int id){
        double hue = std::fmod((double)id*137.508, 360.0); if(hue<0) hue+=360.0;
        double s=0.56, l=0.56 + (double)(((id*73)%7)-3)*0.016;   // small lightness jitter
        double h=hue/360.0;
        auto hue2rgb=[](double p,double q,double t){
            if(t<0)t+=1; if(t>1)t-=1;
            if(t<1.0/6) return p+(q-p)*6*t;
            if(t<1.0/2) return q;
            if(t<2.0/3) return p+(q-p)*(2.0/3-t)*6;
            return p; };
        double q2 = (l<0.5)? l*(1+s) : l+s-l*s;
        double p2 = 2*l-q2;
        int r=(int)std::lround(hue2rgb(p2,q2,h+1.0/3)*255);
        int g=(int)std::lround(hue2rgb(p2,q2,h)*255);
        int b=(int)std::lround(hue2rgb(p2,q2,h-1.0/3)*255);
        char buf[8]; std::snprintf(buf,sizeof buf,"#%02x%02x%02x",r,g,b);
        return std::string(buf);
    }
}

// Emit the Block-M "map" object: terrain mask, palette, cities, and the era
// frames (current state appended as the final "present-day" frame). Pure read.
static void exportMapSection(HexEngine& eng, std::ofstream& f){
    using jsonout::q; using mapout::writeRLE; using mapout::realmColorHex;
    const int W=eng.map->W, H=eng.map->H, N=eng.map->N();

    f << "  \"map\": {\n";
    f << "    \"w\": " << W << ", \"h\": " << H << ",\n";

    // --- terrain mask (0=ocean, 1=land), one shot, RLE ---
    {
        std::vector<uint8_t> land((size_t)N,0);
        for(int i=0;i<N;++i) land[i] = eng.map->isOcean(i)?0:1;
        f << "    \"terrain\": "; writeRLE(f, land); f << ",\n";
    }

    // --- realm colour palette: every state id that appears in any frame ---
    std::set<int> ids;
    for(auto& s: eng.ownerSnapshots) for(int16_t v: s.owner) if(v>=0) ids.insert((int)v);
    for(int v: eng.hexOwner) if(v>=0) ids.insert(v);                  // present-day frame
    f << "    \"realmColors\": {";
    { bool first=true;
      for(int id: ids){ if(!first) f<<", "; first=false;
          f << "\"" << id << "\": " << q(realmColorHex(id)); } }
    f << "},\n";

    // --- city network (founding/razing years let the viewer time their dots) ---
    f << "    \"cities\": [";
    { bool first=true;
      for(auto& c: eng.cities){
          if(c.hex<0 || c.hex>=N) continue;
          if(!first) f<<", "; first=false;
          int x=c.hex%W, y=c.hex/W;
          int razed = c.razed ? c.razedYear : -1;
          f << "{\"x\": " << x << ", \"y\": " << y
            << ", \"f\": " << c.founded << ", \"r\": " << razed
            << ", \"cap\": " << (c.capital?1:0)
            << ", \"pc\": " << (c.provinceCenter?1:0)
            << ", \"s\": " << c.stateId
            << ", \"n\": " << q(c.name) << "}";
      } }
    f << "],\n";

    // --- era frames + a final present-day frame ---
    f << "    \"frames\": [\n";
    for(size_t i=0;i<eng.ownerSnapshots.size();++i){ auto& s=eng.ownerSnapshots[i];
        f << "      {\"y\": " << s.year << ", \"key\": " << (s.key?1:0)
          << ", \"rle\": "; writeRLE(f, s.owner); f << "}";
        f << ",\n";
    }
    // present-day frame from the live map (year = total simulated length); a keyframe
    f << "      {\"y\": " << g_totalYears << ", \"key\": 1, \"rle\": "; writeRLE(f, eng.hexOwner); f << "}\n";
    f << "    ],\n";

    // --- trade routes (geometry for the "Маршруты" overlay) ---
    // Endpoints + a downsampled path (<=24 pts) so the viewer can draw curves
    // and tint maritime vs land. Display-only; does not affect simulation.
    f << "    \"routes\": [";
    { bool first=true;
      for(auto& r: eng.routes){
          if(r.path.size()<2) continue;
          int aHex=r.path.front(), bHex=r.path.back();
          if(aHex<0||aHex>=N||bHex<0||bHex>=N) continue;
          if(!first) f<<", "; first=false;
          int sev = r.active ? -1 : r.severedYear;
          f << "{\"a\": [" << (aHex%W) << ", " << (aHex/W) << "], "
            << "\"b\": [" << (bHex%W) << ", " << (bHex/W) << "], "
            << "\"sea\": " << (r.maritime?1:0) << ", "
            << "\"est\": " << r.established << ", "
            << "\"sev\": " << sev << ", "
            << "\"vol\": " << (int)std::lround(r.volume*100) << ", "
            << "\"name\": " << q(r.name) << ", "
            << "\"goods\": [";
          { bool gf=true; for(int g:r.goods){ if(!gf)f<<", "; gf=false; f<<q(goodNameExt(g)); } }
          f << "], \"path\": [";
          // downsample path to keep the JSON light on large maps
          size_t pn=r.path.size(); size_t stride = (pn>24)? (pn/24):1; bool pf=true;
          for(size_t k=0;k<pn;k+=stride){ int h=r.path[k]; if(h<0||h>=N) continue;
              if(!pf) f<<", "; pf=false; f << (h%W) << ", " << (h/W); }
          // always include the true endpoint
          if((pn-1)%stride!=0){ if(!pf) f<<", "; f << (bHex%W) << ", " << (bHex/W); }
          f << "]}";
      } }
    f << "],\n";

    // --- roads (infrastructure layer) for the "Дороги" overlay ---
    // Land roads (built by settled+ realms) + sea-ferry links via harbours when no
    // land path exists. Display-only. Same downsampled-path codec as routes.
    f << "    \"roads\": [";
    { bool first=true;
      for(auto& rd: eng.roads){
          if(rd.path.size()<2) continue;
          if(!first) f<<", "; first=false;
          f << "{\"sea\": " << (rd.sea?1:0) << ", \"int\": " << (rd.internal?1:0)
            << ", \"est\": " << rd.established << ", \"path\": [";
          size_t pn=rd.path.size(); size_t stride=(pn>24)?(pn/24):1; bool pf=true;
          for(size_t k=0;k<pn;k+=stride){ int h=rd.path[k]; if(h<0||h>=N) continue;
              if(!pf) f<<", "; pf=false; f << (h%W) << ", " << (h/W); }
          if((pn-1)%stride!=0){ int h=rd.path.back(); if(h>=0&&h<N){ if(!pf)f<<", "; f << (h%W) << ", " << (h/W);} }
          f << "]";
          // harbour nodes for sea-ferry roads (rendered as ports)
          if(rd.sea && rd.portA>=0 && rd.portB>=0)
              f << ", \"pA\": [" << (rd.portA%W) << ", " << (rd.portA/W) << "], \"pB\": ["
                << (rd.portB%W) << ", " << (rd.portB/W) << "]";
          f << "}";
      } }
    f << "],\n";

    // --- tribes (markers + territory) for the "Племена" overlay ---
    // Territory is an RLE of tribeIndexByHex (hex -> tribe index, -1 = none),
    // matching the same RLE codec as terrain/frames.
    f << "    \"tribes\": {\n";
    f << "      \"list\": [";
    { bool first=true;
      for(size_t ti=0; ti<eng.map->tribes.size(); ++ti){
          const auto& t = eng.map->tribes[ti];
          if(t.anchor<0||t.anchor>=N) continue;
          if(!first) f<<", "; first=false;
          f << "{\"id\": " << (int)ti
            << ", \"x\": " << (t.anchor%W) << ", \"y\": " << (t.anchor/W)
            << ", \"name\": " << q(t.name)
            << ", \"marine\": " << (t.marine?1:0)
            << ", \"mammoth\": " << (t.mammoth?1:0)
            << ", \"supplies\": [";
          for(size_t s=0;s<t.supplies.size();++s){ if(s) f<<", "; f << t.supplies[s]; }
          f << "]}";
      } }
    f << "],\n";
    f << "      \"territory\": ";
    { // build int16 territory layer from tribeIndexByHex (or empty if absent)
      std::vector<int16_t> terr((size_t)N, -1);
      if(!eng.map->tribeIndexByHex.empty())
          for(int i=0;i<N;++i) terr[i] = (int16_t)eng.map->tribeIndexByHex[i];
      writeRLE(f, terr);
    }
    f << "\n    }\n";
    f << "  }\n";
}

// "tone" of an era for the History tab (derived from its trigger keyword).
static const char* eraTone(const HexEngine::EraRec& e){
    if(!e.tone.empty()) return e.tone.c_str();
    const std::string& t=e.trigger;
    if(t.find("dark")!=std::string::npos||t.find("Long Night")!=std::string::npos) return "ominous";
    if(t.find("Golden")!=std::string::npos||t.find("Ascend")!=std::string::npos)   return "triumphal";
    if(t.find("Warring")!=std::string::npos||t.find("Strife")!=std::string::npos)  return "martial";
    if(t.find("Rebirth")!=std::string::npos) return "hopeful";
    return "neutral";
}

static const char* eraEnd(HexEngine& eng, size_t i){
    static char buf[16];
    int en = (i+1<eng.eras.size()) ? eng.eras[i+1].startYear-1 : g_totalYears;
    std::snprintf(buf,sizeof buf,"%d",en); return buf;
}

// Export the whole chronicle as machine-readable JSON (Block H1).
static void exportChronicleJson(HexEngine& eng, const std::string& path,
                                uint64_t seed, const std::string& mapPath,
                                const std::vector<int>& dates){
    std::ofstream f(path);
    if(!f){ fprintf(stderr,"could not open %s for writing\n", path.c_str()); return; }
    using jsonout::q; using jsonout::esc;
    f << "{\n";
    // ---- meta ----
    f << "  \"meta\": {"
      << "\"seed\": " << seed << ", "
      << "\"years\": " << g_totalYears << ", "
      << "\"map\": " << q(mapPath) << ", "
      << "\"width\": " << eng.map->W << ", \"height\": " << eng.map->H << ", "
      << "\"figures\": " << eng.figures.size() << ", "
      << "\"sites\": " << eng.sites.size() << ", "
      << "\"records\": " << eng.records.size() << ", "
      << "\"worldEvents\": " << eng.worldEventsTotal << ", "
      << "\"disasterDeaths\": " << eng.disasterDeaths << ", "
      << "\"refugeesMoved\": " << eng.refugeesMoved << ", "
      << "\"landsScorched\": " << eng.landsScorched << ", "
      << "\"citiesScorched\": " << eng.citiesScorched << ", "
      << "\"ruinsResettled\": " << eng.ruinsResettled << ", "
      << "\"director\": " << q(directorStyleName(eng.director.style)) << ", "
      << "\"directorReliefs\": " << eng.director.reliefBeats << ", "
      << "\"directorVetoes\": " << eng.director.cataclysmVetoes
      << "},\n";
    // ---- snapshot dates ----
    f << "  \"snapshotDates\": [";
    for(size_t i=0;i<dates.size();++i){ if(i) f<<", "; f<<dates[i]; }
    f << "],\n";
    // ---- eras (with tone) ----
    f << "  \"eras\": [\n";
    for(size_t i=0;i<eng.eras.size();++i){ auto& e=eng.eras[i];
        f << "    {\"start\": " << e.startYear << ", \"end\": " << eraEnd(eng,i)
          << ", \"name\": " << q(e.name) << ", \"trigger\": " << q(e.trigger)
          << ", \"tone\": " << q(eraTone(e)) << "}";
        f << (i+1<eng.eras.size()?",":"") << "\n";
    }
    f << "  ],\n";
    // ---- legendary figures ----
    f << "  \"figures\": [\n";
    bool firstFig=true;
    for(auto& fig: eng.figures){
        if(!fig.legendary && fig.deeds.empty()) continue;
        if(!firstFig) f << ",\n"; firstFig=false;
        std::string people = (fig.peopleId>=0 && fig.peopleId<(int)eng.peoples.size())
                             ? eng.peoples[fig.peopleId].race : "";
        f << "    {\"id\": " << fig.id << ", \"name\": " << q(fig.name)
          << ", \"title\": " << q(fig.title) << ", \"role\": " << q(fig.role)
          << ", \"people\": " << q(people)
          << ", \"birth\": " << fig.birthYear << ", \"death\": " << fig.deathYear
          << ", \"legendary\": " << (fig.legendary?"true":"false")
          << ", \"deeds\": [";
        for(size_t d=0;d<fig.deeds.size();++d){ if(d) f<<", "; f<<q(fig.deeds[d]); }
        f << "]}";
    }
    f << (firstFig?"":"\n") << "  ],\n";
    // ---- sites with their layered records (the live addRecord/recordsAt pipeline) ----
    f << "  \"sites\": [\n";
    bool firstSite=true;
    for(auto& st: eng.sites){
        auto recs = eng.recordsAt(st.id);
        if(recs.empty()) continue;          // only sites history actually remembers
        if(!firstSite) f << ",\n"; firstSite=false;
        f << "    {\"id\": " << st.id << ", \"name\": " << q(st.name)
          << ", \"kind\": " << q(st.kind) << ", \"founded\": " << st.founded
          << ", \"records\": [\n";
        for(size_t r=0;r<recs.size();++r){ const Record* rc=recs[r];
            f << "      {\"year\": " << rc->year
              << ", \"month\": " << rc->month << ", \"day\": " << rc->day
              << ", \"date\": " << q(calDate(rc->year,rc->month,rc->day))
              << ", \"category\": " << q(rc->category) << ", \"medium\": " << q(rc->medium)
              << ", \"figure\": " << rc->subjectFigure
              << ", \"state\": " << rc->subjectState
              << ", \"text\": " << q(rc->text) << "}"
              << (r+1<recs.size()?",":"") << "\n";
        }
        f << "    ]}";
    }
    f << (firstSite?"":"\n") << "  ],\n";
    // ---- world threats ----
    f << "  \"threats\": [\n";
    for(size_t i=0;i<eng.globalThreats.size();++i){ auto& g=eng.globalThreats[i];
        f << "    {\"name\": " << q(g.name) << ", \"kind\": " << q(g.kind)
          << ", \"start\": " << g.startYear << ", \"end\": " << g.endYear
          << ", \"defeated\": " << (g.defeated?"true":"false")
          << ", \"outcome\": " << q(g.outcome) << ", \"realmsDestroyed\": " << g.statesDestroyed
          << ", \"hostInitial\": " << g.hostInitial << ", \"hostSlain\": " << g.hostSlain
          << ", \"lieutenantsSlain\": " << g.generalsSlain << ", \"allianceFell\": " << g.coalitionFell
          << ", \"host\": [";
        for(size_t u=0;u<g.host.size();++u){ if(u) f<<", ";
            f << "{\"kind\": " << q(g.host[u].kind) << ", \"count\": " << g.host[u].count
              << ", \"slain\": " << g.host[u].slain << "}"; }
        f << "]}"
          << (i+1<eng.globalThreats.size()?",":"") << "\n";
    }
    f << "  ],\n";
    // ---- faiths ----
    f << "  \"faiths\": [\n";
    for(size_t i=0;i<eng.religions.size();++i){ auto& r=eng.religions[i];
        f << "    {\"name\": " << q(r.name) << ", \"founded\": " << r.birthYear
          << ", \"forgotten\": " << r.deathYear << ", \"dark\": " << (r.evil?"true":"false")
          << ", \"monotheist\": " << (r.monotheist?"true":"false") << "}"
          << (i+1<eng.religions.size()?",":"") << "\n";
    }
    f << "  ],\n";
    // ---- annals (летописи: своды учёных-хронистов) — Блок V/H стыковка -------
    // До правки своды печатались только в текст (printAnnal) и НЕ попадали в JSON,
    // а значит и во вьюер. Теперь экспортируем заголовок, держателей пера и сами
    // датированные записи — летопись становится частью машинной хроники.
    f << "  \"annals\": [\n";
    bool firstAnn=true;
    for(size_t i=0;i<eng.annals.size();++i){ auto& a=eng.annals[i];
        if(a.entries.empty()) continue;
        if(!firstAnn) f << ",\n"; firstAnn=false;
        int endY = a.endYear<0?g_totalYears:a.endYear;
        f << "    {\"title\": " << q(a.title)
          << ", \"start\": " << a.startYear << ", \"end\": " << endY
          << ", \"active\": " << (a.active?"true":"false")
          << ", \"authors\": [";
        for(size_t k=0;k<a.authors.size();++k){ if(k) f<<", ";
            f << "{\"name\": " << q(a.authors[k].name)
              << ", \"from\": " << a.authors[k].fromYear
              << ", \"to\": " << a.authors[k].toYear << "}"; }
        f << "], \"entries\": [\n";
        for(size_t e=0;e<a.entries.size();++e){
            f << "      {\"year\": " << a.entries[e].year
              << ", \"text\": " << q(a.entries[e].text) << "}"
              << (e+1<a.entries.size()?",":"") << "\n";
        }
        f << "    ]}";
    }
    f << (firstAnn?"":"\n") << "  ],\n";
    // ---- economic crises (модуль 06): голод/эмбарго/инфляция/истощение/коллапс --
    f << "  \"crises\": [\n";
    for(size_t i=0;i<eng.economy.crises.size();++i){ auto& c=eng.economy.crises[i];
        std::string who = (c.state>=0 && c.state<(int)eng.states.size())
                          ? eng.states[c.state].name : std::string("the world");
        f << "    {\"year\": " << c.year << ", \"kind\": " << q(c.kind)
          << ", \"state\": " << q(who) << ", \"severity\": " << c.severity
          << ", \"text\": " << q(c.text) << "}"
          << (i+1<eng.economy.crises.size()?",":"") << "\n";
    }
    f << "  ],\n";
    // ---- Block M: dynamic map over time (terrain, palette, cities, era frames) ----
    exportMapSection(eng, f);
    f << "}\n";
    f.close();
    printf("\n[history] exported chronicle.json -> %s "
           "(%zu eras, %zu sites with records, %zu figures, %zu records, %ld events)\n",
           path.c_str(), eng.eras.size(),
           [&]{ size_t n=0; for(auto&st:eng.sites) if(!eng.recordsAt(st.id).empty()) n++; return n; }(),
           eng.figures.size(), eng.records.size(), eng.worldEventsTotal);
}

// In-chronicle prose section: legends of the age + what famous sites remember
// (surfaces the Block-V events and the live Records pipeline; Block H text layer).
static void printLegendsAndSites(HexEngine& eng){
    // ---- legends of the age: a sample of the most storied figures ----
    std::vector<const Figure*> legends;
    for(auto& f: eng.figures) if(f.legendary && !f.deeds.empty()) legends.push_back(&f);
    std::stable_sort(legends.begin(),legends.end(),
        [](const Figure* a,const Figure* b){ return a->deeds.size()>b->deeds.size(); });

    printf("\n\n########################################################\n");
    printf(" LEGENDS & WONDERS OF THE AGE\n");
    printf("########################################################\n");
    printf("Across the years, the world remembers %zu figures and %zu deeds carved into "
           "%zu places; %ld notable events were recorded.\n",
           eng.figures.size(),
           [&]{ size_t n=0; for(auto&f:eng.figures) n+=f.deeds.size(); return n; }(),
           [&]{ size_t n=0; for(auto&st:eng.sites) if(!eng.recordsAt(st.id).empty()) n++; return n; }(),
           eng.worldEventsTotal);

    int shown=0;
    for(const Figure* f: legends){
        if(shown>=10) break;
        std::string people = (f->peopleId>=0 && f->peopleId<(int)eng.peoples.size())
                             ? eng.peoples[f->peopleId].race : "";
        printf("\n  %s %s%s (%s%s)\n", f->name.c_str(), f->title.c_str(),
               f->role.empty()?"":(", "+f->role).c_str(),
               people.empty()?"":people.c_str(),
               f->birthYear>0?(", b. "+std::to_string(f->birthYear)).c_str():"");
        for(size_t d=0; d<f->deeds.size() && d<3; ++d)
            printf("       %s\n", f->deeds[d].c_str());
        shown++;
    }
    if(shown==0) printf("  (the age left few named legends.)\n");

    // ---- what history remembers at famous sites (recordsAt — finally read) ----
    std::vector<const Site*> storied;
    for(auto& st: eng.sites) if(eng.recordsAt(st.id).size()>=2) storied.push_back(&st);
    std::stable_sort(storied.begin(),storied.end(),[&](const Site* a,const Site* b){
        return eng.recordsAt(a->id).size()>eng.recordsAt(b->id).size(); });

    if(!storied.empty()){
        printf("\n  WHAT HISTORY REMEMBERS AT FAMOUS PLACES:\n");
        int sShown=0;
        for(const Site* st: storied){
            if(sShown>=6) break;
            auto recs=eng.recordsAt(st->id);
            printf("    %s (%s) — %zu layers of history:\n",
                   st->name.empty()?"an unnamed place":st->name.c_str(),
                   st->kind.c_str(), recs.size());
            int rShown=0;
            for(const Record* r: recs){
                if(rShown>=4) break;
                printf("       [%s, %s] %s\n",
                       calDate(r->year,r->month,r->day).c_str(), r->medium.c_str(), r->text.c_str());
                rShown++;
            }
            sShown++;
        }
    }
}


// ===========================================================================
// REALM DOSSIER HELPERS (display-only — никогда не пишут в балансовые поля).
// «Чем живёт держава»: реалистичное население, армия и экономический профиль,
// выведенные из уже существующих величин. Детерминированы; на симуляцию не влияют.
// ===========================================================================

// Реалистичная численность населения (людей, для показа). Балансовое s.population —
// маленькое абстрактное число; здесь оно превращается в правдоподобную «голову»
// по территории и уровню развития: племя — тысячи, империя — миллионы. Только показ.
inline double displayPopulation(const HexEngine& eng, const State& s){
    return eng.realmSouls(s);   // single source of truth (engine medieval model)
}
inline std::string humanCount(double n){
    char b[48];
    if (n>=1e6){ snprintf(b,sizeof b,"%.1f million", n/1e6); }
    else if (n>=1e3){ snprintf(b,sizeof b,"%.0f thousand", n/1e3); }
    else { snprintf(b,sizeof b,"%.0f", n); }
    return b;
}
// Воинственность текущего монарха (0..1) из черт правящего дома.
inline double rulerBellicosity(const HexEngine& eng, const State& s){
    int d=s.royalDynastyId;
    if(d<0||d>=(int)eng.dynasties.size()||eng.dynasties[d].members.empty()) return 0.4;
    const Ruler& r=eng.dynasties[d].members.back();
    double amb=r.ambition/100.0, cru=r.cruelty/100.0;
    double e = (eng.states.empty()?0.0:s.ethos.militarism/100.0);
    return std::min(1.0, 0.25 + amb*0.45 + cru*0.25 + e*0.25);
}
// Армия державы (численность + характер) — реалистичная мобилизация от населения,
// модулируемая воинственностью правителя, внешней угрозой и силой государства.
struct ArmyView { long size; std::string character; };
inline ArmyView armyOf(const HexEngine& eng, const State& s){
    int activeWars=0; for(auto&w:eng.wars) if(w.active&&(w.attacker==s.id||w.defender==s.id)) activeWars++;
    bool darkness = const_cast<HexEngine&>(eng).activeGlobalThreat();
    double belli=rulerBellicosity(eng,s);
    bool existential = darkness || activeWars>=2;
    long size=eng.realmArmy(s, existential);              // engine medieval model
    std::string ch = belli>0.7 ? "a war-host kept ever ready"
                   : belli>0.5 ? "a standing host of fair size"
                   : belli>0.35? "a modest levy raised at need"
                   :             "a small guard, war shunned";
    if (darkness || activeWars>0) ch += ", now swollen by the press of war";
    return { size, ch };
}
// «Чем живёт держава»: что растит/добывает, что вывозит, что вынуждена ввозить.
inline std::string economicProfile(const HexEngine& eng, int sid){
    const State& s=eng.states[sid];
    if (sid>=(int)eng.economy.se.size() || !eng.economy.se[sid].live) return "";
    const StateEcon& e=eng.economy.se[sid];
    bool coastal=false; for(int h:s.hexes){ for(int nb:eng.map->neigh(h)) if(eng.map->isOcean(nb)){coastal=true;break;} if(coastal)break; }
    double coldCoast=false; if(coastal){ for(int h:s.hexes) if(eng.map->tempC[h]<6){ coldCoast=true; break; } }
    // mainstays: топ производимых товаров
    std::vector<std::pair<double,int>> prod;
    for(int g=1;g<15;++g) if(e.produce[g]>0.05) prod.push_back({e.produce[g],g});
    std::sort(prod.rbegin(),prod.rend());
    // импорт/экспорт по балансу produce-consume
    std::vector<int> imports, exports;
    for(int g=1;g<15;++g){
        double bal=e.produce[g]-e.consume[g];
        if (e.consume[g]>0.05 && bal < -0.10*std::max(0.1,e.consume[g])) imports.push_back(g);
        else if (e.produce[g]>0.20 && bal > 0.20*e.produce[g]) exports.push_back(g);
    }
    auto names=[&](std::vector<int>&v,int cap){ std::string o; int n=0;
        for(int g:v){ if(n>=cap)break; if(n)o+=", "; o+=goodName(g); n++; } return o; };
    std::string out;
    // что добывают/растят
    if(!prod.empty()){
        out += "lives by ";
        if(coastal && (prod[0].second==G_FISH || std::any_of(prod.begin(),prod.end(),
              [](auto&p){return p.second==G_FISH;})))
            out += coldCoast ? "the sea — fishing fleets and whalers — and " : "the sea and ";
        int n=0; for(auto&p:prod){ if(n>=3)break; if(n)out+=", "; out+=goodName(p.second); n++; }
        out += ".";
    }
    if(!exports.empty()) out += " It sells its surplus "+names(exports,3)+" abroad";
    if(!imports.empty()){
        out += (exports.empty()?" It must":", yet must");
        out += " buy in "+names(imports,3);
        // флавор: зерно у соседей, пряности/экзотика из-за моря
        bool grainImp=std::find(imports.begin(),imports.end(),(int)G_GRAIN)!=imports.end();
        bool spiceImp=std::find(imports.begin(),imports.end(),(int)G_SPICE)!=imports.end();
        if(grainImp) out += " (grain from its neighbours, for its soil is poor)";
        if(spiceImp) out += (grainImp?", and ":" ("), out += spiceImp&&!grainImp?"spices and exotica from overseas)":"";
        if(spiceImp&&grainImp) out += "spices from overseas";
    }
    out += ".";
    return out;
}
void printRealmDossiers(HexEngine& eng){
    // отобрать до 6 крупнейших живых держав
    std::vector<std::pair<double,int>> rank;
    for(auto&s:eng.states) if(s.ended<0) rank.push_back({(double)s.hexes.size()+s.power*0.1, s.id});
    std::sort(rank.rbegin(),rank.rend());
    if(rank.empty()) return;
    printf("\n  WHAT THE GREAT REALMS LIVE ON (population, trade and arms at the close):\n");
    int shown=0;
    for(auto&pr:rank){ if(shown>=6)break; const State& s=eng.states[pr.second];
        ArmyView a=armyOf(eng,s);
        double pop=displayPopulation(eng,s);
        std::string prof=economicProfile(eng,pr.second);
        const StateEcon* e = pr.second<(int)eng.economy.se.size()? &eng.economy.se[pr.second]:nullptr;
        printf("    [%s] — %s souls. %s\n", s.name.c_str(), humanCount(pop).c_str(),
               prof.empty()? "Its ledgers are lost to us." : prof.c_str());
        printf("        Treasury %.0f, %d trade partner(s); lifetime tolls %.0f. Army: %s — %s.\n",
               s.treasury, (int)s.tradePartners.size(), s.tollIncome,
               humanCount((double)a.size).c_str(), a.character.c_str());
        (void)e;
        shown++;
    }
}


// ===========================================================================
// SNAPSHOT
// ===========================================================================
struct PowerRow {
    std::string name, govWord, rulerName, rulerArch, dynName, race;
    std::string faith; bool faithEvil=false;
    bool savage=false;
    int hexes, cities, reign, age;
    double population, power;
    bool isColony, atWar, foremost;
    std::string foeName, motherName;
    int tradePartners;
    double tollIncome=0;
    double nobleLoyalty=60; int nobleCount=0;
};
struct Snapshot {
    int year; std::string era;
    int alive, totalHex, cities, colonies;
    int tribal, settled, feudal, imperial;
    int activeWars, activeRoutes, activeTreaties, alliances;
    int faiths;                 // living faiths at this moment
    double avgInflation=1.0; int activeMerchants=0; int faminesSoFar=0;
    std::string hungriest; double hungriestDeficit=0;
    int landHex=0, ownedHex=0, harshFree=0; double fertOwned=0, fertWild=0;
    std::vector<PowerRow> top;
};

static int liveCities(HexEngine& e, State& s){
    int n=0; for(int cid:s.cityIds) if(!e.cities[cid].razed) n++; return n;
}
static const char* govWord(State& s){
    if (s.isColony) return "colony";
    switch(s.devLevel){
        case DEV_TRIBAL:   return "tribe";
        case DEV_CHIEFDOM: return "chiefdom";
        case DEV_SETTLED:  return "city-state";
        case DEV_FEUDAL:   return "kingdom";
        default:           return "empire";
    }
}
static Snapshot takeSnapshot(HexEngine& e){
    Snapshot s; s.year=e.year;
    s.era = e.eras.empty()? "—" : e.eras.back().name;
    s.alive=s.totalHex=s.cities=s.colonies=0;
    s.tribal=s.settled=s.feudal=s.imperial=0; s.faiths=0;
    for(auto&r:e.religions) if(r.deathYear<0 && r.followerStates>0) s.faiths++;
    std::vector<int> ids; double maxPow=0;
    for (auto& st : e.states) if(st.ended<0){
        s.alive++; s.totalHex+=st.hexes.size();
        if(st.isColony)s.colonies++;
        if(st.devLevel<=DEV_CHIEFDOM)s.tribal++; else if(st.devLevel==DEV_SETTLED)s.settled++;
        else if(st.devLevel==DEV_FEUDAL)s.feudal++; else s.imperial++;
        ids.push_back(st.id); maxPow=std::max(maxPow,st.power);
    }
    for (auto& c : e.cities) if(!c.razed) s.cities++;
    s.activeWars=0; for(auto&w:e.wars) if(w.active)s.activeWars++;
    s.activeRoutes=0; for(auto&r:e.routes) if(r.active)s.activeRoutes++;
    s.activeTreaties=0; s.alliances=0;
    for(auto&t:e.treaties){ if(t.active&&!t.broken)s.activeTreaties++;
        if(t.kind==Treaty::Alliance&&!t.broken)s.alliances++; }
    std::sort(ids.begin(),ids.end(),
        [&](int a,int b){return e.states[a].hexes.size()>e.states[b].hexes.size();});
    // ★ экономический срез на момент снимка
    {
        auto es = e.economy.stats(e);
        s.avgInflation = es.avgInflation;
        s.activeMerchants = es.activeMerchants;
        s.faminesSoFar = es.famines;
        for (int id : ids){
            if (id>=(int)e.economy.se.size()) continue;
            double def = -e.economy.se[id].foodBalance;
            if (def > s.hungriestDeficit){ s.hungriestDeficit=def; s.hungriest=e.states[id].name; }
        }
    }
    int show=std::min((size_t)6, ids.size());
    for (int k=0;k<show;++k){
        State& st=e.states[ids[k]];
        PowerRow r;
        r.name=st.name; r.govWord=govWord(st);
        r.hexes=(int)st.hexes.size(); r.cities=liveCities(e,st);
        r.population=st.population; r.power=st.power;
        r.age=e.year-st.founded; r.isColony=st.isColony;
        r.race = (st.dominantPeople>=0 && st.dominantPeople<(int)e.peoples.size())
                 ? e.peoples[st.dominantPeople].race : "?";
        r.savage = isSavageRace(r.race);
        r.foremost=(st.power>=maxPow-1e-9);
        r.tradePartners=(int)st.tradePartners.size();
        r.tollIncome=st.tollIncome;
        r.nobleLoyalty=st.nobleLoyaltyAvg; r.nobleCount=(int)st.nobleIds.size();
        if(st.religionId>=0 && st.religionId<(int)e.religions.size()){
            r.faith=e.religions[st.religionId].name; r.faithEvil=e.religions[st.religionId].evil; }
        Dynasty& d=e.dynById(st.royalDynastyId);
        if(!d.members.empty()){ Ruler& ru=d.members.back();
            r.rulerName=ru.name; r.rulerArch=ru.archetype; r.dynName=d.name;
            r.reign=std::max(0,e.year-ru.reignStart); }
        else { r.rulerName="(none)"; r.reign=0; }
        r.atWar=false;
        for(auto&w:e.wars) if(w.active&&(w.attacker==st.id||w.defender==st.id)){
            r.atWar=true; int foe=(w.attacker==st.id?w.defender:w.attacker);
            r.foeName=e.states[foe].name; break; }
        if(st.isColony && st.motherland>=0) r.motherName=e.states[st.motherland].name;
        s.top.push_back(r);
    }
    // --- land usage: claimed realms vs neutral wilderness, and terrain quality ---
    if(e.map){ auto&m=*e.map; double fo=0,fw=0; int no=0,nw=0;
        for(int i=0;i<m.N();++i){ if(!m.isLand(i))continue; s.landHex++;
            bool owned = i<(int)e.hexOwner.size() && e.hexOwner[i]>=0;
            double met = std::max(0.0,m.meters(i)), f=m.fertility[i], t=m.tempC[i];
            if(owned){ s.ownedHex++; fo+=f; no++; }
            else { fw+=f; nw++;
                if(f<0.08 || met>3000 || t<-8) s.harshFree++; }
        }
        s.fertOwned = no? fo/no : 0; s.fertWild = nw? fw/nw : 0;
    }
    return s;
}
static void printSnapshot(Snapshot& snap){
    printf("\n========================================================\n");
    printf(" YEAR %d — STATE OF THE WORLD\n", snap.year);
    printf("========================================================\n");
    printf("Era: %s\n", snap.era.c_str());
    printf("%d realms stand (%d empires, %d feudal, %d settled, %d tribal; %d colonies).\n",
        snap.alive, snap.imperial, snap.feudal, snap.settled, snap.tribal, snap.colonies);
    printf("%d cities, %d active wars, %d trade routes, %d treaties (%d alliances), %d living faiths.\n",
        snap.cities, snap.activeWars, snap.activeRoutes, snap.activeTreaties, snap.alliances, snap.faiths);
    double warIntensity = snap.alive>0? (double)snap.activeWars/snap.alive : 0;
    const char* mood =
        snap.activeWars==0 ? "An uneasy peace blankets the world." :
        warIntensity>0.5 ? "The age is consumed by widespread war." :
        warIntensity>0.25 ? "War smoulders across several frontiers." :
        "The powers are largely at peace, with isolated conflicts.";
    const char* trade =
        snap.activeRoutes>snap.alive ? " Trade flows thickly between the realms." :
        snap.activeRoutes>0 ? " A handful of trade routes bind the powers." :
        " Commerce between realms is scarce.";
    printf("\n%s%s\n", mood, trade);
    // ★ экономическая строка снимка
    {
        const char* infl = snap.avgInflation>1.3? "prices are soaring" :
                           snap.avgInflation>1.1? "prices creep upward" :
                           snap.avgInflation<0.9? "prices have fallen" : "coin holds its value";
        printf("Economy: %s; %d merchants ply the roads; %d famines have struck so far.",
            infl, snap.activeMerchants, snap.faminesSoFar);
        if (!snap.hungriest.empty() && snap.hungriestDeficit>1.0)
            printf(" [%s] goes hungry this year.", snap.hungriest.c_str());
        printf("\n");
    }
    if(snap.landHex>0){
        double pct = 100.0*snap.ownedHex/snap.landHex;
        printf("Land: %.0f%% of land is claimed by realms; %d%% is neutral wilderness "
               "(%d harsh tiles — ice/desert/peaks — left unclaimed). "
               "Settled land is %.0f%% more fertile than the wilds.\n",
               pct, (int)(100-pct), snap.harshFree,
               snap.fertWild>0? 100.0*(snap.fertOwned-snap.fertWild)/snap.fertWild : 0.0);
    }
    printf("\nDOMINANT POWERS:\n");
    for (size_t k=0;k<snap.top.size();++k){
        PowerRow& r=snap.top[k];
        printf("  %zu. %-34s  %s, %d lands, %d cities, pop %.0f\n",
            k+1, r.name.c_str(), r.govWord.c_str(), r.hexes, r.cities, r.population);
        printf("       %s%s-ruled; ruler: %s %s (%s), reigning %d yr%s\n",
            r.race.c_str(), r.savage?" (savage)":"",
            r.rulerName.c_str(), r.rulerArch.c_str(), r.dynName.c_str(),
            r.reign, r.reign==1?"":"s");
        std::string tags;
        if (r.foremost) tags+="the foremost power; ";
        if (!r.faith.empty()) tags+="follows "+r.faith+(r.faithEvil?" (dark)":"")+"; ";
        if (r.atWar) tags+="at war with "+r.foeName+"; ";
        if (r.isColony && !r.motherName.empty()) tags+="colony of "+r.motherName+"; ";
        if (r.tradePartners>0) tags+=std::to_string(r.tradePartners)+" trade partners; ";
        if (r.tollIncome>20) tags+="grown rich on transit tolls; ";
        if (r.nobleCount>0){
            tags += (r.nobleLoyalty>=62? "loyal nobility" :
                     r.nobleLoyalty>=42? "restive nobility" :
                     r.nobleLoyalty>=25? "disloyal, scheming magnates" :
                                         "rebellious magnates");
            tags += "; ";
        }
        if (r.age>800) tags+="an ancient realm; ";
        else if (r.age<150) tags+="a young and rising power; ";
        if (!tags.empty()){ tags.pop_back(); tags.pop_back();
            printf("       %s.\n", tags.c_str()); }
    }
}

// ===========================================================================
// ANALYSIS HELPERS (genealogy / annal) — reused
// ===========================================================================
struct YearStat { int alive=0, wars=0, hexes=0, cities=0, routes=0, darkAge=0, threat=0; double maxPow=0; };

static std::string succLabel(HexEngine& e, int prevG, int curG){
    if (prevG<0||curG<0) return "founder";
    if (e.kin[curG].fatherGid==prevG || e.kin[curG].motherGid==prevG)
        return e.kin[curG].sex? "daughter of the last" : "son of the last";
    std::string r=kinRelation(e.kin, curG, prevG);
    if (r.empty()) return "of the house";
    if (r=="father"||r=="mother") return "parent of the last";
    return r+" of the last";
}
static void printDynasty(HexEngine& e, int dynId, const char* realmName){
    if (dynId<0 || dynId>=(int)e.dynasties.size()) return;
    Dynasty& d=e.dynasties[dynId];
    printf("\n\n########################################################\n");
    printf(" GENEALOGY — the royal line of %s\n", d.name.c_str());
    printf("########################################################\n");
    printf("The house that holds %s. %d sovereigns of the blood across the ages.\n\n",
           realmName, (int)d.members.size());
    int n=(int)d.members.size();
    auto printReign=[&](int i){
        Ruler& r=d.members[i]; int g=r.gid;
        int bs = e.kin[g>=0?g:0].reignStart>=0? e.kin[g].reignStart : r.reignStart;
        int be = (g>=0)? e.kin[g].reignEnd : -1;
        std::string span = std::to_string(bs)+"-"+(be<0?std::string("now"):std::to_string(be));
        std::string rel = succLabel(e, i>0?d.members[i-1].gid:-1, g);
        std::string spouse;
        if (g>=0 && e.kin[g].spouseGid>=0){
            int sp=e.kin[g].spouseGid; spouse=" m. "+e.kin[sp].name;
            int sd=e.kin[sp].dynastyId;
            if (sd>=0 && sd!=dynId && sd<(int)e.dynasties.size())
                spouse += " of "+e.dynasties[sd].name;
        }
        int kids = (g>=0)? (int)e.kin[g].childGids.size() : 0;
        printf("  %-22s %s  [%s] %s (%d heirs)%s\n",
            r.name.c_str(), ("the "+r.archetype.substr(r.archetype.find(' ')==std::string::npos?0:r.archetype.find(' ')+1)).c_str(),
            span.c_str(), rel.c_str(), kids, spouse.c_str());
    };
    int head=std::min(n,9), tailStart=std::max(head,n-6);
    for(int i=0;i<head;++i) printReign(i);
    if (tailStart>head) printf("       ... %d sovereigns omitted ...\n", tailStart-head);
    for(int i=tailStart;i<n;++i) printReign(i);
}
static void printAnnal(HexEngine& e, const std::vector<int>& dates){
    int best=-1; int bestLen=-1;
    for (size_t i=0;i<e.annals.size();++i){ auto&a=e.annals[i];
        int span=(a.endYear<0?g_totalYears:a.endYear)-a.startYear;
        if (span>bestLen){bestLen=span;best=(int)i;} }
    if (best<0) return;
    Annal& a=e.annals[best];
    int endY=a.endYear<0?g_totalYears:a.endYear;
    printf("\n\n########################################################\n");
    printf(" A CHRONICLE OF THE AGE — \"%s\"\n", a.title.c_str());
    printf("########################################################\n");
    printf("Kept across %d years (%d-%d) by %d successive hands%s.\n",
        endY-a.startYear, a.startYear, endY, (int)a.authors.size(),
        a.active?", and still written":"");
    int shownAuthors=std::min((size_t)4,a.authors.size());
    for(int i=0;i<shownAuthors;++i){ auto&au=a.authors[i];
        printf("   scribe: %-22s (%d-%s)\n", au.name.c_str(), au.fromYear,
            au.toYear<0?"...":std::to_string(au.toYear).c_str()); }
    if ((int)a.authors.size()>shownAuthors) printf("   ... and %d more hands ...\n",(int)a.authors.size()-shownAuthors);
    auto nearest=[&](int yr)->int{ int b=-1,bd=1<<30;
        for(size_t i=0;i<a.entries.size();++i){ int dd=std::abs(a.entries[i].year-yr);
            if(dd<bd){bd=dd;b=(int)i;} } return b; };
    int N=(int)a.entries.size(); std::vector<int> picks; int want=16;
    for(int i=0;i<want && N>0;++i) picks.push_back((int)((long)i*(N-1)/std::max(1,want-1)));
    for(int dt:dates){ if(dt>=a.startYear&&dt<=endY){ int idx=nearest(dt); if(idx>=0) picks.push_back(idx); } }
    std::sort(picks.begin(),picks.end()); picks.erase(std::unique(picks.begin(),picks.end()),picks.end());
    printf("\n   — entries across the years —\n");
    int last=-1;
    for(int idx:picks){ if(idx==last||idx<0||idx>=N)continue; last=idx;
        printf("   %4d  %s\n", a.entries[idx].year, a.entries[idx].text.c_str()); }
}

// ===========================================================================
// MAIN — flexible CLI
// ===========================================================================
int main(int argc,char**argv){
    if (argc<3){
        fprintf(stderr,
          "usage: %s <map.world> <seed> [DATES...] [--years N] [--random K] [--range LO HI]\n"
          "                 [--export-json FILE] [--map-interval N]\n"
          "  seed 0 = random (resolved seed is printed).\n"
          "  --map-interval N: political-map snapshot every N years (default 50; with --export-json).\n"
          "  e.g. %s world_medium.world 7 1200 2800 4100\n"
          "       %s world_medium.world 0 --years 10000 --random 5\n",
          argv[0],argv[0],argv[0]);
        return 1;
    }
    std::string mapPath = argv[1];
    uint64_t seed = std::strtoull(argv[2],nullptr,10);

    std::vector<int> dates;
    int optYears=-1, optRandom=-1, rangeLo=-1, rangeHi=-1, mapInterval=50;
    std::string exportJsonPath;
    for(int i=3;i<argc;++i){
        if(!std::strcmp(argv[i],"--years") && i+1<argc) optYears=std::atoi(argv[++i]);
        else if(!std::strcmp(argv[i],"--random") && i+1<argc) optRandom=std::atoi(argv[++i]);
        else if(!std::strcmp(argv[i],"--range") && i+2<argc){ rangeLo=std::atoi(argv[++i]); rangeHi=std::atoi(argv[++i]); }
        else if(!std::strcmp(argv[i],"--export-json") && i+1<argc) exportJsonPath=argv[++i];
        else if(!std::strcmp(argv[i],"--map-interval") && i+1<argc) mapInterval=std::atoi(argv[++i]);
        else dates.push_back(std::atoi(argv[i]));
    }
    if (seed==0){ std::random_device rd; seed=((uint64_t)rd()<<32)^rd(); if(!seed)seed=1; }

    // Resolve total years: --years > explicit max date > range hi > default 5000.
    int maxDate=0; for(int d:dates) maxDate=std::max(maxDate,d);
    if(optYears>0)        g_totalYears=optYears;
    else if(maxDate>0)    g_totalYears=maxDate;
    else if(rangeHi>0)    g_totalYears=rangeHi;
    else                  g_totalYears=5000;

    // Random dates (reproducible from the seed) if requested or if none given.
    if(optRandom<0 && dates.empty()) optRandom=3;     // sensible default
    if(optRandom>0){
        RNG dr(seed ^ 0xDA7E5EEDULL);
        int lo = rangeLo>0?rangeLo:std::max(1,g_totalYears/20);
        int hi = rangeHi>0?rangeHi:g_totalYears;
        if(hi<=lo) hi=lo+1;
        for(int i=0;i<optRandom;++i) dates.push_back(dr.range(lo,hi));
    }
    std::sort(dates.begin(),dates.end());
    dates.erase(std::unique(dates.begin(),dates.end()),dates.end());
    // ensure we simulate far enough to capture the latest snapshot
    for(int d:dates) g_totalYears=std::max(g_totalYears,d);

    WorldMap m;
    try { m=WorldMap::load(mapPath); }
    catch(std::exception&e){ fprintf(stderr,"map load: %s\n",e.what()); return 1; }

    printf("PROCEDURAL CHRONICLE TEST — %d years\n", g_totalYears);
    printf("map: %s (%dx%d)   seed: %llu\n", mapPath.c_str(), m.W, m.H,
           (unsigned long long)seed);
    { std::string ds; for(size_t i=0;i<dates.size();++i){ if(i)ds+=", "; ds+=std::to_string(dates[i]); }
      printf("snapshot dates: %s\n", ds.empty()?"(none)":ds.c_str()); }

    HexEngine eng(seed, &m);
    // M3: regular political-map snapshots only when exporting JSON (the viewer's
    // smooth border animation reads them). Off otherwise → no extra memory, and
    // stdout stays byte-identical for the determinism audit.
    eng.mapSnapInterval = exportJsonPath.empty() ? 0 : std::max(0, mapInterval);
    eng.seedPeoples();

    std::vector<Snapshot> snaps;
    std::vector<YearStat> timeline; timeline.reserve(g_totalYears);
    struct Peak { int stateId; double power; int year; };
    std::map<int,Peak> peakOf;

    for (int y=0; y<g_totalYears; ++y){
        eng.tick();
        YearStat ys;
        for(auto&s:eng.states) if(s.ended<0){ ys.alive++; ys.hexes+=s.hexes.size();
            ys.maxPow=std::max(ys.maxPow,s.power);
            if((s.darkAgeUntil>=0 && eng.year<s.darkAgeUntil) ||
               (eng.worldDarkUntil>=0 && eng.year<eng.worldDarkUntil)) ys.darkAge++;
            auto it=peakOf.find(s.id);
            if(it==peakOf.end()||s.power>it->second.power) peakOf[s.id]={s.id,s.power,eng.year}; }
        for(auto&w:eng.wars) if(w.active)ys.wars++;
        for(auto&c:eng.cities) if(!c.razed)ys.cities++;
        for(auto&r:eng.routes) if(r.active)ys.routes++;
        for(auto&g:eng.globalThreats) if(!g.defeated)ys.threat++;
        timeline.push_back(ys);
        for(int dd:dates) if(eng.year==dd){ snaps.push_back(takeSnapshot(eng)); }
    }

    for (auto& sn : snaps) printSnapshot(sn);

    // ===================== THE AGES OF THE WORLD ==========================
    printf("\n\n########################################################\n");
    printf(" THE AGES OF THE WORLD — %d YEARS OF HISTORY\n", g_totalYears);
    printf("########################################################\n");
    printf("\nNamed eras, as the chroniclers would reckon them:\n");
    for(size_t i=0;i<eng.eras.size();++i){
        int st=eng.eras[i].startYear;
        int en=(i+1<eng.eras.size())?eng.eras[i+1].startYear-1:g_totalYears;
        printf("  %5d-%-5d  %-30s (%s)\n", st, en,
            eng.eras[i].name.c_str(), eng.eras[i].trigger.c_str());
    }

    // per-bin statistical timeline (auto-scaled bin width)
    auto avg=[&](int a,int b,std::function<double(const YearStat&)> f){
        double s=0;int n=0; for(int y=a;y<b&&y<(int)timeline.size();++y){s+=f(timeline[y]);n++;}
        return n?s/n:0; };
    int binW = g_totalYears<=2500?100 : g_totalYears<=6000?200 : g_totalYears<=12000?250 : 500;
    printf("\nStatistical timeline (per %d years): A=realms W=avg-wars C=cities T=routes D=darkage !=threat\n", binW);
    for (int c=0;c<g_totalYears;c+=binW){
        double a=avg(c,c+binW,[](const YearStat&y){return y.alive;});
        double w=avg(c,c+binW,[](const YearStat&y){return y.wars;});
        double ci=avg(c,c+binW,[](const YearStat&y){return (double)y.cities;});
        double t=avg(c,c+binW,[](const YearStat&y){return (double)y.routes;});
        double dk=avg(c,c+binW,[](const YearStat&y){return (double)y.darkAge;});
        double th=avg(c,c+binW,[](const YearStat&y){return (double)y.threat;});
        double warShare = a>0? w/a : 0;
        const char* tag =
            th>0.25 ? "dark-lord risen" :
            dk>a*0.4 ? "dark age" :
            warShare<0.15 ? "long peace" :
            warShare>0.6 ? "total war" :
            a<8 ? "consolidation" :
            t>a*1.2 ? "commerce" :
            warShare>0.4 ? "strife" : "balance";
        char bar[40]; int bl=std::min(30,(int)(warShare*40)); for(int i=0;i<bl;++i)bar[i]='#'; bar[bl]=0;
        printf("  %5d-%-5d  A=%4.1f W=%4.1f C=%5.0f T=%4.1f D=%4.1f !=%3.1f  %-16s %s\n",
            c,c+binW-1,a,w,ci,t,dk,th,tag,bar);
    }

    // ===================== OVER THE AGES ==================================
    int everStates=(int)eng.states.size(), fell=0; for(auto&s:eng.states) if(s.ended>=0)fell++;
    int totalWars=(int)eng.wars.size(), longWars=0, maxWar=0;
    for(auto&w:eng.wars){ int d=(w.endYear<0?g_totalYears:w.endYear)-w.startYear;
        if(d>40)longWars++; if(d>maxWar)maxWar=d; }
    int razed=0,sacked=0; for(auto&c:eng.cities){if(c.razed)razed++;if(c.sacked)sacked++;}
    int totalExp=(int)eng.expeditions.size(),colonies=0,circ=0;
    for(auto&e:eng.expeditions){ if(e.kind==Expedition::Colonize&&e.success)colonies++;
        if(e.kind==Expedition::Circumnavigate&&e.success)circ++; }
    int totalRoutes=(int)eng.routes.size();
    int betrayals=0; for(auto&t:eng.treaties) if(t.broken)betrayals++;

    printf("\nOVER %d YEARS:\n", g_totalYears);
    printf("  %d realms rose and %d of them fell. %d stand at the end.\n",
        everStates, fell, everStates-fell);
    printf("  %d wars were fought; %d lasted over 40 years (longest: %d years).\n",
        totalWars, longWars, maxWar);
    printf("  %d cities were sacked and %d razed to ruins across the ages.\n", sacked, razed);
    printf("  %d expeditions set out: %d founded colonies, %d circumnavigated the world.\n",
        totalExp, colonies, circ);
    printf("  %d trade routes were established; %d treaties were betrayed.\n",
        totalRoutes, betrayals);
    {
        // T2: транзит и пошлины — кто разбогател на чужой торговле и сколько войн
        // вспыхнуло за торговые узлы.
        int richest=-1; double rb=0;
        for(auto&s:eng.states) if(s.tollIncome>rb){rb=s.tollIncome; richest=s.id;}
        if(eng.tollRevenue>0){
            printf("  transit tolls: %ld levies skimmed %.0f wealth from passing trade across the ages",
                   eng.tollsCollected, eng.tollRevenue);
            if(richest>=0)
                printf(" (richest on transit: [%s], %.0f)", eng.states[richest].name.c_str(), rb);
            printf(".\n");
            printf("  %ld wars were fought over control of a toll-rich trade node.\n", eng.tradeNodeWars);
        }
    }
    {
        // ARIST: аристократия — сколько домов возникло, мятежей, и где знать всех мятежнее
        if(eng.nobleHousesEver>0){
            int restless=-1; double lowest=101;
            for(auto&s:eng.states){ if(s.ended>=0||s.nobleIds.empty())continue;
                if(s.nobleLoyaltyAvg<lowest){lowest=s.nobleLoyaltyAvg; restless=s.id;} }
            printf("  %ld noble houses held the realms' provinces; %ld times the magnates rose and cast down a throne",
                   eng.nobleHousesEver, eng.nobleRevolts);
            if(restless>=0 && lowest<45)
                printf(" (most rebellious court: [%s], loyalty %.0f)", eng.states[restless].name.c_str(), lowest);
            printf(".\n");
        }
    }

    // ----- HARSH FRONTIER AUDIT (does development unlock harsh-but-rich land?) -----
    {
        long hd=eng.harshClaimsDev, ht=eng.harshClaimsTribe;
        printf("\n  HARSH FRONTIER over the ages (ice/desert/peaks settled by peaceful expansion):\n");
        printf("    %ld harsh tiles were claimed — %ld by developed realms, %ld by tribes/chiefdoms.\n",
               hd+ht, hd, ht);
        printf("    of them %ld were resource-rich tiles taken for their wealth (avg deposit value %.1f).\n",
               eng.harshRichN, eng.harshRichN? eng.harshRichClaims/eng.harshRichN : 0.0);
        if (eng.tribalResourceClaims>0)
            printf("    %ld of the harsh claims were prized lodes (gold/gems/rare ore) seized by "
                   "tribes reaching beyond their easy lands.\n", eng.tribalResourceClaims);
        if (eng.strategicCorridorClaims>0)
            printf("    %ld harsh tiles were seized to command trade corridors — passes, fords and "
                   "oases astride the caravan roads, held for their tolls.\n", eng.strategicCorridorClaims);
    }

    // ----- RESILIENCE (do realms recover after wars / famines / dark ages?) -----
    {
        long rec=eng.popRecoveries, col=eng.popCollapses, fin=eng.popFinishedOff;
        printf("\n  RESILIENCE OF REALMS (after deep slumps from war/famine):\n");
        printf("    %ld realms slumped below half their peak and recovered past 80%%.\n", rec);
        printf("    %ld lingered in the slump for 50+ years and never recovered.\n", col);
        printf("    %ld were finished off (conquered/devoured) within 50 years of slumping.\n", fin);
        if(rec+col>0)
            printf("    recovery rate among realms given the chance (not soon conquered): %.0f%%.\n",
                   100.0*rec/(rec+col));
        long sb=eng.slumpByBlood, sl=eng.slumpByLand;
        if(sb+sl>0)
            printf("    of those slumps: %ld were bled white (lost their people to war), %ld were dispossessed (lost their lands).\n", sb, sl);
    }

    // ----- GREAT WARS AND THEIR CAUSES (causes are read from the hex map) -----
    {
        auto reasonOf=[](const std::string&c)->const char*{
            if(c=="fertile-valley")return "for the fertile valleys of the frontier";
            if(c=="gold")           return "to seize the gold and ore of the borderlands";
            if(c=="river-trade")    return "for control of the river trade";
            if(c=="trade-route")    return "to seize a toll-rich trade node";
            if(c=="religious")      return "as a war of faith";
            if(c=="raid")           return "in a savage raid for plunder and slaves";
            if(c=="purge")          return "as a crusade to scour the dark folk from the land";
            if(c=="revenge")        return "to avenge old wrongs";
            if(c=="betrayal")       return "in a sudden treacherous strike";
            if(c=="reclaim")        return "to reclaim lost lands";
            return "of naked conquest";
        };
        int resGold=0,resVale=0,resRiver=0,resNode=0,relW=0,raceW=0,revW=0,betW=0,recW=0,conqW=0;
        for(auto&w:eng.wars){ const std::string&c=w.casus;
            if(c=="gold")resGold++; else if(c=="fertile-valley")resVale++; else if(c=="river-trade")resRiver++;
            else if(c=="trade-route")resNode++;
            else if(c=="religious")relW++; else if(c=="raid"||c=="purge")raceW++; else if(c=="revenge")revW++;
            else if(c=="betrayal")betW++; else if(c=="reclaim")recW++; else conqW++; }
        int resTotal=resGold+resVale+resRiver+resNode;
        printf("\n  WHY THE WARS WERE FOUGHT (casus belli, drawn from the map):\n");
        printf("    resource wars %d  (gold/ore %d, fertile valleys %d, river trade %d, trade nodes %d)\n",
               resTotal,resGold,resVale,resRiver,resNode);
        printf("    wars of faith %d | race wars (raid/purge) %d | vengeance %d | "
               "betrayal %d | reclamation %d | plain conquest %d\n",
               relW,raceW,revW,betW,recW,conqW);
        struct WS{ const War*w; long score; };
        std::vector<WS> ws;
        for(auto&w:eng.wars){ int dur=(w.endYear<0?g_totalYears:w.endYear)-w.startYear;
            long sc=(long)dur*3 + w.battles*2 + w.hexesTaken + (w.citiesSacked+w.citiesRazed)*4 + w.intensity/10;
            ws.push_back({&w,sc}); }
        std::sort(ws.begin(),ws.end(),[](const WS&a,const WS&b){return a.score>b.score;});
        printf("\n  THE GREATEST WARS OF THE AGE:\n");
        int shown=0;
        for(auto&e:ws){ if(shown>=8)break; const War*w=e.w;
            if(w->attacker<0||w->defender<0)continue;
            int dur=(w->endYear<0?g_totalYears:w->endYear)-w->startYear;
            const std::string&an=eng.states[w->attacker].name, &bn=eng.states[w->defender].name;
            std::string ey = w->endYear<0? std::string("now") : std::to_string(w->endYear);
            std::string flare = w->lullCount>0? (" (flared up "+std::to_string(w->lullCount)+"x)") : std::string();
            printf("   %d-%s  [%s] vs [%s] %s\n", w->startYear, ey.c_str(),
                   an.c_str(), bn.c_str(), reasonOf(w->casus));
            printf("        %d yrs, %d battles, %d lands taken, %d cities sacked/%d razed; %s%s\n",
                   dur, w->battles, w->hexesTaken, w->citiesSacked, w->citiesRazed,
                   w->outcome.empty()?"ongoing":w->outcome.c_str(), flare.c_str());
            shown++;
        }
    }

    // ----- economy (★ модуль экономики) -----
    {
        auto es = eng.economy.stats(eng);
        printf("  ECONOMY: %d famines, %d price-revolutions, %d embargoes, %d mines exhausted; "
               "%d world economic collapses.\n",
            es.famines, es.inflations, es.embargoes, es.depletions, eng.economy.worldCollapses);
        int princesEver=0; for(auto&m:eng.economy.merchants) if(m.prince) princesEver++;
        printf("  %d merchant princes rose to fortune; %d merchants still ply the roads "
               "(avg inflation now %.2f).\n",
            princesEver, es.activeMerchants, es.avgInflation);
    }

    int totalCat=(int)eng.cataclysms.size(), fantasyCat=0, natCat=0;
    for(auto&c:eng.cataclysms){ if(c.fantasy)fantasyCat++; else natCat++; }
    int totalThreats=(int)eng.globalThreats.size();
    int triumphant=0,costly=0,pyrrhic=0,catastrophic=0,apocalyptic=0,threatKills=0;
    for(auto&g:eng.globalThreats){ threatKills+=g.statesDestroyed;
        if(g.outcome=="triumphant")triumphant++; else if(g.outcome=="costly")costly++;
        else if(g.outcome=="pyrrhic")pyrrhic++; else if(g.outcome=="catastrophic")catastrophic++;
        else if(g.outcome=="apocalyptic")apocalyptic++; }
    printf("  %d cataclysms struck (%d natural, %d otherworldly).\n",
        totalCat, natCat, fantasyCat);
    printf("  %d rose to WORLD THREATS led by dark lords (%d triumphant, "
        "%d costly, %d pyrrhic, %d catastrophic, %d apocalyptic; %d realms devoured).\n",
        totalThreats, triumphant, costly, pyrrhic, catastrophic, apocalyptic, threatKills);
    if (eng.threatsSuppressedNoCiv>0)
        printf("  %ld other dark stirrings guttered out unborn in the empty wilds, "
            "with no civilization near enough to give them purchase.\n",
            eng.threatsSuppressedNoCiv);

    // ----- faiths -----
    int faithsFounded=(int)eng.religions.size(), faithsAlive=0, faithsForgotten=0, faithsEvil=0;
    for(auto&r:eng.religions){ if(r.deathYear<0 && r.followerStates>0)faithsAlive++;
        if(r.deathYear>=0)faithsForgotten++; if(r.evil)faithsEvil++; }
    printf("  %d faiths were founded (%d still living, %d forgotten; %d were dark creeds).\n",
        faithsFounded, faithsAlive, faithsForgotten, faithsEvil);

    // ----- extinct peoples -----
    int extinctCount=0; for(auto&p:eng.peoples) if(p.extinct)extinctCount++;
    if(extinctCount>0){
        printf("  %d people(s) were wiped from the world entirely:\n", extinctCount);
        for(auto&p:eng.peoples) if(p.extinct)
            printf("       the %s of %s — lost in year %d\n",
                p.race.c_str(), HexEngine::demonym(p.name).c_str(), p.extinctYear);
    }

    if (totalThreats>0){
        printf("\nThe great world-threats and their fates:\n");
        for(auto&g:eng.globalThreats){
            std::string hero = g.championFigure>=0 && g.championFigure<(int)eng.figures.size()
                ? eng.figures[g.championFigure].name+" "+eng.figures[g.championFigure].title : "unknown";
            const char* status = g.defeated ? g.outcome.c_str() : "UNVANQUISHED";
            printf("  %s (%d-%s, %s): %d realms fell; slain by %s.\n",
                g.name.c_str(), g.startYear,
                g.defeated?std::to_string(g.endYear).c_str():"now", status,
                g.statesDestroyed, hero.c_str());
            if(g.hostInitial>0){
                // состав воинства
                std::string roster;
                for(size_t u=0;u<g.host.size();++u){ if(u) roster+=", ";
                    roster+=std::to_string(g.host[u].count)+" "+g.host[u].kind; }
                printf("       dark host: %ld strong (%s); %d named lieutenants.\n",
                    g.hostInitial, roster.c_str(), (int)(g.generalsSlain+g.generals.size()));
                printf("       in the war: %ld of the host destroyed, %d lieutenants cut down, "
                       "%ld of the alliance's own fell.\n",
                    g.hostSlain, g.generalsSlain, g.coalitionFell);
            }
        }
        if(eng.darkHostRaised>0)
            printf("  Across all the ages, the dark hosts numbered %ld monsters and slaves; "
                   "%ld were destroyed and %ld of their captains slain by the free realms.\n",
                eng.darkHostRaised, eng.darkHostSlain, eng.darkGeneralsSlain);
    }

    // ----- Block K: the toll of catastrophe and the slow healing after -----
    if(eng.disasterDeaths>0 || eng.landsScorched>0 || eng.ruinsResettled>0){
        printf("\nThe toll of catastrophe and the long recovery:\n");
        printf("  Disasters and dark hosts claimed some %ld souls across the ages; "
               "%ld fled their ruined homes as refugees to kinder lands.\n",
            eng.disasterDeaths, eng.refugeesMoved);
        printf("  %ld lands were scorched or blighted and %ld cities cast down into ruin; "
               "in time, %ld of those ruins were resettled and rebuilt.\n",
            eng.landsScorched, eng.citiesScorched, eng.ruinsResettled);
    }

    // ----- Block R: the storyteller / AI Director behind this world's pacing -----
    {
        auto& dir = eng.director;
        printf("\nThe unseen hand that paced this age — %s:\n", directorStyleName(dir.style));
        printf("  This world's chronicle was shaped by a director who %s.\n",
            directorStyleBlurb(dir.style));
        if(dir.reliefBeats>0 || dir.cataclysmVetoes>0 || dir.tensionNudges>0 || dir.restraints>0)
            printf("  Over the years it granted %ld relief%s after great upheavals, stayed %ld "
                   "catastrophe%s, stirred %ld sleeping calm%s toward conflict, and reined in %ld "
                   "runaway war%s.\n",
                dir.reliefBeats, dir.reliefBeats==1?"":"s",
                dir.cataclysmVetoes, dir.cataclysmVetoes==1?"":"s",
                dir.tensionNudges, dir.tensionNudges==1?"":"s",
                dir.restraints, dir.restraints==1?"":"s");
    }
    if(faithsFounded>0){
        std::vector<int> ri; for(int i=0;i<(int)eng.religions.size();++i) ri.push_back(i);
        std::sort(ri.begin(),ri.end(),[&](int a,int b){
            return eng.religions[a].followerStates>eng.religions[b].followerStates; });
        printf("\nThe principal faiths of the world:\n");
        int shown=0;
        for(int idx:ri){ Religion&r=eng.religions[idx];
            if(r.deathYear<0 && r.followerStates==0 && shown>=3) continue;
            printf("  %-30s %s, founded %d%s — %d realm(s) keep it now.\n",
                r.name.c_str(), r.monotheist?"monotheist":"polytheist", r.birthYear,
                r.deathYear>=0?(" (forgotten "+std::to_string(r.deathYear)+")").c_str():(r.evil?" (dark)":""),
                r.followerStates);
            if(++shown>=8) break;
        }
    }

    // mightiest realms
    std::vector<Peak> peaks; for(auto&kv:peakOf) peaks.push_back(kv.second);
    std::sort(peaks.begin(),peaks.end(),[](const Peak&a,const Peak&b){return a.power>b.power;});
    printf("\nThe mightiest realms ever to exist (peak power):\n");
    for (int k=0;k<std::min((size_t)5,peaks.size());++k){
        State& s=eng.states[peaks[k].stateId];
        printf("  %d. %-34s peak power %.0f around year %d%s\n",
            k+1, s.name.c_str(), peaks[k].power, peaks[k].year,
            s.ended>=0? (" — fell year "+std::to_string(s.ended)).c_str() : " — endures");
    }

    printRealmDossiers(eng);

    int genState=-1; size_t bestMembers=0; double topPow=-1; int topState=-1;
    for (auto& s : eng.states) if(s.ended<0 && s.power>topPow){topPow=s.power; topState=s.id;}
    for (auto& s : eng.states) if(s.ended<0){ int d=s.royalDynastyId;
        if(d>=0 && d<(int)eng.dynasties.size() && eng.dynasties[d].members.size()>bestMembers){
            bestMembers=eng.dynasties[d].members.size(); genState=s.id; } }
    if (genState<0) genState=topState;
    if (genState>=0) printDynasty(eng, eng.states[genState].royalDynastyId, eng.states[genState].name.c_str());

    printAnnal(eng, dates);

    // ----- Block H: legends, famous sites, and optional JSON export -----
    printLegendsAndSites(eng);
    if(!exportJsonPath.empty())
        exportChronicleJson(eng, exportJsonPath, seed, mapPath, dates);
    return 0;
}
