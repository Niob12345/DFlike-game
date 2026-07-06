// hexsim_test.cpp — автономный smoke-тест систем на реальной WorldMap.
// HexEngine теперь живёт в hexengine.hpp (единый источник истины); здесь только
// прогон и сводка. Сборка: g++ -std=c++17 -O2 hexsim_test.cpp -o hexsim_test
#include "hexengine.hpp"
#include <cstdio>
#include <iostream>

using namespace hist;

int main(int argc,char**argv){
    std::string mapPath = argc>1?argv[1]:"from_js.world";
    int years = argc>2?std::stoi(argv[2]):400;
    WorldMap m;
    try { m = WorldMap::load(mapPath); }
    catch(std::exception&e){ fprintf(stderr,"map load failed: %s\n",e.what()); return 1; }
    printf("Loaded map %dx%d (land hexes available)\n", m.W,m.H);

    HexEngine eng(m.masterSeed?m.masterSeed:1337, &m);
    eng.seedPeoples();
    for(int y=0;y<years;++y) eng.tick();

    // сводка
    int alive=0,totalHex=0,totalCities=0,razed=0,sacked=0;
    int tribal=0,settled=0,feudal=0,imperial=0,colonies=0;
    for(auto&s:eng.states) if(s.ended<0){ alive++; totalHex+=s.hexes.size();
        if(s.devLevel<=DEV_CHIEFDOM)tribal++; else if(s.devLevel==DEV_SETTLED)settled++;
        else if(s.devLevel==DEV_FEUDAL)feudal++; else imperial++;
        if(s.isColony)colonies++; }
    for(auto&c:eng.cities){ if(c.razed)razed++; else totalCities++; if(c.sacked)sacked++; }
    int activeWars=0,endedWars=0,longWars=0; int longest=0;
    for(auto&w:eng.wars){ if(w.active)activeWars++; else { endedWars++;
        int d=w.endYear-w.startYear; if(d>longest)longest=d; if(d>40)longWars++; } }
    int activeTreaties=0,broken=0,alliances=0;
    for(auto&t:eng.treaties){ if(t.broken)broken++; else if(t.active)activeTreaties++;
        if(t.kind==Treaty::Alliance)alliances++; }
    int expSuccess=0,expSea=0,expColony=0,expTrade=0,expCircum=0;
    for(auto&e:eng.expeditions){ if(e.success)expSuccess++;
        if(e.kind==Expedition::SeaVoyage)expSea++;
        if(e.kind==Expedition::Colonize)expColony++;
        if(e.kind==Expedition::TradeMission)expTrade++;
        if(e.kind==Expedition::Circumnavigate)expCircum++; }
    int activeRoutes=0,severed=0,maritime=0;
    for(auto&r:eng.routes){ if(r.active)activeRoutes++; else severed++; if(r.maritime)maritime++; }
    int raids=0; for(auto&en:eng.chron.entries) if(en.tag=="raid")raids++;

    printf("\n==== AFTER %d YEARS ====\n",years);
    printf("States: %d alive / %zu ever  (dev: %d tribal/chiefdom, %d settled, %d feudal, %d imperial; %d colonies)\n",
           alive, eng.states.size(), tribal,settled,feudal,imperial,colonies);
    printf("Hexes owned: %d   Cities: %d live, %d sacked, %d razed\n",
           totalHex,totalCities,sacked,razed);
    printf("Raids: %d   Wars: %zu (%d active, %d ended); longest=%d yrs, %d wars >40yr\n",
           raids,eng.wars.size(),activeWars,endedWars,longest,longWars);
    printf("Treaties: %zu (%d active, %d alliances, %d broken)\n",
           eng.treaties.size(),activeTreaties,alliances,broken);
    printf("Expeditions: %zu (%d successful; %d sea, %d colonizing, %d circumnav, %d trade)\n",
           eng.expeditions.size(),expSuccess,expSea,expColony,expCircum,expTrade);
    printf("Trade routes: %zu (%d active, %d maritime, %d severed)\n",
           eng.routes.size(),activeRoutes,maritime,severed);

    // показать пару крупнейших держав с городами
    std::vector<int> big; for(auto&s:eng.states) if(s.ended<0) big.push_back(s.id);
    std::sort(big.begin(),big.end(),[&](int a,int b){return eng.states[a].hexes.size()>eng.states[b].hexes.size();});
    printf("\nTop powers:\n");
    for(int k=0;k<std::min((size_t)4,big.size());++k){ auto&s=eng.states[big[k]];
        int liveC=0; for(int cid:s.cityIds) if(!eng.cities[cid].razed)liveC++;
        printf("  %-34s tier %d | %2zu hexes | %d cities | pop %.0f | pow %.1f\n",
               s.name.c_str(),s.govTier,s.hexes.size(),liveC,s.population,s.power);
    }

    // образцы военных событий из хроники
    printf("\nSample chronicle (war / raid / expedition / trade / colony):\n");
    int shown=0;
    for(auto&e:eng.chron.entries){
        if((e.tag=="war"||e.tag=="raid"||e.tag=="expedition"||e.tag=="trade"||
            e.tag=="colony"||e.tag=="diplomacy") && shown<16){
            printf("  [%4d][%-10s] %s\n",e.year,e.tag.c_str(),e.text.c_str()); shown++;
        }
    }
    return 0;
}
