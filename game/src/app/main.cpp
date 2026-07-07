// Playable combat prototype (raylib front-end over the engine-agnostic sim core).
//
// Controls:
//   Mouse            aim / turn the ship toward the cursor
//   W / S            forward / reverse thrust
//   Left click       select target (guns auto-fire when they bear on it)
//   Tab              cycle target
//   Space            hold heading (stop turning toward mouse)
//   P                pause      [ / ]  slow down / speed up      R  restart wave
//
// The rendering here is deliberately simple (vector shapes) — the point of this
// milestone is the combat *simulation*, not art.
#include "raylib.h"
#include <cmath>
#include <string>
#include <vector>
#include "../sim/world.hpp"
#include "../sim/loadouts.hpp"

using namespace sim;

static Color factionColor(Faction f) {
    switch (f) {
        case Faction::Player: return Color{80, 230, 120, 255};
        case Faction::Ally:   return Color{90, 160, 255, 255};
        case Faction::Enemy:  return Color{240, 90, 90, 255};
    }
    return WHITE;
}

static void buildWave(World& w) {
    w.ships.clear();
    w.projectiles.clear();
    w.time = 0;
    Ship p = makePlayerCorvette(1); p.pos = {0, 0};
    Ship a = makeAllyFrigate(2);    a.pos = {-90, 40};
    w.ships.push_back(p);
    w.ships.push_back(a);
    Ship e1 = makeEnemyBrawler(10);    e1.pos = {600, -200};
    Ship e2 = makeEnemyOrbiter(11);    e2.pos = {700, 150};
    Ship e3 = makeEnemySniper(12);     e3.pos = {900, 0};
    Ship e4 = makeEnemySkirmisher(13); e4.pos = {550, 300};
    Ship e5 = makeEnemyZealot(14);     e5.pos = {800, -300};
    w.ships.push_back(e1); w.ships.push_back(e2); w.ships.push_back(e3);
    w.ships.push_back(e4); w.ships.push_back(e5);
}

static void drawShip(const Ship& s, bool isTarget) {
    Color c = factionColor(s.faction);
    Vec2 fwd = fromAngle(s.heading);
    Vec2 side = perp(fwd);
    float r = s.hull.radius;
    Vector2 nose = { s.pos.x + fwd.x * r * 1.4f, s.pos.y + fwd.y * r * 1.4f };
    Vector2 bl = { s.pos.x - fwd.x * r + side.x * r * 0.8f, s.pos.y - fwd.y * r + side.y * r * 0.8f };
    Vector2 br = { s.pos.x - fwd.x * r - side.x * r * 0.8f, s.pos.y - fwd.y * r - side.y * r * 0.8f };
    DrawTriangle(nose, bl, br, c);

    // shield ring
    if (s.shield.value > 0.5f) {
        float a = 0.25f + 0.35f * (s.shield.value / s.shield.max);
        DrawCircleLines((int)s.pos.x, (int)s.pos.y, r * 1.7f, Fade(SKYBLUE, a));
    }
    // hp bar
    float w = r * 2.4f;
    float hpFrac = s.hp / s.hull.maxHp;
    DrawRectangle((int)(s.pos.x - w / 2), (int)(s.pos.y - r * 2.2f), (int)w, 3, Fade(BLACK, 0.6f));
    DrawRectangle((int)(s.pos.x - w / 2), (int)(s.pos.y - r * 2.2f), (int)(w * hpFrac), 3,
                  hpFrac > 0.5f ? GREEN : (hpFrac > 0.25f ? YELLOW : RED));

    if (isTarget) DrawCircleLines((int)s.pos.x, (int)s.pos.y, r * 2.2f, YELLOW);

    // gun mount markers (colored by heat)
    for (const auto& gw : s.weapons) {
        MountArc arc = arcFor(gw.mount);
        float ma = s.heading + degToRad(arc.centerDeg);
        Vec2 mp = { s.pos.x + std::cos(ma) * r, s.pos.y + std::sin(ma) * r };
        float ht = gw.overheated ? 1.0f : gw.heat / gw.def.heatCapacity;
        Color hc = gw.overheated ? RED : ColorFromHSV(200.0f * (1.0f - ht), 0.7f, 1.0f);
        DrawCircle((int)mp.x, (int)mp.y, 2.5f, hc);
    }
}

static void drawProjectile(const Projectile& p) {
    Color c = p.cls == WeaponClass::Kinetic ? YELLOW
            : p.cls == WeaponClass::Energy ? Color{120, 230, 255, 255}
            : Color{255, 160, 60, 255};
    Vec2 d = normalized(p.vel);
    DrawLineEx({p.pos.x, p.pos.y}, {p.pos.x - d.x * 8, p.pos.y - d.y * 8}, 2.0f, c);
}

static void bar(int x, int y, int w, int h, float frac, Color fill, const char* label) {
    DrawRectangle(x, y, w, h, Fade(BLACK, 0.6f));
    DrawRectangle(x, y, (int)(w * clampf(frac, 0, 1)), h, fill);
    DrawRectangleLines(x, y, w, h, Fade(WHITE, 0.4f));
    if (label) DrawText(label, x + 4, y + h / 2 - 6, 12, WHITE);
}

int main() {
    const int SW = 1280, SH = 800;
    InitWindow(SW, SH, "DFlike — Combat Prototype");
    SetTargetFPS(60);

    World world;
    buildWave(world);

    Camera2D cam{};
    cam.zoom = 0.9f;
    cam.offset = { SW / 2.0f, SH / 2.0f };

    bool paused = false;
    float timeScale = 1.0f;
    bool holdHeading = false;
    const float DT = 1.0f / 60.0f;

    while (!WindowShouldClose()) {
        // --- input ---
        if (IsKeyPressed(KEY_P)) paused = !paused;
        if (IsKeyPressed(KEY_R)) buildWave(world);
        if (IsKeyPressed(KEY_LEFT_BRACKET))  timeScale = clampf(timeScale * 0.5f, 0.125f, 4.0f);
        if (IsKeyPressed(KEY_RIGHT_BRACKET)) timeScale = clampf(timeScale * 2.0f, 0.125f, 4.0f);
        holdHeading = IsKeyDown(KEY_SPACE);

        Ship* player = world.find(1);
        if (player && player->alive) {
            cam.target = { player->pos.x, player->pos.y };
            Vector2 mw = GetScreenToWorld2D(GetMousePosition(), cam);
            if (!holdHeading)
                player->desiredHeading = std::atan2(mw.y - player->pos.y, mw.x - player->pos.x);
            player->throttle = IsKeyDown(KEY_W) ? 1.0f : (IsKeyDown(KEY_S) ? -1.0f : 0.0f);

            if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
                int best = -1; float bd = 1e18f;
                for (auto& s : world.ships) {
                    if (!s.alive || !hostile(player->faction, s.faction)) continue;
                    float d = (s.pos.x - mw.x) * (s.pos.x - mw.x) + (s.pos.y - mw.y) * (s.pos.y - mw.y);
                    if (d < bd) { bd = d; best = s.id; }
                }
                if (best >= 0) player->targetId = best;
            }
            if (IsKeyPressed(KEY_TAB)) {
                std::vector<int> foes;
                for (auto& s : world.ships) if (s.alive && hostile(player->faction, s.faction)) foes.push_back(s.id);
                if (!foes.empty()) {
                    int idx = 0;
                    for (size_t i = 0; i < foes.size(); ++i) if (foes[i] == player->targetId) idx = (int)i;
                    player->targetId = foes[(idx + 1) % foes.size()];
                }
            }
        }

        // --- simulate (fixed step, scaled) ---
        if (!paused) {
            int steps = (int)std::round(timeScale >= 1.0f ? timeScale : 1.0f);
            float dt = timeScale < 1.0f ? DT * timeScale : DT;
            for (int i = 0; i < steps; ++i) stepWorld(world, dt);
        }

        // --- render ---
        BeginDrawing();
        ClearBackground(Color{8, 10, 18, 255});
        BeginMode2D(cam);
        // parallax star dust
        for (int i = 0; i < 200; ++i) {
            float sx = std::fmod(i * 137.0f, 4000.0f) - 2000.0f;
            float sy = std::fmod(i * 311.0f, 4000.0f) - 2000.0f;
            DrawPixel((int)(cam.target.x + sx), (int)(cam.target.y + sy), Fade(WHITE, 0.25f));
        }
        for (const auto& p : world.projectiles) drawProjectile(p);
        for (const auto& s : world.ships)
            if (s.alive) drawShip(s, player && s.id == player->targetId);
        EndMode2D();

        // --- HUD ---
        int enemies = 0, allies = 0;
        for (auto& s : world.ships) if (s.alive) { if (s.faction == Faction::Enemy) ++enemies; else ++allies; }

        DrawText("Mouse aim | W/S thrust | LMB target | Tab cycle | Space hold | P pause | [ ] speed | R restart",
                 12, 10, 16, Fade(WHITE, 0.8f));
        DrawText(TextFormat("Enemies: %d   Allies: %d   x%.2f %s", enemies, allies, timeScale, paused ? "PAUSED" : ""),
                 12, 32, 16, Fade(WHITE, 0.8f));

        if (player && player->alive) {
            int y = SH - 150;
            bar(12, y, 240, 16, player->hp / player->hull.maxHp, GREEN, "HULL"); y += 20;
            bar(12, y, 240, 16, player->shield.value / player->shield.max, SKYBLUE, "SHIELD"); y += 20;
            bar(12, y, 240, 16, player->energy / player->reactor.capacity, GOLD, "ENERGY"); y += 20;
            bar(12, y, 240, 16, player->powerFactor, ORANGE, "POWER"); y += 24;

            int gx = 270, gy = SH - 150;
            DrawText("WEAPONS", gx, gy - 18, 14, Fade(WHITE, 0.7f));
            static const char* mn[] = {"F", "L", "R", "B", "T"};
            for (size_t i = 0; i < player->weapons.size(); ++i) {
                const auto& gw = player->weapons[i];
                float ht = gw.overheated ? 1.0f : gw.heat / gw.def.heatCapacity;
                DrawText(TextFormat("[%s] %s", mn[(int)gw.mount], gw.def.name.c_str()), gx, gy, 12, WHITE);
                bar(gx + 150, gy, 90, 12, ht, gw.overheated ? RED : ORANGE, nullptr);
                gy += 16;
            }

            Ship* tgt = player->targetId >= 0 ? world.find(player->targetId) : nullptr;
            if (tgt && tgt->alive) {
                float d = length(tgt->pos - player->pos);
                DrawText(TextFormat("TARGET: %s   HP %.0f%%   %.0fm", tgt->name.c_str(),
                                    100.0f * tgt->hp / tgt->hull.maxHp, d),
                         12, SH - 172, 14, YELLOW);
            }
        } else {
            DrawText("SHIP DESTROYED — press R to restart", SW / 2 - 180, SH / 2, 22, RED);
        }
        if (enemies == 0)
            DrawText("WAVE CLEARED — press R", SW / 2 - 130, SH / 2 - 40, 22, GREEN);

        EndDrawing();
    }

    CloseWindow();
    return 0;
}
