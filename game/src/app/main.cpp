// Playable combat prototype (raylib front-end over the sim core), v0.2.
//
// Turn-based with action timelines:
//   PLANNING (world frozen): aim, orient, choose weapons, then end the turn.
//   RESOLVING: the fixed-step engine plays the turn out; every gun fires on its
//   own heat/cooldown timeline; damage zones and shields resolve.
//
// PLANNING controls:
//   Mouse + hold LMB   swing the aim point ("point of view") toward the cursor
//                      (a small swing is free; more costs Action Points)
//   A / D              rotate the ship's planned heading (turn a broadside to bear)
//   W / S / X          planned throttle: forward / reverse / stop
//   1..6               toggle each weapon on/off (weapon tab); shows its zone
//   RMB                select target        Tab  cycle target
//   Enter / Space      END TURN -> resolve
// Anytime:  R restart   Esc quit   (hold F during resolve to fast-forward)
#include "raylib.h"
#include <cmath>
#include <string>
#include "../sim/world.hpp"
#include "../sim/loadouts.hpp"

using namespace sim;

static Color factionColor(Faction f) {
    switch (f) { case Faction::Player: return {80,230,120,255}; case Faction::Ally: return {90,160,255,255};
                 case Faction::Enemy: return {240,90,90,255}; } return WHITE;
}
static Color dmgColor(DamageType d) {
    switch (d) { case DamageType::Kinetic: return {245,205,80,255}; case DamageType::Energy: return {120,230,255,255};
                 case DamageType::Explosive: return {255,140,60,255}; case DamageType::EM: return {200,120,255,255};
                 default: return WHITE; }
}
static Color shieldColor(ShieldType s) {
    switch (s) { case ShieldType::KineticDeflector: return {245,205,80,255}; case ShieldType::EnergyBarrier: return {120,230,255,255};
                 case ShieldType::ForceField: return {160,255,200,255}; default: return GRAY; }
}

static Vector2 v2(Vec2 p) { return {p.x, p.y}; }

// Draw a weapon's damage zone: a cone (apex at the ship, widening outward) or a
// full circle for radial weapons. Beam = narrow/long, kinetic = wide/short.
static void drawZone(const Ship& s, const WeaponInstance& w, float alpha, bool bright) {
    Vec2 muzzle = s.pos + fromAngle(s.heading) * s.hull.radius;
    Color c = dmgColor(w.def.dmgType);
    float a = alpha * (bright ? 1.6f : 1.0f);
    if (w.def.mode == FireMode::Radial) {
        DrawCircleLines((int)muzzle.x, (int)muzzle.y, w.def.range, Fade(c, clampf(a,0,1)));
        DrawCircleSector(v2(muzzle), w.def.range, 0, 360, 32, Fade(c, clampf(a*0.15f,0,1)));
        return;
    }
    float dir = weaponFireDir(s, w);
    float half = degToRad(w.def.coneHalfDeg);
    const int SEG = 14;
    Vector2 fan[SEG + 2];
    fan[0] = v2(muzzle);
    for (int i = 0; i <= SEG; ++i) {
        float t = dir - half + (2 * half) * (i / (float)SEG);
        fan[i + 1] = { muzzle.x + std::cos(t) * w.def.range, muzzle.y + std::sin(t) * w.def.range };
    }
    DrawTriangleFan(fan, SEG + 2, Fade(c, clampf(a * 0.18f, 0, 1)));
    // edges + centreline
    Vec2 le = muzzle + fromAngle(dir - half) * w.def.range;
    Vec2 re = muzzle + fromAngle(dir + half) * w.def.range;
    DrawLineEx(v2(muzzle), v2(le), 1.0f, Fade(c, clampf(a,0,1)));
    DrawLineEx(v2(muzzle), v2(re), 1.0f, Fade(c, clampf(a,0,1)));
    if (bright) DrawLineEx(v2(muzzle), v2(muzzle + fromAngle(dir) * w.def.range), 1.5f, Fade(c, clampf(a,0,1)));
}

static void drawShip(const Ship& s, bool isTarget) {
    Color c = factionColor(s.faction);
    Vec2 fwd = fromAngle(s.heading), side = perp(fwd);
    float r = s.hull.radius;
    DrawTriangle(v2(s.pos + fwd * (r*1.4f)),
                 v2(s.pos - fwd * r + side * (r*0.8f)),
                 v2(s.pos - fwd * r - side * (r*0.8f)), c);
    if (s.shield.value > 0.5f)
        DrawCircleLines((int)s.pos.x, (int)s.pos.y, r*1.7f,
                        Fade(shieldColor(s.shield.type), 0.25f + 0.4f*(s.shield.value/s.shield.max)));
    float w = r*2.4f, hpF = s.hp/s.hull.maxHp;
    DrawRectangle((int)(s.pos.x-w/2),(int)(s.pos.y-r*2.2f),(int)w,3, Fade(BLACK,0.6f));
    DrawRectangle((int)(s.pos.x-w/2),(int)(s.pos.y-r*2.2f),(int)(w*hpF),3, hpF>0.5f?GREEN:(hpF>0.25f?YELLOW:RED));
    if (isTarget) DrawCircleLines((int)s.pos.x,(int)s.pos.y, r*2.2f, YELLOW);
    if (s.faction == Faction::Enemy) DrawText(s.race.c_str(), (int)(s.pos.x-r), (int)(s.pos.y+r*1.6f), 10, Fade(WHITE,0.5f));
}

static void bar(int x,int y,int w,int h,float f,Color col,const char* label) {
    DrawRectangle(x,y,w,h,Fade(BLACK,0.6f));
    DrawRectangle(x,y,(int)(w*clampf(f,0,1)),h,col);
    DrawRectangleLines(x,y,w,h,Fade(WHITE,0.35f));
    if (label) DrawText(label,x+4,y+h/2-6,12,WHITE);
}

int main() {
    const int SW = 1360, SH = 820;
    InitWindow(SW, SH, "DFlike — Combat Prototype v0.2");
    SetTargetFPS(60);

    World world;
    world.turnDuration = 3.0f;
    buildMixedWave(world);

    Camera2D cam{}; cam.zoom = 0.85f; cam.offset = { SW/2.0f, SH/2.0f };
    int selWeapon = 0;
    const float DT = 1.0f/60.0f;

    while (!WindowShouldClose()) {
        if (IsKeyPressed(KEY_R)) { buildMixedWave(world); }
        Ship* player = world.find(1);

        if (player && player->alive) {
            cam.target = v2(player->pos);
            Vector2 mw = GetScreenToWorld2D(GetMousePosition(), cam);
            float mouseDir = std::atan2(mw.y - player->pos.y, mw.x - player->pos.x);

            if (world.phase == Phase::Planning) {
                // aim swing (costs AP past the free budget)
                if (IsMouseButtonDown(MOUSE_LEFT_BUTTON)) adjustAim(*player, mouseDir);
                // planned heading / throttle
                if (IsKeyDown(KEY_A)) player->desiredHeading = wrapPi(player->desiredHeading - 2.2f*DT);
                if (IsKeyDown(KEY_D)) player->desiredHeading = wrapPi(player->desiredHeading + 2.2f*DT);
                if (IsKeyPressed(KEY_W)) player->throttle = 1.0f;
                if (IsKeyPressed(KEY_S)) player->throttle = -1.0f;
                if (IsKeyPressed(KEY_X)) player->throttle = 0.0f;
                // weapon tab toggles
                int keys[6] = {KEY_ONE,KEY_TWO,KEY_THREE,KEY_FOUR,KEY_FIVE,KEY_SIX};
                for (int i = 0; i < 6 && i < (int)player->weapons.size(); ++i)
                    if (IsKeyPressed(keys[i])) { player->weapons[i].active = !player->weapons[i].active; selWeapon = i; }
                // target
                if (IsMouseButtonPressed(MOUSE_RIGHT_BUTTON)) {
                    int best=-1; float bd=1e18f;
                    for (auto& s: world.ships) if (s.alive && hostile(player->faction,s.faction)) {
                        float d=(s.pos.x-mw.x)*(s.pos.x-mw.x)+(s.pos.y-mw.y)*(s.pos.y-mw.y); if(d<bd){bd=d;best=s.id;}
                    }
                    if (best>=0) player->targetId=best;
                }
                if (IsKeyPressed(KEY_TAB)) {
                    std::vector<int> foes; for (auto& s: world.ships) if (s.alive&&hostile(player->faction,s.faction)) foes.push_back(s.id);
                    if (!foes.empty()) { int idx=0; for (size_t i=0;i<foes.size();++i) if(foes[i]==player->targetId) idx=(int)i;
                        player->targetId=foes[(idx+1)%foes.size()]; }
                }
                if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) beginResolve(world);
            }
        }

        if (world.phase == Phase::Resolving) {
            int steps = IsKeyDown(KEY_F) ? 3 : 1;
            for (int i=0;i<steps;++i) advance(world, DT);
        }

        // ---------- render ----------
        BeginDrawing();
        ClearBackground({8,10,18,255});
        BeginMode2D(cam);
        for (int i=0;i<220;++i){ float sx=std::fmod(i*137.0f,4200.0f)-2100.0f, sy=std::fmod(i*311.0f,4200.0f)-2100.0f;
            DrawPixel((int)(cam.target.x+sx),(int)(cam.target.y+sy),Fade(WHITE,0.22f)); }

        // planning: show damage zones of active weapons
        if (world.phase == Phase::Planning && player && player->alive) {
            for (size_t i=0;i<player->weapons.size();++i)
                if (player->weapons[i].active) drawZone(*player, player->weapons[i], 0.5f, (int)i==selWeapon);
            // aim + heading indicators
            DrawLineEx(v2(player->pos), v2(player->pos+fromAngle(player->aimDir)*90.0f), 2, Fade(YELLOW,0.7f));
            DrawLineEx(v2(player->pos), v2(player->pos+fromAngle(player->desiredHeading)*60.0f), 3, Fade(GREEN,0.5f));
        }
        // fire effects during resolve
        for (auto& f : world.fx) {
            Color c = dmgColor((DamageType)(f.family==WeaponFamily::Kinetic?0:f.family==WeaponFamily::Beam?1:f.family==WeaponFamily::Missile?2:3));
            if (f.mode==FireMode::Cone || f.mode==FireMode::Radial) {
                WeaponInstance tmp; tmp.def.range=f.range; tmp.def.coneHalfDeg=f.halfAngleDeg; tmp.def.mode=f.mode; tmp.def.dmgType=(DamageType)(f.family==WeaponFamily::Kinetic?0:f.family==WeaponFamily::Beam?1:f.family==WeaponFamily::Missile?2:3);
                float half=degToRad(f.halfAngleDeg);
                if (f.mode==FireMode::Radial) DrawCircleLines((int)f.origin.x,(int)f.origin.y,f.range,Fade(c,0.8f));
                else { Vec2 l=f.origin+fromAngle(f.dir-half)*f.range, r=f.origin+fromAngle(f.dir+half)*f.range, m=f.origin+fromAngle(f.dir)*f.range;
                    DrawLineEx(v2(f.origin),v2(m),2.0f,Fade(c,0.9f)); DrawLineEx(v2(f.origin),v2(l),1.0f,Fade(c,0.5f)); DrawLineEx(v2(f.origin),v2(r),1.0f,Fade(c,0.5f)); }
            }
        }
        for (auto& p : world.projectiles) { Vec2 d=normalized(p.vel); DrawLineEx(v2(p.pos),v2(p.pos-d*8.0f),2.0f,dmgColor(p.dmgType)); }
        for (auto& s : world.ships) if (s.alive) drawShip(s, player && s.id==player->targetId);
        EndMode2D();

        // ---------- HUD ----------
        int enemies=0,allies=0; for (auto& s:world.ships) if (s.alive){ if(s.faction==Faction::Enemy)++enemies; else ++allies; }
        const char* phase = world.phase==Phase::Planning?"PLANNING — set aim/heading/weapons, ENTER to resolve":"RESOLVING… (hold F to speed up)";
        DrawText(TextFormat("TURN %d   %s", world.turn, phase), 12, 10, 18, world.phase==Phase::Planning?SKYBLUE:ORANGE);
        DrawText(TextFormat("Enemies %d   Allies %d", enemies, allies), 12, 32, 16, Fade(WHITE,0.8f));
        DrawText("Mouse+LMB aim | A/D turn | W/S/X thrust | 1-6 weapons | RMB target | Tab cycle | ENTER end turn | R restart",
                 12, SH-24, 14, Fade(WHITE,0.6f));

        if (player && player->alive) {
            int y=SH-190;
            bar(12,y,240,16, player->hp/player->hull.maxHp, GREEN, "HULL"); y+=20;
            bar(12,y,240,16, player->shield.value/player->shield.max, shieldColor(player->shield.type),
                TextFormat("SHIELD (%s)", shieldName(player->shield.type))); y+=20;
            bar(12,y,240,16, player->energy/player->reactor.capacity, GOLD, "ENERGY"); y+=20;
            bar(12,y,240,16, player->powerFactor, ORANGE, "POWER"); y+=20;
            bar(12,y,240,16, player->ap/(player->apMax+2.0f), VIOLET, TextFormat("AP %.1f", player->ap)); y+=24;

            int gx=270, gy=SH-190;
            DrawText("WEAPONS (1-6 toggle)", gx, gy-18, 14, Fade(WHITE,0.7f));
            for (size_t i=0;i<player->weapons.size();++i) {
                const auto& gw = player->weapons[i];
                float ht = gw.overheated?1.0f:gw.heat/gw.def.heatCapacity;
                Color nameCol = gw.active ? dmgColor(gw.def.dmgType) : Fade(GRAY,0.7f);
                const char* ammo = gw.def.ammo>=0 ? TextFormat(" x%d", gw.ammoLeft) : "";
                DrawText(TextFormat("%zu[%s] %s%s", i+1, mountShort(gw.mount), gw.def.name.c_str(), ammo), gx, gy, 12, nameCol);
                bar(gx+210, gy, 90, 12, ht, gw.overheated?RED:ORANGE, nullptr);
                if ((int)i==selWeapon) DrawText(">", gx-12, gy, 12, YELLOW);
                gy+=16;
            }
            Ship* tgt = player->targetId>=0?world.find(player->targetId):nullptr;
            if (tgt && tgt->alive)
                DrawText(TextFormat("TARGET: %s [%s]  HULL %.0f%%  SHIELD(%s) %.0f%%  %.0fm",
                         tgt->name.c_str(), tgt->race.c_str(), 100.0f*tgt->hp/tgt->hull.maxHp,
                         shieldName(tgt->shield.type), 100.0f*tgt->shield.value/tgt->shield.max,
                         length(tgt->pos-player->pos)), 12, SH-212, 14, YELLOW);
        } else {
            DrawText("SHIP DESTROYED — press R", SW/2-160, SH/2, 22, RED);
        }
        if (enemies==0) DrawText("WAVE CLEARED — press R", SW/2-140, SH/2-40, 22, GREEN);
        EndDrawing();
    }
    CloseWindow();
    return 0;
}
