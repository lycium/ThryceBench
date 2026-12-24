#include "renderer.h"
#include "noise.h"
#include <thread>
#include <algorithm>
#include <cmath>

namespace {
struct Ray { Vec3 o, d; };
struct Interval { float t0, t1; Vec3 n0, n1; int mat; };
struct Hit { float t=1e30f; Vec3 pos, normal; int mat=-1; bool water=false; bool valid=false; };

float terrainH(const Scene& s, float x, float z, const Noise& n){
    float v = n.musgrave(x*s.terrain.frequency, z*s.terrain.frequency,
                         s.terrain.octaves, s.terrain.lacunarity, s.terrain.gain, s.terrain.ridgeMix);
    return s.terrain.baseHeight + v * s.terrain.amplitude;
}
Vec3 terrainNormal(const Scene& s, float x, float z, const Noise& n){
    float e=0.35f;
    float h=terrainH(s,x,z,n);
    float hx=terrainH(s,x+e,z,n)-h, hz=terrainH(s,x,z+e,n)-h;
    return normalize(Vec3{-hx/e, 1.0f, -hz/e});
}

// Rotate ray into local frame (rotation about Y by -rotY around center)
void toLocal(const Prim& p, const Ray& r, Vec3& lo, Vec3& ld){
    float c=std::cos(-p.rotY), s=std::sin(-p.rotY);
    Vec3 o=r.o-p.center, d=r.d;
    lo={c*o.x+s*o.z, o.y, -s*o.x+c*o.z};
    ld={c*d.x+s*d.z, d.y, -s*d.x+c*d.z};
}
Vec3 toWorldNormal(const Prim& p, Vec3 ln){
    float c=std::cos(p.rotY), s=std::sin(p.rotY);
    return normalize(Vec3{c*ln.x+s*ln.z, ln.y, -s*ln.x+c*ln.z});
}

struct TerrainGrid {
    float lo=-40.0f, step=0.3125f; int n=256; // cells; points n+1
    std::vector<float> h;
    float sample(float x, float z) const {
        if(x<lo||x>lo+step*n||z<lo||z>lo+step*n) return 0.0f;
        float fx=(x-lo)/step, fz=(z-lo)/step;
        int ix=(int)fx, iz=(int)fz; if(ix>=n) ix=n-1; if(iz>=n) iz=n-1;
        float tx=fx-ix, tz=fz-iz;
        const float* row=&h[(size_t)iz*(n+1)];
        return lerp(lerp(row[ix],row[ix+1],tx), lerp(row[ix+n+1],row[ix+n+2],tx), tz);
    }
};
bool primIntervals(const Scene& s, const Prim& p, const Ray& r, std::vector<Interval>& out){
    if(p.isCSG) return false;
    switch(p.type){
    case PrimType::Sphere: {
        Vec3 oc=r.o-p.center; float b=dot(oc,r.d); float c=dot(oc,oc)-p.size.x*p.size.x;
        float disc=b*b-c; if(disc<0) return false; float sq=std::sqrt(disc);
        float t0=-b-sq, t1=-b+sq; if(t1<=0.001f) return false;
        if(t0<=0.001f) t0=0.001f;
        out.push_back({t0,t1, normalize(r.o+r.d*t0-p.center), normalize(r.o+r.d*t1-p.center), p.material});
        return true; }
    case PrimType::Box: {
        Vec3 lo,ld; toLocal(p,r,lo,ld);
        float tmin=0.001f, tmax=1e30f; Vec3 n0{0,0,0}, n1{0,0,0};
        for(int i=0;i<3;i++){
            float o=lo[i], d=ld[i], h=p.size[i];
            if(std::fabs(d)<1e-9f){ if(o<-h||o>h) return false; continue; }
            float inv=1.0f/d, tA=(-h-o)*inv, tB=(h-o)*inv; int axis=i;
            if(tA>tB){ std::swap(tA,tB); }
            if(tA>tmin){ tmin=tA; n0={0,0,0}; n0[axis]= d>0?-1.0f:1.0f; }
            if(tB<tmax){ tmax=tB; n1={0,0,0}; n1[axis]= d>0?1.0f:-1.0f; }
            if(tmin>tmax) return false;
        }
        if(tmax<=0.001f) return false;
        out.push_back({tmin,tmax, toWorldNormal(p,n0), toWorldNormal(p,n1), p.material});
        return true; }
    case PrimType::Cylinder: {
        Vec3 lo,ld; toLocal(p,r,lo,ld);
        float rad=p.size.x, half=p.size.y*0.5f;
        float a=ld.x*ld.x+ld.z*ld.z, b=2.0f*(lo.x*ld.x+lo.z*ld.z), c=lo.x*lo.x+lo.z*lo.z-rad*rad;
        float tmin=0.001f, tmax=1e30f; Vec3 n0{0,0,0}, n1{0,0,0};
        if(std::fabs(a)>1e-9f){
            float disc=b*b-4*a*c; if(disc>=0){
                float sq=std::sqrt(disc), tA=(-b-sq)/(2*a), tB=(-b+sq)/(2*a);
                if(tA>tmin){ tmin=tA; Vec3 q=lo+ld*tA; n0=normalize(Vec3{q.x,0,q.z}); }
                if(tB<tmax){ tmax=tB; Vec3 q=lo+ld*tB; n1=normalize(Vec3{q.x,0,q.z}); }
            }
        }
        // caps
        if(std::fabs(ld.y)>1e-9f){
            float tTop=(-half-lo.y)/ld.y, tBot=(half-lo.y)/ld.y;
            if(tTop>tmin && tTop<tmax){ /* inside side range, cap may be entry */ }
            // entry cap if ray enters through cap before side
            if(tTop>tmin && tTop<tmax && (tTop < tmin || true)){
                // only accept cap as entry if point within radius
                Vec3 q=lo+ld*tTop; if(q.x*q.x+q.z*q.z<=rad*rad && tTop>tmin){ /* keep side entry if earlier */ }
            }
            (void)tBot;
        }
        // Simpler robust approach: sample caps as separate intervals when they are the first hit
        // Recompute: check cap hits
        std::vector<Interval> caps;
        if(std::fabs(ld.y)>1e-9f){
            for(int sgn=-1; sgn<=1; sgn+=2){
                float t=(sgn*half-lo.y)/ld.y; if(t<=0.001f) continue;
                Vec3 q=lo+ld*t; if(q.x*q.x+q.z*q.z>rad*rad) continue;
                caps.push_back({t, t+0.5f, Vec3{0,(float)sgn,0}, Vec3{0,(float)sgn,0}, p.material});
            }
        }
        if(tmax>0.001f && tmin<tmax){
            // If a cap is earlier than side entry, use cap interval
            bool capFirst=false; for(auto& cp: caps) if(cp.t0<tmin) capFirst=true;
            if(!capFirst) out.push_back({tmin,tmax, toWorldNormal(p,n0), toWorldNormal(p,n1), p.material});
        }
        for(auto& cp: caps){
            bool dup=false; for(auto& o: out) if(std::fabs(o.t0-cp.t0)<1e-6f) dup=true;
            if(!dup) out.push_back({cp.t0, cp.t1, toWorldNormal(p,cp.n0), toWorldNormal(p,cp.n1), p.material});
        }
        return !out.empty(); }
    case PrimType::Cone: {
        Vec3 lo,ld; toLocal(p,r,lo,ld);
        float rad=p.size.x, half=p.size.y*0.5f; // apex at +half, base at -half
        float k=rad/half; // slope
        float a=ld.x*ld.x+ld.z*ld.z - k*k*ld.y*ld.y;
        float b=2.0f*(lo.x*ld.x+lo.z*ld.z + k*k*half*ld.y);
        float c=lo.x*lo.x+lo.z*lo.z - k*k*half*half;
        float tmin=0.001f, tmax=1e30f; Vec3 n0{0,0,0}, n1{0,0,0};
        if(std::fabs(a)>1e-9f){
            float disc=b*b-4*a*c; if(disc>=0){
                float sq=std::sqrt(disc), tA=(-b-sq)/(2*a), tB=(-b+sq)/(2*a);
                if(tA>tB) std::swap(tA,tB);
                // validate y in [-half, half]
                auto valid=[&](float t){ float y=lo.y+ld.y*t; return y>=-half-1e-6f && y<=half+1e-6f; };
                if(valid(tA) && tA>tmin){ tmin=tA; Vec3 q=lo+ld*tA; n0=normalize(Vec3{q.x, -k*q.y, q.z}); }
                if(valid(tB) && tB<tmax){ tmax=tB; Vec3 q=lo+ld*tB; n1=normalize(Vec3{q.x, -k*q.y, q.z}); }
            }
        }
        if(tmin<tmax && tmax>0.001f) out.push_back({tmin,tmax, toWorldNormal(p,n0), toWorldNormal(p,n1), p.material});
        // base cap
        if(std::fabs(ld.y)>1e-9f){
            float t=(-half-lo.y)/ld.y; if(t>0.001f){
                Vec3 q=lo+ld*t; if(q.x*q.x+q.z*q.z<=rad*rad)
                    out.push_back({t, t+0.5f, Vec3{0,-1,0}, Vec3{0,-1,0}, p.material});
            }
        }
        return !out.empty(); }
    case PrimType::Plane: case PrimType::Terrain: return false; // surface only
    case PrimType::Torus: return false; // SDF surface only
    }
    return false;
}

std::vector<Interval> csgIntervals(const Scene& s, const Prim& p, const Ray& r, int depth){
    if(!p.isCSG || depth>8) return {};
    auto A = p.csgA>=0 ? (s.prims[p.csgA].isCSG ? csgIntervals(s,s.prims[p.csgA],r,depth+1)
                                                     : [&]{ std::vector<Interval> v; primIntervals(s,s.prims[p.csgA],r,v); return v; }())
                       : std::vector<Interval>{};
    auto B = p.csgB>=0 ? (s.prims[p.csgB].isCSG ? csgIntervals(s,s.prims[p.csgB],r,depth+1)
                                                     : [&]{ std::vector<Interval> v; primIntervals(s,s.prims[p.csgB],r,v); return v; }())
                       : std::vector<Interval>{};
    std::vector<Interval> res;
    if(p.csgOp==CSGOp::Union){
        std::vector<Interval> merged;
        std::vector<Interval> all=A; all.insert(all.end(), B.begin(), B.end());
        std::sort(all.begin(), all.end(), [](auto&a,auto&b){return a.t0<b.t0;});
        for(auto& iv: all){
            if(!merged.empty() && iv.t0 <= merged.back().t1){
                if(iv.t1>merged.back().t1){ merged.back().t1=iv.t1; merged.back().n1=iv.n1; }
            } else merged.push_back(iv);
        }
        return merged;
    }
    if(p.csgOp==CSGOp::Intersect){
        for(auto& a: A) for(auto& b: B){
            float t0=std::max(a.t0,b.t0), t1=std::min(a.t1,b.t1);
            if(t0<t1) res.push_back({t0,t1, a.t0>=b.t0?a.n0:b.n0, a.t1<=b.t1?a.n1:b.n1, a.mat});
        }
        return res;
    }
    // Subtract A - B
    for(auto& a: A){
        std::vector<Interval> segs{a};
        for(auto& b: B){
            std::vector<Interval> nxt;
            for(auto& sg: segs){
                if(b.t1<=sg.t0 || b.t0>=sg.t1){ nxt.push_back(sg); continue; }
                if(b.t0>sg.t0) nxt.push_back({sg.t0, b.t0, sg.n0, -b.n0, sg.mat});
                if(b.t1<sg.t1) nxt.push_back({b.t1, sg.t1, -b.n1, sg.n1, sg.mat});
            }
            segs=nxt;
        }
        for(auto& sg: segs) if(sg.t1>sg.t0) res.push_back(sg);
    }
    return res;
}

float torusSDF(Vec3 p, const Prim& pr){
    Vec3 q=p-pr.center; float xz=std::sqrt(q.x*q.x+q.z*q.z);
    float d=std::sqrt((xz-pr.size.x)*(xz-pr.size.x)+q.y*q.y)-pr.size.y;
    return d;
}
bool hitTorus(const Prim& p, const Ray& r, Hit& h){
    float t=0.001f;
    for(int i=0;i<64;i++){
        Vec3 q=r.o+r.d*t; float d=torusSDF(q,p);
        if(d<1e-4f){
            float e=1e-4f; Vec3 n{
                torusSDF(q+Vec3{e,0,0},p)-torusSDF(q-Vec3{e,0,0},p),
                torusSDF(q+Vec3{0,e,0},p)-torusSDF(q-Vec3{0,e,0},p),
                torusSDF(q+Vec3{0,0,e},p)-torusSDF(q-Vec3{0,0,e},p)};
            h={t,q,normalize(n),p.material,false,true}; return true;
        }
        t+=std::max(d*0.7f, 0.02f);
        if(t>200.0f) return false;
    }
    return false;
}
bool hitTerrain(const Scene& s, const Ray& r, const Noise& n, Hit& h, const TerrainGrid* grid=nullptr){
    if(std::fabs(r.d.y)<1e-9f) return false;
    float t=0.001f;
    auto heightAt=[&](float x,float z){ return grid? grid->sample(x,z) : terrainH(s,x,z,n); };
    float prev = r.o.y - heightAt(r.o.x, r.o.z);
    for(int i=0;i<64;i++){
        Vec3 q=r.o+r.d*t;
        float d=q.y - heightAt(q.x,q.z);
        if(d<=0.0f && prev>0.0f){
            float lo=t - std::max(0.05f, std::fabs(r.d.y)*0.1f), hi=t;
            for(int k=0;k<12;k++){
                float mid=0.5f*(lo+hi); Vec3 qm=r.o+r.d*mid;
                if(qm.y - heightAt(qm.x,qm.z) > 0.0f) lo=mid; else hi=mid;
            }
            float tt=0.5f*(lo+hi); Vec3 qp=r.o+r.d*tt;
            h={tt,qp,terrainNormal(s,qp.x,qp.z,n),0,false,true}; return true;
        }
        prev=d;
        // Terrain wavelength >> step cap, so large steps are safe and fast.
        float step = std::clamp(std::fabs(d)*0.7f, 0.4f, 2.5f);
        t+=step;
        if(t>300.0f) return false;
    }
    return false;
}

bool intersectScene(const Scene& s, const Ray& r, const Noise& n, Hit& best, bool includeTerrain=true, const TerrainGrid* grid=nullptr){
    best={};
    for(size_t i=0;i<s.prims.size();i++){
        const Prim& p=s.prims[i];
        if(p.isCSG){
            auto ivs=csgIntervals(s,p,r,0);
            for(auto& iv: ivs) if(iv.t0>0.001f && iv.t0<best.t)
                best={iv.t0, r.o+r.d*iv.t0, iv.n0, iv.mat, false, true};
        } else if(p.type==PrimType::Plane){
            if(std::fabs(r.d.y)>1e-9f){
                float t=(p.center.y-r.o.y)/r.d.y;
                if(t>0.001f && t<best.t) best={t, r.o+r.d*t, Vec3{0, r.d.y<0?1.0f:-1.0f, 0}, p.material, p.water, true};
            }
        } else if(p.type==PrimType::Terrain){
            if(!includeTerrain) continue;
            Hit h; if(hitTerrain(s,r,n,h,grid) && h.t<best.t) best=h;
        } else if(p.type==PrimType::Torus){
            Hit h; if(hitTorus(p,r,h) && h.t<best.t) best=h;
        } else {
            std::vector<Interval> ivs; primIntervals(s,p,r,ivs);
            for(auto& iv: ivs) if(iv.t0>0.001f && iv.t0<best.t)
                best={iv.t0, r.o+r.d*iv.t0, iv.n0, iv.mat, p.water, true};
        }
    }
    return best.valid;
}

Vec3 textureColor(const Material& m, Vec3 p, const Noise& n){
    float sc=m.texScale;
    switch(m.tex){
    case TexType::Solid: return m.color;
    case TexType::Checker: {
        int cx=(int)std::floor(p.x*sc), cy=(int)std::floor(p.y*sc), cz=(int)std::floor(p.z*sc);
        return ((cx+cy+cz)&1)? m.color2 : m.color; }
    case TexType::Marble: {
        float v=std::sin((p.x+p.y+p.z)*sc*2.0f + n.fbm(p.x*sc,p.y*sc,p.z*sc,4)*6.0f);
        return lerp(m.color2, m.color, 0.5f+0.5f*v); }
    case TexType::Granite: {
        float v=n.fbm(p.x*sc*2.0f+m.seed, p.y*sc*2.0f, p.z*sc*2.0f, 5);
        return lerp(m.color2, m.color, clampf(0.5f+v*1.4f,0.0f,1.0f)); }
    case TexType::Wood: {
        float r=std::sqrt(p.x*p.x+p.z*p.z);
        float v=std::sin(r*sc*8.0f + n.fbm(p.x*sc,p.y*sc,p.z*sc,3)*3.0f);
        return lerp(m.color2, m.color, 0.5f+0.5f*v); }
    case TexType::Brick: {
        float row=std::floor(p.y*sc*2.0f);
        float off=(std::fmod(row,2.0f)<1.0f)?0.5f:0.0f;
        float bx=std::floor((p.x*sc+off)*2.0f), by=std::floor(p.y*sc*2.0f);
        bool mortar = (std::fmod(p.x*sc+off,0.5f)<0.06f) || (std::fmod(p.y*sc*2.0f,1.0f)<0.12f);
        (void)bx; (void)by;
        return mortar? m.color2 : m.color; }
    case TexType::Gradient: {
        float t=clampf(0.5f + p.y*sc*0.15f, 0.0f, 1.0f);
        return lerp(m.color2, m.color, t); }
    case TexType::Noise3D: {
        float v=n.musgrave(p.x*sc, p.z*sc, 4, 2.0f, 0.5f, 0.4f);
        return lerp(m.color2, m.color, clampf(0.5f+v,0.0f,1.0f)); }
    case TexType::Stripes: {
        return (std::fmod(p.x*sc,1.0f)<0.5f)? m.color : m.color2; }
    }
    return m.color;
}

Vec3 skyColor(const Scene& s, Vec3 d, const Noise& n){
    float t=clampf(d.y*1.4f+0.12f, 0.0f, 1.0f);
    Vec3 col = d.y>0.0f ? lerp(s.sky.horizon, s.sky.zenith, std::pow(t,0.8f))
                        : lerp(s.sky.horizon, s.sky.ground, clampf(-d.y*2.0f,0.0f,1.0f));
    float sunDot=dot(d, normalize(s.sky.sunDir));
    if(sunDot>0.9995f) col=s.sky.sunColor*1.6f;
    else if(sunDot>0.995f) col=lerp(col, s.sky.sunColor, (sunDot-0.995f)/0.0045f);
    else if(sunDot>0.85f) col+=s.sky.sunColor*std::pow((sunDot-0.85f)/0.15f, 3.0f)*0.35f;
    // Clouds: project onto horizontal plane
    if(d.y>0.02f && s.sky.cloudCover>0.0f){
        float scale=1.6f*s.sky.cloudDensity;
        float cx=d.x/d.y*scale + s.animTime*0.02f;
        float cz=d.z/d.y*scale + s.animTime*0.011f;
        float cov=n.fbm2(cx, cz, 5, 2.0f, 0.55f);
        float a=smoothstep(1.0f-s.sky.cloudCover-0.25f, 1.0f-s.sky.cloudCover+0.25f, cov);
        if(a>0.0f){
            float shade=clampf(0.55f+cov*0.7f,0.0f,1.0f);
            Vec3 cc=lerp(s.sky.cloudShadow, s.sky.cloudColor, shade);
            col=lerp(col, cc, a*0.9f);
        }
    }
    return col;
}

bool occluded(const Scene& s, Vec3 p, Vec3 dir, float maxT, const Noise& n){
    Ray r{p+dir*0.02f, dir};
    Hit h; if(!intersectScene(s,r,n,h,false)) return false; // shadow rays skip expensive terrain march
    return h.t<maxT;
}

Vec3 trace(const Scene& s, Ray r, int depth, const Noise& n, const TerrainGrid* grid=nullptr){
    Hit h; if(!intersectScene(s,r,n,h,true,grid)) return skyColor(s, r.d, n);
    const Material& m = (h.mat>=0 && h.mat<(int)s.materials.size()) ? s.materials[h.mat] : s.materials[0];
    Vec3 nrm=h.normal;
    if(dot(nrm, r.d)>0.0f) nrm=-nrm;
    // Bump perturbation
    if(m.bump>0.001f){
        float e=0.08f;
        float h0=n.fbm(h.pos.x*2.0f+m.seed, h.pos.y*2.0f, h.pos.z*2.0f, 3);
        float hx=n.fbm(h.pos.x*2.0f+e+m.seed, h.pos.y*2.0f, h.pos.z*2.0f, 3);
        float hz=n.fbm(h.pos.x*2.0f+m.seed, h.pos.y*2.0f, h.pos.z*2.0f+e, 3);
        Vec3 tangent = std::fabs(nrm.y)<0.9f ? normalize(cross(nrm, Vec3{0,1,0})) : Vec3{1,0,0};
        Vec3 bitangent = cross(nrm, tangent);
        nrm=normalize(nrm + (tangent*(hx-h0) + bitangent*(hz-h0))*m.bump*8.0f);
    }
    if(h.water){
        // Rippled normal (animated)
        float t=s.animTime;
        float e=0.12f;
        auto wave=[&](float x,float z){
            return n.fbm2(x*1.4f+t*0.7f, z*1.4f-t*0.5f, 4)*0.35f + std::sin(x*2.1f+t*1.3f)*0.08f + std::cos(z*1.7f-t*1.1f)*0.08f;
        };
        float w0=wave(h.pos.x,h.pos.z), wx=wave(h.pos.x+e,h.pos.z), wz=wave(h.pos.x,h.pos.z+e);
        Vec3 wn=normalize(Vec3{-(wx-w0)/e*0.35f, 1.0f, -(wz-w0)/e*0.35f});
        Vec3 reflDir=reflect(r.d, wn);
        Vec3 refrDir; bool ok=refract(r.d, wn, 1.0f/1.33f, refrDir);
        Vec3 reflCol = depth<s.maxDepth ? trace(s,{h.pos+wn*0.03f, reflDir}, depth+1, n, grid) : skyColor(s,reflDir,n);
        Vec3 refrCol = (ok && depth<s.maxDepth) ? trace(s,{h.pos-wn*0.03f, refrDir}, depth+1, n, grid) : m.color;
        Vec3 col=lerp(refrCol, reflCol, 0.55f);
        col=lerp(col, m.color, 0.18f);
        // sun glint
        float sd=dot(reflDir, normalize(s.sky.sunDir));
        if(sd>0.98f) col+=s.sky.sunColor*std::pow((sd-0.98f)/0.02f,2.0f)*1.2f;
        return col;
    }
    Vec3 base=textureColor(m, h.pos, n);
    Vec3 col{0,0,0};
    // Ambient (sky-ish)
    col += base * 0.28f;
    for(auto& L: s.lights){
        Vec3 ldir; float dist=1e30f;
        if(L.isDirectional){ ldir=normalize(L.dir); }
        else { Vec3 to=L.pos-h.pos; dist=length(to); ldir=normalize(to); }
        float ndl=dot(nrm, ldir);
        if(ndl<=0.0f) continue;
        if(occluded(s, h.pos, ldir, dist, n)) continue;
        float att = L.isDirectional? 1.0f : 1.0f/(1.0f+0.02f*dist+0.001f*dist*dist);
        col += base * L.color * (L.intensity*att*ndl*m.diffuse);
        Vec3 hv=normalize(ldir-r.d);
        float spec=std::pow(std::max(0.0f, dot(nrm,hv)), m.shininess);
        col += L.color * (L.intensity*att*spec*m.specular);
    }
    // Sun as extra directional if no directional light present
    if(std::none_of(s.lights.begin(), s.lights.end(), [](auto&L){return L.isDirectional;})){
        Vec3 ldir=normalize(s.sky.sunDir); float ndl=dot(nrm,ldir);
        if(ndl>0.0f && !occluded(s,h.pos,ldir,1e30f,n)){
            col += base * s.sky.sunColor * (ndl*m.diffuse*1.1f);
            Vec3 hv=normalize(ldir-r.d);
            col += s.sky.sunColor * std::pow(std::max(0.0f,dot(nrm,hv)), m.shininess)*m.specular;
        }
    }
    if(depth<s.maxDepth && m.reflectivity>0.001f){
        Vec3 rd=reflect(r.d, nrm);
        col += trace(s,{h.pos+nrm*0.02f, rd}, depth+1, n, grid) * m.reflectivity;
    }
    if(depth<s.maxDepth && m.ior>0.001f){
        Vec3 td; if(refract(r.d, nrm, 1.0f/m.ior, td))
            col += trace(s,{h.pos-nrm*0.02f, td}, depth+1, n, grid) * 0.85f;
    }
    // Haze
    if(s.sky.hazeDensity>0.0f && h.t>0.5f){
        float f=1.0f-std::exp(-s.sky.hazeDensity*h.t);
        col=lerp(col, s.sky.hazeColor, clampf(f,0.0f,0.85f));
    }
    return col;
}

void renderBand(const Scene& s, int w, int h, int y0, int y1, int ssaa, std::vector<float>& out, const Noise& n, const TerrainGrid* grid=nullptr){
    float aspect=(float)w/(float)h;
    float fovRad=s.camera.fov*3.14159265f/180.0f;
    float focal=1.0f/std::tan(fovRad*0.5f);
    Vec3 fwd{std::sin(s.camera.yaw)*std::cos(s.camera.pitch), std::sin(s.camera.pitch), -std::cos(s.camera.yaw)*std::cos(s.camera.pitch)};
    Vec3 right=normalize(cross(fwd, Vec3{0,1,0}));
    Vec3 up=cross(right, fwd);
    for(int y=y0;y<y1;y++){
        for(int x=0;x<w;x++){
            Vec3 acc{0,0,0};
            for(int sy=0;sy<ssaa;sy++) for(int sx=0;sx<ssaa;sx++){
                float u=((x+(sx+0.5f)/ssaa)/w*2.0f-1.0f)*aspect;
                float v=(1.0f-((y+(sy+0.5f)/ssaa)/h)*2.0f);
                Vec3 d=normalize(fwd*focal + right*u + up*v);
                acc+=trace(s,{s.camera.pos, d}, 0, n, grid);
            }
            acc/= (float)(ssaa*ssaa);
            size_t idx=((size_t)y*w+x)*3;
            out[idx]=clampf(acc.x,0.0f,1.0f); out[idx+1]=clampf(acc.y,0.0f,1.0f); out[idx+2]=clampf(acc.z,0.0f,1.0f);
        }
    }
}
} // namespace

float terrainHeight(const Scene& scene, float x, float z){
    Noise n((uint32_t)(scene.terrain.seed*1000.0f+1));
    return terrainH(scene,x,z,n);
}

void renderScene(const Scene& scene, int w, int h, std::vector<float>& out){
    out.assign((size_t)w*h*3, 0.0f);
    if(w<=0||h<=0) return;
    Noise n((uint32_t)(scene.terrain.seed*1000.0f+1));
    TerrainGrid grid; grid.h.resize((size_t)(grid.n+1)*(grid.n+1));
    for(int iz=0; iz<=grid.n; iz++) for(int ix=0; ix<=grid.n; ix++)
        grid.h[(size_t)iz*(grid.n+1)+ix]=terrainH(scene, grid.lo+ix*grid.step, grid.lo+iz*grid.step, n);
    int ssaa=std::max(1, scene.ssaa);
    unsigned nt=std::thread::hardware_concurrency(); if(nt==0) nt=1; if(nt>16) nt=16; if((int)nt>h) nt=(unsigned)h;
    if(nt<=1){ renderBand(scene,w,h,0,h,ssaa,out,n,&grid); return; }
    std::vector<std::thread> pool;
    int bandH=(h+(int)nt-1)/(int)nt;
    for(unsigned t=0;t<nt;t++){
        int y0=(int)t*bandH, y1=std::min(h,y0+bandH); if(y0>=y1) break;
        pool.emplace_back([&,y0,y1](){ renderBand(scene,w,h,y0,y1,ssaa,out,n,&grid); });
    }
    for(auto& th: pool) th.join();
}
