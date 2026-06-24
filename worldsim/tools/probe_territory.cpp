// probe_territory.cpp — диагностика размеров стран и покрытия карты.
#include "hexengine.hpp"
#include <cstdio>
#include <algorithm>
#include <vector>
using namespace hist;

static bool isHarsh(WorldMap&m,int h){ double me=std::max(0.0,m.meters(h)); int b=m.biome[h];
    return me>2500 || b==11||b==12||b==13||b==23||b==34; }

int main(int argc,char**argv){
    std::string mapPath=argc>1?argv[1]:"map/world_medium.world";
    uint64_t seed=argc>2?std::strtoull(argv[2],nullptr,10):7;
    int years=argc>3?std::stoi(argv[3]):10000;
    WorldMap m=WorldMap::load(mapPath);
    HexEngine eng(seed,&m); eng.seedPeoples();
    for(int y=0;y<years;++y) eng.tick();

    int N=m.N(), land=0, harsh=0, livable=0;
    for(int i=0;i<N;++i){ if(m.isOcean(i)) continue; ++land; if(isHarsh(m,i)) ++harsh; else ++livable; }
    int claimed=0, claimedHarsh=0, claimedLiv=0;
    for(int i=0;i<N;++i){ if(m.isOcean(i)||eng.hexOwner[i]<0) continue; ++claimed;
        if(isHarsh(m,i)) ++claimedHarsh; else ++claimedLiv; }

    std::vector<int> sizes; std::vector<int> byDev(5,0), cntDev(5,0);
    for(auto&s:eng.states){ if(s.ended>=0) continue; int h=(int)s.hexes.size(); sizes.push_back(h);
        int d=std::max(0,std::min(4,s.devLevel)); byDev[d]+=h; cntDev[d]++; }
    std::sort(sizes.begin(),sizes.end());
    int alive=(int)sizes.size();
    auto pct=[&](int a,int b){ return b? 100.0*a/b : 0.0; };
    printf("SEED %llu  %s  y=%d\n",(unsigned long long)seed,mapPath.c_str(),years);
    printf("  LAND %d (livable %d / harsh %d)\n", land, livable, harsh);
    printf("  CLAIMED %d (%.0f%% of land) | livable %d (%.0f%% of livable) | harsh %d (%.0f%% of harsh)\n",
        claimed, pct(claimed,land), claimedLiv, pct(claimedLiv,livable), claimedHarsh, pct(claimedHarsh,harsh));
    printf("  REALMS alive=%d  hexes: min %d  median %d  mean %.1f  max %d\n",
        alive, alive?sizes.front():0, alive?sizes[alive/2]:0,
        alive? (double)claimed/alive:0.0, alive?sizes.back():0);
    const char* dn[5]={"tribal","chiefdom","settled","feudal","imperial"};
    for(int d=0;d<5;++d) if(cntDev[d]) printf("    dev %-9s: %2d realms, avg %.1f hexes\n",dn[d],cntDev[d],(double)byDev[d]/cntDev[d]);
    return 0;
}
