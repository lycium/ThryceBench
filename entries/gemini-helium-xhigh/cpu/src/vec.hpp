#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace thryce {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kInf = 1e30f;

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float s) : x(s), y(s), z(s) {}
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    constexpr Vec3 operator+(const Vec3& b) const { return {x + b.x, y + b.y, z + b.z}; }
    constexpr Vec3 operator-(const Vec3& b) const { return {x - b.x, y - b.y, z - b.z}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator*(const Vec3& b) const { return {x * b.x, y * b.y, z * b.z}; }
    constexpr Vec3 operator/(float s) const { float inv = 1.0f / s; return {x * inv, y * inv, z * inv}; }

    constexpr Vec3& operator+=(const Vec3& b) { x += b.x; y += b.y; z += b.z; return *this; }
    constexpr Vec3& operator-=(const Vec3& b) { x -= b.x; y -= b.y; z -= b.z; return *this; }
    constexpr Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    constexpr Vec3& operator*=(const Vec3& b) { x *= b.x; y *= b.y; z *= b.z; return *this; }

    float& operator[](int i) { return (&x)[i]; }
    float operator[](int i) const { return (&x)[i]; }
};

inline constexpr Vec3 operator*(float s, const Vec3& v) { return {s * v.x, s * v.y, s * v.z}; }
inline constexpr float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline constexpr Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline constexpr float lengthSq(const Vec3& v) { return dot(v, v); }
inline float length(const Vec3& v) { return std::sqrt(dot(v, v)); }
inline Vec3 normalize(const Vec3& v) {
    float l2 = dot(v, v);
    if (l2 > 1e-20f) return v * (1.0f / std::sqrt(l2));
    return {0.0f, 1.0f, 0.0f};
}
inline constexpr Vec3 lerp(const Vec3& a, const Vec3& b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}
inline constexpr float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline constexpr float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline constexpr float saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline constexpr Vec3 clamp01(const Vec3& v) { return {saturate(v.x), saturate(v.y), saturate(v.z)}; }
inline constexpr Vec3 minV(const Vec3& a, const Vec3& b) {
    return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z};
}
inline constexpr Vec3 maxV(const Vec3& a, const Vec3& b) {
    return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z};
}
inline constexpr float smoothstep(float e0, float e1, float x) {
    float inv = 1.0f / ((e1 - e0) > 1e-8f || (e1 - e0) < -1e-8f ? (e1 - e0) : 1e-8f);
    float t = saturate((x - e0) * inv);
    return t * t * (3.0f - 2.0f * t);
}
inline constexpr Vec3 reflect(const Vec3& d, const Vec3& n) { return d - 2.0f * dot(d, n) * n; }

inline bool refractRay(const Vec3& dir, const Vec3& n, float eta, Vec3& out) {
    float cosi = -dot(n, dir);
    float k = 1.0f - eta * eta * (1.0f - cosi * cosi);
    if (k < 0.0f) return false;
    out = eta * dir + (eta * cosi - std::sqrt(k)) * n;
    return true;
}

struct Ray {
    Vec3 o;
    Vec3 d;
};

struct Mat3 {
    // Row-major 3x3
    float m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

    static Mat3 fromEulerDeg(const Vec3& deg) {
        float rx = deg.x * kDegToRad;
        float ry = deg.y * kDegToRad;
        float rz = deg.z * kDegToRad;
        float cx = std::cos(rx), sx = std::sin(rx);
        float cy = std::cos(ry), sy = std::sin(ry);
        float cz = std::cos(rz), sz = std::sin(rz);
        // R = Ry * Rx * Rz
        Mat3 r;
        r.m[0][0] = cy * cz + sy * sx * sz;
        r.m[0][1] = -cy * sz + sy * sx * cz;
        r.m[0][2] = sy * cx;
        r.m[1][0] = cx * sz;
        r.m[1][1] = cx * cz;
        r.m[1][2] = -sx;
        r.m[2][0] = -sy * cz + cy * sx * sz;
        r.m[2][1] = sy * sz + cy * sx * cz;
        r.m[2][2] = cy * cx;
        return r;
    }

    Vec3 mul(const Vec3& v) const {
        return {
            m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z,
            m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
            m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z,
        };
    }

    Vec3 mulT(const Vec3& v) const {
        return {
            m[0][0] * v.x + m[1][0] * v.y + m[2][0] * v.z,
            m[0][1] * v.x + m[1][1] * v.y + m[2][1] * v.z,
            m[0][2] * v.x + m[1][2] * v.y + m[2][2] * v.z,
        };
    }
};

struct AABB {
    Vec3 lo{kInf};
    Vec3 hi{-kInf};

    void expand(const Vec3& p) {
        lo = minV(lo, p);
        hi = maxV(hi, p);
    }

    void expand(const AABB& b) {
        lo = minV(lo, b.lo);
        hi = maxV(hi, b.hi);
    }

    bool valid() const { return lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z; }

    bool intersect(const Vec3& o, const Vec3& invD, float tMax, float& outT0, float& outT1) const {
        float tx0 = (lo.x - o.x) * invD.x;
        float tx1 = (hi.x - o.x) * invD.x;
        if (tx0 > tx1) std::swap(tx0, tx1);

        float ty0 = (lo.y - o.y) * invD.y;
        float ty1 = (hi.y - o.y) * invD.y;
        if (ty0 > ty1) std::swap(ty0, ty1);

        float t0 = tx0 > ty0 ? tx0 : ty0;
        float t1 = tx1 < ty1 ? tx1 : ty1;

        float tz0 = (lo.z - o.z) * invD.z;
        float tz1 = (hi.z - o.z) * invD.z;
        if (tz0 > tz1) std::swap(tz0, tz1);

        t0 = t0 > tz0 ? t0 : tz0;
        t1 = t1 < tz1 ? t1 : tz1;

        if (t1 < 0.0f || t0 > t1 || t0 > tMax) return false;
        outT0 = t0;
        outT1 = t1;
        return true;
    }
};

inline Vec3 safeInvDir(const Vec3& d) {
    auto inv = [](float c) -> float {
        if (std::fabs(c) < 1e-12f) return (c >= 0.0f) ? 1e12f : -1e12f;
        return 1.0f / c;
    };
    return {inv(d.x), inv(d.y), inv(d.z)};
}

struct Xform {
    Vec3 pos{0, 0, 0};
    Vec3 rotDeg{0, 0, 0};
    Vec3 scale{1, 1, 1};

    // Cached world/local transform matrices
    Mat3 rot{};
    Vec3 invScale{1, 1, 1};

    void update() {
        rot = Mat3::fromEulerDeg(rotDeg);
        invScale = {
            1.0f / (std::fabs(scale.x) > 1e-4f ? scale.x : 1e-4f),
            1.0f / (std::fabs(scale.y) > 1e-4f ? scale.y : 1e-4f),
            1.0f / (std::fabs(scale.z) > 1e-4f ? scale.z : 1e-4f),
        };
    }

    Vec3 toWorldPoint(const Vec3& p) const {
        Vec3 sp = p * scale;
        return rot.mul(sp) + pos;
    }

    Vec3 toLocalPoint(const Vec3& p) const {
        Vec3 q = rot.mulT(p - pos);
        return q * invScale;
    }

    Vec3 toLocalDir(const Vec3& d) const {
        Vec3 q = rot.mulT(d);
        return q * invScale;
    }

    Vec3 toWorldNormal(const Vec3& nLocal) const {
        Vec3 sn = nLocal * invScale;
        return normalize(rot.mul(sn));
    }

    AABB transformBox(const Vec3& localMin, const Vec3& localMax) const {
        AABB b;
        for (int i = 0; i < 8; ++i) {
            Vec3 c{
                (i & 1) ? localMax.x : localMin.x,
                (i & 2) ? localMax.y : localMin.y,
                (i & 4) ? localMax.z : localMin.z,
            };
            b.expand(toWorldPoint(c));
        }
        return b;
    }
};

// Fast deterministic integer hash for starfields, dithering, and procedural textures
inline uint32_t hashU32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline float hashFloat(uint32_t x) {
    return static_cast<float>(hashU32(x) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

inline float luminance(const Vec3& c) {
    return 0.299f * c.x + 0.587f * c.y + 0.114f * c.z;
}

// Fast exp2-based pow/exp helpers stay super clean with -ffast-math
inline float fastExp(float x) {
    return std::exp(clampf(x, -40.0f, 40.0f));
}

} // namespace thryce
