#pragma once
#include <cmath>
#include <algorithm>

struct Vec2 {
    float x=0, y=0;
    Vec2()=default; Vec2(float x_,float y_):x(x_),y(y_){}
    Vec2 operator+(Vec2 o) const { return {x+o.x, y+o.y}; }
    Vec2 operator-(Vec2 o) const { return {x-o.x, y-o.y}; }
    Vec2 operator*(float s) const { return {x*s, y*s}; }
    Vec2 operator/(float s) const { return {x/s, y/s}; }
    Vec2& operator+=(Vec2 o){ x+=o.x; y+=o.y; return *this; }
    Vec2& operator-=(Vec2 o){ x-=o.x; y-=o.y; return *this; }
};

struct Vec3 {
    float x=0, y=0, z=0;
    Vec3()=default; Vec3(float x_,float y_,float z_):x(x_),y(y_),z(z_){}
    Vec3 operator+(Vec3 o) const { return {x+o.x, y+o.y, z+o.z}; }
    Vec3 operator-(Vec3 o) const { return {x-o.x, y-o.y, z-o.z}; }
    Vec3 operator-() const { return {-x,-y,-z}; }
    Vec3 operator*(float s) const { return {x*s, y*s, z*s}; }
    Vec3 operator/(float s) const { return {x/s, y/s, z/s}; }
    Vec3 operator*(Vec3 o) const { return {x*o.x, y*o.y, z*o.z}; }
    Vec3& operator+=(Vec3 o){ x+=o.x; y+=o.y; z+=o.z; return *this; }
    Vec3& operator-=(Vec3 o){ x-=o.x; y-=o.y; z-=o.z; return *this; }
    Vec3& operator*=(float s){ x*=s; y*=s; z*=s; return *this; }
    Vec3& operator/=(float s){ x/=s; y/=s; z/=s; return *this; }
    float operator[](int i) const { return i==0?x:(i==1?y:z); }
    float& operator[](int i) { return i==0?x:(i==1?y:z); }
};

inline Vec3 operator*(float s, Vec3 v){ return v*s; }
inline float dot(Vec3 a, Vec3 b){ return a.x*b.x+a.y*b.y+a.z*b.z; }
inline Vec3 cross(Vec3 a, Vec3 b){ return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
inline float length(Vec3 v){ return std::sqrt(dot(v,v)); }
inline float length2(Vec3 v){ return dot(v,v); }
inline Vec3 normalize(Vec3 v){ float l=length(v); return l>1e-12f? v/l : Vec3{0,1,0}; }
inline Vec3 reflect(Vec3 d, Vec3 n){ return d - n*(2.0f*dot(d,n)); }
inline bool refract(Vec3 d, Vec3 n, float eta, Vec3& out){
    float cosI = std::min(1.0f, -dot(d,n));
    Vec3 rPerp = (d + n*cosI) * eta;
    float rPar2 = 1.0f - dot(rPerp,rPerp);
    if (rPar2 < 0.0f) return false;
    out = rPerp - n*std::sqrt(rPar2);
    return true;
}
inline float clampf(float v,float lo,float hi){ return v<lo?lo:(v>hi?hi:v); }
inline float lerp(float a,float b,float t){ return a+(b-a)*t; }
inline Vec3 lerp(Vec3 a, Vec3 b, float t){ return a+(b-a)*t; }
inline float smoothstep(float a,float b,float x){ float t=clampf((x-a)/(b-a),0.0f,1.0f); return t*t*(3.0f-2.0f*t); }
inline float fractf(float x){ return x-std::floor(x); }
