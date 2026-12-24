#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace thryce {

constexpr float PI = 3.14159265358979323846f;
constexpr float EPSILON = 1.0e-4f;

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float xValue, float yValue, float zValue) : x(xValue), y(yValue), z(zValue) {}

    Vec3& operator+=(const Vec3& other) {
        x += other.x;
        y += other.y;
        z += other.z;
        return *this;
    }
    Vec3& operator-=(const Vec3& other) {
        x -= other.x;
        y -= other.y;
        z -= other.z;
        return *this;
    }
    Vec3& operator*=(float value) {
        x *= value;
        y *= value;
        z *= value;
        return *this;
    }
    Vec3& operator/=(float value) {
        const float inverse = 1.0f / value;
        x *= inverse;
        y *= inverse;
        z *= inverse;
        return *this;
    }
};

constexpr Vec3 operator+(Vec3 a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
constexpr Vec3 operator-(Vec3 a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
constexpr Vec3 operator-(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
constexpr Vec3 operator*(Vec3 a, float value) { return {a.x * value, a.y * value, a.z * value}; }
constexpr Vec3 operator*(float value, Vec3 a) { return a * value; }
constexpr Vec3 operator*(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
constexpr Vec3 operator/(Vec3 a, float value) { return a * (1.0f / value); }
constexpr bool operator==(const Vec3& a, const Vec3& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float lengthSquared(const Vec3& value) { return dot(value, value); }
inline float length(const Vec3& value) { return std::sqrt(lengthSquared(value)); }
inline Vec3 normalize(const Vec3& value) {
    const float len = length(value);
    return len > 1.0e-20f ? value / len : Vec3{0.0f, 1.0f, 0.0f};
}
inline Vec3 mix(const Vec3& a, const Vec3& b, float amount) { return a + (b - a) * amount; }
inline float clamp01(float value) { return std::clamp(value, 0.0f, 1.0f); }
inline Vec3 clamp01(const Vec3& value) {
    return {clamp01(value.x), clamp01(value.y), clamp01(value.z)};
}
inline Vec3 saturate(const Vec3& value) { return clamp01(value); }
inline float smoothstep(float edge0, float edge1, float value) {
    const float t = clamp01((value - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}
inline float fract(float value) { return value - std::floor(value); }

struct Ray {
    Vec3 origin;
    Vec3 direction;
};

struct Camera {
    Vec3 target{0.0f, 1.0f, 0.0f};
    float yaw = -1.35f;
    float pitch = 0.28f;
    float distance = 13.0f;
    float fov = 55.0f * PI / 180.0f;
    float moveSpeed = 5.0f;

    Vec3 position() const {
        const float cp = std::cos(pitch);
        return target + Vec3{std::cos(yaw) * cp, std::sin(pitch), std::sin(yaw) * cp} * distance;
    }

    Ray ray(float ndcX, float ndcY, float aspect) const {
        const Vec3 eye = position();
        const Vec3 forward = normalize(target - eye);
        const Vec3 right = normalize(cross(forward, Vec3{0.0f, 1.0f, 0.0f}));
        const Vec3 up = normalize(cross(right, forward));
        const float tangent = std::tan(fov * 0.5f);
        const Vec3 direction = normalize(forward + right * (ndcX * tangent * aspect) + up * (ndcY * tangent));
        return {eye, direction};
    }
};

inline Vec3 rotateX(const Vec3& value, float angle) {
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return {value.x, value.y * c - value.z * s, value.y * s + value.z * c};
}
inline Vec3 rotateY(const Vec3& value, float angle) {
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return {value.x * c + value.z * s, value.y, -value.x * s + value.z * c};
}
inline Vec3 rotateZ(const Vec3& value, float angle) {
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return {value.x * c - value.y * s, value.x * s + value.y * c, value.z};
}
inline Vec3 rotateEuler(const Vec3& value, const Vec3& angles) {
    return rotateZ(rotateY(rotateX(value, angles.x), angles.y), angles.z);
}
inline Vec3 inverseRotateEuler(const Vec3& value, const Vec3& angles) {
    return rotateX(rotateY(rotateZ(value, -angles.z), -angles.y), -angles.x);
}

} // namespace thryce
