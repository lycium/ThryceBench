#include "presets.h"

namespace {
Material mat(Vec3 c, Vec3 c2, TexType t, float refl=0.0f, float ior=0.0f, float spec=0.35f, float shin=32.0f){
    Material m; m.color=c; m.color2=c2; m.tex=t; m.reflectivity=refl; m.ior=ior; m.specular=spec; m.shininess=shin; return m;
}
Prim prim(PrimType t, Vec3 c, Vec3 s, int m, float rot=0.0f){
    Prim p; p.type=t; p.center=c; p.size=s; p.material=m; p.rotY=rot; return p;
}
Prim csgPrim(CSGOp op, int a, int b, int m){
    Prim p; p.isCSG=true; p.csgOp=op; p.csgA=a; p.csgB=b; p.material=m; return p;
}
Scene base(const char* name){
    Scene s; s.name=name; s.ssaa=2; s.maxDepth=4;
    s.camera={Vec3{0,4,14}, 0.0f, 0.05f, 55.0f};
    s.lights.push_back(Light{true, Vec3{0.5f,0.6f,0.3f}, Vec3{0,0,0}, Vec3{1,1,1}, 1.0f});
    return s;
}
} // namespace

const char* presetName(int i){
    static const char* names[8]={"Canyon Sunset","Crystal Lake","Alien Dunes","Crystal Forest",
        "Volcano Dusk","Arctic Mirage","Neon Monoliths","Temple of the Sun"};
    return (i>=0&&i<8)? names[i] : "Unknown";
}

Scene makePreset(int index){
    switch(index){
    case 0: { // Canyon Sunset
        Scene s=base("Canyon Sunset");
        s.sky.zenith={0.35f,0.45f,0.85f}; s.sky.horizon={1.0f,0.55f,0.25f}; s.sky.ground={0.4f,0.25f,0.15f};
        s.sky.sunDir={-0.6f,0.18f,0.4f}; s.sky.sunColor={1.0f,0.6f,0.3f}; s.sky.cloudCover=0.35f;
        s.sky.hazeDensity=0.02f; s.sky.hazeColor={1.0f,0.6f,0.35f};
        s.terrain={7.0f,0.04f,2.1f,0.5f,5,0.75f,0.0f,3.0f,0.4f};
        s.materials={ mat({0.75f,0.35f,0.18f},{0.45f,0.2f,0.1f},TexType::Noise3D),
                      mat({0.9f,0.85f,0.7f},{0.6f,0.5f,0.4f},TexType::Granite),
                      mat({0.2f,0.35f,0.6f},{0.1f,0.2f,0.4f},TexType::Solid,0.6f,0.0f,0.8f,80.0f) };
        s.materials[0].texScale=0.35f; s.materials[1].texScale=0.5f;
        s.prims.push_back(prim(PrimType::Terrain,Vec3{0,0,0},Vec3{1,1,1},0));
        Prim w=prim(PrimType::Plane,Vec3{0,0.4f,0},Vec3{1,1,1},2); w.water=true; s.prims.push_back(w);
        s.prims.push_back(prim(PrimType::Sphere,Vec3{-4,2.5f,-6},Vec3{1.6f,1,1},1));
        s.prims.push_back(prim(PrimType::Box,Vec3{3.5f,1.2f,-5},Vec3{1.2f,1.2f,1.2f},1,0.4f));
        s.prims.push_back(prim(PrimType::Cylinder,Vec3{-1.5f,1.5f,-8},Vec3{0.7f,3.0f,1},1));
        s.camera={Vec3{0,3.5f,13},0.0f,0.02f,55.0f};
        return s; }
    case 1: { // Crystal Lake
        Scene s=base("Crystal Lake");
        s.sky.zenith={0.2f,0.4f,0.9f}; s.sky.horizon={0.7f,0.85f,1.0f}; s.sky.ground={0.3f,0.35f,0.4f};
        s.sky.sunDir={0.4f,0.7f,0.2f}; s.sky.cloudCover=0.5f; s.sky.hazeDensity=0.008f;
        s.terrain={3.5f,0.05f,2.0f,0.5f,5,0.35f,0.0f,11.0f,0.5f};
        s.materials={ mat({0.35f,0.55f,0.35f},{0.15f,0.3f,0.15f},TexType::Noise3D),
                      mat({0.85f,0.9f,1.0f},{0.4f,0.6f,0.9f},TexType::Solid,0.15f,1.5f,0.9f,120.0f),
                      mat({0.15f,0.35f,0.7f},{0.05f,0.15f,0.4f},TexType::Solid,0.65f,0.0f,0.9f,100.0f),
                      mat({0.9f,0.9f,0.95f},{0.5f,0.5f,0.6f},TexType::Solid,0.3f,0.0f,0.6f,60.0f) };
        s.materials[0].texScale=0.4f;
        s.prims.push_back(prim(PrimType::Terrain,Vec3{0,0,0},Vec3{1,1,1},0));
        Prim w=prim(PrimType::Plane,Vec3{0,0.5f,0},Vec3{1,1,1},2); w.water=true; s.prims.push_back(w);
        for(int i=0;i<6;i++) s.prims.push_back(prim(PrimType::Sphere,Vec3{-6.0f+i*2.4f, 1.2f+0.3f*(i%2), -4.0f-(i%3)},Vec3{0.7f+0.15f*(i%3),1,1},1));
        s.prims.push_back(prim(PrimType::Torus,Vec3{0,1.6f,-6},Vec3{1.4f,0.35f,1},3));
        s.prims.push_back(prim(PrimType::Cone,Vec3{4,1.5f,-7},Vec3{1.0f,3.0f,1},1));
        s.camera={Vec3{0,3.0f,12},0.0f,0.05f,55.0f};
        return s; }
    case 2: { // Alien Dunes
        Scene s=base("Alien Dunes");
        s.sky.zenith={0.55f,0.25f,0.75f}; s.sky.horizon={1.0f,0.6f,0.35f}; s.sky.ground={0.5f,0.3f,0.2f};
        s.sky.sunDir={0.7f,0.35f,-0.2f}; s.sky.sunColor={1.0f,0.75f,0.5f}; s.sky.cloudCover=0.2f;
        s.sky.hazeDensity=0.015f; s.sky.hazeColor={0.9f,0.55f,0.4f};
        s.terrain={4.5f,0.035f,2.0f,0.45f,5,0.2f,0.0f,23.0f,0.3f};
        s.materials={ mat({0.85f,0.45f,0.25f},{0.5f,0.2f,0.15f},TexType::Noise3D),
                      mat({0.3f,0.8f,0.6f},{0.1f,0.4f,0.35f},TexType::Solid,0.4f,0.0f,0.5f,40.0f),
                      mat({0.9f,0.2f,0.4f},{0.4f,0.05f,0.2f},TexType::Solid,0.2f,0.0f,0.4f,30.0f) };
        s.materials[0].texScale=0.3f;
        s.prims.push_back(prim(PrimType::Terrain,Vec3{0,0,0},Vec3{1,1,1},0));
        s.prims.push_back(prim(PrimType::Sphere,Vec3{-3,2.0f,-6},Vec3{1.2f,1,1},1));
        s.prims.push_back(prim(PrimType::Sphere,Vec3{3,1.6f,-5},Vec3{0.9f,1,1},2));
        s.prims.push_back(prim(PrimType::Torus,Vec3{0,2.2f,-9},Vec3{1.8f,0.4f,1},1));
        s.camera={Vec3{0,4.0f,13},0.0f,0.03f,55.0f};
        return s; }
    case 3: { // Crystal Forest
        Scene s=base("Crystal Forest");
        s.sky.zenith={0.15f,0.35f,0.8f}; s.sky.horizon={0.6f,0.8f,0.9f}; s.sky.ground={0.2f,0.3f,0.2f};
        s.sky.sunDir={0.2f,0.8f,0.3f}; s.sky.cloudCover=0.6f; s.sky.hazeDensity=0.01f;
        s.terrain={2.5f,0.06f,2.1f,0.5f,5,0.3f,0.0f,31.0f,0.2f};
        s.materials={ mat({0.25f,0.45f,0.25f},{0.1f,0.25f,0.1f},TexType::Noise3D),
                      mat({0.7f,0.9f,1.0f},{0.3f,0.5f,0.9f},TexType::Solid,0.1f,1.6f,0.9f,140.0f),
                      mat({0.6f,0.3f,0.8f},{0.25f,0.1f,0.45f},TexType::Solid,0.1f,1.5f,0.8f,100.0f),
                      mat({0.4f,0.3f,0.2f},{0.2f,0.15f,0.1f},TexType::Wood) };
        s.materials[0].texScale=0.5f; s.materials[3].texScale=0.6f;
        s.prims.push_back(prim(PrimType::Terrain,Vec3{0,0,0},Vec3{1,1,1},0));
        for(int i=0;i<8;i++){
            float x=-7.0f+i*2.0f, z=-3.0f-((i*37)%5);
            s.prims.push_back(prim(PrimType::Cylinder,Vec3{x,1.2f,z},Vec3{0.25f,2.4f,1},3));
            s.prims.push_back(prim(PrimType::Cone,Vec3{x,3.2f,z},Vec3{0.9f,2.2f,1}, i%2?1:2));
        }
        s.prims.push_back(prim(PrimType::Sphere,Vec3{0,1.0f,-8},Vec3{1.3f,1,1},1));
        s.camera={Vec3{0,2.5f,11},0.0f,0.08f,55.0f};
        return s; }
    case 4: { // Volcano Dusk
        Scene s=base("Volcano Dusk");
        s.sky.zenith={0.2f,0.15f,0.4f}; s.sky.horizon={1.0f,0.35f,0.15f}; s.sky.ground={0.3f,0.15f,0.1f};
        s.sky.sunDir={-0.5f,0.12f,0.5f}; s.sky.sunColor={1.0f,0.45f,0.2f}; s.sky.cloudCover=0.45f;
        s.sky.hazeDensity=0.025f; s.sky.hazeColor={0.9f,0.4f,0.2f};
        s.terrain={8.0f,0.04f,2.2f,0.55f,6,0.85f,0.0f,41.0f,0.3f};
        s.materials={ mat({0.35f,0.2f,0.15f},{0.15f,0.08f,0.05f},TexType::Noise3D),
                      mat({1.0f,0.35f,0.05f},{0.6f,0.1f,0.0f},TexType::Solid,0.0f,0.0f,0.2f,10.0f),
                      mat({0.2f,0.2f,0.25f},{0.1f,0.1f,0.12f},TexType::Granite) };
        s.materials[0].texScale=0.4f;
        s.prims.push_back(prim(PrimType::Terrain,Vec3{0,0,0},Vec3{1,1,1},0));
        s.prims.push_back(prim(PrimType::Cone,Vec3{0,3.0f,-9},Vec3{3.5f,6.0f,1},0));
        s.prims.push_back(prim(PrimType::Sphere,Vec3{0,6.2f,-9},Vec3{1.1f,1,1},1));
        s.prims.push_back(prim(PrimType::Box,Vec3{-4,1.0f,-4},Vec3{1.0f,1.0f,1.0f},2,0.3f));
        s.prims.push_back(prim(PrimType::Sphere,Vec3{4,1.2f,-4},Vec3{1.0f,1,1},2));
        s.camera={Vec3{0,4.0f,14},0.0f,0.05f,55.0f};
        return s; }
    case 5: { // Arctic Mirage
        Scene s=base("Arctic Mirage");
        s.sky.zenith={0.4f,0.6f,0.95f}; s.sky.horizon={0.9f,0.95f,1.0f}; s.sky.ground={0.7f,0.75f,0.8f};
        s.sky.sunDir={0.3f,0.45f,0.4f}; s.sky.cloudCover=0.55f; s.sky.hazeDensity=0.012f;
        s.terrain={3.0f,0.045f,2.0f,0.5f,5,0.45f,0.0f,53.0f,0.4f};
        s.materials={ mat({0.9f,0.93f,0.97f},{0.6f,0.7f,0.85f},TexType::Noise3D),
                      mat({0.85f,0.9f,1.0f},{0.4f,0.6f,0.9f},TexType::Solid,0.1f,1.5f,0.9f,120.0f),
                      mat({0.2f,0.4f,0.7f},{0.05f,0.15f,0.4f},TexType::Solid,0.6f,0.0f,0.9f,100.0f) };
        s.materials[0].texScale=0.35f;
        s.prims.push_back(prim(PrimType::Terrain,Vec3{0,0,0},Vec3{1,1,1},0));
        Prim w=prim(PrimType::Plane,Vec3{0,0.4f,0},Vec3{1,1,1},2); w.water=true; s.prims.push_back(w);
        s.prims.push_back(prim(PrimType::Sphere,Vec3{-3,1.5f,-6},Vec3{1.2f,1,1},1));
        s.prims.push_back(prim(PrimType::Cone,Vec3{3,1.8f,-6},Vec3{1.1f,3.6f,1},1));
        s.prims.push_back(prim(PrimType::Box,Vec3{0,1.0f,-8},Vec3{1.5f,1.0f,0.6f},1));
        s.camera={Vec3{0,3.0f,12},0.0f,0.04f,55.0f};
        return s; }
    case 6: { // Neon Monoliths (CSG showcase)
        Scene s=base("Neon Monoliths");
        s.sky.zenith={0.05f,0.05f,0.2f}; s.sky.horizon={0.4f,0.15f,0.5f}; s.sky.ground={0.1f,0.08f,0.12f};
        s.sky.sunDir={0.2f,0.5f,0.4f}; s.sky.sunColor={0.7f,0.8f,1.0f}; s.sky.cloudCover=0.25f;
        s.sky.hazeDensity=0.01f; s.sky.hazeColor={0.35f,0.15f,0.45f};
        s.terrain={1.5f,0.05f,2.0f,0.5f,4,0.3f,0.0f,61.0f,0.2f};
        s.materials={ mat({0.15f,0.15f,0.2f},{0.05f,0.05f,0.08f},TexType::Noise3D),
                      mat({0.1f,0.9f,0.9f},{0.02f,0.3f,0.3f},TexType::Solid,0.5f,0.0f,0.7f,60.0f),
                      mat({1.0f,0.2f,0.6f},{0.4f,0.02f,0.25f},TexType::Solid,0.4f,0.0f,0.6f,50.0f),
                      mat({0.9f,0.9f,0.95f},{0.4f,0.4f,0.5f},TexType::Solid,0.7f,0.0f,0.8f,90.0f) };
        s.prims.push_back(prim(PrimType::Terrain,Vec3{0,0,0},Vec3{1,1,1},0));
        // Monolith: box minus sphere (CSG subtract)
        s.prims.push_back(prim(PrimType::Box,Vec3{-3,2.5f,-6},Vec3{1.2f,2.5f,1.2f},1));
        s.prims.push_back(prim(PrimType::Sphere,Vec3{-3,2.5f,-6},Vec3{1.0f,1,1},1));
        s.prims.push_back(csgPrim(CSGOp::Subtract,1,2,1));
        // Union of two spheres
        s.prims.push_back(prim(PrimType::Sphere,Vec3{2.5f,1.2f,-5},Vec3{1.2f,1,1},2));
        s.prims.push_back(prim(PrimType::Sphere,Vec3{3.8f,1.2f,-5},Vec3{1.2f,1,1},2));
        s.prims.push_back(csgPrim(CSGOp::Union,4,5,2));
        // Intersect box & sphere
        s.prims.push_back(prim(PrimType::Box,Vec3{0,1.2f,-7},Vec3{1.4f,1.4f,1.4f},3));
        s.prims.push_back(prim(PrimType::Sphere,Vec3{0,1.2f,-7},Vec3{1.6f,1,1},3));
        s.prims.push_back(csgPrim(CSGOp::Intersect,7,8,3));
        s.prims.push_back(prim(PrimType::Torus,Vec3{0,0.8f,-3},Vec3{1.6f,0.3f,1},4-1));
        s.camera={Vec3{0,3.0f,12},0.0f,0.05f,55.0f};
        return s; }
    default: { // Temple of the Sun
        Scene s=base("Temple of the Sun");
        s.sky.zenith={0.3f,0.5f,0.9f}; s.sky.horizon={1.0f,0.8f,0.45f}; s.sky.ground={0.45f,0.35f,0.2f};
        s.sky.sunDir={0.0f,0.35f,0.6f}; s.sky.sunColor={1.0f,0.85f,0.5f}; s.sky.cloudCover=0.4f;
        s.sky.hazeDensity=0.014f; s.sky.hazeColor={0.95f,0.8f,0.55f};
        s.terrain={4.0f,0.04f,2.1f,0.5f,5,0.5f,0.0f,71.0f,0.4f};
        s.materials={ mat({0.8f,0.65f,0.4f},{0.5f,0.35f,0.2f},TexType::Brick),
                      mat({0.9f,0.85f,0.7f},{0.6f,0.5f,0.35f},TexType::Granite),
                      mat({0.2f,0.4f,0.7f},{0.1f,0.2f,0.4f},TexType::Solid,0.6f,0.0f,0.9f,100.0f),
                      mat({1.0f,0.8f,0.3f},{0.6f,0.4f,0.1f},TexType::Solid,0.3f,0.0f,0.6f,50.0f) };
        s.materials[0].texScale=0.5f; s.materials[1].texScale=0.4f;
        s.prims.push_back(prim(PrimType::Terrain,Vec3{0,0,0},Vec3{1,1,1},0));
        Prim w=prim(PrimType::Plane,Vec3{0,0.4f,0},Vec3{1,1,1},2); w.water=true; s.prims.push_back(w);
        s.prims.push_back(prim(PrimType::Box,Vec3{0,1.5f,-7},Vec3{3.0f,1.5f,1.5f},1));
        s.prims.push_back(prim(PrimType::Box,Vec3{-2.2f,3.2f,-7},Vec3{0.5f,1.7f,0.5f},1));
        s.prims.push_back(prim(PrimType::Box,Vec3{2.2f,3.2f,-7},Vec3{0.5f,1.7f,0.5f},1));
        s.prims.push_back(prim(PrimType::Box,Vec3{0,5.2f,-7},Vec3{3.2f,0.4f,1.6f},1));
        s.prims.push_back(prim(PrimType::Sphere,Vec3{0,6.2f,-7},Vec3{0.9f,1,1},3));
        s.prims.push_back(prim(PrimType::Cylinder,Vec3{-4,1.2f,-4},Vec3{0.6f,2.4f,1},1));
        s.prims.push_back(prim(PrimType::Cylinder,Vec3{4,1.2f,-4},Vec3{0.6f,2.4f,1},1));
        s.camera={Vec3{0,3.5f,13},0.0f,0.04f,55.0f};
        return s; }
    }
}
