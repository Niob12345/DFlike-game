// probe_net.cpp — render roads (land) + active trade routes over terrain to
// inspect network density. Mirrors the viewer's active-only filtering.
#include "hexengine.hpp"
#include <cstdio>
#include <cstdint>
using namespace hist;
int main(int argc,char**argv){
    std::string mp=argc>1?argv[1]:"map/world_medium.world";
    int years=argc>2?atoi(argv[2]):4000; uint64_t seed=argc>3?strtoull(argv[3],0,10):7;
    WorldMap m=WorldMap::load(mp); HexEngine e(seed,&m); e.mapSnapInterval=50; e.seedPeoples();
    for(int y=0;y<years;y++) e.tick();
    int W=m.W,H=m.H,N=W*H; const int SC=3, OW=W*SC, OH=H*SC;
    std::vector<uint8_t> img((size_t)N*3);
    for(int i=0;i<N;i++){ uint8_t R,G,B;
        if(m.isOcean(i)){R=22;G=36;B=60;} else {R=210;G=200;B=165;}
        img[i*3]=R;img[i*3+1]=G;img[i*3+2]=B; }
    int roadsDrawn=0, routesDrawn=0;
    for(auto&rd:e.roads){ if(rd.path.size()<2)continue;
        bool aDead=rd.cityA<0||e.cities[rd.cityA].razed, bDead=rd.cityB<0||e.cities[rd.cityB].razed;
        if(aDead||bDead)continue; roadsDrawn++;
        for(int h:rd.path){ if(h<0||h>=N)continue; img[h*3]=60;img[h*3+1]=40;img[h*3+2]=30; } }
    for(auto&r:e.routes){ if(!r.active||r.path.size()<2)continue; routesDrawn++;
        for(int h:r.path){ if(h<0||h>=N)continue; if(r.maritime){img[h*3]=80;img[h*3+1]=200;img[h*3+2]=230;}
            else {img[h*3]=235;img[h*3+1]=140;img[h*3+2]=40;} } }
    // cities (live) as red dots
    int liveCities=0; for(auto&c:e.cities){ if(c.razed||c.hex<0||c.hex>=N)continue; liveCities++;
        img[c.hex*3]=230;img[c.hex*3+1]=30;img[c.hex*3+2]=30; }
    FILE*f=fopen("/tmp/net.rgb","wb");
    for(int oy=0;oy<OH;oy++)for(int ox=0;ox<OW;ox++){ int i=(oy/SC)*W+(ox/SC);
        fputc(img[i*3],f);fputc(img[i*3+1],f);fputc(img[i*3+2],f); }
    fclose(f); FILE*d=fopen("/tmp/net.dim","w"); fprintf(d,"%d %d\n",OW,OH); fclose(d);
    printf("roads(land,live)=%d  routes(active)=%d  liveCities=%d\n",roadsDrawn,routesDrawn,liveCities);
    return 0;
}
