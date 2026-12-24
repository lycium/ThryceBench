#pragma once
#include "vec.h"
#include <array>
#include <cstdint>
#include <cmath>

// Improved Perlin noise (3D) with seeded permutation, plus fBm / Musgrave ridged.
class Noise {
public:
    explicit Noise(uint32_t seed=1337){
        std::array<uint8_t,256> p{};
        for(int i=0;i<256;i++) p[i]=(uint8_t)i;
        uint32_t s = seed*2654435761u + 0x9e3779b9u;
        auto rnd=[&](){ s^=s<<13; s^=s>>17; s^=s<<5; return s; };
        for(int i=255;i>0;--i){ int j=(int)(rnd()%(uint32_t)(i+1)); std::swap(p[i],p[j]); }
        for(int i=0;i<512;i++) perm_[i]=p[i&255];
    }
    static float fade(float t){ return t*t*t*(t*(t*6.0f-15.0f)+10.0f); }
    static float grad(int h, float x, float y, float z){
        switch(h&15){
            case 0: return  x+y; case 1: return  x-y; case 2: return -x+y; case 3: return -x-y;
            case 4: return  x+z; case 5: return  x-z; case 6: return -x+z; case 7: return -x-z;
            case 8: return  y+z; case 9: return  y-z; case 10: return -y+z; case 11: return -y-z;
            case 12: return  x+y-z; default: return  x-y-z;
        }
    }
    float noise3(float x,float y,float z) const {
        int X=(int)std::floor(x)&255, Y=(int)std::floor(y)&255, Z=(int)std::floor(z)&255;
        x-=std::floor(x); y-=std::floor(y); z-=std::floor(z);
        float u=fade(x), v=fade(y), w=fade(z);
        int A=perm_[X]+Y, AA=perm_[A]+Z, AB=perm_[A+1]+Z;
        int B=perm_[X+1]+Y, BA=perm_[B]+Z, BB=perm_[B+1]+Z;
        return lerp(
            lerp(lerp(grad(perm_[AA],x,y,z),   grad(perm_[BA],x-1,y,z),u),
                 lerp(grad(perm_[AB],x,y-1,z), grad(perm_[BB],x-1,y-1,z),u), v),
            lerp(lerp(grad(perm_[AA+1],x,y,z-1),   grad(perm_[BA+1],x-1,y,z-1),u),
                 lerp(grad(perm_[AB+1],x,y-1,z-1), grad(perm_[BB+1],x-1,y-1,z-1),u), v), w)*0.70710678f;
    }
    float noise2(float x,float y) const { return noise3(x,y,0.0f); }
    float fbm(float x,float y,float z,int oct,float lac=2.0f,float gain=0.5f) const {
        float sum=0, amp=0.5f, f=1.0f, norm=0;
        for(int i=0;i<oct;i++){ sum+=amp*noise3(x*f,y*f,z*f); norm+=amp; amp*=gain; f*=lac; }
        return norm>0? sum/norm : 0.0f;
    }
    float fbm2(float x,float y,int oct,float lac=2.0f,float gain=0.5f) const { return fbm(x,y,0.0f,oct,lac,gain); }
    // Musgrave ridged: sharp crests, classic Bryce terrain look.
    float ridged(float x,float y,float z,int oct,float lac=2.0f,float gain=0.5f) const {
        float sum=0, amp=0.5f, f=1.0f, norm=0;
        for(int i=0;i<oct;i++){ float n=1.0f-std::fabs(noise3(x*f,y*f,z*f)); sum+=amp*n*n; norm+=amp; amp*=gain; f*=lac; }
        return norm>0? sum/norm : 0.0f;
    }
    // Domain-warped Musgrave mix used for terrain height.
    float musgrave(float x,float y,int oct,float lac,float gain,float ridgeMix) const {
        float wx = noise2(x*0.35f, y*0.35f)*0.6f;
        float wy = noise2(x*0.35f+31.7f, y*0.35f+17.3f)*0.6f; // single-octave warp (fast path)
        float base = fbm2(x+wx, y+wy, oct, lac, gain);
        float ridge = ridged(x+wx*1.3f, y+wy*1.3f, 0.0f, oct, lac, gain);
        return lerp(base, ridge, clampf(ridgeMix,0.0f,1.0f));
    }
private:
    std::array<uint8_t,512> perm_{};
};
