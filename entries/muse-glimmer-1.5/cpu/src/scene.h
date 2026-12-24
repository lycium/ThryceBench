#pragma once
#include "vec.h"
#include <string>
#include <vector>

enum class TexType { Solid=0, Checker, Marble, Granite, Wood, Brick, Gradient, Noise3D, Stripes };
enum class PrimType { Sphere=0, Box, Cylinder, Cone, Torus, Plane, Terrain };
enum class CSGOp { Union=0, Intersect, Subtract };

struct Material {
    Vec3 color{0.7f,0.4f,0.2f};
    Vec3 color2{0.2f,0.2f,0.2f};
    float diffuse=0.85f, specular=0.35f, shininess=32.0f;
    float reflectivity=0.0f;   // 0..1, fixed (non-Fresnel)
    float ior=0.0f;            // >0 => refracting
    TexType tex=TexType::Solid;
    float texScale=1.0f;
    float seed=0.0f;
    float bump=0.0f;           // procedural normal perturbation amount
};

struct Prim {
    PrimType type=PrimType::Sphere;
    Vec3 center{0,1,0};
    Vec3 size{1,1,1};          // sphere r=size.x; box half-extents; cyl r=size.x,h=size.y; cone r=size.x,h=size.y; torus R=size.x,r=size.y; plane y=center.y
    float rotY=0.0f;
    int material=0;
    bool water=false;
    // CSG: when isCSG, type ignored; a/b index into Scene::prims (may themselves be CSG)
    bool isCSG=false;
    CSGOp csgOp=CSGOp::Union;
    int csgA=-1, csgB=-1;
};

struct Sky {
    Vec3 zenith{0.25f,0.45f,0.85f};
    Vec3 horizon{0.85f,0.75f,0.55f};
    Vec3 ground{0.35f,0.28f,0.20f};
    Vec3 sunColor{1.0f,0.9f,0.7f};
    Vec3 sunDir{0.5f,0.6f,0.3f}; // direction TO sun
    float sunSize=0.04f;
    float cloudCover=0.45f;
    float cloudDensity=1.0f;
    Vec3 cloudColor{1.0f,1.0f,1.0f};
    Vec3 cloudShadow{0.45f,0.5f,0.65f};
    float hazeDensity=0.012f;
    Vec3 hazeColor{0.85f,0.75f,0.6f};
    float seed=7.0f;
};

struct TerrainParams {
    float amplitude=6.0f, frequency=0.045f, lacunarity=2.05f, gain=0.52f;
    int octaves=5;
    float ridgeMix=0.55f;
    float baseHeight=0.0f;
    float seed=3.0f;
    float waterLevel=0.6f;
};

struct Light {
    bool isDirectional=false;
    Vec3 dir{0.5f,0.6f,0.3f}; // to light
    Vec3 pos{10,20,10};
    Vec3 color{1,1,1};
    float intensity=1.0f;
};

struct Camera {
    Vec3 pos{0,4,14};
    float yaw=0.0f;   // radians, 0 = looking -Z
    float pitch=0.0f;
    float fov=55.0f;  // degrees, vertical
};

struct Scene {
    std::string name="Untitled";
    Camera camera;
    Sky sky;
    TerrainParams terrain;
    std::vector<Material> materials;
    std::vector<Prim> prims;
    std::vector<Light> lights;
    int ssaa=2;
    int maxDepth=4;
    float animTime=0.0f;
};
