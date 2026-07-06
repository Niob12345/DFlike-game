// =====================================================================
//  worldreport.cpp — DEDICATED TEST/ANALYSIS HARNESS (Block STD-TEST)
//  ------------------------------------------------------------------
//  Built for the "standard test" (see tests/STANDARD_TEST.md). It runs the
//  SAME deterministic engine as ./chronicle (same seed+map => same world),
//  but emits a compact machine-readable JSON tailored to the test questions:
//
//    * per requested snapshot YEAR:
//        - count of living realms (split: empire/feudal/settled/tribal/colony)
//        - dominant powers: name, government, RACE, ruler+archetype+dynasty,
//          faith, war status, size, population, power
//        - RACIAL COMPOSITION of the world's realms (by dominant people)
//        - DISCOVERED continents/islands (home landmasses + expedition finds)
//        - EXTENDED trade routes (long / cross-realm) with the GOOD they carry
//        - world mood stats (wars, threats, faiths, economy)
//    * a FULL-HISTORY block (eras, rise/fall tallies, threats, faiths,
//      legendary figures, biggest powers ever) for the 10k-year narrative.
//
//  This harness is OUTPUT-ONLY: it never feeds anything back into the
//  engine, makes no RNG draws of its own, and does not touch the canonical
//  ./chronicle path — so determinism and balance are untouched.
//
//  Usage:
//    worldreport <map.world> <seed> --years N --dates Y1,Y2,...  [--out file.json]
// =====================================================================
#include "hexengine.hpp"
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <map>
#include <set>
#include <fstream>
#include <sstream>
#include <cmath>
using namespace hist;

int g_totalYears = 10000; // referenced by some headers; set from --years

// ---- tiny JSON string escaper ----
static std::string jq(const std::string& s){
    std::string o="\"";
    for(char c: s){
        switch(c){
            case '"': o+="\\\""; break;
            case '\\':o+="\\\\"; break;
            case '\n':o+="\\n"; break;
            case '\t':o+="\\t"; break;
            case '\r': break;
            default: o+=c;
        }
    }
    o+="\"";
    return o;
}

static const char* govWord(const State& s){
    if (s.isColony) return "colony";
    switch(s.devLevel){
        case 0: return "tribe";
        case 1: return "chiefdom";
        case 2: return "city-state";
        case 3: return "kingdom";
        default:return "empire";
    }
}

static bool isLandmass(const std::string& t){
    return t=="continent"||t=="island"||t=="bigisland"||t=="archipelago";
}
static std::string landmassKind(const std::string& t){
    if(t=="continent") return "continent";
    if(t=="island")    return "island";
    if(t=="bigisland") return "great island";
    if(t=="archipelago")return "archipelago";
    return "land";
}

// Accurate hex -> MapFeature(landmass) attribution.
// The shipped maps ship with an EMPTY landReg layer, so we reconstruct true
// landmass membership ourselves: flood-fill connected land components, then bind
// each component to the landmass feature whose centroid sits inside it (ties ->
// larger area). Components with no feature centroid inside go to the nearest
// landmass centroid. Computed ONCE; pure read of the map (no RNG, no engine state).
static std::vector<int> g_hexFeat;   // hex -> feature index (or -1)
static void buildHexFeatures(WorldMap& m){
    int N=m.N();
    g_hexFeat.assign(N,-1);
    std::vector<int> comp(N,-1);
    int nComp=0;
    std::vector<int> stack;
    for(int s=0;s<N;++s){
        if(!m.isLand(s) || comp[s]>=0) continue;
        comp[s]=nComp; stack.clear(); stack.push_back(s);
        while(!stack.empty()){
            int h=stack.back(); stack.pop_back();
            for(int nb : m.neigh(h)) if(nb>=0 && m.isLand(nb) && comp[nb]<0){
                comp[nb]=nComp; stack.push_back(nb);
            }
        }
        ++nComp;
    }
    // bind a feature to a component if its centroid hex lands in that component
    std::vector<int> compFeat(nComp,-1);
    for(size_t i=0;i<m.features.size();++i){ auto&f=m.features[i];
        if(!isLandmass(f.type)) continue;
        int hx=f.cy*m.W+f.cx;
        if(hx<0||hx>=N) continue;
        int c=comp[hx];
        if(c<0){ // centroid fell on water (archipelago gap) — snap to nearest land hex of any
            // find nearest land hex to centroid
            int best=-1; double bd=1e18;
            for(int h=0;h<N;++h){ if(!m.isLand(h))continue; double dx=h%m.W-f.cx,dy=h/m.W-f.cy,d=dx*dx+dy*dy; if(d<bd){bd=d;best=h;} }
            if(best>=0) c=comp[best];
        }
        if(c<0) continue;
        if(compFeat[c]<0 || m.features[compFeat[c]].area<f.area) compFeat[c]=(int)i;
    }
    // components with no feature -> nearest landmass centroid (rare leftovers)
    for(int h=0;h<N;++h){
        if(comp[h]<0) continue;
        int fi=compFeat[comp[h]];
        if(fi<0){
            int best=-1; double bd=1e18;
            for(size_t i=0;i<m.features.size();++i){ auto&f=m.features[i]; if(!isLandmass(f.type))continue;
                double dx=f.cx-h%m.W,dy=f.cy-h/m.W,d=dx*dx+dy*dy; if(d<bd){bd=d;best=(int)i;} }
            fi=best;
        }
        g_hexFeat[h]=fi;
    }
}
static int featureOfHex(WorldMap& m, int hex){
    (void)m;
    return (hex>=0 && hex<(int)g_hexFeat.size())? g_hexFeat[hex] : -1;
}

// goods catalog: base goods (1..G_RARE) have English names in hexworld's goodName;
// the extended economy catalog only carries Russian labels, so translate the few
// that can appear on routes, else fall back to the extended label.
static std::string goodLabel(int g){
    if(g<=0) return "mixed wares";
    if(g<=G_RARE) return std::string(goodName(g)); // base 14: English
    std::string ru = goodNameExt(g);
    return ru.empty()? "wares" : ru;
}

struct Args {
    std::string map, out="world_report.json";
    uint64_t seed=0;
    int years=10000;
    std::vector<int> dates;
};

static void dumpSnapshot(std::ofstream& f, HexEngine& eng){
    WorldMap& m = *eng.map;
    // ---- realm tallies + collect living ids ----
    int empire=0,feudal=0,settled=0,tribal=0,colony=0,alive=0;
    std::vector<int> ids;
    double maxPow=0;
    long long totalHex=0;
    for(auto& s: eng.states) if(s.ended<0){
        alive++; ids.push_back(s.id); totalHex+=(long long)s.hexes.size();
        maxPow=std::max(maxPow,s.power);
        if(s.isColony) colony++;
        if(s.devLevel<=1) tribal++;
        else if(s.devLevel==2) settled++;
        else if(s.devLevel==3) feudal++;
        else empire++;
    }
    std::sort(ids.begin(),ids.end(),[&](int a,int b){
        return eng.states[a].hexes.size()>eng.states[b].hexes.size(); });

    int wars=0; for(auto&w:eng.wars) if(w.active)wars++;
    int routesActive=0; for(auto&r:eng.routes) if(r.active)routesActive++;
    int faiths=0; for(auto&r:eng.religions) if(r.deathYear<0 && r.followerStates>0) faiths++;
    int threats=0; for(auto&g:eng.globalThreats) if(!g.defeated)threats++;

    f << "    {\n";
    f << "      \"year\": " << eng.year << ",\n";
    // ── dual dating (WORLD_THREATS / chronology): from Creation + within macro-era ──
    f << "      \"yearFromCreation\": " << eng.year << ",\n";
    f << "      \"macroEra\": " << jq(eng.macroEraName())
      << ", \"macroEraStart\": " << eng.macroEraStart()
      << ", \"yearOfEra\": " << eng.yearOfEra() << ",\n";
    f << "      \"subPeriod\": " << jq(eng.subEraName())
      << ", \"subPeriodStart\": " << eng.subEraStart()
      << ", \"yearOfSubPeriod\": " << eng.yearOfSub() << ",\n";
    f << "      \"era\": " << jq(eng.eras.empty()?"—":eng.eras.back().name) << ",\n";
    f << "      \"realmsAlive\": " << alive << ",\n";
    f << "      \"byTier\": {\"empire\": " << empire << ", \"feudal\": " << feudal
      << ", \"settled\": " << settled << ", \"tribal\": " << tribal
      << ", \"colony\": " << colony << "},\n";
    f << "      \"activeWars\": " << wars << ", \"activeRoutes\": " << routesActive
      << ", \"livingFaiths\": " << faiths << ", \"activeThreats\": " << threats << ",\n";
    {
        auto es = eng.economy.stats(eng);
        f << "      \"economy\": {\"avgInflation\": " << es.avgInflation
          << ", \"merchants\": " << es.activeMerchants
          << ", \"faminesSoFar\": " << es.famines << "},\n";
    }

    // ---- dominant powers (top 8) ----
    f << "      \"dominant\": [\n";
    int show=std::min((size_t)8, ids.size());
    for(int k=0;k<show;++k){
        State& s=eng.states[ids[k]];
        std::string race = (s.dominantPeople>=0 && s.dominantPeople<(int)eng.peoples.size())
                           ? eng.peoples[s.dominantPeople].race : "?";
        std::string rulerName="(none)", arch="", dyn="";
        int reign=0;
        Dynasty& d=eng.dynById(s.royalDynastyId);
        if(!d.members.empty()){ Ruler& ru=d.members.back();
            rulerName=ru.name; arch=ru.archetype; dyn=d.name;
            reign=std::max(0,eng.year-ru.reignStart); }
        std::string faith=""; bool faithEvil=false;
        if(s.religionId>=0 && s.religionId<(int)eng.religions.size()){
            faith=eng.religions[s.religionId].name; faithEvil=eng.religions[s.religionId].evil; }
        bool atWar=false; std::string foe="";
        for(auto&w:eng.wars) if(w.active&&(w.attacker==s.id||w.defender==s.id)){
            atWar=true; int fo=(w.attacker==s.id?w.defender:w.attacker);
            if(fo>=0&&fo<(int)eng.states.size()) foe=eng.states[fo].name; break; }
        int liveCities=0; for(int cid:s.cityIds) if(cid>=0&&cid<(int)eng.cities.size()&&!eng.cities[cid].razed) liveCities++;
        std::string mother=""; if(s.isColony && s.motherland>=0 && s.motherland<(int)eng.states.size())
            mother=eng.states[s.motherland].name;
        f << "        {\"name\": " << jq(s.name)
          << ", \"gov\": " << jq(govWord(s))
          << ", \"race\": " << jq(race)
          << ", \"savage\": " << (isSavageRace(race)?"true":"false")
          << ", \"ruler\": " << jq(rulerName)
          << ", \"archetype\": " << jq(arch)
          << ", \"dynasty\": " << jq(dyn)
          << ", \"reign\": " << reign
          << ", \"faith\": " << jq(faith)
          << ", \"faithDark\": " << (faithEvil?"true":"false")
          << ", \"hexes\": " << (int)s.hexes.size()
          << ", \"cities\": " << liveCities
          << ", \"population\": " << (long long)llround(eng.realmSouls(s))
          << ", \"power\": " << s.power
          << ", \"foremost\": " << (s.power>=maxPow-1e-9?"true":"false")
          << ", \"atWar\": " << (atWar?"true":"false")
          << ", \"foe\": " << jq(foe)
          << ", \"isColony\": " << (s.isColony?"true":"false")
          << ", \"motherland\": " << jq(mother)
          << ", \"tradePartners\": " << (int)s.tradePartners.size()
          << ", \"tollIncome\": " << s.tollIncome
          << "}" << (k+1<show?",":"") << "\n";
    }
    f << "      ],\n";

    // ---- racial composition of all living realms (by dominant people) ----
    std::map<std::string,std::pair<int,long long>> byRace; // race -> (realms, hexes)
    std::map<std::string,double> byRacePop;
    for(int id: ids){ State& s=eng.states[id];
        std::string race = (s.dominantPeople>=0 && s.dominantPeople<(int)eng.peoples.size())
                           ? eng.peoples[s.dominantPeople].race : "?";
        byRace[race].first++; byRace[race].second+=(long long)s.hexes.size();
        byRacePop[race]+=eng.realmSouls(s);
    }
    f << "      \"racialComposition\": [\n";
    {
        // sort by hexes desc
        std::vector<std::string> rs; for(auto&kv:byRace) rs.push_back(kv.first);
        std::sort(rs.begin(),rs.end(),[&](const std::string&a,const std::string&b){
            return byRace[a].second>byRace[b].second; });
        for(size_t i=0;i<rs.size();++i){
            f << "        {\"race\": " << jq(rs[i])
              << ", \"realms\": " << byRace[rs[i]].first
              << ", \"hexes\": " << byRace[rs[i]].second
              << ", \"hexShare\": " << (totalHex>0? (double)byRace[rs[i]].second/totalHex : 0.0)
              << ", \"population\": " << (long long)llround(byRacePop[rs[i]])
              << ", \"savage\": " << (isSavageRace(rs[i])?"true":"false")
              << "}" << (i+1<rs.size()?",":"") << "\n";
        }
    }
    f << "      ],\n";

    // ---- discovered continents / islands ----
    // A landmass is "known" at year Y if a living realm holds territory on it, OR a
    // successful expedition that ended by year Y reported it as a discovery.
    std::set<int> known;                       // feature index
    std::map<int,std::set<int>> realmsOnFeat;  // feature index -> set of state ids present
    for(int h=0; h<m.N() && h<(int)eng.hexOwner.size(); ++h){
        if(eng.hexOwner[h]<0) continue;
        int fi=featureOfHex(m,h);
        if(fi>=0){ known.insert(fi); realmsOnFeat[fi].insert(eng.hexOwner[h]); }
    }
    std::map<int,int> discoveredYear; // featureIdx -> first discovery year (expeditions)
    for(auto& e: eng.expeditions){
        if(e.success && e.endYear>=0 && e.endYear<=eng.year && e.discoveredFeature>=0){
            for(size_t i=0;i<m.features.size();++i) if(m.features[i].id==e.discoveredFeature){
                known.insert((int)i);
                auto it=discoveredYear.find((int)i);
                if(it==discoveredYear.end()||e.endYear<it->second) discoveredYear[(int)i]=e.endYear;
                break;
            }
        }
    }
    f << "      \"discoveredLands\": [\n";
    {
        std::vector<int> ks(known.begin(),known.end());
        std::sort(ks.begin(),ks.end(),[&](int a,int b){ return m.features[a].area>m.features[b].area; });
        for(size_t i=0;i<ks.size();++i){
            int fi=ks[i]; auto& ft=m.features[fi];
            int realmsHere = realmsOnFeat.count(fi)? (int)realmsOnFeat[fi].size() : 0;
            int dy = discoveredYear.count(fi)? discoveredYear[fi] : -1;
            f << "        {\"name\": " << jq(ft.name.empty()?std::string("(unnamed)"):ft.name)
              << ", \"kind\": " << jq(landmassKind(ft.type))
              << ", \"area\": " << ft.area
              << ", \"realmsPresent\": " << realmsHere
              << ", \"discoveredByExpeditionYear\": " << dy
              << ", \"settled\": " << (realmsHere>0?"true":"false")
              << "}" << (i+1<ks.size()?",":"") << "\n";
        }
    }
    f << "      ],\n";

    // ---- extended trade routes (with the good they carry) ----
    // "extended" = maritime, OR crosses a third realm's land (transit), OR long path.
    f << "      \"tradeRoutes\": [\n";
    {
        std::vector<const TradeRoute*> ext;
        for(auto& r: eng.routes){
            if(!r.active) continue;
            bool isExtended = r.maritime || !r.transit.empty() || (int)r.path.size()>=10;
            if(isExtended) ext.push_back(&r);
        }
        std::sort(ext.begin(),ext.end(),[](const TradeRoute*a,const TradeRoute*b){
            return a->path.size()>b->path.size(); });
        int cap=std::min((size_t)24, ext.size());
        for(int i=0;i<cap;++i){ const TradeRoute* r=ext[i];
            std::string a = (r->stateA>=0&&r->stateA<(int)eng.states.size())?eng.states[r->stateA].name:"?";
            std::string b = (r->stateB>=0&&r->stateB<(int)eng.states.size())?eng.states[r->stateB].name:"?";
            f << "        {\"good\": " << jq(goodLabel(r->good))
              << ", \"maritime\": " << (r->maritime?"true":"false")
              << ", \"from\": " << jq(a) << ", \"to\": " << jq(b)
              << ", \"length\": " << (int)r->path.size()
              << ", \"transitRealms\": " << (int)r->transit.size()
              << ", \"established\": " << r->established
              << ", \"volume\": " << r->volume
              << "}" << (i+1<cap?",":"") << "\n";
        }
        f << "      ],\n";
        f << "      \"tradeRoutesExtendedTotal\": " << (int)ext.size() << ",\n";
    }
    // goods traded across all active routes (histogram)
    {
        std::map<std::string,int> goods;
        for(auto&r:eng.routes) if(r.active) goods[goodLabel(r.good)]++;
        f << "      \"goodsTraded\": [";
        std::vector<std::pair<std::string,int>> gv(goods.begin(),goods.end());
        std::sort(gv.begin(),gv.end(),[](auto&a,auto&b){return a.second>b.second;});
        for(size_t i=0;i<gv.size();++i){ if(i)f<<", ";
            f << "{\"good\": " << jq(gv[i].first) << ", \"routes\": " << gv[i].second << "}"; }
        f << "]\n";
    }
    f << "    }";
}

int main(int argc,char**argv){
    if(argc<3){ fprintf(stderr,"usage: %s <map.world> <seed> --years N --dates Y1,Y2,... [--out f.json]\n",argv[0]); return 1; }
    Args a; a.map=argv[1]; a.seed=std::strtoull(argv[2],nullptr,10);
    for(int i=3;i<argc;++i){
        if(!strcmp(argv[i],"--years")&&i+1<argc) a.years=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--out")&&i+1<argc) a.out=argv[++i];
        else if(!strcmp(argv[i],"--dates")&&i+1<argc){
            std::string s=argv[++i]; std::stringstream ss(s); std::string tok;
            while(std::getline(ss,tok,',')) if(!tok.empty()) a.dates.push_back(atoi(tok.c_str()));
        }
    }
    std::sort(a.dates.begin(),a.dates.end());
    a.dates.erase(std::unique(a.dates.begin(),a.dates.end()),a.dates.end());
    g_totalYears=a.years;
    int lastYear=a.years; for(int d:a.dates) lastYear=std::max(lastYear,d);

    WorldMap m;
    try{ m=WorldMap::load(a.map); }
    catch(std::exception&e){ fprintf(stderr,"map load: %s\n",e.what()); return 1; }
    buildHexFeatures(m);

    HexEngine eng(a.seed,&m);
    eng.seedPeoples();

    std::ofstream f(a.out);
    f << "{\n";
    f << "  \"meta\": {\"seed\": " << a.seed << ", \"map\": " << jq(a.map)
      << ", \"years\": " << a.years << ", \"width\": " << m.W << ", \"height\": " << m.H
      << ", \"director\": " << jq(directorStyleName(eng.director.style)) << "},\n";
    f << "  \"snapshots\": [\n";

    std::set<int> dateSet(a.dates.begin(),a.dates.end());
    bool firstSnap=true;
    for(int y=0;y<lastYear;++y){
        eng.tick();
        if(dateSet.count(eng.year)){
            if(!firstSnap) f << ",\n"; firstSnap=false;
            dumpSnapshot(f,eng);
        }
    }
    f << "\n  ],\n";

    // ---- FULL HISTORY block (after running the full span) ----
    f << "  \"history\": {\n";
    f << "    \"finalYear\": " << eng.year << ",\n";
    // eras
    f << "    \"eras\": [\n";
    for(size_t i=0;i<eng.eras.size();++i){
        int st=eng.eras[i].startYear;
        int en=(i+1<eng.eras.size())?eng.eras[i+1].startYear-1:eng.year;
        f << "      {\"start\": " << st << ", \"end\": " << en
          << ", \"name\": " << jq(eng.eras[i].name)
          << ", \"trigger\": " << jq(eng.eras[i].trigger)
          << ", \"tone\": " << jq(eng.eras[i].tone) << "}"
          << (i+1<eng.eras.size()?",":"") << "\n";
    }
    f << "    ],\n";
    // sub-periods (3..5 per macro-era; Golden/Silver/Dark/Blood/Discovery/Oblivion/Rebirth)
    f << "    \"subPeriods\": [\n";
    for(size_t i=0;i<eng.subEras.size();++i){
        int st=eng.subEras[i].startYear;
        int en=(i+1<eng.subEras.size())?eng.subEras[i+1].startYear-1:eng.year;
        int mi=eng.subEras[i].macroIndex;
        std::string macroName = (mi>=0&&mi<(int)eng.eras.size())?eng.eras[mi].name:"—";
        f << "      {\"start\": " << st << ", \"end\": " << en
          << ", \"name\": " << jq(eng.subEras[i].name)
          << ", \"tone\": " << jq(eng.subEras[i].tone)
          << ", \"macroEra\": " << jq(macroName) << "}"
          << (i+1<eng.subEras.size()?",":"") << "\n";
    }
    f << "    ],\n";
    // rise/fall
    int everStates=(int)eng.states.size(), fell=0;
    for(auto&s:eng.states) if(s.ended>=0)fell++;
    int totalWars=(int)eng.wars.size(), longWars=0, maxWar=0;
    for(auto&w:eng.wars){ int d=(w.endYear<0?eng.year:w.endYear)-w.startYear;
        if(d>40)longWars++; if(d>maxWar)maxWar=d; }
    int razed=0,sacked=0; for(auto&c:eng.cities){if(c.razed)razed++;if(c.sacked)sacked++;}
    int totalExp=(int)eng.expeditions.size(),colonies=0,circ=0;
    for(auto&e:eng.expeditions){ if(e.kind==Expedition::Colonize&&e.success)colonies++;
        if(e.kind==Expedition::Circumnavigate&&e.success)circ++; }
    f << "    \"realmsEver\": " << everStates << ", \"realmsFell\": " << fell
      << ", \"realmsStanding\": " << (everStates-fell) << ",\n";
    f << "    \"wars\": " << totalWars << ", \"longWars\": " << longWars
      << ", \"longestWar\": " << maxWar << ",\n";
    f << "    \"citiesSacked\": " << sacked << ", \"citiesRazed\": " << razed << ",\n";
    f << "    \"expeditions\": " << totalExp << ", \"colonies\": " << colonies
      << ", \"circumnavigations\": " << circ << ",\n";
    f << "    \"tradeRoutesEver\": " << (int)eng.routes.size() << ",\n";
    // director tallies
    f << "    \"director\": {\"style\": " << jq(directorStyleName(eng.director.style))
      << ", \"reliefs\": " << eng.director.reliefBeats
      << ", \"vetoes\": " << eng.director.cataclysmVetoes
      << ", \"tensionNudges\": " << eng.director.tensionNudges
      << ", \"restraints\": " << eng.director.restraints << "},\n";
    // world events
    f << "    \"worldEvents\": " << eng.worldEventsTotal
      << ", \"disasterDeaths\": " << (long long)eng.disasterDeaths
      << ", \"refugeesMoved\": " << (long long)eng.refugeesMoved
      << ", \"landsScorched\": " << eng.landsScorched
      << ", \"citiesScorched\": " << eng.citiesScorched
      << ", \"ruinsResettled\": " << eng.ruinsResettled << ",\n";
    // ---- threats (full detail) ----
    // helper: figure name+title
    auto figName=[&](int fid)->std::string{
        if(fid<0||fid>=(int)eng.figures.size()) return "";
        std::string n=eng.figures[fid].name;
        if(!eng.figures[fid].title.empty()) n+=" "+eng.figures[fid].title;
        return n;
    };
    auto figRace=[&](int fid)->std::string{
        if(fid<0||fid>=(int)eng.figures.size()) return "";
        int p=eng.figures[fid].peopleId;
        return (p>=0&&p<(int)eng.peoples.size())?eng.peoples[p].race:"";
    };
    // WORLD_THREATS §4/§5/§10.2 bestiary detail: temperament, defeatMode, pageantry,
    // returnYear, generals (named, with effect-while-alive deed), lieutenant count,
    // and the tiered host with apex contingents.
    auto emitBestiary=[&](const GlobalThreat& g){
        f << ", \"temperament\": " << jq(g.temperament)
          << ", \"defeatMode\": " << jq(g.defeatMode)
          << ", \"pageantry\": " << g.pageantry
          << ", \"returnYear\": " << g.returnYear
          << ", \"lieutenants\": " << (int)g.lieutenants.size();
        // generals (names + effect-while-alive)
        f << ", \"generals\": [";
        for(size_t k=0;k<g.generalRoster.size();++k){ int fid=g.generalRoster[k];
            std::string nm = (fid>=0&&fid<(int)eng.figures.size())
                ? eng.figures[fid].name+" "+eng.figures[fid].title : std::string("a dread general");
            std::string deed = (fid>=0&&fid<(int)eng.figures.size()&&!eng.figures[fid].deeds.empty())
                ? eng.figures[fid].deeds.front() : std::string("");
            bool slain = (fid>=0&&fid<(int)eng.figures.size()&&eng.figures[fid].deathYear>=0);
            f << (k?",":"") << "{\"name\": " << jq(nm) << ", \"deed\": " << jq(deed)
              << ", \"slain\": " << (slain?"true":"false") << "}";
        }
        f << "]";
        // host contingents with tiers/apex
        f << ", \"host\": [";
        for(size_t k=0;k<g.host.size();++k){ auto&u=g.host[k];
            f << (k?",":"") << "{\"kind\": " << jq(u.kind) << ", \"count\": " << u.count
              << ", \"slain\": " << u.slain << ", \"tier\": " << u.tier
              << ", \"apex\": " << (u.apex?"true":"false") << "}";
        }
        f << "]";
    };
    // outcome severity rank (apocalyptic worst .. triumphant best)
    auto outRank=[](const std::string& o)->int{
        if(o=="apocalyptic")return 5; if(o=="catastrophic")return 4;
        if(o=="pyrrhic")return 3; if(o=="costly")return 2; if(o=="triumphant")return 1; return 0; };
    f << "    \"threats\": [\n";
    for(size_t i=0;i<eng.globalThreats.size();++i){ auto&g=eng.globalThreats[i];
        int warYears=(g.endYear>=0?g.endYear:eng.year)-g.startYear;
        f << "      {\"name\": " << jq(g.name) << ", \"kind\": " << jq(g.kind)
          << ", \"lordTitle\": " << jq(g.lordTitle)
          << ", \"lordRace\": " << jq(figRace(g.lordFigure))
          << ", \"start\": " << g.startYear << ", \"end\": " << g.endYear
          << ", \"warYears\": " << warYears
          << ", \"defeated\": " << (g.defeated?"true":"false")
          << ", \"outcome\": " << jq(g.outcome)
          << ", \"outcomeRank\": " << outRank(g.outcome)
          << ", \"realmsDestroyed\": " << g.statesDestroyed
          << ", \"coalitionSize\": " << (int)g.coalition.size()
          << ", \"hostInitial\": " << g.hostInitial
          << ", \"hostSlain\": " << g.hostSlain
          << ", \"generalsSlain\": " << g.generalsSlain
          << ", \"coalitionFell\": " << g.coalitionFell << ", \"coalitionRaised\": " << g.coalitionRaised
          << ", \"champion\": " << jq(figName(g.championFigure))
          << ", \"championRace\": " << jq(figRace(g.championFigure));
        emitBestiary(g);
        f << "}" << (i+1<eng.globalThreats.size()?",":"") << "\n"; }
    f << "    ],\n";
    // ---- worst threat: the war with the heaviest consequences ----
    // ranked by (outcome severity, realms devoured, mortal soldiers lost, war length).
    {
        int worst=-1;
        auto score=[&](const GlobalThreat& g)->double{
            return outRank(g.outcome)*1e9 + g.statesDestroyed*1e6
                 + (double)g.coalitionFell*1.0
                 + ((g.endYear>=0?g.endYear:eng.year)-g.startYear)*1e3; };
        double best=-1;
        for(size_t i=0;i<eng.globalThreats.size();++i){
            double sc=score(eng.globalThreats[i]);
            if(sc>best){best=sc;worst=(int)i;} }
        if(worst>=0){ auto&g=eng.globalThreats[worst];
            int warYears=(g.endYear>=0?g.endYear:eng.year)-g.startYear;
            f << "    \"worstThreat\": {\"name\": " << jq(g.name)
              << ", \"kind\": " << jq(g.kind) << ", \"lordTitle\": " << jq(g.lordTitle)
              << ", \"lordRace\": " << jq(figRace(g.lordFigure))
              << ", \"attackYear\": " << g.startYear << ", \"endYear\": " << g.endYear
              << ", \"warYears\": " << warYears
              << ", \"outcome\": " << jq(g.outcome)
              << ", \"realmsDestroyed\": " << g.statesDestroyed
              << ", \"coalitionSize\": " << (int)g.coalition.size()
              << ", \"hostInitial\": " << g.hostInitial
              << ", \"hostSlain\": " << g.hostSlain
              << ", \"generalsSlain\": " << g.generalsSlain
              << ", \"coalitionFell\": " << g.coalitionFell << ", \"coalitionRaised\": " << g.coalitionRaised
              << ", \"champion\": " << jq(figName(g.championFigure))
              << ", \"championRace\": " << jq(figRace(g.championFigure))
              << ", \"healthAtStrike\": " << g.healthAtStrike;
            emitBestiary(g);
            f << "},\n";
        } else {
            f << "    \"worstThreat\": null,\n";
        }
    }
    // faiths summary
    int faithsEver=(int)eng.religions.size(), darkFaiths=0, livingFaiths=0;
    for(auto&r:eng.religions){ if(r.evil)darkFaiths++; if(r.deathYear<0&&r.followerStates>0)livingFaiths++; }
    f << "    \"faithsEver\": " << faithsEver << ", \"darkFaiths\": " << darkFaiths
      << ", \"livingFaiths\": " << livingFaiths << ",\n";
    // legendary figures (top by deeds)
    std::vector<const Figure*> legends;
    for(auto&fg:eng.figures) if(fg.legendary && !fg.deeds.empty()) legends.push_back(&fg);
    std::stable_sort(legends.begin(),legends.end(),
        [](const Figure*a,const Figure*b){return a->deeds.size()>b->deeds.size();});
    f << "    \"legends\": [\n";
    int lcap=std::min((size_t)14, legends.size());
    for(int i=0;i<lcap;++i){ const Figure* fg=legends[i];
        std::string people=(fg->peopleId>=0&&fg->peopleId<(int)eng.peoples.size())?eng.peoples[fg->peopleId].race:"";
        f << "      {\"name\": " << jq(fg->name) << ", \"title\": " << jq(fg->title)
          << ", \"role\": " << jq(fg->role) << ", \"race\": " << jq(people)
          << ", \"birth\": " << fg->birthYear << ", \"death\": " << fg->deathYear
          << ", \"deeds\": [";
        for(size_t d=0; d<fg->deeds.size() && d<4; ++d){ if(d)f<<", "; f<<jq(fg->deeds[d]); }
        f << "]}" << (i+1<lcap?",":"") << "\n"; }
    f << "    ],\n";
    // biggest powers ever recorded (final-state size leaders + any imperial)
    std::vector<int> bigIds;
    for(auto&s:eng.states) bigIds.push_back(s.id);
    std::sort(bigIds.begin(),bigIds.end(),[&](int a,int b){
        return eng.states[a].peakTerritory>eng.states[b].peakTerritory; });
    f << "    \"greatestRealms\": [\n";
    int bcap=std::min((size_t)12,bigIds.size());
    for(int i=0;i<bcap;++i){ State& s=eng.states[bigIds[i]];
        std::string race=(s.dominantPeople>=0&&s.dominantPeople<(int)eng.peoples.size())?eng.peoples[s.dominantPeople].race:"?";
        f << "      {\"name\": " << jq(s.name) << ", \"race\": " << jq(race)
          << ", \"peakHexes\": " << s.peakTerritory
          << ", \"founded\": " << s.founded << ", \"ended\": " << s.ended
          << ", \"alive\": " << (s.ended<0?"true":"false") << "}"
          << (i+1<bcap?",":"") << "\n"; }
    f << "    ]\n";
    f << "  }\n";
    f << "}\n";
    f.close();
    fprintf(stderr,"worldreport: wrote %s (seed %llu, %d snapshots, %zu eras)\n",
        a.out.c_str(),(unsigned long long)a.seed,(int)a.dates.size(),eng.eras.size());
    return 0;
}
