// probe_races.cpp — диагностика: сколько народов и РАЗЛИЧНЫХ рас живёт по годам.
#include "hexengine.hpp"
#include <cstdio>
#include <set>
#include <map>
using namespace hist;

static void snapshot(HexEngine& eng, int y){
    std::set<std::string> liveRaces, liveCivRaces;
    int livePeoples=0, liveCiv=0, liveSav=0;
    for(auto&p:eng.peoples){ if(p.extinct) continue; ++livePeoples;
        liveRaces.insert(p.race);
        if(isSavageRace(p.race)){++liveSav;} else {++liveCiv; liveCivRaces.insert(p.race);} }
    // расы, реально правящие живыми державами
    std::set<std::string> rulingRaces;
    int aliveStates=0;
    for(auto&s:eng.states){ if(s.ended>=0) continue; ++aliveStates;
        if(s.dominantPeople>=0 && s.dominantPeople<(int)eng.peoples.size())
            rulingRaces.insert(eng.peoples[s.dominantPeople].race); }
    printf("y=%5d  peoples=%2d (civ=%d sav=%d)  distinctRaces=%2zu (civ=%zu)  states=%d  rulingRaces=%zu\n",
           y, livePeoples, liveCiv, liveSav, liveRaces.size(), liveCivRaces.size(), aliveStates, rulingRaces.size());
}

int main(int argc,char**argv){
    std::string mapPath = argc>1?argv[1]:"map/world_medium.world";
    uint64_t seed = argc>2?std::strtoull(argv[2],nullptr,10):7;
    int years = argc>3?std::stoi(argv[3]):10000;
    WorldMap m = WorldMap::load(mapPath);
    HexEngine eng(seed, &m);
    eng.seedPeoples();

    // стартовый состав
    std::map<std::string,int> startRaces;
    for(auto&p:eng.peoples) startRaces[p.race]++;
    printf("SEED %llu  start peoples=%zu  races:", (unsigned long long)seed, eng.peoples.size());
    for(auto&kv:startRaces) printf(" %s×%d", kv.first.c_str(), kv.second);
    printf("\n");

    for(int y=0;y<years;++y){ eng.tick();
        if((y+1)%1000==0) snapshot(eng, y+1); }

    // финал: перечислить выживших
    printf("FINAL survivors:\n");
    for(auto&p:eng.peoples) if(!p.extinct)
        printf("   %-10s %s (born %d)\n", p.race.c_str(), HexEngine::demonym(p.name).c_str(), p.birthYear);
    return 0;
}
