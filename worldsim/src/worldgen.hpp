// worldgen.hpp — C++17 port of the Tectonic Worldforge generator (genworld.js /
// viewer/worldforge_mod.html). Builds a WorldMap in memory from a GenConfig of
// the same knobs the HTML settings panel exposes (seed, size, sea level,
// continents, mountains, volcanism, erosion, temperature, humidity, rivers,
// lakes, magic, alignment, …). Deterministic: same seed string + knobs ⇒ same
// world (RNG/noise ported verbatim, so output closely matches the HTML).
//
// Only the dense layers the engine consumes (elev/tempC/moist/biome/flags/
// fertility/plate/stress/distVolcano/flowto/accum) plus features/peaks/
// volcanoes/biomeNames are produced — same set the .world exporter wrote.
#pragma once
#include "worldmap.hpp"
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <cstdio>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace hist {

// ---- world-gen configuration (mirrors the HTML settings panel) -------------
struct GenConfig {
    std::string seed = "aurora-7";
    int    W = 280, H = 168;      // map dimensions (size preset)
    bool   wrap = true;
    int    continents = 4;
    double minAlt = -11000, maxAlt = 8849;
    // knobs k.* — all 0..100 unless noted
    double seaLevel = 50, coastline = 55, oceanDepth = 50, tectonics = 50,
           mountains = 60, volcanism = 40, erosion = 45;
    double peaks = 10, volcanoes = 35;            // counts (peaks 0..40, volc 0..100)
    double islands = 45, archipelago = 50, coastIslets = 45;
    double temperature = 0;                       // °C offset, -50..50
    double humidity = 50, rivers = 50, lakes = 50;
    double magic = 35, alignment = 50;
    // долгосрочный климат: горизонт мира + разрешённые типы событий (как в HTML)
    int worldSpan = 10000;
    bool climIceAge = true, climWarming = true, climImpact = true, climVolcanic = true,
         climDrought = true, climPluvial = true, climMana = true, climGrandWinter = true;
};

namespace wg {

// ---- RNG: xmur3 seed + mulberry32 (ported verbatim from genworld.js) -------
inline uint32_t xmur3_seed(const std::string& s){
    uint32_t h = 1779033703u ^ (uint32_t)s.size();
    for(char c : s){ h = (h ^ (uint32_t)(unsigned char)c) * 3432918353u; h = (h<<13)|(h>>19); }
    h = (h ^ (h>>16)) * 2246822507u; h = (h ^ (h>>13)) * 3266489909u; return h ^ (h>>16);
}
struct Rng {
    uint32_t a;
    explicit Rng(const std::string& s){ a = xmur3_seed(s); }
    double operator()(){
        a += 0x6D2B79F5u;
        uint32_t t = (a ^ (a>>15)) * (1u | a);
        t = (t + ((t ^ (t>>7)) * (61u | t))) ^ t;
        return (double)((t ^ (t>>14))) / 4294967296.0;
    }
};
// .world masterSeed: same 64-bit derivation the JS exporter used (seedToU64)
inline uint64_t seedToU64(const std::string& s){
    uint32_t h = 1779033703u ^ (uint32_t)s.size();
    for(char c : s){ h = (h ^ (uint32_t)(unsigned char)c) * 3432918353u; h = (h<<13)|(h>>19); }
    auto step=[&](){ h = (h ^ (h>>16)) * 2246822507u; h = (h ^ (h>>13)) * 3266489909u; return (h ^= (h>>16)); };
    uint32_t lo = step(), hi = step();
    return ((uint64_t)hi<<32) | (uint64_t)lo;
}

// ---- Perlin noise (ported from makeNoise) ----------------------------------
struct Noise {
    uint8_t perm[512];
    Noise(Rng& rng){
        uint8_t p[256]; for(int i=0;i<256;i++) p[i]=(uint8_t)i;
        for(int i=255;i>0;i--){ int j=(int)(rng()*(i+1)); uint8_t t=p[i]; p[i]=p[j]; p[j]=t; }
        for(int i=0;i<512;i++) perm[i]=p[i&255];
    }
    static double fade(double t){ return t*t*t*(t*(t*6-15)+10); }
    static double lerp(double a,double b,double t){ return a+t*(b-a); }
    double dot(int gi,double x,double y,double z) const {
        static const int g[12][3]={{1,1,0},{-1,1,0},{1,-1,0},{-1,-1,0},{1,0,1},{-1,0,1},
            {1,0,-1},{-1,0,-1},{0,1,1},{0,-1,1},{0,1,-1},{0,-1,-1}};
        return g[gi][0]*x+g[gi][1]*y+g[gi][2]*z;
    }
    double operator()(double x,double y,double z) const {
        int X=(int)std::floor(x)&255, Y=(int)std::floor(y)&255, Z=(int)std::floor(z)&255;
        x-=std::floor(x); y-=std::floor(y); z-=std::floor(z);
        double u=fade(x),v=fade(y),w=fade(z);
        int A=perm[X]+Y, AA=perm[A]+Z, AB=perm[A+1]+Z, B=perm[X+1]+Y, BA=perm[B]+Z, BB=perm[B+1]+Z;
        return lerp(lerp(lerp(dot(perm[AA]%12,x,y,z), dot(perm[BA]%12,x-1,y,z),u),
                         lerp(dot(perm[AB]%12,x,y-1,z), dot(perm[BB]%12,x-1,y-1,z),u),v),
                    lerp(lerp(dot(perm[AA+1]%12,x,y,z-1), dot(perm[BA+1]%12,x-1,y,z-1),u),
                         lerp(dot(perm[AB+1]%12,x,y-1,z-1), dot(perm[BB+1]%12,x-1,y-1,z-1),u),v),w);
    }
};

// ---- name generator (ported from makeNamer) --------------------------------
struct Namer {
    Rng& rng;
    Namer(Rng& r):rng(r){}
    std::string operator()(int styleHint=-1){
        static const std::vector<std::vector<std::string>> O={
            {"Kor","Vael","Thal","Mor","Aer","Dra","Sol","Bryn","Cael","Tor","Vyr","Os"},
            {"Ish","Zan","Mei","Tao","Rho","Xan","Qel","Vish","Nor","Suo","Kai"},
            {"Brann","Fjor","Sten","Vald","Holm","Grun","Skar","Eld","Norn","Hael"}};
        static const std::vector<std::vector<std::string>> M={
            {"a","o","e","an","or","el","ad","ir","os"},
            {"a","i","u","en","ai","ou","an"},
            {"a","o","e","u"}};
        static const std::vector<std::vector<std::string>> E={
            {"ia","eth","os","an","ar","or","un","ys","en","al"},
            {"ara","un","eth","io","aan","esh","ur","ai"},
            {"gard","heim","vik","fell","dal","stad","mark","ness"}};
        int pi = (styleHint>=0?styleHint:(int)(rng()*3))%3;
        auto pick=[&](const std::vector<std::string>& a){ return a[(int)(rng()*a.size())]; };
        std::string n = pick(O[pi]) + (rng()<0.55?pick(M[pi]):std::string()) + pick(E[pi]);
        if(!n.empty()) n[0]=(char)std::toupper((unsigned char)n[0]);
        return n;
    }
};

// 40-biome catalog names (display); indices match landBiome/oceanBiome IDs.
inline std::vector<std::string> biomeCatalog(){
    return {"Морской лёд","Коралловый риф","Ламинариевый лес","Прибрежное мелководье",
        "Континентальный шельф","Сумеречная зона","Батиаль","Абиссаль","Ультраабиссаль",
        "Озеро","Болото и марши","Ледник и снега","Полярная пустыня","Арктическая тундра",
        "Тундра","Альпийские луга","Голые скалы","Тайга","Холодная пустыня","Степь",
        "Широколиственный лес","Умеренный дождевой лес","Маквис (средиземном.)","Жаркая пустыня",
        "Саванна","Тропические луга","Муссонный лес","Тропический сезонный лес",
        "Тропический дождевой лес","Мангры","Солончак","Дюнный эрг","Каменистая хамада",
        "Оазис","Выжженная пустошь","Лесотундра","Лесостепь","Облачный лес","Торфяник","Верещатник"};
}

} // namespace wg

// ===========================================================================
//  generateWorld — the full pipeline, returns a ready-to-simulate WorldMap.
// ===========================================================================
inline WorldMap generateWorld(const GenConfig& cfg){
    using namespace wg;
    const int W=cfg.W, H=cfg.H, N=W*H; const bool wrap=cfg.wrap;
    Rng rng(cfg.seed);
    Noise noise(rng), warpNoise(rng);
    auto idx=[&](int c,int r){ return r*W+c; };

    const double targetOcean = 0.34 + (cfg.seaLevel/100.0)*0.56;
    const int    nPlates = (int)std::lround(6 + (cfg.tectonics/100.0)*34);
    const double mtnAmt = (cfg.mountains/100.0)*1.5;
    const double stressScale = 0.5 + (cfg.tectonics/100.0)*1.1;
    const double warpAmt = 0.805;
    const double coastRough = cfg.coastline/100.0;
    const double isletAmt = cfg.coastIslets/100.0;
    const double oceanDepthVar = cfg.oceanDepth/100.0;
    const double erosion = cfg.erosion/100.0;
    const double riverD = cfg.rivers/100.0, lakeD = cfg.lakes/100.0;
    const double globalT = cfg.temperature;
    const double rainfall = 0.55 + (cfg.humidity/100.0)*0.9;
    const double islandAmt = cfg.islands/100.0, archi = cfg.archipelago/100.0, volc = cfg.volcanism/100.0;
    const double magicAmt = cfg.magic/100.0, alignBias = (cfg.alignment-50)/50.0;
    const double minAlt = cfg.minAlt, maxAlt = cfg.maxAlt;

    auto wdx=[&](double a,double b){ double d=a-b; if(wrap){ if(d>W/2.0)d-=W; if(d<-W/2.0)d+=W; } return d; };
    auto fbm=[&](double x,double y,double f,int oct){ double a=1,s=0,nrm=0;
        for(int o=0;o<oct;o++){ double v;
            if(wrap){ double ang=(x/W)*2*M_PI, R=W/(2*M_PI);
                v=noise(std::cos(ang)*R*f*0.0628, y*f*0.02, std::sin(ang)*R*f*0.0628); }
            else v=noise(x*f*0.02, y*f*0.02, 13.37);
            s+=v*a; nrm+=a; a*=0.5; f*=2; } return s/nrm; };
    auto warpedSample=[&](double c,double r,double f,int oct){
        double wx=warpAmt*fbm(c+131,r+57,f*0.5,2)*6, wy=warpAmt*fbm(c+311,r+929,f*0.5,2)*6;
        return fbm(c+wx,r+wy,f,oct); };
    auto ridged=[&](double c,double r,double freq,int oct){ double sum=0,amp=0.5,f=freq,w=1,norm=0;
        for(int o=0;o<oct;o++){ double n=fbm(c+o*37.3,r+o*13.1,f,1); n=1-std::fabs(n); n*=n; n*=w;
            w=std::max(0.0,std::min(1.0,n*2.2)); sum+=n*amp; norm+=amp; amp*=0.5; f*=2; } return sum/norm; };
    // hex neighbours (odd-r)
    static const int ODD[2][6][2]={{{+1,0},{0,-1},{-1,-1},{-1,0},{-1,+1},{0,+1}},
                                   {{+1,0},{+1,-1},{0,-1},{-1,0},{0,+1},{+1,+1}}};
    auto neighInto=[&](int i,int out[6])->int{ int c=i%W,r=i/W; const auto&t=ODD[r&1]; int n=0;
        for(int k=0;k<6;k++){ int nc=c+t[k][0],nr=r+t[k][1]; if(nr<0||nr>=H)continue;
            if(nc<0||nc>=W){ if(wrap)nc=(nc%W+W)%W; else continue; } out[n++]=nr*W+nc; } return n; };

    // 1. CONTINENTAL CORES
    struct Core{ double x,y,rad,ax,ay,rot; };
    std::vector<Core> cores;
    for(int i=0;i<cfg.continents;i++) cores.push_back({rng()*W, 0.14*H+rng()*0.72*H,
        (0.13+rng()*0.13)*H, 0.65+rng()*0.8, 0.65+rng()*0.8, rng()*6.283});
    const double BIGWARP=H*0.17;
    std::vector<double> cont(N);
    for(int r=0;r<H;r++)for(int c=0;c<W;c++){
        double wx=warpedSample(c+417,r+913,0.55,4)*BIGWARP, wy=warpedSample(c+1231,r+77,0.55,4)*BIGWARP;
        double sc=c+wx, sr=r+wy, best=-2;
        for(auto&co:cores){ double dx=wdx(sc,co.x),dy=sr-co.y,ca=std::cos(co.rot),sa=std::sin(co.rot);
            double rx=(dx*ca+dy*sa)/co.ax, ry=(-dx*sa+dy*ca)/co.ay;
            double v=1-std::sqrt(rx*rx+ry*ry)/co.rad; if(v>best)best=v; }
        double cn=fbm(c+700,r+1300,0.9,5)*(0.30+coastRough*0.30)+fbm(c+2200,r+640,2.1,4)*(0.05+coastRough*0.42);
        cont[idx(c,r)]=std::max(-1.0,best+cn);
    }
    auto contAt=[&](double x,double y){ double best=-2; for(auto&co:cores){ double dx=wdx(x,co.x),dy=y-co.y;
        double v=1-std::sqrt(dx*dx+dy*dy)/co.rad; if(v>best)best=v; } return std::max(-1.0,best); };

    // 2. PLATES (warped Voronoi)
    struct Seed{ double x,y,vx,vy; };
    std::vector<Seed> seeds;
    for(int i=0;i<nPlates;i++){ double a=rng()*6.283, sp=0.4+rng()*0.9;
        seeds.push_back({rng()*W,rng()*H,std::cos(a)*sp,std::sin(a)*sp}); }
    std::vector<int16_t> plateOf(N); std::vector<double> stress(N,0);
    const double PW=W*0.045;
    for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r);
        double ox=PW*(warpNoise(c*0.05,r*0.05,1.3)+0.5*warpNoise(c*0.11,r*0.11,4.1));
        double oy=PW*(warpNoise(c*0.05+50,r*0.05+50,7.7)+0.5*warpNoise(c*0.11+9,r*0.11+9,2.2));
        double sc=c+ox, sr=r+oy; int b1=-1,b2=-1; double d1=1e9,d2=1e9;
        for(int s=0;s<(int)seeds.size();s++){ double dx=wdx(sc,seeds[s].x),dy=sr-seeds[s].y,d=dx*dx+dy*dy;
            if(d<d1){d2=d1;b2=b1;d1=d;b1=s;}else if(d<d2){d2=d;b2=s;} }
        plateOf[i]=(int16_t)b1;
        if(b2>=0){ auto&A=seeds[b1];auto&B=seeds[b2]; double nx=wdx(B.x,A.x),ny=B.y-A.y,nl=std::hypot(nx,ny); if(nl==0)nl=1; nx/=nl;ny/=nl;
            double rel=(A.vx-B.vx)*nx+(A.vy-B.vy)*ny;
            double edge=1-std::min(1.0,(std::sqrt(d2)-std::sqrt(d1))/7);
            stress[i]=rel*std::max(0.0,edge)*stressScale; }
    }

    // 3. ELEVATION + ISLANDS
    std::vector<double> elev(N,0);
    struct Hot{ double x,y,ang,len,h; int n; };
    std::vector<Hot> hotspots; int nHot=(int)std::lround(volc*10);
    for(int i=0;i<nHot;i++){ double x=0,y=0; int tries=0; do{ x=rng()*W; y=0.12*H+rng()*0.76*H; tries++; }while(tries<20&&contAt(x,y)>-0.15);
        hotspots.push_back({x,y,rng()*6.283,4+rng()*10,0.4+rng()*0.5,2+(int)(rng()*5)}); }
    struct BIsl{ double x,y,rad,h; };
    std::vector<BIsl> bigIslands; int nBig=(int)std::lround((islandAmt*0.5+archi*0.5)*5);
    for(int i=0;i<nBig;i++){ double x=0,y=0; int tries=0; do{ x=rng()*W; y=0.14*H+rng()*0.72*H; tries++; }while(tries<25&&contAt(x,y)>-0.2);
        bigIslands.push_back({x,y,(0.03+rng()*0.06)*H,0.25+rng()*0.4}); }
    for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r);
        double detail=warpedSample(c,r,3,5), med=warpedSample(c+90,r+40,7,4);
        double lat=(double)r/(H-1), polar=std::sin(lat*M_PI), cv=cont[i], e;
        if(cv<=-0.2){ e=cv*0.9+(detail*0.3+med*0.12)*(oceanDepthVar*2); }
        else { double coast=std::min(1.0,(cv+0.2)/0.30); double base=0.04+coast*0.30;
            base+=warpedSample(c+260,r+730,1.0,3)*0.16; e=base+detail*0.14+med*0.09; }
        if(e<0.04){ double aLarge=warpedSample(c+500,r+300,5,3), aSmall=warpedSample(c+800,r+650,12,3);
            double aField=aLarge*0.6+aSmall*0.5, gate=0.93-isletAmt*0.75;
            if(aField>gate) e+=(aField-gate)*(1.0+isletAmt*2.0);
            for(auto&b:bigIslands){ double dx=wdx(c,b.x),dy=r-b.y,d=std::sqrt(dx*dx+dy*dy)/b.rad; if(d<1.4)e+=std::max(0.0,(1-d))*b.h*1.3; }
            for(auto&hs:hotspots)for(int s=0;s<hs.n;s++){ double px=hs.x+std::cos(hs.ang)*hs.len*s,py=hs.y+std::sin(hs.ang)*hs.len*s;
                double dx=wdx(c,px),dy=r-py,d=std::hypot(dx,dy); if(d<2.6)e+=std::max(0.0,(2.6-d)/2.6)*hs.h*(1-(double)s/(hs.n+1)); } }
        e*=(0.5+0.5*polar); elev[i]=e;
    }
    for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r); double s=stress[i]; bool land=cont[i]>-0.2;
        if(land){ if(s>0)elev[i]+=s*mtnAmt*1.28; else elev[i]+=s*0.3;
            double mask=std::max(0.0,fbm(c+1200,r+800,2.2,3)); elev[i]+=ridged(c+15,r+99,4.5,4)*mask*mtnAmt*0.82;
            double plat=fbm(c+640,r+410,1.5,2); if(plat>0.64)elev[i]+=(plat-0.64)*mtnAmt*0.5;
        } else { if(s>0)elev[i]+=s*mtnAmt*0.5; if(s<0)elev[i]+=-s*mtnAmt*0.7;
            double sm=ridged(c+900,r+250,6,3); elev[i]+=sm*0.16+std::max(0.0,sm-0.84)*1.5*islandAmt; } }
    const double REF_LO=-1.25, RSPAN=2.7-REF_LO;
    for(int i=0;i<N;i++) elev[i]=std::max(0.0,std::min(1.0,(elev[i]-REF_LO)/RSPAN));

    // 4. HYDRAULIC EROSION
    if(erosion>0){ int drops=(int)std::floor(N*0.5*erosion); double er=0.3*erosion,inertia=0.05,cap=4,evap=0.02;
        for(int d=0;d<drops;d++){ double px=rng()*(W-1),py=1+rng()*(H-3),dx=0,dy=0,vel=1,water=1,sed=0;
            for(int st=0;st<26;st++){ int x0=(int)std::floor(px),y0=(int)std::floor(py); if(y0<1||y0>=H-1)break;
                double fx=px-x0,fy=py-y0; int x1=wrap?(x0+1)%W:std::min(x0+1,W-1);
                double h00=elev[y0*W+x0],h10=elev[y0*W+x1],h01=elev[(y0+1)*W+x0],h11=elev[(y0+1)*W+x1];
                double gx=(h10-h00)*(1-fy)+(h11-h01)*fy, gy=(h01-h00)*(1-fx)+(h11-h10)*fx;
                dx=dx*inertia-gx*(1-inertia); dy=dy*inertia-gy*(1-inertia); double L=std::hypot(dx,dy); if(L==0)L=1; dx/=L;dy/=L;
                double hOld=h00*(1-fx)*(1-fy)+h10*fx*(1-fy)+h01*(1-fx)*fy+h11*fx*fy;
                px+=dx;py+=dy; if(py<1||py>=H-1)break; if(wrap)px=std::fmod(px+W,W); else if(px<0||px>=W-1)break;
                int nx0=(int)std::floor(px),ny0=(int)std::floor(py); double nfx=px-nx0,nfy=py-ny0; int nx1=wrap?(nx0+1)%W:std::min(nx0+1,W-1);
                double n00=elev[ny0*W+nx0],n10=elev[ny0*W+nx1],n01=elev[(ny0+1)*W+nx0],n11=elev[(ny0+1)*W+nx1];
                double hNew=n00*(1-nfx)*(1-nfy)+n10*nfx*(1-nfy)+n01*(1-nfx)*nfy+n11*nfx*nfy, dh=hNew-hOld;
                double capac=std::max(-dh,0.0005)*vel*water*cap;
                if(sed>capac||dh>0){ double drop=dh>0?std::min(dh,sed):(sed-capac)*0.25; sed-=drop;
                    elev[y0*W+x0]+=drop*(1-fx)*(1-fy); elev[y0*W+x1]+=drop*fx*(1-fy); elev[(y0+1)*W+x0]+=drop*(1-fx)*fy; elev[(y0+1)*W+x1]+=drop*fx*fy; }
                else { double e2=std::min((capac-sed)*er,-dh); sed+=e2;
                    elev[y0*W+x0]-=e2*(1-fx)*(1-fy); elev[y0*W+x1]-=e2*fx*(1-fy); elev[(y0+1)*W+x0]-=e2*(1-fx)*fy; elev[(y0+1)*W+x1]-=e2*fx*fy; }
                vel=std::sqrt(std::max(0.0,vel*vel+dh*-0.49)); water*=(1-evap); if(water<0.01)break; } }
        for(int i=0;i<N;i++) elev[i]=std::max(0.0,std::min(1.0,elev[i])); }

    // LONE STRATOVOLCANOES
    std::vector<int> coneSites;
    { int nC=(int)std::lround((cfg.volcanoes/100.0)*7);
      for(int v=0;v<nC;v++){ int x=0,y=0; bool ok=false;
        for(int tries=0;tries<60&&!ok;tries++){ x=(int)(rng()*W); y=(int)((0.12+rng()*0.74)*H); int i0=idx(x,y);
            if(cont[i0]<0)continue; if(elev[i0]<0.40||elev[i0]>0.58)continue;
            bool flat=true; static const int dd[6][2]={{1,0},{-1,0},{0,1},{0,-1},{2,0},{-2,0}};
            for(auto&p:dd){ int cc=x+p[0]; if(cc<0||cc>=W){ if(wrap)cc=(cc+W)%W; else continue; } int rr=y+p[1]; if(rr<1||rr>=H-1)continue;
                if(std::fabs(elev[idx(cc,rr)]-elev[i0])>0.03){flat=false;break;} } if(flat)ok=true; }
        if(!ok)continue; double hgt=0.17+rng()*0.13, rad=1.5+rng()*1.5;
        for(int dr=-6;dr<=6;dr++){ int rr=y+dr; if(rr<1||rr>=H-1)continue;
            for(int dc=-6;dc<=6;dc++){ int cc=x+dc; if(cc<0||cc>=W){ if(wrap)cc=(cc+W)%W; else continue; }
                double d=std::hypot((double)dc,(double)dr)/rad; if(d>2.4)continue; int j=idx(cc,rr); elev[j]=std::min(1.0,elev[j]+hgt*std::exp(-d*d*1.35)); } }
        coneSites.push_back(idx(x,y)); } }

    // SEA level (percentile) + ocean mask
    std::vector<double> sorted=elev; std::sort(sorted.begin(),sorted.end());
    double SEA=sorted[std::min(N-1,std::max(0,(int)std::floor(targetOcean*N)))];
    std::vector<uint8_t> isOcean(N); for(int i=0;i<N;i++) isOcean[i]=elev[i]<SEA?1:0;
    auto elevToM=[&](double e){ return e>=SEA ? (e-SEA)/(1-SEA)*maxAlt : -(SEA-e)/SEA*(-minAlt); };

    // OCEAN CURRENTS → temperature anomaly, then BFS its origin onto land
    std::vector<double> curAnom(N,0);
    for(int i=0;i<N;i++) if(isOcean[i]){ int c=i%W,r=i/W; double lat=((double)r/(H-1))*2-1;
        double swirl=warpedSample(c+1500,r+1500,1.2,3);
        double vy=-std::sin(lat*M_PI)*0.5+warpedSample(c+220,r+990,1.0,3)*0.5;
        double polewardness=(lat>0? vy : -vy);
        curAnom[i]=(swirl*4.5)+polewardness*-3.5*((lat<0)?-1:1); }
    std::vector<double> distO(N,1e9), originA(N,0); std::vector<int> cq; size_t cqh=0;
    for(int i=0;i<N;i++) if(isOcean[i]){ distO[i]=0; originA[i]=curAnom[i]; cq.push_back(i); }
    while(cqh<cq.size()){ int i=cq[cqh++]; double nd=distO[i]+1; int nb[6],nn=neighInto(i,nb);
        for(int k=0;k<nn;k++) if(nd<distO[nb[k]]){ distO[nb[k]]=nd; originA[nb[k]]=originA[i]; cq.push_back(nb[k]); } }
    double contScale=std::max(6.0,W*0.055); std::vector<double> continental(N);
    for(int i=0;i<N;i++) continental[i]=isOcean[i]?0:1-std::exp(-distO[i]/contScale);

    // 5. CLIMATE — temperature
    std::vector<double> tempC(N), moist(N);
    for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r);
        double latE=(((double)r/(H-1))*2-1)+warpedSample(c+777,r+333,1.1,3)*0.42+warpedSample(c+55,r+912,3.0,2)*0.12;
        double lat=std::min(1.0,std::fabs(latE)); double m=std::max(0.0,elevToM(elev[i]));
        double t=30-lat*lat*44; t-=m/1000*6.5;
        double contEffect=lat<0.4?(0.42-lat):(0.42-lat)*0.55; t+=continental[i]*contEffect*17;
        t+=isOcean[i]?curAnom[i]:originA[i]*(1-continental[i])*0.65; t+=globalT;
        t+=warpedSample(c+11,r+11,7,3)*4.2; t+=warpedSample(c+311,r+711,17,2)*2.5; tempC[i]=t; }

    // humidity — warped wind, multi-pass
    for(int i=0;i<N;i++) moist[i]=isOcean[i]?1.0:0.0;
    for(int pass=0;pass<5;pass++){ double po=pass*379.3;
        for(int sweep=0;sweep<2;sweep++)
        for(int r=1;r<H-1;r++){ double latA=std::fabs(((double)r/(H-1))*2-1);
            for(int c0=0;c0<W;c0++){ int c=sweep?W-1-c0:c0,i=idx(c,r); if(isOcean[i]){moist[i]=1;continue;}
                double wLat=latA+warpedSample(c+po+401,r+po+99,1.4,3)*0.38+warpedSample(c+po+88,r+po+55,4.5,2)*0.14;
                int dir=wLat<0.28?-1:wLat<0.62?1:-1;
                int sc=wrap?((c-dir+W)%W):std::max(0,std::min(W-1,c-dir));
                int meridOff=warpedSample(c+po+701,r+po+303,2.2,2)>0?1:-1, rM=std::max(0,std::min(H-1,r+meridOff));
                double upW=(moist[idx(sc,r)]+moist[idx(c,rM)]*0.38)/1.38;
                double rise=std::max(0.0,elev[i]-std::max(elev[idx(sc,r)],elev[idx(c,rM)]));
                double conv=std::max(0.0,warpedSample(c+po+150,r+po+777,6,3))*(0.18+std::max(0.0,std::min(28.0,tempC[i]))*0.004);
                double mm=(upW*0.952-rise*1.55+conv)*rainfall; mm=std::max(0.0,std::min(1.0,mm));
                if(mm>moist[i])moist[i]=mm; } } }
    double humBias=(cfg.humidity-50)/50.0;
    for(int i=0;i<N;i++) if(!isOcean[i]){ int c=i%W,r=i/W;
        double province=warpedSample(c+970,r+1330,0.9,4)*0.85+warpedSample(c+213,r+876,4.0,3)*0.26+warpedSample(c+512,r+221,11.0,2)*0.15;
        double mm=moist[i]*(1-0.52*continental[i]); mm=mm*(0.76+0.46*(province*0.5+0.5));
        double latZ=std::fabs((((double)r/(H-1))*2-1)+warpedSample(c+777,r+333,1.1,3)*0.3);
        mm+=std::exp(-std::pow(latZ/0.13,2))*0.15; mm-=std::exp(-std::pow((latZ-0.35)/0.14,2))*0.18; mm+=humBias*0.18;
        double mtr=std::max(0.0,elevToM(elev[i]));
        if(mtr>900)mm+=std::min(0.22,(mtr-900)/4200)*(0.5+0.5*std::max(0.0,province));
        mm+=std::max(0.0,ridged(c+311,r+177,3.5,3)-0.55)*0.5;
        double tt=tempC[i]; if(tt<0){ double capw=tt<=-22?0.08:0.08+(tt+22)/22*0.30; mm=std::min(mm,capw); }
        moist[i]=std::max(0.0,std::min(1.0,mm)); }
    { std::vector<double> tmp=moist, tt=tempC;
      for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r); if(isOcean[i])continue;
        double sm=tmp[i],stc=tt[i]; int nb[6],nn=neighInto(i,nb),n=1;
        for(int k=0;k<nn;k++){ sm+=tmp[nb[k]]; stc+=tt[nb[k]]; n++; } moist[i]=sm/n; tempC[i]=stc/n; } }

    // blurred humidity for biome decision
    std::vector<double> moistB=moist;
    for(int pass=0;pass<3;pass++){ std::vector<double> tmp=moistB;
        for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r); if(isOcean[i])continue;
            double sm=tmp[i]*2; int nb[6],nn=neighInto(i,nb),n=2; for(int k=0;k<nn;k++){ sm+=tmp[nb[k]]; n++; } moistB[i]=sm/n; } }

    // 6. LAKES + RIVERS (priority-flood, Strahler order)
    std::vector<double> filled(N,0); std::vector<uint8_t> vis(N,0);
    std::vector<double> hv; std::vector<int> hi;
    auto hpush=[&](double v,int i){ hv.push_back(v); hi.push_back(i); int n=(int)hv.size()-1;
        while(n>0){ int p=(n-1)>>1; if(hv[p]<=hv[n])break; std::swap(hv[p],hv[n]); std::swap(hi[p],hi[n]); n=p; } };
    auto hpop=[&](double& ov,int& oi){ ov=hv[0]; oi=hi[0]; int l=(int)hv.size()-1; hv[0]=hv[l]; hi[0]=hi[l]; hv.pop_back(); hi.pop_back();
        int n=0,L=(int)hv.size(); while(true){ int s=n,a=2*n+1,b=2*n+2; if(a<L&&hv[a]<hv[s])s=a; if(b<L&&hv[b]<hv[s])s=b; if(s==n)break; std::swap(hv[s],hv[n]); std::swap(hi[s],hi[n]); n=s; } };
    std::vector<int> drainTo(N,-1);
    for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r); if(isOcean[i]||r==0||r==H-1){ filled[i]=elev[i]; vis[i]=1; hpush(elev[i],i); } }
    while(!hv.empty()){ double e; int i; hpop(e,i); int nb[6],nn=neighInto(i,nb);
        for(int k=0;k<nn;k++){ int q=nb[k]; if(vis[q])continue; double ne=std::max(elev[q],e); filled[q]=ne; vis[q]=1; drainTo[q]=i; hpush(ne,q); } }
    std::vector<uint8_t> isLake(N,0); double lt=0.012*(1.4-lakeD);
    for(int i=0;i<N;i++) if(!isOcean[i]&&filled[i]-elev[i]>lt) isLake[i]=1;
    std::vector<int> flowto(N,-1);
    for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r); if(isOcean[i])continue;
        int best=-1; double be=filled[i]; int nb[6],nn=neighInto(i,nb);
        for(int k=0;k<nn;k++) if(filled[nb[k]]<be){ be=filled[nb[k]]; best=nb[k]; } if(best<0)best=drainTo[i]; flowto[i]=best; }
    std::vector<int> order(N); for(int i=0;i<N;i++) order[i]=i;
    std::sort(order.begin(),order.end(),[&](int a,int b){ return filled[a]>filled[b]; });
    std::vector<double> accum(N); for(int i=0;i<N;i++) accum[i]=isOcean[i]?0:(0.15+moist[i]*1.1);
    for(int i:order){ int t=flowto[i]; if(t>=0&&!isOcean[t])accum[t]+=accum[i]; }
    double maxA=1; for(int i=0;i<N;i++) if(accum[i]>maxA)maxA=accum[i];
    std::vector<uint8_t> isRiver(N,0); double rt=maxA*(0.17-riverD*0.155)+6;
    for(int i=0;i<N;i++) if(!isOcean[i]&&!isLake[i]&&accum[i]>rt) isRiver[i]=1;
    for(int i=0;i<N;i++){ if(!isRiver[i])continue; int j=flowto[i],guard=0; while(j>=0&&!isOcean[j]&&!isLake[j]&&guard++<8000){ isRiver[j]=1; j=flowto[j]; } }
    std::vector<uint8_t> riverOrder(N,0);
    for(int i:order){ if(!isRiver[i])continue; if(riverOrder[i]==0)riverOrder[i]=1; int t=flowto[i];
        if(t>=0&&isRiver[t]){ uint8_t o=riverOrder[i]; if(riverOrder[t]==0)riverOrder[t]=o;
            else if(riverOrder[t]==o)riverOrder[t]=(uint8_t)std::min(7,o+1); else riverOrder[t]=std::max(riverOrder[t],o); } }

    // РЕЧНЫЕ ДЕЛЬТЫ: крупные реки у устья разветвляются на рукава (как в HTML).
    { std::vector<int> mouths;
      for(int i=0;i<N;i++) if(isRiver[i]&&flowto[i]>=0&&isOcean[flowto[i]]&&(riverOrder[i]>=2||accum[i]>maxA*0.08)) mouths.push_back(i);
      std::sort(mouths.begin(),mouths.end(),[&](int a,int b){return accum[a]>accum[b];});
      int want=(int)std::lround(1+riverD*9), made=0; std::vector<std::pair<int,int>> taken;
      for(int mth:mouths){ if(made>=want)break; int mc=mth%W,mr=mth/W; bool near=false;
        for(auto&p:taken){ double dx=wdx(mc,p.first),dy=mr-p.second; if(dx*dx+dy*dy<110){near=true;break;} } if(near)continue;
        if(rng()>0.30+riverD*0.65)continue;
        int f=mth; int back=2+(int)(rng()*3);   // подняться вверх к точке разветвления
        for(int s=0;s<back;s++){ int best=-1; double ba=-1; int fc=f%W,fr=f/W; int nb[6],nn=neighInto(f,nb);
          for(int k=0;k<nn;k++){ int q=nb[k]; if(isRiver[q]&&flowto[q]==f&&accum[q]>ba){ba=accum[q];best=q;} } (void)fc;(void)fr; if(best<0)break; f=best; }
        int nCh=1+std::min(2,(int)(rng()*(0.8+riverD*2.4))); uint8_t ord=(uint8_t)std::max(2,(int)riverOrder[mth]); bool carved=false;
        for(int ch=0;ch<nCh;ch++){ std::vector<int> path; int cur=f,guard=0; bool reached=false;
          while(guard++<9){ int cc=cur%W,cr=cur/W; int best=-1; double bs=1e9; int sea=-1; int nb[6],nn=neighInto(cur,nb);
            for(int k=0;k<nn;k++){ int q=nb[k]; if(isOcean[q]){sea=q;continue;}
              if(isRiver[q]||isLake[q]||std::find(path.begin(),path.end(),q)!=path.end())continue;
              if(elev[q]>elev[f]+0.012)continue; double sc2=elev[q]+rng()*0.006; if(sc2<bs){bs=sc2;best=q;} } (void)cc;(void)cr;
            if(sea>=0&&(best<0||((int)path.size()>=2&&rng()<0.6))){ path.push_back(sea); reached=true; break; }
            if(best<0)break; path.push_back(best); cur=best; }
          if(!reached||path.size()<2)continue;
          for(size_t s=0;s+1<path.size();s++){ int a=path[s]; if(isOcean[a])break; isRiver[a]=1; riverOrder[a]=std::max(riverOrder[a],ord); flowto[a]=path[s+1]; }
          carved=true; }
        if(carved){ made++; taken.push_back({mc,mr}); } } }

    // 7. BIOMES
    auto oceanBiome=[&](double e,double t)->int{ double d=-elevToM(e);
        if(t<-1.7)return 0; if(d<70){ if(t>=21&&t<33)return 1; if(t<=12)return 2; return 3; }
        if(d<200)return 4; if(d<1000)return 5; if(d<3000)return 6; if(d<6000)return 7; return 8; };
    auto landBiome=[&](double t,double m,double el,double lat)->int{ double meters=std::max(0.0,elevToM(el));
        double P=std::pow(m,1.15)*3000+40;
        if(t>=19){ double sez=std::exp(-std::pow((std::fabs(lat)-0.27)/0.16,2)); P*=1-0.38*sez; }
        P=std::max(0.0,P-std::max(0.0,t-27)*34);
        if(t>44)return 34; double snow=4900-std::fabs(lat)*3600;
        if(meters>snow&&t<3)return 11; if(meters>snow-650&&t<6)return 16; if(meters>2900&&t>0&&t<8)return 15;
        if(meters>1500&&meters<2900&&t>=12&&t<22&&P>1700)return 37;
        if(t<-13)return P>230?11:P<100?12:13; if(t<-7)return P<110?12:13;
        if(t<0)return P<110?18:(t>-2.5&&P>340?35:14);
        if(t<7)return P<110?18:P<380?19:(t<1.5?35:17);
        if(t<15)return P<115?18:P<380?19:P<560?36:P<1100?20:21;
        if(t<22)return P<150?23:P<420?22:P<1050?20:21;
        if(P<150)return 23; if(P<700)return 24; if(P<1000)return 25; if(P<1500)return 26; if(P<2300)return 27; return 28; };
    std::vector<uint8_t> biome(N,0);
    for(int i=0;i<N;i++){
        if(isOcean[i]){ biome[i]=(uint8_t)oceanBiome(elev[i],tempC[i]); continue; }
        if(isLake[i]){ int lc=i%W,lr=i/W; biome[i]=(moistB[i]<0.17&&tempC[i]>6&&warpedSample(lc+1444,lr+888,5,3)>-0.2)?30:9; continue; }
        int c=i%W,r=i/W; double lat=((double)r/(H-1))*2-1; int b=landBiome(tempC[i],moistB[i],elev[i],lat);
        double meters=elevToM(elev[i]),t=tempC[i]; int nb[6],nn=neighInto(i,nb);
        double sl=0; bool lakeN=false,rivN=false,oceanN=false;
        for(int k=0;k<nn;k++){ sl+=std::fabs(elev[nb[k]]-elev[i]); if(isLake[nb[k]])lakeN=true; if(isRiver[nb[k]])rivN=true; if(isOcean[nb[k]])oceanN=true; }
        sl/=nn; double dep=filled[i]-elev[i], bog=warpedSample(c+1444,r+888,5,3);
        if(t>-1&&meters<420&&b!=11&&b!=16&&b!=15&&b!=34){ double wet=moistB[i];
            if((dep>0.0010&&wet>0.34&&bog>-0.08)||(sl<0.011&&wet>0.47&&accum[i]>rt*0.20&&bog>0.16)
             ||((lakeN||rivN)&&sl<0.009&&wet>0.52&&bog>0.40)) b=(t<8.5?38:10); }
        if(t>0&&moistB[i]<0.30&&b!=38&&b!=10){ if((dep>0.0008&&bog>0.05)||(lakeN&&moistB[i]<0.22&&bog>0.25))b=30; }
        if(((b>=24&&b<=29)||b==10)&&t>22&&meters<60&&oceanN)b=29;
        if(b==23){ double dune=warpedSample(c+2222,r+331,2.6,3); if(sl<0.012&&dune>0.34)b=31; else if(meters>1150||sl>0.05||dune<-0.55)b=32; }
        if((b==23||b==31||b==32||b==30||b==18)&&lakeN&&t>4&&bog>0.05)b=33;
        if(b==23||b==18||b==31||b==32){ bool onRiv=isRiver[i], bigNb=isRiver[i]&&riverOrder[i]>=2;
            if(!bigNb)for(int k=0;k<nn;k++) if(isRiver[nb[k]]&&riverOrder[nb[k]]>=2){bigNb=true;break;}
            if(onRiv||bigNb)b=(b==18)?19:(t>22?24:22);
            else for(int k=0;k<nn;k++) if(isRiver[nb[k]]){ b=(b==18)?19:((b==23||b==31||b==32)?33:b); break; } }
        if((b==20||b==17||b==36)&&t>=4&&t<13&&continental[i]<0.25&&moistB[i]>0.18&&moistB[i]<0.42&&bog<-0.18)b=39;
        biome[i]=(uint8_t)b;
    }

    // VOLCANOES (cones + convergent peaks) → distV
    struct Volc{ int i; std::string name; std::string status; int m; };
    std::vector<Volc> volcanoes; int volcN=(int)std::lround((cfg.volcanoes/100.0)*32);
    if(volcN>0){ struct Cand{ int i; double score,conv; }; std::vector<Cand> cand;
        for(int r=1;r<H-1;r++)for(int c=0;c<W;c++){ int i=idx(c,r); if(isOcean[i])continue; double m=elevToM(elev[i]); if(m<700)continue;
            bool loc=true; int nb[6],nn=neighInto(i,nb); for(int k=0;k<nn;k++) if(elev[nb[k]]>elev[i]){loc=false;break;}
            double conv=stress[i]; double score=(loc?2:0)+(conv>0.4?2.4:0)+(m/maxAlt)*2; if(score>1.3)cand.push_back({i,score,conv}); }
        std::sort(cand.begin(),cand.end(),[](const Cand&a,const Cand&b){return a.score>b.score;});
        double md=std::max(4.0,W*0.022), act=cfg.volcanoes/100.0; Namer vn(rng);
        auto farEnough=[&](int i){ int c=i%W,r=i/W; for(auto&v:volcanoes){ double dx=wdx(c,v.i%W),dy=r-(v.i/W); if(dx*dx+dy*dy<md*md)return false; } return true; };
        for(int ci:coneSites){ if((int)volcanoes.size()>=volcN)break; if(!farEnough(ci))continue; double roll=rng();
            std::string st=roll<0.45+act*0.35?"active":roll<0.78?"dormant":"extinct";
            volcanoes.push_back({ci,"влк. "+vn(),st,(int)std::lround(elevToM(elev[ci]))}); }
        for(auto&cc:cand){ if((int)volcanoes.size()>=volcN)break; if(!farEnough(cc.i))continue; double roll=rng(); std::string st;
            if(cc.conv>0.55&&roll<0.45+act*0.4)st="active"; else if(roll<0.4+act*0.25)st="dormant"; else st="extinct";
            volcanoes.push_back({cc.i,"влк. "+vn(),st,(int)std::lround(elevToM(elev[cc.i]))}); } }
    std::vector<uint8_t> distVolcano(N,99);
    if(!volcanoes.empty()){ std::vector<int> vq; size_t vqh=0; for(auto&v:volcanoes){ distVolcano[v.i]=0; vq.push_back(v.i); }
        while(vqh<vq.size()){ int i=vq[vqh++]; int nd=distVolcano[i]+1; if(nd>13)continue; int nb[6],nn=neighInto(i,nb);
            for(int k=0;k<nn;k++) if(nd<distVolcano[nb[k]]){ distVolcano[nb[k]]=(uint8_t)nd; vq.push_back(nb[k]); } } }

    // SOIL FERTILITY
    auto FERTB=[&](int b)->double{ switch(b){ case 10:return 0.72; case 11:return 0.01; case 12:return 0.04; case 13:return 0.06;
        case 14:return 0.12; case 15:return 0.18; case 16:return 0.02; case 17:return 0.22; case 18:return 0.07; case 19:return 0.95;
        case 20:return 0.72; case 21:return 0.58; case 22:return 0.48; case 23:return 0.04; case 24:return 0.52; case 25:return 0.58;
        case 26:return 0.62; case 27:return 0.55; case 28:return 0.42; case 29:return 0.58; case 30:return 0.03; case 31:return 0.01;
        case 32:return 0.02; case 33:return 0.95; case 34:return 0.0; case 35:return 0.30; case 36:return 0.92; case 37:return 0.50;
        case 38:return 0.30; case 39:return 0.35; default:return 0.0; } };
    std::vector<double> fertility(N,0);
    for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r); if(isOcean[i]||isLake[i]){ fertility[i]=0; continue; }
        int b=biome[i]; double f=FERTB(b); double t=tempC[i],m=moist[i],meters=std::max(0.0,elevToM(elev[i]));
        bool isTropical=(b>=24&&b<=29)||b==33; if(!isTropical)f*=0.45+0.55*std::exp(-std::pow((t-14)/14,2));
        double mOpt=(b==19||b==20||b==36)?0.55:((b==23||b==18||(b>=30&&b<=33))?0.15:0.62);
        f*=0.5+0.5*std::exp(-std::pow((m-mOpt)/0.34,2));
        double sl=0; int nb[6],nn=neighInto(i,nb); for(int k=0;k<nn;k++) sl+=std::fabs(elev[nb[k]]-elev[i]); sl/=6;
        f*=std::max(0.3,1-sl*14); f*=std::max(0.25,1-meters/5000);
        if(sl<0.015)for(int k=0;k<nn;k++) if(isRiver[nb[k]]){ f=std::min(1.0,f+0.20); break; }
        if(distVolcano[i]<11)f=std::min(1.0,f+(1-distVolcano[i]/11.0)*0.40);
        fertility[i]=std::max(0.0,std::min(1.0,f)); }

    // flags layer (ocean/lake/river/coast)
    std::vector<uint8_t> flags(N,0);
    for(int i=0;i<N;i++){ uint8_t f=0; if(isOcean[i])f|=HF_OCEAN; if(isLake[i])f|=HF_LAKE; if(isRiver[i])f|=HF_RIVER;
        if(!isOcean[i]){ int nb[6],nn=neighInto(i,nb); for(int k=0;k<nn;k++) if(isOcean[nb[k]]){ f|=HF_COAST; break; } } flags[i]=f; }

    // статус ближайшего вулкана на гекс (2 активный·1 спящий·0 потухший·-1 нет) — BFS
    std::vector<int8_t> volcStatusAt(N,-1);
    { std::vector<double> dv(N,1e9); std::vector<int> vq; size_t vqh=0;
      for(auto&v:volcanoes){ dv[v.i]=0; vq.push_back(v.i); volcStatusAt[v.i]=v.status=="active"?2:v.status=="dormant"?1:0; }
      while(vqh<vq.size()){ int i=vq[vqh++]; double nd=dv[i]+1; if(nd>13)continue; int nb[6],nn=neighInto(i,nb);
        for(int k=0;k<nn;k++) if(nd<dv[nb[k]]){ dv[nb[k]]=nd; volcStatusAt[nb[k]]=volcStatusAt[i]; vq.push_back(nb[k]); } } }

    // СЕЗОНЫ (лето/зима)
    std::vector<float> tempMin(N,0), tempMax(N,0);
    for(int i=0;i<N;i++){ int r=i/W; double lat=std::fabs(((double)r/(H-1))*2-1); double meters=std::max(0.0,elevToM(elev[i]));
        double amp=lat*lat*28*(0.5+continental[i]*0.85)+meters/520.0;
        tempMax[i]=(float)(tempC[i]+amp/2); tempMin[i]=(float)(tempC[i]-amp/2); }

    // ГРУНТОВЫЕ ВОДЫ → водоносность (0 нет·1 лёгкий·2 тяжёлый)
    std::vector<double> groundwater(N,0); std::vector<uint8_t> aquifer(N,0);
    for(int i=0;i<N;i++){ if(isOcean[i]){ groundwater[i]=1; aquifer[i]=2; continue; }
        double meters=std::max(0.0,elevToM(elev[i])); double g=moist[i]*0.5+(1-std::min(1.0,meters/2500.0))*0.3;
        int nb[6],nn=neighInto(i,nb); for(int k=0;k<nn;k++){ if(isRiver[nb[k]]||isLake[nb[k]]) g+=0.25; }
        if(filled[i]-elev[i]>0) g+=0.2; g=std::max(0.0,std::min(1.0,g)); groundwater[i]=g;
        aquifer[i]=(uint8_t)(g>0.66?2:g>0.4?1:0); }

    // ТИП БЕРЕГА (0 нет·1 утёс·2 пляж·3 дельта·4 фьорд)
    std::vector<uint8_t> coastType(N,0);
    for(int i=0;i<N;i++){ if(isOcean[i]||isLake[i])continue; int nb[6],nn=neighInto(i,nb);
        bool oceanNb=false,riverMouth=false; double sl=0;
        for(int k=0;k<nn;k++){ if(isOcean[nb[k]])oceanNb=true; if(isRiver[nb[k]])riverMouth=true; sl+=std::fabs(elev[nb[k]]-elev[i]); }
        if(!oceanNb)continue; sl/=nn; double meters=elevToM(elev[i]);
        if(isRiver[i]||riverMouth)coastType[i]=3; else if(meters>600&&sl>0.05)coastType[i]=4; else if(sl>0.045)coastType[i]=1; else coastType[i]=2; }

    // МАГИЯ/ВЫРАВНИВАНИЕ (−1 зло … +1 добро)
    std::vector<float> magic(N,0);
    if(magicAmt>0){ struct MN{ double x,y,rad; int sign; double strength; }; std::vector<MN> nodes;
        int nN=(int)std::lround(3+magicAmt*22);
        for(int n=0;n<nN;n++){ double x=rng()*W,y=rng()*H,rad=(0.04+rng()*0.12)*H*(0.6+magicAmt*0.8);
            double a=alignBias*0.6+(rng()*2-1)*0.8; nodes.push_back({x,y,rad,a>=0?1:-1,0.4+rng()*0.6}); }
        for(int r=0;r<H;r++)for(int c=0;c<W;c++){ int i=idx(c,r); double v=0;
            for(auto&nd:nodes){ double dx=wdx(c,nd.x),dy=r-nd.y,d=std::sqrt(dx*dx+dy*dy)/nd.rad; if(d<1.6)v+=nd.sign*nd.strength*std::exp(-d*d*1.4); }
            v+=warpedSample(c+333,r+1212,2.0,3)*magicAmt*0.20; v+=alignBias*magicAmt*0.12;
            double mv=v*magicAmt; mv=(mv<0?-1:1)*std::pow(std::min(1.0,std::fabs(mv)),1.9);
            magic[i]=(float)std::max(-1.0,std::min(1.0,mv)); } }

    // ПРИГОДНОСТЬ ДЛЯ ПОСЕЛЕНИЙ
    std::vector<float> settle(N,0);
    for(int i=0;i<N;i++){ if(isOcean[i]||isLake[i])continue; int c=i%W,r=i/W; double meters=std::max(0.0,elevToM(elev[i])),t=tempC[i];
        double s=fertility[i]*0.40; int nb[6],nn=neighInto(i,nb); double sl=0; bool river=false,lakeN=false,oceanN=false;
        for(int k=0;k<nn;k++){ sl+=std::fabs(elev[nb[k]]-elev[i]); if(isRiver[nb[k]])river=true; if(isLake[nb[k]])lakeN=true; if(isOcean[nb[k]])oceanN=true; }
        sl/=nn; s+=std::max(0.0,1-sl*16)*0.12; if(river)s+=0.18; if(lakeN)s+=0.06; if(oceanN)s+=0.14; s+=groundwater[i]*0.08;
        s*=0.45+0.55*std::exp(-std::pow((t-16)/16,2)); s*=std::max(0.25,1-meters/4000);
        if(distVolcano[i]<3&&volcStatusAt[i]==2)s*=0.6; s*=(1-0.25*std::max(0.0,-(double)magic[i])); s+=std::max(0.0,(double)magic[i])*0.05;
        settle[i]=(float)std::max(0.0,std::min(1.0,s)); (void)c;(void)r; }

    // ---- assemble WorldMap -------------------------------------------------
    WorldMap m; m.W=W; m.H=H; m.wrap=wrap; m.masterSeed=seedToU64(cfg.seed);
    m.seaLevelElev=(float)SEA; m.minAlt=(float)minAlt; m.maxAlt=(float)maxAlt;
    m.elev.assign(N,0); m.tempC.assign(N,0); m.moist.assign(N,0); m.fertility.assign(N,0); m.stress.assign(N,0); m.accum.assign(N,0);
    for(int i=0;i<N;i++){ m.elev[i]=(float)elev[i]; m.tempC[i]=(float)tempC[i]; m.moist[i]=(float)moist[i];
        m.fertility[i]=(float)fertility[i]; m.stress[i]=(float)stress[i]; m.accum[i]=(float)accum[i]; }
    m.biome=biome; m.flags=flags; m.distVolcano=distVolcano; m.plateId=plateOf;
    m.flowto.assign(N,-1); for(int i=0;i<N;i++) m.flowto[i]=flowto[i];
    m.biomeNames=biomeCatalog();
    // доп. слои инспектора (паритет с HTML)
    m.alignment=magic; m.aquifer=aquifer; m.coastType=coastType; m.settle=settle;
    m.tempMin=tempMin; m.tempMax=tempMax; m.riverOrder=riverOrder;
    m.curAnom.assign(N,0); for(int i=0;i<N;i++) m.curAnom[i]=(float)curAnom[i];
    m.landReg.assign(N,-1); m.waterReg.assign(N,-1); m.rangeReg.assign(N,-1); m.riverReg.assign(N,-1);

    // Классы рек (ручей/река/большая) по ПЕРЦЕНТИЛЯМ accum этой карты, а не по
    // фиксированным порогам — иначе на картах с иным масштабом стока «большие реки»
    // не появляются. Так широкие реки видны на любой сгенерированной карте.
    { std::vector<double> ra; for(int i=0;i<N;i++) if(isRiver[i]) ra.push_back(accum[i]);
      if(ra.size()>=8){ std::sort(ra.begin(),ra.end());
        auto pct=[&](double p){ return ra[std::min(ra.size()-1,(size_t)(p*ra.size()))]; };
        m.rcBrook  = (long)std::max(1.0, pct(0.0));
        m.rcStream = (long)std::max(2.0, pct(0.35));
        m.rcRiver  = (long)std::max(4.0, pct(0.78)); } }

    // ---- features / peaks / volcanoes (display labels) ---------------------
    Namer namer(rng);
    auto floodComps=[&](auto pred){ struct Comp{ std::vector<int> cells; double cx,cy; int area; };
        std::vector<Comp> comps; std::vector<uint8_t> seen(N,0); std::vector<int> st;
        for(int s=0;s<N;s++){ if(seen[s]||!pred(s))continue; st.clear(); st.push_back(s); seen[s]=1;
            std::vector<int> cells; double sx=0,sy=0;
            while(!st.empty()){ int i=st.back(); st.pop_back(); cells.push_back(i); int c=i%W,r=i/W; sx+=c+((r&1)?0.5:0); sy+=r;
                int nb[6],nn=neighInto(i,nb); for(int k=0;k<nn;k++) if(!seen[nb[k]]&&pred(nb[k])){ seen[nb[k]]=1; st.push_back(nb[k]); } }
            comps.push_back({cells,sx/cells.size(),sy/cells.size(),(int)cells.size()}); }
        return comps; };
    int fid=0;
    auto oceanComps=floodComps([&](int s){ return isOcean[s]==1; });
    std::sort(oceanComps.begin(),oceanComps.end(),[](auto&a,auto&b){return a.area>b.area;});
    for(size_t ci=0;ci<oceanComps.size();ci++){ auto&cp=oceanComps[ci]; std::string type;
        if(cp.area>N*0.07)type="ocean"; else if(cp.area>N*0.008)type="sea"; else if(cp.area>N*0.0025)type="bay"; else continue;
        int id=fid++; m.features.push_back({id,type,namer((int)(ci%3)),(int)std::lround(cp.cx),(int)std::lround(cp.cy),cp.area});
        for(int h:cp.cells) m.waterReg[h]=id; }
    auto landComps=floodComps([&](int s){ return isOcean[s]==0&&isLake[s]==0; });
    std::sort(landComps.begin(),landComps.end(),[](auto&a,auto&b){return a.area>b.area;});
    for(size_t ci=0;ci<landComps.size();ci++){ auto&cp=landComps[ci]; std::string type;
        if(cp.area>N*0.04)type="continent"; else if(cp.area>N*0.004)type="bigisland"; else if(cp.area>N*0.0007)type="island"; else continue;
        int id=fid++; m.features.push_back({id,type,namer((int)(ci%3)),(int)std::lround(cp.cx),(int)std::lround(cp.cy),cp.area});
        for(int h:cp.cells) m.landReg[h]=id; }
    auto rangeComps=floodComps([&](int s){ return !isOcean[s]&&elevToM(elev[s])>2200; });
    std::sort(rangeComps.begin(),rangeComps.end(),[](auto&a,auto&b){return a.area>b.area;});
    { int added=0; for(auto&cp:rangeComps){ if(added>=12)break; if(cp.area<std::max(8.0,N*0.0009))continue;
        int id=fid++; m.features.push_back({id,"range",namer(),(int)std::lround(cp.cx),(int)std::lround(cp.cy),cp.area});
        for(int h:cp.cells) m.rangeReg[h]=id; added++; } }
    // rivers (named by largest accum sources)
    { std::vector<int> src; for(int i=0;i<N;i++) if(isRiver[i])src.push_back(i);
      std::sort(src.begin(),src.end(),[&](int a,int b){return accum[a]>accum[b];});
      std::vector<uint8_t> visR(N,0); int named=0, want=std::min(16,(int)std::lround(7+riverD*12));
      for(int s:src){ if(named>=want)break; if(visR[s])continue; int i=s; std::vector<int> cells; int guard=0;
        while(i>=0&&!isOcean[i]&&isRiver[i]&&!visR[i]&&guard++<4000){ visR[i]=1; cells.push_back(i); i=flowto[i]; }
        if((int)cells.size()<std::max(4.0,W*0.022))continue; int mid=cells[cells.size()/2];
        int id=fid++; m.features.push_back({id,"river",namer(),mid%W,mid/W,(int)cells.size()});
        for(int h:cells) m.riverReg[h]=id; named++; } }
    // named peaks
    if(cfg.peaks>0){ std::vector<int> cand; for(int r=1;r<H-1;r++)for(int c=0;c<W;c++){ int i=idx(c,r); if(isOcean[i])continue;
        bool mx=true; int nb[6],nn=neighInto(i,nb); for(int k=0;k<nn;k++) if(elev[nb[k]]>elev[i]){mx=false;break;} if(mx)cand.push_back(i); }
        std::sort(cand.begin(),cand.end(),[&](int a,int b){return elev[a]>elev[b];}); double md=std::max(6.0,W*0.04); Namer pn(rng);
        for(int i:cand){ if((int)m.peaks.size()>=(int)cfg.peaks)break; int c=i%W,r=i/W; bool ok=true;
            for(auto&p:m.peaks){ double dx=wdx(c,p.i%W),dy=r-(p.i/W); if(dx*dx+dy*dy<md*md){ok=false;break;} }
            if(ok)m.peaks.push_back({i,"г. "+pn(),(int)std::lround(elevToM(elev[i]))}); } }
    for(auto&v:volcanoes) m.volcanoes.push_back({v.i,v.name,v.status,v.m});

    // ---- долгосрочный климат (вшит в сид; включаемые типы — из настроек) -----
    m.worldSpan = cfg.worldSpan>0 ? cfg.worldSpan : 10000;
    struct CT{ const char* type; const char* name; double dT,dP,dMag; const char* profile; int durLo,durHi; };
    std::vector<CT> pool;
    if(cfg.climIceAge)     pool.push_back({"ice_age","Великий ледниковый период",-12,-0.10,0,"trap",800,2500});
    if(cfg.climWarming)    pool.push_back({"warming","Великое потепление",+8,+0.10,0,"trap",600,2000});
    if(cfg.climImpact)     pool.push_back({"impact_winter","Импактная зима",-18,-0.20,0,"spike",30,120});
    if(cfg.climVolcanic)   pool.push_back({"volcanic_winter","Вулканическая зима",-9,-0.15,0,"spike",20,80});
    if(cfg.climDrought)    pool.push_back({"megadrought","Великая засуха",+2,-0.40,0,"trap",200,800});
    if(cfg.climPluvial)    pool.push_back({"pluvial","Плювиал (эпоха дождей)",0,+0.40,0,"trap",200,800});
    if(cfg.climMana)       pool.push_back({"mana_surge","Всплеск маны",0,0,+0.60,"trap",100,500});
    if(cfg.climGrandWinter)pool.push_back({"grand_winter","Великая зима",-14,-0.10,0,"trap",400,1200});
    if(!pool.empty()){
        int span=m.worldSpan; int want=1 + span/2500 + (int)(rng()*2);   // ~2–6 событий
        for(int k=0;k<want;k++){
            const CT& t = pool[(int)(rng()*pool.size())];
            ClimateEvent e; e.id=k; e.type=t.type; e.name=t.name;
            e.dur = t.durLo + (int)(rng()*(t.durHi-t.durLo+1));
            e.start = (int)(span*0.05 + rng()*span*0.85);
            e.dT=t.dT; e.dP=t.dP; e.dMag=t.dMag; e.profile=t.profile;
            m.climateEvents.push_back(std::move(e));
        }
    }

    return m;
}

// ===========================================================================
//  serializeWorld — pack a WorldMap into the .world v1 binary (same layout the
//  JS exporter wrote: 64-byte header + dense layers 0..10 + minimal JSON tail).
//  Lets the app SAVE a generated world to a .world file the engine can reload.
// ===========================================================================
inline std::vector<uint8_t> serializeWorld(const WorldMap& m){
    const int N=m.N();
    enum{ U8=0,I16=1,I32=2,F32=3 };
    auto bytesOf=[&](int dt,auto getter)->std::vector<uint8_t>{
        int sz = dt==U8?1:dt==I16?2:4; std::vector<uint8_t> b((size_t)N*sz);
        for(int i=0;i<N;i++){ if(dt==U8){ uint8_t v=(uint8_t)getter(i); b[i]=v; }
            else if(dt==I16){ int16_t v=(int16_t)getter(i); std::memcpy(&b[i*2],&v,2); }
            else if(dt==I32){ int32_t v=(int32_t)getter(i); std::memcpy(&b[i*4],&v,4); }
            else { float v=(float)getter(i); std::memcpy(&b[i*4],&v,4); } }
        return b; };
    struct L{ uint8_t id,dt; std::vector<uint8_t> b; };
    std::vector<L> layers;
    layers.push_back({0,F32, bytesOf(F32,[&](int i){return m.elev[i];})});
    layers.push_back({1,F32, bytesOf(F32,[&](int i){return m.tempC[i];})});
    layers.push_back({2,F32, bytesOf(F32,[&](int i){return m.moist[i];})});
    layers.push_back({3,U8,  bytesOf(U8 ,[&](int i){return m.biome[i];})});
    layers.push_back({4,U8,  bytesOf(U8 ,[&](int i){return m.flags[i];})});
    layers.push_back({5,F32, bytesOf(F32,[&](int i){return m.fertility[i];})});
    layers.push_back({6,I16, bytesOf(I16,[&](int i){return m.plateId.empty()?0:m.plateId[i];})});
    layers.push_back({7,F32, bytesOf(F32,[&](int i){return m.stress.empty()?0.f:m.stress[i];})});
    layers.push_back({8,U8,  bytesOf(U8 ,[&](int i){return m.distVolcano.empty()?99:m.distVolcano[i];})});
    layers.push_back({9,I32, bytesOf(I32,[&](int i){return m.flowto.empty()?-1:m.flowto[i];})});
    layers.push_back({10,F32,bytesOf(F32,[&](int i){return m.accum.empty()?0.f:m.accum[i];})});
    if(!m.alignment.empty()) layers.push_back({15,F32,bytesOf(F32,[&](int i){return m.alignment[i];})});
    if(!m.aquifer.empty())   layers.push_back({16,U8, bytesOf(U8 ,[&](int i){return m.aquifer[i];})});
    if(!m.landReg.empty())   layers.push_back({20,I32,bytesOf(I32,[&](int i){return m.landReg[i];})});
    if(!m.waterReg.empty())  layers.push_back({21,I32,bytesOf(I32,[&](int i){return m.waterReg[i];})});
    if(!m.rangeReg.empty())  layers.push_back({22,I32,bytesOf(I32,[&](int i){return m.rangeReg[i];})});
    if(!m.riverReg.empty())  layers.push_back({23,I32,bytesOf(I32,[&](int i){return m.riverReg[i];})});

    // minimal JSON tail: seed + biomeNames + features/peaks/volcanoes
    std::string j="{";
    j+="\"seeds\":{\"master\":\""+std::to_string(m.masterSeed)+"\"},";
    j+="\"biomeNames\":[";
    for(size_t i=0;i<m.biomeNames.size();++i){ if(i)j+=","; j+="\""+m.biomeNames[i]+"\""; }
    j+="],\"features\":[";
    for(size_t i=0;i<m.features.size();++i){ const auto&f=m.features[i]; if(i)j+=",";
        j+="{\"id\":"+std::to_string(f.id)+",\"type\":\""+f.type+"\",\"name\":\""+f.name+"\",\"cx\":"
          +std::to_string(f.cx)+",\"cy\":"+std::to_string(f.cy)+",\"area\":"+std::to_string(f.area)+"}"; }
    j+="],\"peaks\":[";
    for(size_t i=0;i<m.peaks.size();++i){ const auto&p=m.peaks[i]; if(i)j+=",";
        j+="{\"i\":"+std::to_string(p.i)+",\"name\":\""+p.name+"\",\"m\":"+std::to_string(p.m)+"}"; }
    j+="],\"volcanoes\":[";
    for(size_t i=0;i<m.volcanoes.size();++i){ const auto&v=m.volcanoes[i]; if(i)j+=",";
        j+="{\"i\":"+std::to_string(v.i)+",\"name\":\""+v.name+"\",\"status\":\""+v.status+"\",\"m\":"+std::to_string(v.m)+"}"; }
    j+="],\"climate\":{\"worldSpan\":"+std::to_string(m.worldSpan)+",\"events\":[";
    for(size_t i=0;i<m.climateEvents.size();++i){ const auto&c=m.climateEvents[i]; if(i)j+=",";
        char buf[64]; std::string dT,dP,dMag;
        std::snprintf(buf,sizeof buf,"%.3f",c.dT); dT=buf;
        std::snprintf(buf,sizeof buf,"%.3f",c.dP); dP=buf;
        std::snprintf(buf,sizeof buf,"%.3f",c.dMag); dMag=buf;
        j+="{\"id\":"+std::to_string(c.id)+",\"type\":\""+c.type+"\",\"name\":\""+c.name+"\",\"start\":"
          +std::to_string(c.start)+",\"dur\":"+std::to_string(c.dur)+",\"dT\":"+dT+",\"dP\":"+dP
          +",\"dMag\":"+dMag+",\"profile\":\""+c.profile+"\"}"; }
    j+="]}";
    j+=",\"hydrology\":{\"riverClassThresholds\":{\"brook\":"+std::to_string(m.rcBrook)
      +",\"stream\":"+std::to_string(m.rcStream)+",\"river\":"+std::to_string(m.rcRiver)+"}}";
    j+="}";
    std::vector<uint8_t> json(j.begin(),j.end());

    const int HEADER=64; uint32_t layersSize=0; for(auto&L:layers) layersSize+=8+(uint32_t)L.b.size();
    uint32_t jsonOffset=HEADER+layersSize, total=jsonOffset+(uint32_t)json.size();
    std::vector<uint8_t> out(total,0);
    auto put16=[&](size_t o,uint16_t v){ std::memcpy(&out[o],&v,2); };
    auto put32=[&](size_t o,uint32_t v){ std::memcpy(&out[o],&v,4); };
    auto put64=[&](size_t o,uint64_t v){ std::memcpy(&out[o],&v,8); };
    auto putf =[&](size_t o,float v){ std::memcpy(&out[o],&v,4); };
    out[0]='W';out[1]='R';out[2]='L';out[3]='D';
    put16(4,1); put16(6,m.wrap?1:0); put32(8,(uint32_t)m.W); put32(12,(uint32_t)m.H);
    put64(16,m.masterSeed); put32(24,(uint32_t)layers.size());
    putf(28,m.seaLevelElev); putf(32,m.minAlt); putf(36,m.maxAlt);
    put32(40,jsonOffset); put32(44,(uint32_t)json.size());
    size_t off=HEADER;
    for(auto&L:layers){ out[off]=L.id; out[off+1]=L.dt; out[off+2]=0; out[off+3]=0;
        put32(off+4,(uint32_t)L.b.size()); off+=8; std::memcpy(&out[off],L.b.data(),L.b.size()); off+=L.b.size(); }
    std::memcpy(&out[jsonOffset],json.data(),json.size());
    return out;
}

} // namespace hist
