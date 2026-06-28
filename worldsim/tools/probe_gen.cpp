// probe_gen.cpp — sanity check for the C++ world generator port.
#include "worldgen.hpp"
#include "hexengine.hpp"
#include <cstdio>
using namespace hist;
int main(int argc,char**argv){
    GenConfig cfg;
    cfg.seed = argc>1?argv[1]:"aurora-7";
    std::string size = argc>2?argv[2]:"medium";
    if(size=="small"){cfg.W=160;cfg.H=96;} else if(size=="large"){cfg.W=500;cfg.H=300;} else {cfg.W=280;cfg.H=168;}
    WorldMap m = generateWorld(cfg);
    int N=m.N(), land=0, ocean=0, lake=0, river=0, coast=0;
    for(int i=0;i<N;i++){ if(m.isOcean(i))ocean++; else land++; if(m.isLake(i))lake++; if(m.isRiver(i))river++; if(m.isCoast(i))coast++; }
    printf("GEN seed=%s %dx%d  land=%.0f%% ocean=%d lake=%d river=%d coast=%d\n",
        cfg.seed.c_str(),m.W,m.H,100.0*land/N,ocean,lake,river,coast);
    printf("  features=%zu peaks=%zu volcanoes=%zu masterSeed=%llu SEA=%.3f\n",
        m.features.size(),m.peaks.size(),m.volcanoes.size(),(unsigned long long)m.masterSeed,(double)m.seaLevelElev);
    // biome histogram (top few)
    int bh[40]={0}; for(int i=0;i<N;i++) if(m.biome[i]<40) bh[m.biome[i]]++;
    printf("  biome sample:"); for(int b=11;b<=28;b++) if(bh[b]>0) printf(" %d:%d",b,bh[b]); printf("\n");
    // run the history engine a bit to confirm the generated map drives the sim
    HexEngine e(7,&m); e.seedPeoples();
    for(int y=0;y<2000;y++) e.tick();
    int realms=0,cl=0; for(auto&s:e.states) if(s.ended<0)realms++;
    for(int i=0;i<N;i++) if(!m.isOcean(i)&&e.hexOwner[i]>=0)cl++;
    printf("  after 2000y: realms=%d claimed=%.0f%% land  chron=%zu entries\n",
        realms,100.0*cl/std::max(1,land),e.chron.entries.size());
    return 0;
}
