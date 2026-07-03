// hextactics_game — a basic SDL2 graphical frontend over the tactical engine.
//
// Renders the flat-top hex battlefield, units (HP bars), tile elements and skill
// telegraphs, and plays the mission with an auto-defence you can watch. Controls:
//   Space  pause/resume      +/-  speed        R  restart      Esc/Q  quit
//   Left-click a deployable hex to summon a unit.
// Headless verification: `--shot out.png [seconds]` renders one frame and exits.
#include "hextactics/data.hpp"
#include "hextactics/battle.hpp"
#define SDL_MAIN_HANDLED   // use a plain main(); no SDL2main / WinMain needed
#include <SDL.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include <cmath>
#include <vector>
#include <string>
#include <iostream>

using namespace ht;

static const double SQRT3 = 1.7320508075688772;
static double HEX = 22.0, OX = 210.0, OY = 44.0;

struct Col { Uint8 r, g, b, a; };
static Col hexcol(unsigned v, Uint8 a = 255) { return { Uint8(v>>16&255), Uint8(v>>8&255), Uint8(v&255), a }; }

static Col terrainColor(const std::string& id) {
    if (id=="forest")     return hexcol(0x2f6b3a);
    if (id=="mountain")   return hexcol(0x6b6f7a);
    if (id=="highground") return hexcol(0x8a7f4a);
    if (id=="water")      return hexcol(0x2f5f8a);
    if (id=="ice")        return hexcol(0x6aa6c8);
    if (id=="lava")       return hexcol(0xb1462f);
    if (id=="sanctum")    return hexcol(0x9a6fd0);
    if (id=="hole")       return hexcol(0x0b0d12);
    if (id=="obstacle")   return hexcol(0x454b57);
    return hexcol(0x2f3a4d); // plain
}
static Col elementColor(const std::string& id) {
    if (id=="fire")   return hexcol(0xe05a2b,140);
    if (id=="poison") return hexcol(0x4caf50,140);
    if (id=="cold")   return hexcol(0x5bb6d6,140);
    if (id=="wet")    return hexcol(0x3f7fd6,120);
    if (id=="oil")    return hexcol(0x8a6d3b,140);
    return hexcol(0xffffff,80);
}

static void hexCenter(const Hex& h, double& x, double& y) {
    x = OX + HEX * 1.5 * h.q;
    y = OY + HEX * SQRT3 * (h.r + h.q / 2.0);
}
static Hex pixelToHex(int px, int py) {
    double x = (px - OX), y = (py - OY);
    double q = (2.0/3.0 * x) / HEX;
    double r = (-1.0/3.0 * x + SQRT3/3.0 * y) / HEX;
    return hexRound(q, r);
}

// Filled convex polygon via a triangle fan (SDL_RenderGeometry).
static void fillPoly(SDL_Renderer* ren, double cx, double cy,
                     const std::vector<SDL_FPoint>& pts, Col c) {
    SDL_Color col{c.r, c.g, c.b, c.a};
    std::vector<SDL_Vertex> v;
    for (size_t i = 0; i < pts.size(); ++i) {
        size_t j = (i + 1) % pts.size();
        v.push_back({ {(float)cx, (float)cy}, col, {0,0} });
        v.push_back({ pts[i], col, {0,0} });
        v.push_back({ pts[j], col, {0,0} });
    }
    SDL_RenderGeometry(ren, nullptr, v.data(), (int)v.size(), nullptr, 0);
}
static std::vector<SDL_FPoint> hexCorners(double cx, double cy, double size) {
    std::vector<SDL_FPoint> p;
    for (int i = 0; i < 6; ++i) {
        double a = M_PI/180.0 * (60.0*i);
        p.push_back({ (float)(cx + size*std::cos(a)), (float)(cy + size*std::sin(a)) });
    }
    return p;
}
static void fillHex(SDL_Renderer* ren, double cx, double cy, double size, Col c) {
    fillPoly(ren, cx, cy, hexCorners(cx, cy, size), c);
}
static void outlineHex(SDL_Renderer* ren, double cx, double cy, double size, Col c) {
    auto p = hexCorners(cx, cy, size);
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    for (int i = 0; i < 6; ++i) {
        auto& a = p[i]; auto& b = p[(i+1)%6];
        SDL_RenderDrawLine(ren, (int)a.x, (int)a.y, (int)b.x, (int)b.y);
    }
}
static void fillCircle(SDL_Renderer* ren, double cx, double cy, double rad, Col c) {
    std::vector<SDL_FPoint> p;
    for (int i = 0; i < 18; ++i) {
        double a = M_PI/180.0 * (20.0*i);
        p.push_back({ (float)(cx + rad*std::cos(a)), (float)(cy + rad*std::sin(a)) });
    }
    fillPoly(ren, cx, cy, p, c);
}

static void render(SDL_Renderer* ren, Battle& b, int winW, int winH) {
    SDL_SetRenderDrawColor(ren, 16, 18, 24, 255);
    SDL_RenderClear(ren);
    const HexGrid& g = b.grid();

    for (const auto& kv : g.tiles()) {
        double x, y; hexCenter(kv.first, x, y);
        fillHex(ren, x, y, HEX*0.94, terrainColor(g.catalog().at(kv.second.terrain).id));
        // base markers
        if (kv.second.site == SiteType::PlayerBase) outlineHex(ren, x, y, HEX*0.94, hexcol(0xf0c14b));
        if (kv.second.site == SiteType::EnemyBase)  outlineHex(ren, x, y, HEX*0.94, hexcol(0xc0392b));
        if (kv.second.deployable) outlineHex(ren, x, y, HEX*0.62, hexcol(0x3a4a63));
        // tile elements (tinted overlay)
        if (const auto* els = b.hexElementsAt(kv.first))
            for (const auto& e : *els) { fillHex(ren, x, y, HEX*0.94, elementColor(e.id)); break; }
    }
    // skill telegraphs
    for (const auto& u : b.units())
        if (u.casting())
            for (const Hex& h : u.castCells) { double x,y; hexCenter(h,x,y); outlineHex(ren,x,y,HEX*0.9, hexcol(0xf0a44b)); }
    // units
    for (const auto& u : b.units()) {
        double x, y; hexCenter(u.pos, x, y);
        Col c = (u.faction == Faction::Defender) ? hexcol(0x4aa3ff) : hexcol(0xe05555);
        if (u.tmpl->flying) c = (u.faction==Faction::Defender)? hexcol(0x7fd0ff) : hexcol(0xff9a7a);
        fillCircle(ren, x, y, HEX*0.5, c);
        // HP bar
        double frac = u.maxHp > 0 ? std::max(0.0, u.hp / u.maxHp) : 0;
        SDL_Rect bg{ (int)(x-HEX*0.5), (int)(y-HEX*0.72), (int)(HEX), 5 };
        SDL_SetRenderDrawColor(ren, 30,30,30,255); SDL_RenderFillRect(ren, &bg);
        SDL_Rect hpb = bg; hpb.w = (int)(HEX*frac);
        SDL_SetRenderDrawColor(ren, 92,214,92,255); SDL_RenderFillRect(ren, &hpb);
    }
    // HUD bar (lives / DP / outcome) as colored rectangles at the top
    SDL_SetRenderDrawColor(ren, 24,28,38,255);
    SDL_Rect hud{0,0,winW,26}; SDL_RenderFillRect(ren,&hud);
    for (int i = 0; i < b.lives(); ++i) { SDL_Rect r{8+i*14,7,10,12}; SDL_SetRenderDrawColor(ren,240,80,80,255); SDL_RenderFillRect(ren,&r); }
    int dp = (int)b.dp();
    for (int i = 0; i < dp && i < 40; ++i) { SDL_Rect r{ winW-8-(i+1)*6, 9, 4, 9 }; SDL_SetRenderDrawColor(ren,240,200,80,255); SDL_RenderFillRect(ren,&r); }
    if (b.outcome()!=BattleOutcome::Ongoing) {
        Col oc = b.outcome()==BattleOutcome::Victory? hexcol(0x5cd65c): hexcol(0xe05555);
        SDL_SetRenderDrawColor(ren, oc.r,oc.g,oc.b,255);
        SDL_Rect band{0, winH/2-4, winW, 8}; SDL_RenderFillRect(ren,&band);
    }
}

// Fill a good starting defence as DP allows (mirrors the demo).
static void autoDeploy(Battle& b) {
    struct P { const char* id; Hex at; };
    static const P plan[] = { {"guardian",Hex(5,5)}, {"ranger",Hex(6,4)}, {"ranger",Hex(6,6)}, {"flamecaster",Hex(7,5)} };
    for (auto& p : plan) if (b.canSummon(p.id, p.at)) { b.summon(p.id, p.at); break; }
}

int main(int argc, char** argv) {
    std::string dataDir = "data", shot; double shotSecs = 6.0;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--shot" && i+1 < argc) shot = argv[++i];
        else if (a == "--secs" && i+1 < argc) shotSecs = std::stod(argv[++i]);
        else if (a[0] != '-') dataDir = a;
    }
    try {
        Content content = loadContent(dataDir);
        auto templates  = loadUnits(dataDir);
        Mission mission; HexGrid grid = loadMapFile(dataDir + "/maps/verge_pass.json", mission);
        auto makeBattle = [&]{ Battle b(grid, mission, content, templates, 2026); b.setAutoSkills(true); return b; };
        Battle battle = makeBattle();

        SDL_SetMainReady();
        if (SDL_Init(SDL_INIT_VIDEO) != 0) { std::cerr << "SDL init: " << SDL_GetError() << "\n"; return 1; }
        const int W = 760, H = 680;
        Uint32 wflags = shot.empty() ? SDL_WINDOW_SHOWN : SDL_WINDOW_HIDDEN;
        SDL_Window* win = SDL_CreateWindow("Hex Tactics", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, wflags);
        SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
        if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        if (!ren) { std::cerr << "renderer: " << SDL_GetError() << "\n"; return 1; }
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

        // --- Screenshot mode: advance, render one frame, save PNG, exit -------
        if (!shot.empty()) {
            for (double t = 0; t < shotSecs; t += 1.0/30.0) { autoDeploy(battle); battle.update(1.0/30.0); }
            render(ren, battle, W, H);
            std::vector<unsigned char> px(W*H*4);
            SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ABGR8888, px.data(), W*4);
            stbi_write_png(shot.c_str(), W, H, 4, px.data(), W*4);
            std::cout << "wrote " << shot << " (t=" << shotSecs << "s, "
                      << (battle.outcome()==BattleOutcome::Victory?"victory":battle.outcome()==BattleOutcome::Defeat?"defeat":"ongoing")
                      << ", lives=" << battle.lives() << ")\n";
            SDL_Quit(); return 0;
        }

        // --- Interactive loop -------------------------------------------------
        bool running = true; double speed = 1.0; bool paused = false;
        Uint32 last = SDL_GetTicks();
        while (running) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) running = false;
                else if (e.type == SDL_KEYDOWN) {
                    auto k = e.key.keysym.sym;
                    if (k==SDLK_ESCAPE||k==SDLK_q) running=false;
                    else if (k==SDLK_SPACE) paused=!paused;
                    else if (k==SDLK_EQUALS||k==SDLK_PLUS||k==SDLK_KP_PLUS) speed=std::min(4.0,speed*2);
                    else if (k==SDLK_MINUS||k==SDLK_KP_MINUS) speed=std::max(0.25,speed/2);
                    else if (k==SDLK_r) { battle = makeBattle(); paused=false; }
                } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button==SDL_BUTTON_LEFT) {
                    Hex h = pixelToHex(e.button.x, e.button.y);
                    for (const char* id : {"flamecaster","ranger","guardian","pyromancer"})
                        if (battle.canSummon(id, h)) { battle.summon(id, h); break; }
                }
            }
            Uint32 now = SDL_GetTicks(); double dt = (now-last)/1000.0; last = now;
            if (!paused) { autoDeploy(battle); battle.update(dt*speed); }
            render(ren, battle, W, H);
            SDL_RenderPresent(ren);
            SDL_Delay(16);
        }
        SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); SDL_Quit();
        return 0;
    } catch (const std::exception& ex) { std::cerr << "error: " << ex.what() << "\n"; return 1; }
}
