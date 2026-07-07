// Engine-agnostic 2D math for the combat simulation core.
// No external dependencies — must compile in the headless test build.
#pragma once
#include <cmath>

// raylib (the front-end) defines PI as a macro; drop it so our constexpr wins in
// translation units that include both. The sim core never needs raylib's macro.
#ifdef PI
#undef PI
#endif

namespace sim {

constexpr float PI = 3.14159265358979323846f;
constexpr float TAU = 2.0f * PI;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    Vec2() = default;
    Vec2(float x_, float y_) : x(x_), y(y_) {}

    Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
    Vec2 operator/(float s) const { return {x / s, y / s}; }
    Vec2& operator+=(Vec2 o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(Vec2 o) { x -= o.x; y -= o.y; return *this; }
    Vec2& operator*=(float s) { x *= s; y *= s; return *this; }
};

inline float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline float lengthSq(Vec2 a) { return a.x * a.x + a.y * a.y; }
inline float length(Vec2 a) { return std::sqrt(lengthSq(a)); }

inline Vec2 normalized(Vec2 a) {
    float l = length(a);
    return l > 1e-6f ? Vec2{a.x / l, a.y / l} : Vec2{0, 0};
}

// Unit vector pointing along `heading` radians (0 = +X, CCW positive).
inline Vec2 fromAngle(float heading) { return {std::cos(heading), std::sin(heading)}; }

inline float angleOf(Vec2 a) { return std::atan2(a.y, a.x); }

// Rotate 90 degrees counter-clockwise.
inline Vec2 perp(Vec2 a) { return {-a.y, a.x}; }

// Wrap an angle into (-PI, PI].
inline float wrapPi(float a) {
    while (a > PI) a -= TAU;
    while (a <= -PI) a += TAU;
    return a;
}

// Shortest signed angular delta to rotate `from` toward `to`.
inline float angleDelta(float from, float to) { return wrapPi(to - from); }

inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float degToRad(float d) { return d * (PI / 180.0f); }
inline float radToDeg(float r) { return r * (180.0f / PI); }

} // namespace sim
