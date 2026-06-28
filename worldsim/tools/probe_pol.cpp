// probe_pol.cpp — dump the political map (owner colours) as raw RGB for visual
// inspection of territory shapes (line-artifact hunt). Upscales each hex.
#include "hexengine.hpp"
#include <cstdio>
#include <cstdint>
#include <cmath>
using namespace hist;
static void hsl(int id,uint8_t&R,uint8_t&G,uint8_t&B){
    double hue=std::fmod((double)id*137.508,360.0); if(hue<0)hue+=360; double s=0.56,l=0.56,h=hue/360.0;
    auto f=[&](double p,double q,double t){ if(t<0)t+=1; if(t>1)t-=1; if(t<1.0/6)return p+(q-p)*6*t;
        if(t<0.5)return q; if(t<2.0/3)return p+(q-p)*(2.0/3-t)*6; return p; };
    double q=l<0.5?l*(1+s):l+s-l*s,p=2*l-q;
    R=(uint8_t)std::lround(f(p,q,h+1.0/3)*255); G=(uint8_t)std::lround(f(p,q,h)*255); B=(uint8_t)std::lround(f(p,q,h-1.0/3)*255);
}
int main(int argc,char**argv){
    std::string mp=argc>1?argv[1]:"map/world_medium.world";
    int years=argc>2?atoi(argv[2]):3000; uint64_t seed=argc>3?strtoull(argv[3],0,10):7;
    WorldMap m=WorldMap::load(mp); HexEngine e(seed,&m); e.seedPeoples();
    for(int y=0;y<years;y++) e.tick();
    int W=m.W,H=m.H; const int SC=3;          // upscale factor
    int OW=W*SC, OH=H*SC;
    FILE*f=fopen("/tmp/pol.rgb","wb");
    for(int oy=0;oy<OH;oy++){ for(int ox=0;ox<OW;ox++){
        int c=ox/SC, r=oy/SC, i=r*W+c; uint8_t R,G,B;
        if(m.isOcean(i)){ R=20;G=34;B=58; }
        else { int o=e.hexOwner[i]; if(o<0){ R=200;G=190;B=150; } else hsl(o,R,G,B); }
        fputc(R,f);fputc(G,f);fputc(B,f);
    }}
    fclose(f);
    FILE*d=fopen("/tmp/pol.dim","w"); fprintf(d,"%d %d\n",OW,OH); fclose(d);
    printf("wrote /tmp/pol.rgb %dx%d (years=%d seed=%llu)\n",OW,OH,years,(unsigned long long)seed);
    return 0;
}
