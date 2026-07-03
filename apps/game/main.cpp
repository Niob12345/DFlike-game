// hextactics_game — an interactive SDL2 frontend over the tactical engine.
//
// Rectangular (offset) flat-top hex board. You control the defence:
//   - bottom palette: click a unit, then click a deploy hex to summon it
//   - click your unit to select it; left-click hexes to plot its route (waypoints)
//   - press 1..9 to arm one of its skills, aim with the mouse (direction + footprint
//     preview), left-click to cast/queue in that direction; right-click clears route
//   - Space pause/resume, +/- speed, A auto-play, R restart, Esc/Q quit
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
#include <iostream>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

using namespace ht;
static const double SQRT3 = 1.7320508075688772;
static double HEX = 30.0, OX = 46.0, OY = 40.0;
static const int WINW = 940, WINH = 700, PAL_Y = 604;

struct Col { Uint8 r,g,b,a; };
static Col rgb(unsigned v, Uint8 a=255){ return {Uint8(v>>16&255),Uint8(v>>8&255),Uint8(v&255),a}; }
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
    auto p=corners(x,y,s); SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);
    for(int t=0;t<th;t++){ auto q=corners(x,y,s-t);
        for(int i=0;i<6;i++){ auto&a=q[i]; auto&b=q[(i+1)%6]; SDL_RenderDrawLine(r,(int)a.x,(int)a.y,(int)b.x,(int)b.y);} }
}
static void fillCircle(SDL_Renderer* r,double x,double y,double rad,Col c){
    std::vector<SDL_FPoint> p; for(int i=0;i<20;i++){double a=M_PI/180.0*(18.0*i); p.push_back({(float)(x+rad*cos(a)),(float)(y+rad*sin(a))});}
    fillPoly(r,x,y,p,c);
}
// Nearest tile to a pixel (robust click mapping).
static bool pixelToHex(const Battle& b,int px,int py,Hex& out){
    double best=1e18; bool found=false;
    for(const auto& kv:b.grid().tiles()){ double x,y; hexCenter(kv.first,x,y);
        double d=(x-px)*(x-px)+(y-py)*(y-py); if(d<best && d < (HEX*HEX)){best=d;out=kv.first;found=true;} }
    return found;
}
static void txt(SDL_Renderer* r,int x,int y,int s,const std::string& t,Col c){ font5x7::draw(r,x,y,s,t,c.r,c.g,c.b,c.a); }

int main(int argc,char** argv){
    std::string dataDir="data", shot; double shotSecs=8.0;
    for(int i=1;i<argc;i++){ std::string a=argv[i];
        if(a=="--shot"&&i+1<argc) shot=argv[++i];
        else if(a=="--secs"&&i+1<argc) shotSecs=std::stod(argv[++i]);
        else if(a[0]!='-') dataDir=a; }
    try{
        Content content=loadContent(dataDir); auto templates=loadUnits(dataDir);
        Mission mission; HexGrid grid=loadMapFile(dataDir+"/maps/verge_pass.json",mission);
        auto fresh=[&]{ return Battle(grid,mission,content,templates,2026); };
        Battle battle=fresh();

        // Summon palette: player units by ascending cost.
        std::vector<std::string> palette;
        for(auto& kv:templates) if(kv.second.deployCost>0) palette.push_back(kv.first);
        std::sort(palette.begin(),palette.end(),[&](const std::string&a,const std::string&b){return templates[a].deployCost<templates[b].deployCost;});

        SDL_SetMainReady();
        if(SDL_Init(SDL_INIT_VIDEO)!=0){ std::cerr<<"SDL init: "<<SDL_GetError()<<"\n"; return 1; }
        Uint32 wf = shot.empty()?SDL_WINDOW_SHOWN:SDL_WINDOW_HIDDEN;
        SDL_Window* win=SDL_CreateWindow("Hex Tactics",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,WINW,WINH,wf);
        SDL_Renderer* ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED);
        if(!ren) ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_SOFTWARE);
        if(!ren){ std::cerr<<"renderer: "<<SDL_GetError()<<"\n"; return 1; }
        SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);

        int selected=-1, summonIdx=-1; std::string armed;
        bool paused=!shot.empty()?false:true, autoMode=!shot.empty();
        double speed=2.0; Hex mouseHex; int mx=0,my=0;
        auto findU=[&](int id)->const Unit*{ for(auto&u:battle.units()) if(u.id==id) return &u; return nullptr; };
        auto autoDeploy=[&]{ // tank the choke, ranged on high tiles (anti-air)
            for(const auto& kv:battle.grid().tiles()){ if(!kv.second.deployable||battle.unitAt(kv.first)) continue;
                std::string terr=battle.grid().terrainAt(kv.first).id;
                std::string id = terr=="sanctum"?"guardian": terr=="highground"?"ranger":"flamecaster";
                if(battle.canSummon(id,kv.first)){ battle.summon(id,kv.first); return; } } };

        auto render=[&]{
            SDL_SetRenderDrawColor(ren,16,18,24,255); SDL_RenderClear(ren);
            const HexGrid& g=battle.grid();
            for(const auto& kv:g.tiles()){ double x,y; hexCenter(kv.first,x,y);
                fillHex(ren,x,y,HEX*0.93,terrainColor(g.catalog().at(kv.second.terrain).id));
                if(kv.second.site==SiteType::PlayerBase) outlineHex(ren,x,y,HEX*0.93,rgb(0xf0c14b),2);
                if(kv.second.site==SiteType::EnemyBase) outlineHex(ren,x,y,HEX*0.93,rgb(0xc0392b),2);
                if(kv.second.deployable){ Col dc = (summonIdx>=0)? rgb(0x5cd65c):rgb(0x3a4a63); outlineHex(ren,x,y,HEX*0.6,dc);}
                if(kv.second.elevation>0){ txt(ren,(int)x+HEX*0.5,(int)y-HEX*0.7,1,std::to_string(kv.second.elevation),rgb(0xd8c98a)); }
                if(const auto* e=battle.hexElementsAt(kv.first)) if(!e->empty()) fillHex(ren,x,y,HEX*0.93,elementColor((*e)[0].id));
            }
            // telegraphs
            for(const auto& u:battle.units()) if(u.casting()) for(const Hex& h:u.castCells){double x,y;hexCenter(h,x,y);outlineHex(ren,x,y,HEX*0.9,rgb(0xf0a44b),2);}
            // selected unit's route + skill preview
            if(const Unit* su=findU(selected)){
                double ux,uy; hexCenter(su->pos,ux,uy);
                if(!su->path.empty()){ SDL_SetRenderDrawColor(ren,240,164,75,220);
                    for(size_t i=0;i+1<su->path.size();++i){double x1,y1,x2,y2;hexCenter(su->path[i],x1,y1);hexCenter(su->path[i+1],x2,y2);SDL_RenderDrawLine(ren,(int)x1,(int)y1,(int)x2,(int)y2);} }
                for(const Hex& w:su->waypoints){double x,y;hexCenter(w,x,y);fillCircle(ren,x,y,4,rgb(0xf0a44b));}
                outlineHex(ren,ux,uy,HEX*0.93,rgb(0xffffff),2);
                if(!armed.empty()){
                    int dir=hexDirectionIndexTo(su->pos,mouseHex);
                    for(const auto& c:battle.previewSkill(selected,armed,dir)){ double x,y;hexCenter(c.hex,x,y);
                        Uint8 al=(Uint8)std::min(200.0,90.0+c.multiplier*90.0); fillHex(ren,x,y,HEX*0.9,rgb(0xf05a2b,al)); }
                    // aim arrow
                    Hex nb=hexNeighbor(su->pos,dir); double ax,ay;hexCenter(nb,ax,ay);
                    SDL_SetRenderDrawColor(ren,255,220,120,255); SDL_RenderDrawLine(ren,(int)ux,(int)uy,(int)ax,(int)ay);
                }
            }
            // units
            for(const auto& u:battle.units()){ double x,y;hexCenter(u.pos,x,y);
                Col c=(u.faction==Faction::Defender)?rgb(0x4aa3ff):rgb(0xe05555);
                if(u.tmpl->flying) c=(u.faction==Faction::Defender)?rgb(0x7fd0ff):rgb(0xff9a7a);
                fillCircle(ren,x,y,HEX*0.5,c);
                std::string ini(1,(char)std::toupper(u.tmpl->name[0])); txt(ren,(int)x-3,(int)y-4,2,ini,rgb(0x0c0f15));
                double frac=u.maxHp>0?std::max(0.0,u.hp/u.maxHp):0;
                SDL_Rect bg{(int)(x-HEX*0.5),(int)(y-HEX*0.72),(int)HEX,5}; SDL_SetRenderDrawColor(ren,30,30,30,255);SDL_RenderFillRect(ren,&bg);
                SDL_Rect hp=bg; hp.w=(int)(HEX*frac); SDL_SetRenderDrawColor(ren,92,214,92,255);SDL_RenderFillRect(ren,&hp);
                if(u.level>1) txt(ren,(int)(x+HEX*0.3),(int)(y+HEX*0.3),1,std::to_string(u.level),rgb(0xffe08a));
            }
            // top HUD
            SDL_SetRenderDrawColor(ren,24,28,38,255); SDL_Rect hud{0,0,WINW,26};SDL_RenderFillRect(ren,&hud);
            for(int i=0;i<battle.lives();++i){SDL_Rect r{8+i*12,8,9,11};SDL_SetRenderDrawColor(ren,240,80,80,255);SDL_RenderFillRect(ren,&r);}
            txt(ren,150,9,1,"LIVES "+std::to_string(battle.lives()),rgb(0xcfd6e2));
            txt(ren,270,9,1,"DP "+std::to_string((int)battle.dp()),rgb(0xf0c860));
            txt(ren,360,9,1,paused?"PAUSED":(std::string("SPEED X")+std::to_string((int)speed)),rgb(0xcfd6e2));
            txt(ren,500,9,1,std::string("T ")+std::to_string((int)battle.clock())+"S",rgb(0x9aa4b2));
            if(autoMode) txt(ren,580,9,1,"AUTO",rgb(0x5cd65c));
            // right panel: selected unit + skills + help
            int px=660; SDL_SetRenderDrawColor(ren,20,24,32,255); SDL_Rect pan{px-10,30,WINW-px+10,PAL_Y-40};SDL_RenderFillRect(ren,&pan);
            if(const Unit* su=findU(selected)){
                txt(ren,px,40,2,su->tmpl->name,rgb(0x9fd0ff));
                txt(ren,px,66,1,"HP "+std::to_string((int)su->hp)+"/"+std::to_string((int)su->maxHp),rgb(0xcfd6e2));
                txt(ren,px,80,1,"LV "+std::to_string(su->level)+"  SP "+std::to_string((int)su->sp),rgb(0xcfd6e2));
                int yy=104; txt(ren,px,yy,1,"SKILLS:",rgb(0x8a94a6)); yy+=14;
                int n=1; for(const auto& s:su->tmpl->skills){ Col c = (armed==s)?rgb(0xf0a44b):rgb(0xcfd6e2);
                    txt(ren,px,yy,1,std::to_string(n)+" "+s,c); yy+=13; n++; }
                txt(ren,px,yy+8,1,"CLICK HEX: ROUTE",rgb(0x8a94a6));
                txt(ren,px,yy+20,1,"1-9 ARM SKILL, AIM+CLICK",rgb(0x8a94a6));
                txt(ren,px,yy+32,1,"RMB CLEAR ROUTE",rgb(0x8a94a6));
            } else {
                txt(ren,px,44,1,"CLICK A UNIT TO SELECT",rgb(0x8a94a6));
                txt(ren,px,64,1,"PICK BELOW + CLICK",rgb(0x8a94a6));
                txt(ren,px,76,1,"A DEPLOY HEX TO SUMMON",rgb(0x8a94a6));
                txt(ren,px,104,1,"SPACE PAUSE  +/- SPEED",rgb(0x8a94a6));
                txt(ren,px,116,1,"A AUTO   R RESTART",rgb(0x8a94a6));
            }
            // bottom summon palette
            SDL_SetRenderDrawColor(ren,20,24,32,255); SDL_Rect palbar{0,PAL_Y,WINW,WINH-PAL_Y};SDL_RenderFillRect(ren,&palbar);
            for(size_t i=0;i<palette.size();++i){ const auto& t=templates[palette[i]];
                int bx=12+(int)i*104, by=PAL_Y+10; SDL_Rect box{bx,by,96,74};
                bool afford=battle.dp()>=t.deployCost;
                SDL_SetRenderDrawColor(ren,afford?46:32,afford?54:38,afford?70:48,255);SDL_RenderFillRect(ren,&box);
                if((int)i==summonIdx){SDL_SetRenderDrawColor(ren,240,164,75,255);SDL_RenderDrawRect(ren,&box);}
                fillCircle(ren,bx+20,by+22,12, t.flying?rgb(0x7fd0ff):rgb(0x4aa3ff));
                txt(ren,bx+16,by+16,2,std::string(1,(char)std::toupper(t.name[0])),rgb(0x0c0f15));
                txt(ren,bx+40,by+12,1,t.name,rgb(0xcfd6e2));
                txt(ren,bx+40,by+30,1,"DP "+std::to_string(t.deployCost),rgb(0xf0c860));
                txt(ren,bx+8,by+50,1,"HP"+std::to_string((int)t.maxHp),rgb(0x8a94a6));
            }
            // outcome banner
            if(battle.outcome()!=BattleOutcome::Ongoing){
                bool win=battle.outcome()==BattleOutcome::Victory;
                SDL_SetRenderDrawColor(ren, win?40:70, win?90:30, 40,220); SDL_Rect band{0,WINH/2-26,WINW,52};SDL_RenderFillRect(ren,&band);
                txt(ren,WINW/2-70,WINH/2-14,4, win?"VICTORY":"DEFEAT", win?rgb(0x5cd65c):rgb(0xe05555));
            }
            SDL_RenderPresent(ren);
        };

        // Screenshot mode.
        if(!shot.empty()){
            battle.setAutoSkills(true);
            for(double t=0;t<shotSecs;t+=1.0/30.0){ autoDeploy(); battle.update(1.0/30.0); }
            // draw once into backbuffer and read it
            render();
            std::vector<unsigned char> px(WINW*WINH*4);
            SDL_RenderReadPixels(ren,nullptr,SDL_PIXELFORMAT_ABGR8888,px.data(),WINW*4);
            stbi_write_png(shot.c_str(),WINW,WINH,4,px.data(),WINW*4);
            std::cout<<"wrote "<<shot<<" (t="<<shotSecs<<"s, lives="<<battle.lives()<<")\n";
            SDL_Quit(); return 0;
        }

        bool running=true; Uint32 last=SDL_GetTicks();
        while(running){
            SDL_Event e;
            while(SDL_PollEvent(&e)){
                if(e.type==SDL_QUIT) running=false;
                else if(e.type==SDL_MOUSEMOTION){ mx=e.motion.x;my=e.motion.y; pixelToHex(battle,mx,my,mouseHex); }
                else if(e.type==SDL_KEYDOWN){ auto k=e.key.keysym.sym;
                    if(k==SDLK_q) running=false;
                    else if(k==SDLK_ESCAPE){ if(!armed.empty()) armed.clear(); else if(selected>=0) selected=-1; else running=false; }
                    else if(k==SDLK_SPACE) paused=!paused;
                    else if(k==SDLK_a){ autoMode=!autoMode; battle.setAutoSkills(autoMode); }
                    else if(k==SDLK_EQUALS||k==SDLK_PLUS||k==SDLK_KP_PLUS) speed=std::min(4.0,speed*2);
                    else if(k==SDLK_MINUS||k==SDLK_KP_MINUS) speed=std::max(0.25,speed/2);
                    else if(k==SDLK_r){ battle=fresh(); selected=-1;armed.clear();summonIdx=-1;paused=true;autoMode=false; }
                    else if(k>=SDLK_1&&k<=SDLK_9){ if(const Unit* su=findU(selected)){ size_t idx=k-SDLK_1; if(idx<su->tmpl->skills.size()) armed=su->tmpl->skills[idx]; } }
                }
                else if(e.type==SDL_MOUSEBUTTONDOWN){
                    int X=e.button.x,Y=e.button.y;
                    if(e.button.button==SDL_BUTTON_RIGHT){ if(selected>=0){ battle.setWaypoints(selected,{}); armed.clear(); } }
                    else if(Y>=PAL_Y){ int i=(X-12)/104; if(i>=0&&i<(int)palette.size()) summonIdx=(summonIdx==i?-1:i); }
                    else { Hex h; if(pixelToHex(battle,X,Y,h)){
                        if(summonIdx>=0 && battle.canSummon(palette[summonIdx],h)){ battle.summon(palette[summonIdx],h); }
                        else if(selected>=0 && !armed.empty()){ const Unit* su=findU(selected);
                            int dir=hexDirectionIndexTo(su->pos,h);
                            if(!battle.castSkill(selected,armed,dir)) battle.queueSkill(selected,armed,su->pos,dir);
                            armed.clear();
                        } else {
                            const Unit* occ=battle.unitAt(h);
                            if(occ&&occ->faction==Faction::Defender){ selected=occ->id; armed.clear(); }
                            else if(selected>=0){ const Unit* su=findU(selected); std::vector<Hex> wp=su->waypoints; wp.push_back(h); battle.setWaypoints(selected,wp); }
                            else selected=-1;
                        }
                    }}
                }
            }
            Uint32 now=SDL_GetTicks(); double dt=(now-last)/1000.0; last=now;
            if(autoMode) autoDeploy();
            if(!paused) battle.update(dt*speed);
            render();
            SDL_Delay(16);
        }
        SDL_DestroyRenderer(ren);SDL_DestroyWindow(win);SDL_Quit();
        return 0;
    }catch(const std::exception& ex){ std::cerr<<"error: "<<ex.what()<<"\n"; return 1; }
}
