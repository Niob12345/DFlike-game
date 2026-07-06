// probe_cover.cpp — покрытие карты державами по годам.
#include "hexengine.hpp"
#include <cstdio>
using namespace hist;
static bool harsh(WorldMap&m,int h){ double me=std::max(0.0,m.meters(h)); int b=m.biome[h];
    return me>2500||b==11||b==12||b==13||b==23||b==34; }
int main(int argc,char**argv){
    std::string mp=argc>1?argv[1]:"map/world_medium.world";
    uint64_t seed=argc>2?std::strtoull(argv[2],nullptr,10):7;
    WorldMap m=WorldMap::load(mp); HexEngine e(seed,&m); e.seedPeoples();
    int N=m.N(), land=0,liv=0; for(int i=0;i<N;++i) if(!m.isOcean(i)){++land; if(!harsh(m,i))++liv;}
    int marks[]={1000,2000,3000,5000,8000,10000}; int mi=0;
    printf("SEED %llu %s land=%d (livable=%d)\n",(unsigned long long)seed,mp.c_str(),land,liv);
    for(int y=1;y<=10000;++y){ e.tick();
        if(mi<6 && y==marks[mi]){ int cl=0,clh=0,realms=0;
            for(int i=0;i<N;++i){ if(!m.isOcean(i)&&e.hexOwner[i]>=0){++cl; if(harsh(m,i))++clh;} }
            for(auto&s:e.states) if(s.ended<0)++realms;
            printf("  y=%5d: claimed %5d (%2.0f%% land, %2.0f%% livable; harsh %d) · realms=%d\n",
                y, cl, 100.0*cl/land, 100.0*cl/liv, clh, realms);
            ++mi; }
    }
    return 0;
}
