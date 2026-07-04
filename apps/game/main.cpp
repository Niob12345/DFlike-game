// hextactics_game — an interactive SDL2 frontend over the tactical engine.
//
// Screens: a main menu (pick any map under data/maps, or quit) and the battle.
// In battle you control the defence:
//   - bottom palette: click a unit, then click a deploy hex to summon it
//   - click your unit to select it; left-click hexes to plot its route (waypoints)
//   - press 1..9 to arm a skill, aim with the mouse (direction + footprint +
//     push arrows + lethal-hex hints), left-click to cast — or, while paused, to
//     QUEUE the order at that hex so it fires when the unit arrives (TЗ time control)
//   - top bar buttons (or keys): Pause/step, speed, Auto, Menu; right-click clears route
//   - floating damage numbers, status pips and an attack-range ring aid readability
// Persistent unit levels are saved to <data>/profile.json between battles.
// Headless check: `--shot out.png [--secs t]` renders one auto-played frame.
#include "hextactics/data.hpp"
#include "hextactics/battle.hpp"
#define SDL_MAIN_HANDLED
#include <SDL.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include "font5x7.hpp"
#include <cmath>
#include <vector>
#include <string>
#include <algorithm>
#include <filesystem>
#include <iostream>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

using namespace ht;
namespace fs = std::filesystem;
static const double SQRT3 = 1.7320508075688772;
static double HEX = 30.0, OX = 46.0, OY = 40.0;
static const int WINW = 940, WINH = 700, PAL_Y = 604;

struct Col { Uint8 r,g,b,a; };
static Col rgb(unsigned v, Uint8 a=255){ return {Uint8(v>>16&255),Uint8(v>>8&255),Uint8(v&255),a}; }
static bool inRect(int x,int y,const SDL_Rect& r){ return x>=r.x&&x<r.x+r.w&&y>=r.y&&y<r.y+r.h; }
static Col terrainColor(const std::string& id){
    if(id=="forest")return rgb(0x2f6b3a); if(id=="mountain")return rgb(0x6b6f7a);
    if(id=="highground")return rgb(0x8a7f4a); if(id=="water")return rgb(0x2f5f8a);
    if(id=="ice")return rgb(0x6aa6c8); if(id=="lava")return rgb(0xb1462f);
    if(id=="sanctum")return rgb(0x9a6fd0); if(id=="hole")return rgb(0x0b0d12);
    if(id=="obstacle")return rgb(0x454b57); return rgb(0x2f3a4d);
}
static Col elementColor(const std::string& id){
    if(id=="fire")return rgb(0xe05a2b,150); if(id=="poison")return rgb(0x4caf50,150);
    if(id=="cold")return rgb(0x5bb6d6,150); if(id=="wet")return rgb(0x3f7fd6,120);
    if(id=="oil")return rgb(0x8a6d3b,150); return rgb(0xffffff,80);
}
// A small coloured pip per active status kind (battle readability).
static bool statusPip(EffectKind k, Col& out){
    switch(k){
        case EffectKind::DamageOverTime: out=rgb(0xe0642b); return true; // burn/poison DoT
        case EffectKind::HealOverTime:   out=rgb(0x5cd67a); return true;
        case EffectKind::Slow:           out=rgb(0x5bb6d6); return true;
        case EffectKind::Stun:           out=rgb(0xf0d24a); return true;
        case EffectKind::Taunt:          out=rgb(0xe05555); return true;
        case EffectKind::Stealth:        out=rgb(0x9aa4b2); return true;
        default: return false;
    }
}
static void hexCenter(const Hex& h, double& x, double& y){
    int col,row; hexToOffsetQ(h,col,row);
    x = OX + HEX*1.5*col;
    y = OY + HEX*SQRT3*(row + 0.5*(col&1));
}
static std::vector<SDL_FPoint> corners(double cx,double cy,double s){
    std::vector<SDL_FPoint> p;
    for(int i=0;i<6;i++){ double a=M_PI/180.0*(60.0*i); p.push_back({(float)(cx+s*cos(a)),(float)(cy+s*sin(a))}); }
    return p;
}
static void fillPoly(SDL_Renderer* ren,double cx,double cy,const std::vector<SDL_FPoint>& pts,Col c){
    SDL_Color col{c.r,c.g,c.b,c.a}; std::vector<SDL_Vertex> v;
    for(size_t i=0;i<pts.size();++i){ size_t j=(i+1)%pts.size();
        v.push_back({{(float)cx,(float)cy},col,{0,0}}); v.push_back({pts[i],col,{0,0}}); v.push_back({pts[j],col,{0,0}}); }
    SDL_RenderGeometry(ren,nullptr,v.data(),(int)v.size(),nullptr,0);
}
static void fillHex(SDL_Renderer* r,double x,double y,double s,Col c){ fillPoly(r,x,y,corners(x,y,s),c); }
static void outlineHex(SDL_Renderer* r,double x,double y,double s,Col c,int th=1){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);
    for(int t=0;t<th;t++){ auto q=corners(x,y,s-t);
        for(int i=0;i<6;i++){ auto&a=q[i]; auto&b=q[(i+1)%6]; SDL_RenderDrawLine(r,(int)a.x,(int)a.y,(int)b.x,(int)b.y);} }
}
static void fillCircle(SDL_Renderer* r,double x,double y,double rad,Col c){
    std::vector<SDL_FPoint> p; for(int i=0;i<20;i++){double a=M_PI/180.0*(18.0*i); p.push_back({(float)(x+rad*cos(a)),(float)(y+rad*sin(a))});}
    fillPoly(r,x,y,p,c);
}
static void arrow(SDL_Renderer* r,double x1,double y1,double x2,double y2,Col c){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);
    SDL_RenderDrawLine(r,(int)x1,(int)y1,(int)x2,(int)y2);
    double a=std::atan2(y2-y1,x2-x1);
    for(double da:{2.5,-2.5}) SDL_RenderDrawLine(r,(int)x2,(int)y2,(int)(x2+8*cos(a+da)),(int)(y2+8*sin(a+da)));
}
static bool pixelToHex(const Battle& b,int px,int py,Hex& out){
    double best=1e18; bool found=false;
    for(const auto& kv:b.grid().tiles()){ double x,y; hexCenter(kv.first,x,y);
        double d=(x-px)*(x-px)+(y-py)*(y-py); if(d<best && d < (HEX*HEX)){best=d;out=kv.first;found=true;} }
    return found;
}
static void txt(SDL_Renderer* r,int x,int y,int s,const std::string& t,Col c){ font5x7::draw(r,x,y,s,t,c.r,c.g,c.b,c.a); }

// A short-lived floating combat number (damage/heal readout over a hex).
struct FloatNum { double x,y,vy,life; std::string s; Col c; };

int main(int argc,char** argv){
    std::string dataDir="data", shot; double shotSecs=8.0;
    for(int i=1;i<argc;i++){ std::string a=argv[i];
        if(a=="--shot"&&i+1<argc) shot=argv[++i];
        else if(a=="--secs"&&i+1<argc) shotSecs=std::stod(argv[++i]);
        else if(a[0]!='-') dataDir=a; }
    try{
        Content content=loadContent(dataDir); auto templates=loadUnits(dataDir);
        const std::string profilePath = dataDir+"/profile.json";

        // Discover playable maps (name + path), sorted for a stable menu.
        struct MapEntry { std::string path, name; };
        std::vector<MapEntry> maps;
        std::error_code ec;
        for(const auto& e:fs::directory_iterator(dataDir+"/maps",ec))
            if(e.path().extension()==".json"){ Mission m; loadMapFile(e.path().string(),m);
                maps.push_back({e.path().string(), m.name.empty()?e.path().stem().string():m.name}); }
        std::sort(maps.begin(),maps.end(),[](const MapEntry&a,const MapEntry&b){return a.name<b.name;});
        if(maps.empty()){ std::cerr<<"no maps under "<<dataDir<<"/maps\n"; return 1; }

        // Persistent progression: template id -> peak level reached across battles.
        Progress profile = loadProgressFile(profilePath);

        // Summon palette: player units by ascending cost.
        std::vector<std::string> palette;
        for(auto& kv:templates) if(kv.second.deployCost>0) palette.push_back(kv.first);
        std::sort(palette.begin(),palette.end(),[&](const std::string&a,const std::string&b){return templates[a].deployCost<templates[b].deployCost;});

        // Live battle state (rebuilt when a map is chosen or restarted).
        int curMap = 0;
        Mission mission; HexGrid grid;
        std::vector<FloatNum> floats;
        Battle battle = [&]{ Mission m; HexGrid g=loadMapFile(maps[0].path,m); return Battle(g,m,content,templates,2026); }();
        bool profileSaved=false;

        // Apply saved levels to the roster before a battle starts.
        auto applyProfile=[&]{ for(auto& kv:templates) if(kv.second.deployCost>0){
            auto it=profile.find(kv.first); if(it!=profile.end()) kv.second.level=std::max(kv.second.level,it->second); } };
        // Spawn floating numbers straight from engine hits (readability hook).
        // Negative damage = the target ABSORBED the element: green heal number.
        auto hookBattle=[&]{ battle.onHit=[&](const Hex& h,double dmg,bool crit){
            if(std::abs(dmg)<0.5) return; double x,y; hexCenter(h,x,y);
            bool heal=dmg<0;
            floats.push_back({x,y-HEX*0.4,-24.0,0.9,
                (heal?"+":"")+std::to_string((int)std::round(std::abs(dmg))),
                heal?rgb(0x6ce08a):(crit?rgb(0xffd54a):rgb(0xffe0e0))}); }; };
        auto startMap=[&](int idx){ curMap=idx; applyProfile();
            grid=loadMapFile(maps[idx].path,mission);
            battle=Battle(grid,mission,content,templates,2026);
            floats.clear(); hookBattle(); profileSaved=false; };

        SDL_SetMainReady();
        if(SDL_Init(SDL_INIT_VIDEO)!=0){ std::cerr<<"SDL init: "<<SDL_GetError()<<"\n"; return 1; }
        Uint32 wf = shot.empty()?SDL_WINDOW_SHOWN:SDL_WINDOW_HIDDEN;
        SDL_Window* win=SDL_CreateWindow("Hex Tactics",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,WINW,WINH,wf);
        SDL_Renderer* ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED);
        if(!ren) ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_SOFTWARE);
        if(!ren){ std::cerr<<"renderer: "<<SDL_GetError()<<"\n"; return 1; }
        SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);

        enum class Screen { Menu, Play };
        Screen screen = shot.empty()?Screen::Menu:Screen::Play;
        int selected=-1, summonIdx=-1; std::string armed;
        bool skillPick=false; Hex skillPickHex;   // per-hex skill icon popup
        bool paused=true, autoMode=!shot.empty();
        double speed=2.0; Hex mouseHex; int mx=0,my=0;
        auto findU=[&](int id)->const Unit*{ for(auto&u:battle.units()) if(u.id==id) return &u; return nullptr; };
        auto autoDeploy=[&]{ // blockers on melee slots, shooters on ranged slots
            static const char* meleePick[]  = {"guardian","templar","lancer"};
            static const char* rangedPick[] = {"ranger","flamecaster","mender","pyromancer"};
            for(const auto& kv:battle.grid().tiles()){ if(!kv.second.deployable||battle.unitAt(kv.first)) continue;
                bool ranged = kv.second.deploy==DeployKind::Ranged;
                const char* const* pick = ranged?rangedPick:meleePick;
                for(size_t pi=0; pi<(ranged?4u:3u); ++pi){ const char* id = pick[pi];
                    if(battle.canSummon(id,kv.first)){ battle.summon(id,kv.first); return; } } } };
        // Harvest peak levels into the profile and persist once per finished battle.
        auto saveProgress=[&]{ if(profileSaved) return;
            for(const auto& u:battle.units()) if(u.faction==Faction::Defender)
                profile[u.tmpl->id]=std::max(profile.count(u.tmpl->id)?profile[u.tmpl->id]:1,u.level);
            saveProgressFile(profilePath,profile); profileSaved=true; };

        if(shot.empty()) startMap(0); else { startMap(0); paused=false; }

        // Skill-picker geometry: one small box per skill above the picked hex.
        auto pickerRects=[&](const Unit* su)->std::vector<SDL_Rect>{
            std::vector<SDL_Rect> out; if(!su) return out;
            double x,y; hexCenter(skillPickHex,x,y);
            int n=(int)su->tmpl->skills.size();
            int x0=(int)x-(n*26)/2;
            for(int i=0;i<n;i++) out.push_back({x0+i*26,(int)y-(int)HEX-30,24,24});
            return out;
        };
        // Direction of travel at a route hex (used to auto-aim queued skills).
        auto travelDirAt=[&](const Unit* su,const Hex& at)->int{
            for(size_t i=0;i+1<su->path.size();++i)
                if(su->path[i]==at) { int d=hexNeighborDir(su->path[i],su->path[i+1]); if(d>=0) return d; }
            return su->facing;
        };

        // Clickable HUD hot-zones (filled during render, tested on click).
        SDL_Rect btnPause{360,6,66,16}, btnStep{430,6,42,16}, btnSlow{500,6,16,16},
                 btnFast{540,6,16,16}, btnAuto{580,6,44,16}, btnMenu{860,6,72,16};
        SDL_Rect btnRestart{WINW/2-150,WINH/2+18,130,30}, btnToMenu{WINW/2+20,WINH/2+18,130,30};
        SDL_Rect btnRetreat{660,560,110,20};

        auto renderPlay=[&]{
            SDL_SetRenderDrawColor(ren,16,18,24,255); SDL_RenderClear(ren);
            const HexGrid& g=battle.grid();
            const Unit* su=findU(selected);
            // Attack-range ring for the selected unit (readability).
            std::vector<Hex> rangeRing;
            if(su) rangeRing = hexRange(su->pos, std::max(1,su->tmpl->attackRange));
            for(const auto& kv:g.tiles()){ double x,y; hexCenter(kv.first,x,y);
                fillHex(ren,x,y,HEX*0.93,terrainColor(g.catalog().at(kv.second.terrain).id));
                if(kv.second.site==SiteType::PlayerBase) outlineHex(ren,x,y,HEX*0.93,rgb(0xf0c14b),2);
                if(kv.second.site==SiteType::EnemyBase) outlineHex(ren,x,y,HEX*0.93,rgb(0xc0392b),2);
                if(kv.second.deployable){
                    bool rangedSlot = kv.second.deploy==DeployKind::Ranged;
                    Col dc = rangedSlot? rgb(0x5b9bd6):rgb(0xd6a55b); // blue=ranged, amber=melee
                    if(summonIdx>=0){ dc = battle.canSummon(palette[summonIdx],kv.first)? rgb(0x5cd65c) : rgb(0x743a3a); }
                    outlineHex(ren,x,y,HEX*0.6,dc);
                }
                if(kv.second.elevation>0){ txt(ren,(int)x+HEX*0.5,(int)y-HEX*0.7,1,std::to_string(kv.second.elevation),rgb(0xd8c98a)); }
                if(const auto* e=battle.hexElementsAt(kv.first)) if(!e->empty()) fillHex(ren,x,y,HEX*0.93,elementColor((*e)[0].id));
            }
            for(const Hex& h:rangeRing){ if(!g.contains(h)) continue; double x,y;hexCenter(h,x,y);
                outlineHex(ren,x,y,HEX*0.5,rgb(0x9fd0ff,90)); }
            // telegraphs
            for(const auto& u:battle.units()) if(u.casting()) for(const Hex& h:u.castCells){double x,y;hexCenter(h,x,y);outlineHex(ren,x,y,HEX*0.9,rgb(0xf0a44b),2);}
            // selected unit's route + queued skill markers + live skill preview
            if(su){
                double ux,uy; hexCenter(su->pos,ux,uy);
                for(size_t i=su->pathIndex;i<su->path.size();++i){ double x,y;hexCenter(su->path[i],x,y);
                    fillHex(ren,x,y,HEX*0.55,rgb(0xf0a44b,60)); } // hexes the unit will cross
                if(!su->path.empty()){ SDL_SetRenderDrawColor(ren,240,164,75,220);
                    for(size_t i=0;i+1<su->path.size();++i){double x1,y1,x2,y2;hexCenter(su->path[i],x1,y1);hexCenter(su->path[i+1],x2,y2);SDL_RenderDrawLine(ren,(int)x1,(int)y1,(int)x2,(int)y2);} }
                for(const Hex& w:su->waypoints){double x,y;hexCenter(w,x,y);fillCircle(ren,x,y,4,rgb(0xf0a44b));}
                for(const auto& o:su->skillOrders){ if(o.fired) continue; double x,y;hexCenter(o.at,x,y);
                    outlineHex(ren,x,y,HEX*0.7,rgb(0xf05a2b),2); txt(ren,(int)x-6,(int)y-3,1,"SK",rgb(0xf0a44b)); }
                outlineHex(ren,ux,uy,HEX*0.93,rgb(0xffffff),2);
                if(!armed.empty()){
                    int dir=hexDirectionIndexTo(su->pos,mouseHex);
                    const SkillDef* def=battle.skillDef(armed);
                    for(const auto& c:battle.previewSkill(selected,armed,dir)){ double x,y;hexCenter(c.hex,x,y);
                        Uint8 al=(Uint8)std::min(200.0,90.0+c.multiplier*90.0); fillHex(ren,x,y,HEX*0.9,rgb(0xf05a2b,al));
                        // Displacement in UI: draw a push arrow and flag a lethal landing.
                        if(def && def->push!=SkillDef::Push::None && def->pushDistance>0){
                            int pd = def->push==SkillDef::Push::Away ? dir : (dir+3)%6;
                            Hex dest=c.hex; for(int s=0;s<def->pushDistance;s++){ Hex n=hexNeighbor(dest,pd);
                                if(!g.contains(n)||!g.passable(n)||battle.unitAt(n)) break; dest=n; }
                            double dx,dy;hexCenter(dest,dx,dy); arrow(ren,x,y,dx,dy,rgb(0xffe0a0));
                            if(g.instantDeath(dest)){ fillHex(ren,dx,dy,HEX*0.6,rgb(0x000000,150));
                                txt(ren,(int)dx-5,(int)dy-4,2,"X",rgb(0xff5050)); } }
                    }
                    Hex nb=hexNeighbor(su->pos,dir); double ax,ay;hexCenter(nb,ax,ay);
                    arrow(ren,ux,uy,ax,ay,rgb(0xffdc78));
                    if(paused) txt(ren,(int)ux-14,(int)uy-HEX*1.1,1,"QUEUE",rgb(0xf0a44b));
                }
            }
            // per-hex skill picker: icons above the picked route hex
            if(skillPick){ if(const Unit* su=findU(selected)){
                auto rects=pickerRects(su);
                for(size_t i=0;i<rects.size();++i){ const std::string& sid=su->tmpl->skills[i];
                    const SkillDef* sd=battle.skillDef(sid);
                    bool ready = sd && su->sp >= sd->spCost;
                    SDL_SetRenderDrawColor(ren,ready?52:34,ready?64:40,ready?86:50,240);
                    SDL_RenderFillRect(ren,&rects[i]);
                    SDL_SetRenderDrawColor(ren,240,164,75,255); SDL_RenderDrawRect(ren,&rects[i]);
                    txt(ren,rects[i].x+8,rects[i].y+4,1,std::to_string(i+1),rgb(0xffffff));
                    if(sd) txt(ren,rects[i].x+3,rects[i].y+15,1,std::to_string((int)sd->spCost),rgb(0xf0c860));
                }
                double px2,py2; hexCenter(skillPickHex,px2,py2);
                outlineHex(ren,px2,py2,HEX*0.8,rgb(0xf0a44b),2);
                txt(ren,(int)px2-30,(int)py2-(int)HEX-42,1,"CAST HERE:",rgb(0xf0a44b));
            }}
            // block links: a thin line ties each held enemy to its blocker
            for(const auto& u:battle.units()){ if(u.blockedBy<0) continue;
                for(const auto& bl:battle.units()) if(bl.id==u.blockedBy){
                    double x1,y1,x2,y2;hexCenter(u.pos,x1,y1);hexCenter(bl.pos,x2,y2);
                    SDL_SetRenderDrawColor(ren,200,200,220,110);
                    SDL_RenderDrawLine(ren,(int)x1,(int)y1,(int)x2,(int)y2); break; } }
            // units
            for(const auto& u:battle.units()){ double x,y;hexCenter(u.pos,x,y);
                Col c=(u.faction==Faction::Defender)?rgb(0x4aa3ff):rgb(0xe05555);
                if(u.tmpl->flying) c=(u.faction==Faction::Defender)?rgb(0x7fd0ff):rgb(0xff9a7a);
                // Graphics hook: a real sprite (u.tmpl->sprite) would be blitted here;
                // while art is absent we fall back to the coloured token below.
                fillCircle(ren,x,y,HEX*0.5,c);
                std::string ini(1,(char)std::toupper(u.tmpl->name[0])); txt(ren,(int)x-3,(int)y-4,2,ini,rgb(0x0c0f15));
                double frac=u.maxHp>0?std::max(0.0,u.hp/u.maxHp):0;
                SDL_Rect bg{(int)(x-HEX*0.5),(int)(y-HEX*0.72),(int)HEX,5}; SDL_SetRenderDrawColor(ren,30,30,30,255);SDL_RenderFillRect(ren,&bg);
                SDL_Rect hp=bg; hp.w=(int)(HEX*frac); SDL_SetRenderDrawColor(ren,92,214,92,255);SDL_RenderFillRect(ren,&hp);
                if(u.level>1) txt(ren,(int)(x+HEX*0.3),(int)(y+HEX*0.3),1,std::to_string(u.level),rgb(0xffe08a));
                // status pips (readability): one square per distinct active kind
                int pip=0; bool seen[8]={false};
                for(const auto& s:u.statuses){ if(!s.def) continue; int ki=(int)s.def->kind; if(ki<8&&seen[ki])continue; if(ki<8)seen[ki]=true;
                    Col pc; if(!statusPip(s.def->kind,pc)) continue;
                    SDL_Rect r{(int)(x-HEX*0.5)+pip*7,(int)(y+HEX*0.55),6,6};
                    SDL_SetRenderDrawColor(ren,pc.r,pc.g,pc.b,255);SDL_RenderFillRect(ren,&r); pip++; }
            }
            // floating combat numbers
            for(const auto& f:floats){ Uint8 a=(Uint8)std::min(255.0,f.life*300.0);
                txt(ren,(int)f.x-6,(int)f.y,1,f.s,{f.c.r,f.c.g,f.c.b,a}); }
            // top HUD with clickable controls
            SDL_SetRenderDrawColor(ren,24,28,38,255); SDL_Rect hud{0,0,WINW,26};SDL_RenderFillRect(ren,&hud);
            for(int i=0;i<battle.lives();++i){SDL_Rect r{8+i*12,8,9,11};SDL_SetRenderDrawColor(ren,240,80,80,255);SDL_RenderFillRect(ren,&r);}
            txt(ren,150,9,1,"LIVES "+std::to_string(battle.lives()),rgb(0xcfd6e2));
            txt(ren,220,9,1,"DP "+std::to_string((int)battle.dp()),rgb(0xf0c860));
            txt(ren,278,9,1,"UNITS "+std::to_string(battle.defenderCount())+"/"+
                std::to_string(battle.mission().deployLimit),rgb(0x9fd0ff));
            auto button=[&](const SDL_Rect& b,const std::string& s,bool on){ SDL_SetRenderDrawColor(ren,on?60:36,on?70:42,on?92:54,255);
                SDL_RenderFillRect(ren,&b); txt(ren,b.x+4,b.y+4,1,s,rgb(0xcfd6e2)); };
            button(btnPause,paused?"RESUME":"PAUSE",!paused); button(btnStep,"STEP",false);
            button(btnSlow,"-",false); txt(ren,520,9,1,"X"+std::to_string((int)speed),rgb(0xcfd6e2)); button(btnFast,"+",false);
            button(btnAuto,"AUTO",autoMode); button(btnMenu,"MENU",false);
            txt(ren,632,9,1,std::string("T ")+std::to_string((int)battle.clock())+"S",rgb(0x9aa4b2));
            // right panel: selected unit + skills + help
            int px=660; SDL_SetRenderDrawColor(ren,20,24,32,255); SDL_Rect pan{px-10,30,WINW-px+10,PAL_Y-40};SDL_RenderFillRect(ren,&pan);
            if(su){
                txt(ren,px,40,2,su->tmpl->name,rgb(0x9fd0ff));
                txt(ren,px,66,1,"HP "+std::to_string((int)su->hp)+"/"+std::to_string((int)su->maxHp),rgb(0xcfd6e2));
                txt(ren,px,80,1,"LV "+std::to_string(su->level)+"  SP "+std::to_string((int)su->sp),rgb(0xcfd6e2));
                if(su->tmpl->blockCount>0)
                    txt(ren,px,92,1,"BLOCK "+std::to_string(su->blocking)+"/"+
                        std::to_string(su->tmpl->blockCount),rgb(0xd8c98a));
                int yy=104; txt(ren,px,yy,1,"SKILLS:",rgb(0x8a94a6)); yy+=14;
                int n=1; for(const auto& s:su->tmpl->skills){ Col c = (armed==s)?rgb(0xf0a44b):rgb(0xcfd6e2);
                    txt(ren,px,yy,1,std::to_string(n)+" "+s,c); yy+=13; n++; }
                txt(ren,px,yy+8,1,"CLICK HEX: ROUTE",rgb(0x8a94a6));
                txt(ren,px,yy+20,1,"1-9 ARM SKILL, AIM+CLICK",rgb(0x8a94a6));
                txt(ren,px,yy+32,1,paused?"PAUSED: CLICK QUEUES":"RUNNING: CLICK CASTS",rgb(0x8a94a6));
                txt(ren,px,yy+44,1,"RMB CLEAR ROUTE",rgb(0x8a94a6));
                SDL_SetRenderDrawColor(ren,70,44,44,255);SDL_RenderFillRect(ren,&btnRetreat);
                SDL_SetRenderDrawColor(ren,150,90,90,255);SDL_RenderDrawRect(ren,&btnRetreat);
                txt(ren,btnRetreat.x+8,btnRetreat.y+6,1,"RETREAT (X) +50% DP",rgb(0xe0b0b0));
            } else {
                txt(ren,px,44,1,"CLICK A UNIT TO SELECT",rgb(0x8a94a6));
                txt(ren,px,64,1,"PICK BELOW + CLICK",rgb(0x8a94a6));
                txt(ren,px,76,1,"A DEPLOY HEX TO SUMMON",rgb(0x8a94a6));
                txt(ren,px,104,1,"SPACE PAUSE / PLAN",rgb(0x8a94a6));
                txt(ren,px,116,1,"S STEP  A AUTO  R RESTART",rgb(0x8a94a6));
                txt(ren,px,128,1,"M MENU",rgb(0x8a94a6));
            }
            // bottom summon palette
            SDL_SetRenderDrawColor(ren,20,24,32,255); SDL_Rect palbar{0,PAL_Y,WINW,WINH-PAL_Y};SDL_RenderFillRect(ren,&palbar);
            bool atCap = battle.defenderCount()>=battle.mission().deployLimit;
            for(size_t i=0;i<palette.size();++i){ const auto& t=templates[palette[i]];
                int bx=12+(int)i*104, by=PAL_Y+10; SDL_Rect box{bx,by,96,74};
                double cd=battle.redeployLeft(palette[i]);
                bool afford=battle.dp()>=t.deployCost && cd<=0.0 && !atCap;
                SDL_SetRenderDrawColor(ren,afford?46:32,afford?54:38,afford?70:48,255);SDL_RenderFillRect(ren,&box);
                if((int)i==summonIdx){SDL_SetRenderDrawColor(ren,240,164,75,255);SDL_RenderDrawRect(ren,&box);}
                fillCircle(ren,bx+20,by+22,12, t.flying?rgb(0x7fd0ff):rgb(0x4aa3ff));
                txt(ren,bx+16,by+16,2,std::string(1,(char)std::toupper(t.name[0])),rgb(0x0c0f15));
                txt(ren,bx+40,by+12,1,t.name,rgb(0xcfd6e2));
                txt(ren,bx+40,by+30,1,"DP "+std::to_string(t.deployCost),rgb(0xf0c860));
                txt(ren,bx+8,by+50,1,"HP"+std::to_string((int)t.maxHp),rgb(0x8a94a6));
                if(t.blockCount>0) txt(ren,bx+58,by+50,1,"BLK"+std::to_string(t.blockCount),rgb(0xd8c98a));
                if(cd>0.0){ SDL_SetRenderDrawColor(ren,10,12,16,180);SDL_RenderFillRect(ren,&box);
                    txt(ren,bx+22,by+30,2,"CD "+std::to_string((int)std::ceil(cd)),rgb(0xe0b0b0)); }
            }
            // hovered unit: class + resist tiers readout (know your matchups)
            if(const Unit* hu=battle.unitAt(mouseHex)){
                int hy=PAL_Y-120, px3=660;
                txt(ren,px3,hy,1,std::string("> ")+hu->tmpl->name+
                    (hu->tmpl->unitClass.empty()?"":"  ["+hu->tmpl->unitClass+"]"),rgb(0xd8c98a)); hy+=13;
                txt(ren,px3,hy,1,"HP "+std::to_string((int)hu->hp)+"/"+std::to_string((int)hu->maxHp),rgb(0x9aa4b2)); hy+=13;
                int shown=0;
                for(const auto& rv:hu->tmpl->resist){ if(shown>=4) break;
                    std::string lab; Col c=rgb(0x9aa4b2);
                    if(rv.second>1.0){ lab="ABSORBS"; c=rgb(0x6ce08a); }
                    else if(rv.second>=1.0){ lab="IMMUNE"; c=rgb(0x9fd0ff); }
                    else if(rv.second<0){ lab="WEAK "+std::to_string((int)(-rv.second*100))+"%"; c=rgb(0xe08a8a); }
                    else if(rv.second>0){ lab="RES "+std::to_string((int)(rv.second*100))+"%"; }
                    else continue;
                    std::string t2=rv.first; for(auto& ch:t2) ch=(char)std::toupper(ch);
                    txt(ren,px3,hy,1,t2+": "+lab,c); hy+=12; shown++;
                }
                for(const auto& rv:hu->tmpl->statusResist){ if(shown>=6) break;
                    if(rv.second<1.0) continue;
                    std::string t2=rv.first; for(auto& ch:t2) ch=(char)std::toupper(ch);
                    txt(ren,px3,hy,1,t2+": IMMUNE",rgb(0x9fd0ff)); hy+=12; shown++;
                }
            }
            // outcome banner + restart/menu buttons
            if(battle.outcome()!=BattleOutcome::Ongoing){
                bool win=battle.outcome()==BattleOutcome::Victory;
                SDL_SetRenderDrawColor(ren, win?30:60, win?70:24, 34,230); SDL_Rect band{WINW/2-200,WINH/2-70,400,140};SDL_RenderFillRect(ren,&band);
                txt(ren,WINW/2-70,WINH/2-52,4, win?"VICTORY":"DEFEAT", win?rgb(0x5cd65c):rgb(0xe05555));
                txt(ren,WINW/2-150,WINH/2-14,1, win?"THE PASS HELD. LEVELS SAVED.":"THE BASE FELL.",rgb(0xcfd6e2));
                auto ob=[&](const SDL_Rect& b,const std::string& s){ SDL_SetRenderDrawColor(ren,50,60,80,255);SDL_RenderFillRect(ren,&b);
                    SDL_SetRenderDrawColor(ren,120,140,170,255);SDL_RenderDrawRect(ren,&b); txt(ren,b.x+18,b.y+11,1,s,rgb(0xffffff)); };
                ob(btnRestart,"RESTART"); ob(btnToMenu,"MENU");
            }
            SDL_RenderPresent(ren);
        };

        // Map-selection menu row rectangles (computed here, reused on click).
        auto menuRow=[&](int i){ return SDL_Rect{WINW/2-220,150+i*44,440,36}; };
        SDL_Rect menuQuit{WINW/2-70,150+(int)maps.size()*44+24,140,34};
        auto renderMenu=[&]{
            SDL_SetRenderDrawColor(ren,14,16,22,255); SDL_RenderClear(ren);
            txt(ren,WINW/2-130,60,5,"HEX TACTICS",rgb(0x9fd0ff));
            txt(ren,WINW/2-150,110,1,"SELECT A MAP  (LEVELS PERSIST BETWEEN BATTLES)",rgb(0x8a94a6));
            for(size_t i=0;i<maps.size();++i){ SDL_Rect r=menuRow((int)i);
                bool hov=inRect(mx,my,r); SDL_SetRenderDrawColor(ren,hov?46:28,hov?58:34,hov?82:46,255);SDL_RenderFillRect(ren,&r);
                SDL_SetRenderDrawColor(ren,80,100,130,255);SDL_RenderDrawRect(ren,&r);
                txt(ren,r.x+14,r.y+13,2,maps[i].name,rgb(0xcfd6e2)); }
            bool hq=inRect(mx,my,menuQuit); SDL_SetRenderDrawColor(ren,hq?70:40,30,34,255);SDL_RenderFillRect(ren,&menuQuit);
            txt(ren,menuQuit.x+50,menuQuit.y+13,2,"QUIT",rgb(0xe0a0a0));
            SDL_RenderPresent(ren);
        };

        // Screenshot mode.
        if(!shot.empty()){
            battle.setAutoSkills(true);
            for(double t=0;t<shotSecs;t+=1.0/30.0){ autoDeploy(); battle.update(1.0/30.0); }
            renderPlay();
            std::vector<unsigned char> px(WINW*WINH*4);
            SDL_RenderReadPixels(ren,nullptr,SDL_PIXELFORMAT_ABGR8888,px.data(),WINW*4);
            stbi_write_png(shot.c_str(),WINW,WINH,4,px.data(),WINW*4);
            std::cout<<"wrote "<<shot<<" (t="<<shotSecs<<"s, lives="<<battle.lives()<<")\n";
            SDL_Quit(); return 0;
        }

        // A single simulation step for tactical pause "STEP" (advance one tick).
        auto stepOnce=[&]{ bool p=battle.time().paused; battle.setPaused(false); battle.update(1.0/30.0); battle.setPaused(p); };

        bool running=true; Uint32 last=SDL_GetTicks();
        while(running){
            SDL_Event e;
            while(SDL_PollEvent(&e)){
                if(e.type==SDL_QUIT) running=false;
                else if(e.type==SDL_MOUSEMOTION){ mx=e.motion.x;my=e.motion.y; if(screen==Screen::Play) pixelToHex(battle,mx,my,mouseHex); }
                else if(screen==Screen::Menu){
                    if(e.type==SDL_MOUSEBUTTONDOWN){
                        for(size_t i=0;i<maps.size();++i) if(inRect(e.button.x,e.button.y,menuRow((int)i))){
                            startMap((int)i); screen=Screen::Play; selected=-1;armed.clear();summonIdx=-1;paused=true;autoMode=false; }
                        if(inRect(e.button.x,e.button.y,menuQuit)) running=false;
                    } else if(e.type==SDL_KEYDOWN && (e.key.keysym.sym==SDLK_ESCAPE||e.key.keysym.sym==SDLK_q)) running=false;
                }
                else if(e.type==SDL_KEYDOWN){ auto k=e.key.keysym.sym;
                    if(k==SDLK_q) running=false;
                    else if(k==SDLK_ESCAPE){ if(skillPick) skillPick=false; else if(!armed.empty()) armed.clear(); else if(selected>=0) selected=-1; else screen=Screen::Menu; }
                    else if(k==SDLK_m) screen=Screen::Menu;
                    else if(k==SDLK_SPACE) paused=!paused;
                    else if(k==SDLK_s) stepOnce();
                    else if(k==SDLK_a){ autoMode=!autoMode; battle.setAutoSkills(autoMode); }
                    else if(k==SDLK_EQUALS||k==SDLK_PLUS||k==SDLK_KP_PLUS) speed=std::min(4.0,speed*2);
                    else if(k==SDLK_MINUS||k==SDLK_KP_MINUS) speed=std::max(0.25,speed/2);
                    else if(k==SDLK_r){ startMap(curMap); selected=-1;armed.clear();summonIdx=-1;paused=true;autoMode=false; }
                    else if(k==SDLK_x){ if(selected>=0 && battle.retreat(selected)){ selected=-1; armed.clear(); } }
                    else if(k>=SDLK_1&&k<=SDLK_9){ if(const Unit* su=findU(selected)){ size_t idx=k-SDLK_1; if(idx<su->tmpl->skills.size()) armed=su->tmpl->skills[idx]; } }
                }
                else if(e.type==SDL_MOUSEBUTTONDOWN){
                    int X=e.button.x,Y=e.button.y;
                    // Outcome overlay buttons take priority.
                    if(battle.outcome()!=BattleOutcome::Ongoing){
                        if(inRect(X,Y,btnRestart)){ startMap(curMap); selected=-1;armed.clear();summonIdx=-1;paused=true;autoMode=false; }
                        else if(inRect(X,Y,btnToMenu)) screen=Screen::Menu;
                        continue;
                    }
                    // HUD control buttons.
                    if(inRect(X,Y,btnPause)) paused=!paused;
                    else if(inRect(X,Y,btnStep)) stepOnce();
                    else if(inRect(X,Y,btnSlow)) speed=std::max(0.25,speed/2);
                    else if(inRect(X,Y,btnFast)) speed=std::min(4.0,speed*2);
                    else if(inRect(X,Y,btnAuto)){ autoMode=!autoMode; battle.setAutoSkills(autoMode); }
                    else if(inRect(X,Y,btnMenu)) screen=Screen::Menu;
                    else if(selected>=0 && inRect(X,Y,btnRetreat)){ if(battle.retreat(selected)){ selected=-1; armed.clear(); } }
                    else if(e.button.button==SDL_BUTTON_RIGHT){ if(selected>=0){ battle.setWaypoints(selected,{}); armed.clear(); } }
                    else if(Y>=PAL_Y){ int i=(X-12)/104; if(i>=0&&i<(int)palette.size()) summonIdx=(summonIdx==i?-1:i); }
                    else if(skillPick){ // skill icon popup takes the click
                        const Unit* su=findU(selected);
                        auto rects=pickerRects(su);
                        for(size_t i=0;i<rects.size();++i) if(su&&inRect(X,Y,rects[i])){
                            battle.queueSkill(selected,su->tmpl->skills[i],skillPickHex,
                                              travelDirAt(su,skillPickHex));
                            break; }
                        skillPick=false; // any click closes the popup
                    }
                    else { Hex h; if(pixelToHex(battle,X,Y,h)){
                        if(summonIdx>=0 && battle.canSummon(palette[summonIdx],h)){
                            int nid=battle.summon(palette[summonIdx],h);
                            // Arknights flow: deploying drops into tactical pause
                            // with the newcomer selected, ready to plot its route.
                            if(nid>=0){ selected=nid; paused=true; summonIdx=-1; }
                        }
                        else if(selected>=0 && !armed.empty()){ const Unit* su=findU(selected);
                            int dir=hexDirectionIndexTo(su->pos,h);
                            // Tactical pause: plan by queuing at the target hex; live play casts now.
                            if(paused) battle.queueSkill(selected,armed,h,dir);
                            else if(!battle.castSkill(selected,armed,dir)) battle.queueSkill(selected,armed,su->pos,dir);
                            armed.clear();
                        } else {
                            const Unit* occ=battle.unitAt(h);
                            if(occ&&occ->faction==Faction::Defender){ selected=occ->id; armed.clear(); }
                            else if(selected>=0){ const Unit* su=findU(selected);
                                bool onPath=false;
                                for(size_t i=su->pathIndex;i<su->path.size();++i) if(su->path[i]==h){ onPath=true; break; }
                                if(onPath && !(h==su->pos)){ skillPick=true; skillPickHex=h; }
                                else { std::vector<Hex> wp=su->waypoints; wp.push_back(h); battle.setWaypoints(selected,wp); } }
                            else selected=-1;
                        }
                    }}
                }
            }
            Uint32 now=SDL_GetTicks(); double dt=(now-last)/1000.0; last=now;
            if(screen==Screen::Menu){ renderMenu(); SDL_Delay(16); continue; }
            if(autoMode) autoDeploy();
            if(!paused && battle.outcome()==BattleOutcome::Ongoing) battle.update(dt*speed);
            if(battle.outcome()==BattleOutcome::Victory) saveProgress();
            // advance floating numbers
            for(auto& f:floats){ f.y+=f.vy*dt; f.life-=dt; }
            floats.erase(std::remove_if(floats.begin(),floats.end(),[](const FloatNum& f){return f.life<=0;}),floats.end());
            renderPlay();
            SDL_Delay(16);
        }
        SDL_DestroyRenderer(ren);SDL_DestroyWindow(win);SDL_Quit();
        return 0;
    }catch(const std::exception& ex){ std::cerr<<"error: "<<ex.what()<<"\n"; return 1; }
}
