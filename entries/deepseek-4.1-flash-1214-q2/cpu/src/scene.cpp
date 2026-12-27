#include "scene.h"

#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>

Vec3 sunDir(const SkyParams& s) {
    return sunDirFromAngles(s.sunAzimuth, s.sunElevation);
}

Vec3 moonDir(const SkyParams& s) {
    return sunDirFromAngles(s.moonAzimuth, s.moonElevation);
}

static Vec3 catmullClosed(const std::vector<Vec3>& pts, float u) {
    int n = (int)pts.size();
    if (n <= 0) return {0, 10, 0};
    if (n == 1) return pts[0];
    float s = u * (float)n;
    int i1 = (int)std::floor(s);
    float t = s - (float)i1;
    i1 %= n;
    if (i1 < 0) i1 += n;
    int i0 = (i1 - 1 + n) % n;
    int i2 = (i1 + 1) % n;
    int i3 = (i1 + 2) % n;
    const Vec3& p0 = pts[i0];
    const Vec3& p1 = pts[i1];
    const Vec3& p2 = pts[i2];
    const Vec3& p3 = pts[i3];
    float t2 = t * t;
    float t3 = t2 * t;
    return (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 +
            (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) *
           0.5f;
}

Camera animatedCamera(const Scene& s, float time) {
    Camera c = s.camera;
    const AnimParams& a = s.anim;
    if (a.mode == AnimMode::Turntable) {
        float angle = radians(a.baseAngle) + time * a.speed * 2.0f * (float)M_PI;
        float bob = std::sin(time * 0.7f) * a.bob;
        c.pos = {a.center.x + std::sin(angle) * a.radius, a.height + bob,
                 a.center.z + std::cos(angle) * a.radius};
        c.target = a.center;
    } else {
        if (a.path.size() >= 2) {
            float u = std::fmod(time * a.speed, 1.0f);
            if (u < 0.0f) u += 1.0f;
            c.pos = catmullClosed(a.path, u);
            c.target = a.lookTarget;
        }
    }
    return c;
}

static Material matSimple(Vec3 c1, Vec3 c2, int tex, float scale, float amp) {
    Material m;
    m.color1 = c1;
    m.color2 = c2;
    m.tex = tex;
    m.texScale = scale;
    m.texAmp = amp;
    return m;
}

static Material matGlass(Vec3 tint, float ior, float refl) {
    Material m;
    m.color1 = tint;
    m.color2 = tint * 0.7f;
    m.tex = (int)TexType::Solid;
    m.diffuse = 0.15f;
    m.ambient = 0.10f;
    m.specular = 0.8f;
    m.shininess = 180.0f;
    m.reflectivity = refl;
    m.transparency = 0.82f;
    m.refractTint = tint;
    m.ior = ior;
    m.reflectTint = Vec3(0.95f, 0.98f, 1.0f);
    return m;
}

static Material matMirror(Vec3 c1, Vec3 tint, float refl) {
    Material m;
    m.color1 = c1;
    m.color2 = c1 * 0.7f;
    m.tex = (int)TexType::Solid;
    m.diffuse = 0.28f;
    m.ambient = 0.16f;
    m.specular = 1.2f;
    m.shininess = 220.0f;
    m.reflectivity = refl;
    m.reflectTint = tint;
    return m;
}

static Primitive makePrim(PrimType type, Vec3 pos, Vec3 scale, Material mat, int group, PrimOp op,
                          Vec3 rot, const char* name) {
    Primitive p;
    p.type = type;
    p.pos = pos;
    p.scale = scale;
    p.mat = mat;
    p.group = group;
    p.op = op;
    p.rot = rot;
    p.name = name;
    return p;
}

Scene makePreset(int index) {
    Scene s;
    index = ((index % 8) + 8) % 8;
    s.prims.clear();

    if (index == 0) {
        // Grand Canyon Sunrise
        s.name = "Grand Canyon Sunrise";
        s.terrain.seed = 11;
        s.terrain.octaves = 7;
        s.terrain.frequency = 0.011f;
        s.terrain.height = 50.0f;
        s.terrain.offset = 0.36f;
        s.terrain.ridge = 0.45f;
        s.terrain.warp = 0.55f;
        s.terrain.extent = 340.0f;
        s.terrain.colorLow = {0.34f, 0.15f, 0.07f};
        s.terrain.colorMid = {0.62f, 0.28f, 0.10f};
        s.terrain.colorHigh = {0.38f, 0.14f, 0.05f};
        s.terrain.colorPeak = {0.78f, 0.56f, 0.30f};
        s.terrain.texScale = 0.08f;
        s.terrain.colorVariation = 0.32f;
        s.terrain.specular = 0.06f;

        s.water.enabled = true;
        s.water.level = 0.0f;
        s.water.color = {0.06f, 0.10f, 0.12f};
        s.water.reflectivity = 0.86f;
        s.water.transparency = 0.12f;
        s.water.underwaterTint = {0.55f, 0.24f, 0.10f};
        s.water.rippleScale = 1.0f;
        s.water.rippleAmp = 0.08f;
        s.water.specular = 1.1f;
        s.water.shininess = 190.0f;
        s.water.depthAbsorb = 0.16f;

        s.sky.zenith = {0.04f, 0.075f, 0.34f};
        s.sky.horizon = {0.95f, 0.34f, 0.10f};
        s.sky.ground = {0.14f, 0.09f, 0.08f};
        s.sky.sunColor = {1.00f, 0.55f, 0.20f};
        s.sky.sunAzimuth = 200.0f;
        s.sky.sunElevation = 6.5f;
        s.sky.sunSize = 1.3f;
        s.sky.sunGlow = 0.85f;
        s.sky.glowPower = 42.0f;
        s.sky.cloudLight = {1.00f, 0.60f, 0.28f};
        s.sky.cloudDark = {0.16f, 0.08f, 0.22f};
        s.sky.cloudCover = 0.56f;
        s.sky.cloudScale = 1.25f;
        s.sky.cloudSharp = 0.20f;
        s.sky.cloudSpeed = 0.025f;
        s.sky.hazeColor = {0.92f, 0.40f, 0.16f};
        s.sky.hazeDensity = 0.0011f;
        s.sky.hazeMax = 0.78f;
        s.sky.ambient = 0.36f;

        s.camera.pos = {0.0f, 40.0f, 155.0f};
        s.camera.target = {0.0f, 14.0f, -5.0f};
        s.camera.fov = 58.0f;
        s.exposure = 1.0f;

        Material rock = matSimple({0.58f, 0.28f, 0.10f}, {0.20f, 0.08f, 0.04f}, (int)TexType::Strata, 0.09f, 3.4f);
        rock.specular = 0.12f;
        Primitive p1 = makePrim(PrimType::Sphere, {-58.0f, 9.0f, 8.0f}, {11.0f, 9.0f, 9.0f}, rock, 0, PrimOp::Add, {0, 0, 0}, "Sandstone Boulder");
        Primitive p2 = makePrim(PrimType::Sphere, {52.0f, 8.0f, 22.0f}, {9.0f, 7.0f, 8.0f}, rock, 1, PrimOp::Add, {0, 0, 0}, "River Rock");
        Material sandstone = matSimple({0.62f, 0.34f, 0.12f}, {0.26f, 0.12f, 0.05f}, (int)TexType::Marble, 0.11f, 2.6f);
        sandstone.specular = 0.16f;
        Primitive p3 = makePrim(PrimType::Cylinder, {66.0f, 13.0f, -18.0f}, {8.0f, 15.0f, 8.0f}, sandstone, 2, PrimOp::Add, {0, 0, 0}, "Hoodoo Pillar");
        Primitive p4 = makePrim(PrimType::Sphere, {66.0f, 27.0f, -18.0f}, {7.0f, 7.0f, 7.0f}, sandstone, 2, PrimOp::Subtract, {0, 0, 0}, "Hoodoo Crater");
        s.prims = {p1, p2, p3, p4};

        s.anim.mode = AnimMode::Flythrough;
        s.anim.speed = 0.065f;
        s.anim.lookTarget = {0.0f, 14.0f, -8.0f};
        s.anim.path = {
            {-95.0f, 46.0f, 140.0f}, {-20.0f, 52.0f, 152.0f}, {92.0f, 48.0f, 108.0f},
            {122.0f, 42.0f, -10.0f}, {60.0f, 46.0f, -120.0f}, {-70.0f, 50.0f, -125.0f},
            {-125.0f, 46.0f, -20.0f}};
    } else if (index == 1) {
        // Crystal Lake Morning
        s.name = "Crystal Lake Morning";
        s.terrain.seed = 23;
        s.terrain.octaves = 6;
        s.terrain.frequency = 0.013f;
        s.terrain.height = 44.0f;
        s.terrain.offset = 0.40f;
        s.terrain.ridge = 0.45f;
        s.terrain.warp = 0.45f;
        s.terrain.extent = 320.0f;
        s.terrain.colorLow = {0.05f, 0.13f, 0.19f};
        s.terrain.colorMid = {0.13f, 0.26f, 0.32f};
        s.terrain.colorHigh = {0.44f, 0.56f, 0.66f};
        s.terrain.colorPeak = {0.93f, 0.96f, 1.00f};
        s.terrain.texScale = 0.08f;
        s.terrain.colorVariation = 0.28f;
        s.terrain.specular = 0.18f;
        s.terrain.shininess = 56.0f;

        s.water.enabled = true;
        s.water.level = 0.0f;
        s.water.color = {0.03f, 0.20f, 0.26f};
        s.water.reflectivity = 0.88f;
        s.water.transparency = 0.30f;
        s.water.underwaterTint = {0.25f, 0.74f, 0.82f};
        s.water.rippleScale = 1.2f;
        s.water.rippleAmp = 0.05f;
        s.water.specular = 1.2f;
        s.water.shininess = 240.0f;
        s.water.depthAbsorb = 0.18f;

        s.sky.zenith = {0.07f, 0.24f, 0.58f};
        s.sky.horizon = {0.95f, 0.58f, 0.44f};
        s.sky.ground = {0.14f, 0.20f, 0.26f};
        s.sky.sunColor = {1.00f, 0.78f, 0.58f};
        s.sky.sunAzimuth = 140.0f;
        s.sky.sunElevation = 12.0f;
        s.sky.sunSize = 1.1f;
        s.sky.sunGlow = 0.62f;
        s.sky.glowPower = 48.0f;
        s.sky.cloudLight = {1.00f, 0.88f, 0.76f};
        s.sky.cloudDark = {0.28f, 0.32f, 0.45f};
        s.sky.cloudCover = 0.44f;
        s.sky.cloudScale = 1.0f;
        s.sky.cloudSharp = 0.26f;
        s.sky.cloudSpeed = 0.02f;
        s.sky.hazeColor = {0.78f, 0.68f, 0.66f};
        s.sky.hazeDensity = 0.0009f;
        s.sky.hazeMax = 0.58f;
        s.sky.ambient = 0.34f;

        s.camera.pos = {75.0f, 26.0f, 115.0f};
        s.camera.target = {0.0f, 6.0f, -6.0f};
        s.camera.fov = 55.0f;

        Material glass = matGlass({0.58f, 0.86f, 1.00f}, 1.42f, 0.14f);
        Material copper = matMirror({0.78f, 0.50f, 0.26f}, {1.00f, 0.74f, 0.48f}, 0.86f);
        Material ice = matSimple({0.72f, 0.90f, 1.00f}, {0.30f, 0.55f, 0.78f}, (int)TexType::Strata, 0.10f, 2.2f);
        ice.specular = 0.5f;
        ice.shininess = 96.0f;
        Primitive p1 = makePrim(PrimType::Sphere, {0.0f, 12.0f, 10.0f}, {9.0f, 9.0f, 9.0f}, glass, 0, PrimOp::Add, {0, 0, 0}, "Crystal Orb");
        Primitive p2 = makePrim(PrimType::Sphere, {-30.0f, 8.0f, 4.0f}, {6.5f, 6.5f, 6.5f}, copper, 1, PrimOp::Add, {0, 0, 0}, "Copper Orb");
        Primitive p3 = makePrim(PrimType::Cylinder, {36.0f, 12.0f, -16.0f}, {5.0f, 14.0f, 5.0f}, ice, 2, PrimOp::Add, {0, 0, 0}, "Ice Spire Base");
        Primitive p4 = makePrim(PrimType::Cone, {36.0f, 31.0f, -16.0f}, {8.0f, 9.0f, 8.0f}, ice, 2, PrimOp::Add, {0, 0, 0}, "Ice Spire Tip");
        s.prims = {p1, p2, p3, p4};

        s.anim.mode = AnimMode::Turntable;
        s.anim.speed = 0.085f;
        s.anim.center = {0.0f, 7.0f, 0.0f};
        s.anim.radius = 122.0f;
        s.anim.height = 25.0f;
        s.anim.bob = 3.0f;
        s.anim.baseAngle = 0.55f;
    } else if (index == 2) {
        // Desert Storm
        s.name = "Desert Storm";
        s.terrain.seed = 37;
        s.terrain.octaves = 6;
        s.terrain.frequency = 0.011f;
        s.terrain.height = 50.0f;
        s.terrain.offset = 0.32f;
        s.terrain.ridge = 0.25f;
        s.terrain.warp = 0.65f;
        s.terrain.extent = 340.0f;
        s.terrain.colorLow = {0.22f, 0.13f, 0.06f};
        s.terrain.colorMid = {0.48f, 0.28f, 0.10f};
        s.terrain.colorHigh = {0.58f, 0.38f, 0.18f};
        s.terrain.colorPeak = {0.78f, 0.60f, 0.34f};
        s.terrain.texScale = 0.07f;
        s.terrain.colorVariation = 0.28f;
        s.terrain.specular = 0.03f;

        s.water.enabled = false;
        s.water.level = 0.0f;

        s.sky.zenith = {0.06f, 0.06f, 0.11f};
        s.sky.horizon = {0.52f, 0.34f, 0.20f};
        s.sky.ground = {0.10f, 0.08f, 0.07f};
        s.sky.sunColor = {1.00f, 0.62f, 0.30f};
        s.sky.sunAzimuth = 230.0f;
        s.sky.sunElevation = 8.0f;
        s.sky.sunSize = 1.0f;
        s.sky.sunGlow = 0.55f;
        s.sky.glowPower = 30.0f;
        s.sky.cloudLight = {0.95f, 0.58f, 0.30f};
        s.sky.cloudDark = {0.10f, 0.09f, 0.16f};
        s.sky.cloudCover = 0.74f;
        s.sky.cloudScale = 1.5f;
        s.sky.cloudSharp = 0.16f;
        s.sky.cloudSpeed = 0.045f;
        s.sky.cloudOpacity = 0.97f;
        s.sky.cloudOctaves = 6;
        s.sky.hazeColor = {0.55f, 0.34f, 0.20f};
        s.sky.hazeDensity = 0.0018f;
        s.sky.hazeMax = 0.80f;
        s.sky.ambient = 0.24f;

        s.camera.pos = {-115.0f, 40.0f, 125.0f};
        s.camera.target = {0.0f, 12.0f, -5.0f};
        s.camera.fov = 58.0f;

        Material stone = matSimple({0.58f, 0.38f, 0.18f}, {0.20f, 0.12f, 0.06f}, (int)TexType::Strata, 0.10f, 3.2f);
        stone.specular = 0.10f;
        Material bronze = matMirror({0.78f, 0.46f, 0.18f}, {1.00f, 0.72f, 0.44f}, 0.86f);
        Primitive p1 = makePrim(PrimType::Box, {-32.0f, 18.0f, -12.0f}, {8.0f, 20.0f, 8.0f}, stone, 0, PrimOp::Add, {0, 4, 0}, "Monolith A");
        Primitive p2 = makePrim(PrimType::Box, {-32.0f, 25.0f, -12.0f}, {3.5f, 5.0f, 5.0f}, stone, 0, PrimOp::Subtract, {0, 4, 0}, "Monolith A Slot");
        Primitive p3 = makePrim(PrimType::Box, {12.0f, 25.0f, -28.0f}, {9.0f, 26.0f, 6.0f}, stone, 1, PrimOp::Add, {2, -8, 0}, "Monolith B");
        Primitive p4 = makePrim(PrimType::Box, {12.0f, 32.0f, -28.0f}, {3.0f, 5.0f, 8.0f}, stone, 1, PrimOp::Subtract, {2, -8, 0}, "Monolith B Eye");
        Primitive p5 = makePrim(PrimType::Sphere, {45.0f, 9.0f, 10.0f}, {7.5f, 7.5f, 7.5f}, bronze, 2, PrimOp::Add, {0, 0, 0}, "Bronze Sphere");
        Primitive p6 = makePrim(PrimType::Cone, {-58.0f, 20.0f, 24.0f}, {11.0f, 19.0f, 11.0f}, stone, 3, PrimOp::Add, {0, 0, 0}, "Sand Spire");
        s.prims = {p1, p2, p3, p4, p5, p6};

        s.anim.mode = AnimMode::Flythrough;
        s.anim.speed = 0.060f;
        s.anim.lookTarget = {0.0f, 16.0f, 0.0f};
        s.anim.path = {
            {-102.0f, 46.0f, 128.0f}, {-22.0f, 52.0f, 144.0f}, {108.0f, 44.0f, 76.0f},
            {126.0f, 40.0f, -64.0f}, {4.0f, 48.0f, -132.0f}, {-104.0f, 44.0f, -74.0f}};
    } else if (index == 3) {
        // Alien Twin Moons
        s.name = "Alien Twin Moons";
        s.terrain.seed = 53;
        s.terrain.octaves = 6;
        s.terrain.frequency = 0.012f;
        s.terrain.height = 46.0f;
        s.terrain.offset = 0.34f;
        s.terrain.ridge = 0.55f;
        s.terrain.warp = 0.50f;
        s.terrain.extent = 320.0f;
        s.terrain.colorLow = {0.05f, 0.13f, 0.13f};
        s.terrain.colorMid = {0.09f, 0.34f, 0.27f};
        s.terrain.colorHigh = {0.26f, 0.45f, 0.27f};
        s.terrain.colorPeak = {0.70f, 0.88f, 0.52f};
        s.terrain.texScale = 0.09f;
        s.terrain.colorVariation = 0.32f;
        s.terrain.specular = 0.12f;
        s.terrain.shininess = 50.0f;

        s.water.enabled = true;
        s.water.level = 0.0f;
        s.water.color = {0.07f, 0.02f, 0.16f};
        s.water.reflectivity = 0.82f;
        s.water.transparency = 0.28f;
        s.water.underwaterTint = {0.36f, 0.18f, 0.78f};
        s.water.rippleScale = 1.1f;
        s.water.rippleAmp = 0.11f;
        s.water.specular = 1.1f;
        s.water.shininess = 200.0f;
        s.water.depthAbsorb = 0.18f;
        s.water.glow = {0.02f, 0.005f, 0.05f};

        s.sky.zenith = {0.035f, 0.015f, 0.14f};
        s.sky.horizon = {0.62f, 0.12f, 0.38f};
        s.sky.ground = {0.08f, 0.04f, 0.12f};
        s.sky.sunColor = {1.00f, 0.34f, 0.58f};
        s.sky.sunAzimuth = 245.0f;
        s.sky.sunElevation = 14.0f;
        s.sky.sunSize = 1.7f;
        s.sky.sunGlow = 0.70f;
        s.sky.glowPower = 38.0f;
        s.sky.moonEnabled = true;
        s.sky.moonAzimuth = 80.0f;
        s.sky.moonElevation = 34.0f;
        s.sky.moonSize = 2.6f;
        s.sky.moonColor = {0.30f, 0.68f, 0.86f};
        s.sky.cloudLight = {0.78f, 0.24f, 0.58f};
        s.sky.cloudDark = {0.08f, 0.03f, 0.16f};
        s.sky.cloudCover = 0.50f;
        s.sky.cloudScale = 1.3f;
        s.sky.cloudSharp = 0.22f;
        s.sky.cloudSpeed = 0.03f;
        s.sky.hazeColor = {0.34f, 0.10f, 0.32f};
        s.sky.hazeDensity = 0.0012f;
        s.sky.hazeMax = 0.72f;
        s.sky.ambient = 0.35f;

        s.camera.pos = {78.0f, 30.0f, 130.0f};
        s.camera.target = {0.0f, 11.0f, 0.0f};
        s.camera.fov = 56.0f;

        Material ringMat = matMirror({0.42f, 0.45f, 0.52f}, {0.70f, 0.82f, 1.00f}, 0.72f);
        ringMat.tex = (int)TexType::Ridged;
        ringMat.texScale = 0.16f;
        Material obsidian = matSimple({0.12f, 0.08f, 0.16f}, {0.04f, 0.06f, 0.08f}, (int)TexType::Granite, 0.12f, 2.4f);
        obsidian.specular = 0.35f;
        Primitive p1 = makePrim(PrimType::Cylinder, {0.0f, 34.0f, -10.0f}, {12.0f, 1.4f, 12.0f}, ringMat, 0, PrimOp::Add, {24, 10, 18}, "Floating Ring");
        Primitive p2 = makePrim(PrimType::Cylinder, {0.0f, 34.0f, -10.0f}, {8.0f, 2.4f, 8.0f}, ringMat, 0, PrimOp::Subtract, {24, 10, 18}, "Floating Ring Hole");
        Material glassP = matGlass({0.55f, 0.35f, 0.95f}, 1.45f, 0.16f);
        Material mirrorT = matMirror({0.25f, 0.72f, 0.60f}, {0.60f, 1.00f, 0.85f}, 0.86f);
        Primitive p3 = makePrim(PrimType::Sphere, {-36.0f, 21.0f, 16.0f}, {8.0f, 8.0f, 8.0f}, glassP, 1, PrimOp::Add, {0, 0, 0}, "Alien Glass Orb");
        Primitive p4 = makePrim(PrimType::Sphere, {32.0f, 25.0f, 26.0f}, {6.5f, 6.5f, 6.5f}, mirrorT, 2, PrimOp::Add, {0, 0, 0}, "Teal Mirror Orb");
        Primitive p5 = makePrim(PrimType::Cylinder, {56.0f, 12.0f, -26.0f}, {6.0f, 20.0f, 6.0f}, obsidian, 3, PrimOp::Add, {0, 0, 0}, "Alien Spire");
        Primitive p6 = makePrim(PrimType::Cone, {56.0f, 38.0f, -26.0f}, {8.5f, 10.0f, 8.5f}, obsidian, 3, PrimOp::Add, {0, 0, 0}, "Alien Spire Tip");
        Primitive p7 = makePrim(PrimType::Sphere, {56.0f, 26.0f, -26.0f}, {4.5f, 4.5f, 4.5f}, obsidian, 3, PrimOp::Subtract, {0, 0, 0}, "Alien Spire Notch");
        s.prims = {p1, p2, p3, p4, p5, p6, p7};

        s.anim.mode = AnimMode::Turntable;
        s.anim.speed = 0.085f;
        s.anim.center = {0.0f, 11.0f, 0.0f};
        s.anim.radius = 132.0f;
        s.anim.height = 32.0f;
        s.anim.bob = 5.0f;
        s.anim.baseAngle = 0.55f;
    } else if (index == 4) {
        // Island Archipelago
        s.name = "Island Archipelago";
        s.terrain.seed = 67;
        s.terrain.octaves = 6;
        s.terrain.frequency = 0.016f;
        s.terrain.height = 55.0f;
        s.terrain.offset = 0.345f;
        s.terrain.ridge = 0.30f;
        s.terrain.warp = 0.50f;
        s.terrain.island = 0.22f;
        s.terrain.extent = 340.0f;
        s.terrain.colorLow = {0.62f, 0.48f, 0.24f};
        s.terrain.colorMid = {0.18f, 0.30f, 0.08f};
        s.terrain.colorHigh = {0.28f, 0.22f, 0.12f};
        s.terrain.colorPeak = {0.62f, 0.52f, 0.36f};
        s.terrain.texScale = 0.08f;
        s.terrain.colorVariation = 0.30f;
        s.terrain.specular = 0.03f;

        s.water.enabled = true;
        s.water.level = 0.0f;
        s.water.color = {0.015f, 0.22f, 0.26f};
        s.water.reflectivity = 0.82f;
        s.water.transparency = 0.42f;
        s.water.underwaterTint = {0.18f, 0.72f, 0.68f};
        s.water.rippleScale = 1.2f;
        s.water.rippleAmp = 0.095f;
        s.water.specular = 1.2f;
        s.water.shininess = 230.0f;
        s.water.depthAbsorb = 0.22f;

        s.sky.zenith = {0.05f, 0.24f, 0.62f};
        s.sky.horizon = {0.98f, 0.48f, 0.16f};
        s.sky.ground = {0.10f, 0.16f, 0.18f};
        s.sky.sunColor = {1.00f, 0.64f, 0.26f};
        s.sky.sunAzimuth = 190.0f;
        s.sky.sunElevation = 5.5f;
        s.sky.sunSize = 1.5f;
        s.sky.sunGlow = 0.90f;
        s.sky.glowPower = 34.0f;
        s.sky.cloudLight = {1.00f, 0.68f, 0.36f};
        s.sky.cloudDark = {0.18f, 0.14f, 0.28f};
        s.sky.cloudCover = 0.52f;
        s.sky.cloudScale = 1.1f;
        s.sky.cloudSharp = 0.22f;
        s.sky.cloudSpeed = 0.022f;
        s.sky.hazeColor = {0.86f, 0.48f, 0.24f};
        s.sky.hazeDensity = 0.0010f;
        s.sky.hazeMax = 0.68f;
        s.sky.ambient = 0.32f;

        s.camera.pos = {-72.0f, 36.0f, 112.0f};
        s.camera.target = {0.0f, 10.0f, -4.0f};
        s.camera.fov = 56.0f;

        Material glass = matGlass({0.50f, 0.90f, 1.00f}, 1.42f, 0.15f);
        Material copper = matMirror({0.86f, 0.50f, 0.22f}, {1.00f, 0.78f, 0.50f}, 0.86f);
        Material white = matSimple({0.72f, 0.72f, 0.68f}, {0.38f, 0.38f, 0.34f}, (int)TexType::Mottled, 0.12f, 2.0f);
        white.specular = 0.18f;
        Material red = matSimple({0.55f, 0.08f, 0.04f}, {0.22f, 0.03f, 0.02f}, (int)TexType::Wood, 0.14f, 2.2f);
        red.specular = 0.20f;
        Primitive p1 = makePrim(PrimType::Sphere, {18.0f, 11.0f, 10.0f}, {8.5f, 8.5f, 8.5f}, glass, 0, PrimOp::Add, {0, 0, 0}, "Sea Glass Orb");
        Primitive p2 = makePrim(PrimType::Sphere, {-26.0f, 9.0f, 20.0f}, {6.5f, 6.5f, 6.5f}, copper, 1, PrimOp::Add, {0, 0, 0}, "Copper Buoy");
        Primitive p3 = makePrim(PrimType::Cylinder, {52.0f, 12.0f, -18.0f}, {5.0f, 16.0f, 5.0f}, white, 2, PrimOp::Add, {0, 0, 0}, "Lighthouse");
        Primitive p4 = makePrim(PrimType::Cone, {52.0f, 31.0f, -18.0f}, {7.5f, 8.0f, 7.5f}, red, 2, PrimOp::Add, {0, 0, 0}, "Lighthouse Roof");
        Primitive p5 = makePrim(PrimType::Sphere, {52.0f, 25.0f, -18.0f}, {3.2f, 3.2f, 3.2f}, white, 2, PrimOp::Subtract, {0, 0, 0}, "Lighthouse Window");
        s.prims = {p1, p2, p3, p4, p5};

        s.anim.mode = AnimMode::Flythrough;
        s.anim.speed = 0.052f;
        s.anim.lookTarget = {0.0f, 10.0f, 0.0f};
        s.anim.path = {
            {-86.0f, 44.0f, 120.0f}, {-28.0f, 38.0f, 132.0f}, {66.0f, 42.0f, 112.0f},
            {122.0f, 35.0f, 36.0f}, {58.0f, 37.0f, -104.0f}, {-64.0f, 43.0f, -122.0f}};
    } else if (index == 5) {
        // Frozen Tundra
        s.name = "Frozen Tundra";
        s.terrain.seed = 71;
        s.terrain.octaves = 7;
        s.terrain.frequency = 0.012f;
        s.terrain.height = 46.0f;
        s.terrain.offset = 0.35f;
        s.terrain.ridge = 0.55f;
        s.terrain.warp = 0.40f;
        s.terrain.extent = 320.0f;
        s.terrain.colorLow = {0.05f, 0.12f, 0.22f};
        s.terrain.colorMid = {0.14f, 0.30f, 0.44f};
        s.terrain.colorHigh = {0.46f, 0.64f, 0.80f};
        s.terrain.colorPeak = {0.96f, 0.98f, 1.00f};
        s.terrain.texScale = 0.09f;
        s.terrain.colorVariation = 0.22f;
        s.terrain.specular = 0.20f;
        s.terrain.shininess = 70.0f;

        s.water.enabled = true;
        s.water.level = 0.0f;
        s.water.color = {0.02f, 0.10f, 0.22f};
        s.water.reflectivity = 0.90f;
        s.water.transparency = 0.32f;
        s.water.underwaterTint = {0.20f, 0.55f, 0.82f};
        s.water.rippleScale = 1.5f;
        s.water.rippleAmp = 0.045f;
        s.water.specular = 1.3f;
        s.water.shininess = 300.0f;
        s.water.depthAbsorb = 0.20f;

        s.sky.zenith = {0.05f, 0.18f, 0.48f};
        s.sky.horizon = {0.62f, 0.78f, 0.94f};
        s.sky.ground = {0.16f, 0.24f, 0.36f};
        s.sky.sunColor = {0.72f, 0.86f, 1.00f};
        s.sky.sunAzimuth = 130.0f;
        s.sky.sunElevation = 11.0f;
        s.sky.sunSize = 1.2f;
        s.sky.sunGlow = 0.50f;
        s.sky.glowPower = 48.0f;
        s.sky.cloudLight = {0.88f, 0.94f, 1.00f};
        s.sky.cloudDark = {0.30f, 0.40f, 0.55f};
        s.sky.cloudCover = 0.46f;
        s.sky.cloudScale = 1.0f;
        s.sky.cloudSharp = 0.25f;
        s.sky.cloudSpeed = 0.02f;
        s.sky.hazeColor = {0.62f, 0.76f, 0.92f};
        s.sky.hazeDensity = 0.0008f;
        s.sky.hazeMax = 0.55f;
        s.sky.ambient = 0.38f;

        s.camera.pos = {95.0f, 34.0f, 122.0f};
        s.camera.target = {0.0f, 10.0f, -5.0f};
        s.camera.fov = 54.0f;

        Material glass = matGlass({0.42f, 0.85f, 1.00f}, 1.48f, 0.12f);
        Material chrome = matMirror({0.62f, 0.78f, 0.95f}, {0.75f, 0.90f, 1.00f}, 0.90f);
        Material ice = matSimple({0.78f, 0.94f, 1.00f}, {0.24f, 0.52f, 0.82f}, (int)TexType::Strata, 0.10f, 2.2f);
        ice.specular = 0.6f;
        ice.shininess = 120.0f;
        Primitive p1 = makePrim(PrimType::Box, {-22.0f, 11.0f, 12.0f}, {8.0f, 8.0f, 8.0f}, glass, 0, PrimOp::Add, {12, 26, 8}, "Glass Ice Cube");
        Primitive p1b = makePrim(PrimType::Box, {-22.0f, 11.0f, 12.0f}, {9.0f, 9.0f, 9.0f}, glass, 0, PrimOp::Intersect, {50, 20, 40}, "Glass Ice Crystal Cut");
        Primitive p2 = makePrim(PrimType::Sphere, {0.0f, 10.0f, 28.0f}, {7.0f, 7.0f, 7.0f}, chrome, 1, PrimOp::Add, {0, 0, 0}, "Chrome Sphere");
        Primitive p3 = makePrim(PrimType::Cone, {42.0f, 21.0f, -20.0f}, {9.0f, 21.0f, 9.0f}, ice, 2, PrimOp::Add, {0, 0, 0}, "Ice Spire A");
        Primitive p4 = makePrim(PrimType::Cone, {28.0f, 16.0f, -29.0f}, {6.0f, 16.0f, 6.0f}, ice, 2, PrimOp::Add, {0, 0, 0}, "Ice Spire B");
        Primitive p5 = makePrim(PrimType::Cone, {55.0f, 14.0f, -10.0f}, {5.0f, 13.0f, 5.0f}, ice, 2, PrimOp::Add, {0, 0, 0}, "Ice Spire C");
        s.prims = {p1, p1b, p2, p3, p4, p5};

        s.anim.mode = AnimMode::Turntable;
        s.anim.speed = 0.10f;
        s.anim.center = {0.0f, 8.0f, 0.0f};
        s.anim.radius = 124.0f;
        s.anim.height = 28.0f;
        s.anim.bob = 4.0f;
        s.anim.baseAngle = 0.65f;
    } else if (index == 6) {
        // Volcanic Rift
        s.name = "Volcanic Rift";
        s.terrain.seed = 89;
        s.terrain.octaves = 7;
        s.terrain.frequency = 0.0115f;
        s.terrain.height = 60.0f;
        s.terrain.offset = 0.28f;
        s.terrain.ridge = 0.70f;
        s.terrain.warp = 0.58f;
        s.terrain.island = 0.0f;
        s.terrain.extent = 320.0f;
        s.terrain.colorLow = {0.06f, 0.03f, 0.025f};
        s.terrain.colorMid = {0.16f, 0.07f, 0.045f};
        s.terrain.colorHigh = {0.32f, 0.14f, 0.075f};
        s.terrain.colorPeak = {0.70f, 0.32f, 0.14f};
        s.terrain.texScale = 0.09f;
        s.terrain.colorVariation = 0.38f;
        s.terrain.specular = 0.20f;

        s.water.enabled = true;
        s.water.level = 0.0f;
        s.water.color = {0.16f, 0.018f, 0.004f};
        s.water.reflectivity = 0.50f;
        s.water.transparency = 0.02f;
        s.water.underwaterTint = {1.00f, 0.25f, 0.05f};
        s.water.rippleScale = 1.15f;
        s.water.rippleAmp = 0.09f;
        s.water.specular = 0.80f;
        s.water.shininess = 130.0f;
        s.water.depthAbsorb = 0.35f;
        s.water.glow = {0.10f, 0.013f, 0.0016f};

        s.sky.zenith = {0.012f, 0.006f, 0.010f};
        s.sky.horizon = {0.44f, 0.052f, 0.010f};
        s.sky.ground = {0.026f, 0.010f, 0.007f};
        s.sky.sunColor = {1.00f, 0.30f, 0.08f};
        s.sky.sunAzimuth = 210.0f;
        s.sky.sunElevation = 11.0f;
        s.sky.sunSize = 1.4f;
        s.sky.sunGlow = 0.72f;
        s.sky.glowPower = 30.0f;
        s.sky.cloudLight = {0.62f, 0.12f, 0.020f};
        s.sky.cloudDark = {0.020f, 0.010f, 0.013f};
        s.sky.cloudCover = 0.74f;
        s.sky.cloudScale = 1.30f;
        s.sky.cloudSharp = 0.16f;
        s.sky.cloudSpeed = 0.045f;
        s.sky.cloudOpacity = 0.97f;
        s.sky.cloudOctaves = 6;
        s.sky.hazeColor = {0.28f, 0.045f, 0.012f};
        s.sky.hazeDensity = 0.0010f;
        s.sky.hazeMax = 0.55f;
        s.sky.ambient = 0.30f;

        s.camera.pos = {-78.0f, 46.0f, 120.0f};
        s.camera.target = {0.0f, 8.0f, -5.0f};
        s.camera.fov = 60.0f;

        Material lava = matSimple({0.95f, 0.20f, 0.015f}, {0.25f, 0.03f, 0.004f}, (int)TexType::Granite, 0.16f, 2.4f);
        lava.glow = {0.80f, 0.16f, 0.012f};
        lava.specular = 0.25f;
        Material basalt = matSimple({0.10f, 0.05f, 0.04f}, {0.02f, 0.012f, 0.010f}, (int)TexType::Strata, 0.12f, 3.0f);
        basalt.specular = 0.16f;
        Material obsidian = matMirror({0.03f, 0.025f, 0.03f}, {0.85f, 0.42f, 0.28f}, 0.80f);
        Primitive p1 = makePrim(PrimType::Sphere, {-24.0f, 14.0f, 16.0f}, {6.5f, 6.5f, 6.5f}, lava, 0, PrimOp::Add, {0, 0, 0}, "Lava Bomb");
        Primitive p2 = makePrim(PrimType::Sphere, {18.0f, 15.0f, 26.0f}, {4.6f, 4.6f, 4.6f}, lava, 1, PrimOp::Add, {0, 0, 0}, "Lava Bomb Small");
        Primitive p3 = makePrim(PrimType::Box, {30.0f, 28.0f, -24.0f}, {8.0f, 28.0f, 8.0f}, basalt, 2, PrimOp::Add, {0, 0, 9}, "Broken Obelisk");
        Primitive p4 = makePrim(PrimType::Sphere, {30.0f, 40.0f, -24.0f}, {10.0f, 10.0f, 10.0f}, basalt, 2, PrimOp::Subtract, {0, 0, 9}, "Obelisk Bite");
        Primitive p5 = makePrim(PrimType::Sphere, {28.0f, 27.0f, -24.0f}, {4.0f, 7.0f, 4.0f}, basalt, 2, PrimOp::Subtract, {0, 0, 9}, "Obelisk Window");
        Primitive p6 = makePrim(PrimType::Sphere, {50.0f, 18.0f, 12.0f}, {5.5f, 5.5f, 5.5f}, obsidian, 3, PrimOp::Add, {0, 0, 0}, "Obsidian Orb");
        s.prims = {p1, p2, p3, p4, p5, p6};

        s.anim.mode = AnimMode::Flythrough;
        s.anim.speed = 0.055f;
        s.anim.lookTarget = {0.0f, 10.0f, -4.0f};
        s.anim.path = {
            {-86.0f, 46.0f, 118.0f}, {-20.0f, 42.0f, 122.0f}, {85.0f, 44.0f, 75.0f},
            {95.0f, 38.0f, -55.0f}, {4.0f, 46.0f, -118.0f}, {-88.0f, 42.0f, -72.0f}};
    } else {
        // Floating Monoliths
        s.name = "Floating Monoliths";
        s.terrain.seed = 101;
        s.terrain.octaves = 6;
        s.terrain.frequency = 0.011f;
        s.terrain.height = 46.0f;
        s.terrain.offset = 0.33f;
        s.terrain.ridge = 0.30f;
        s.terrain.warp = 0.50f;
        s.terrain.terrace = 5.0f;
        s.terrain.extent = 320.0f;
        s.terrain.colorLow = {0.26f, 0.17f, 0.08f};
        s.terrain.colorMid = {0.54f, 0.35f, 0.16f};
        s.terrain.colorHigh = {0.66f, 0.44f, 0.20f};
        s.terrain.colorPeak = {0.88f, 0.72f, 0.44f};
        s.terrain.texScale = 0.07f;
        s.terrain.colorVariation = 0.30f;
        s.terrain.specular = 0.07f;

        s.water.enabled = true;
        s.water.level = 0.0f;
        s.water.color = {0.02f, 0.12f, 0.16f};
        s.water.reflectivity = 0.88f;
        s.water.transparency = 0.28f;
        s.water.underwaterTint = {0.24f, 0.58f, 0.62f};
        s.water.rippleScale = 1.05f;
        s.water.rippleAmp = 0.065f;
        s.water.specular = 1.1f;
        s.water.shininess = 220.0f;
        s.water.depthAbsorb = 0.17f;

        s.sky.zenith = {0.04f, 0.20f, 0.58f};
        s.sky.horizon = {0.58f, 0.78f, 0.94f};
        s.sky.ground = {0.12f, 0.18f, 0.22f};
        s.sky.sunColor = {1.00f, 0.90f, 0.72f};
        s.sky.sunAzimuth = 160.0f;
        s.sky.sunElevation = 32.0f;
        s.sky.sunSize = 1.1f;
        s.sky.sunGlow = 0.65f;
        s.sky.glowPower = 56.0f;
        s.sky.cloudLight = {1.00f, 0.97f, 0.90f};
        s.sky.cloudDark = {0.22f, 0.28f, 0.42f};
        s.sky.cloudCover = 0.58f;
        s.sky.cloudScale = 1.20f;
        s.sky.cloudSharp = 0.17f;
        s.sky.cloudSpeed = 0.022f;
        s.sky.cloudOpacity = 0.98f;
        s.sky.hazeColor = {0.56f, 0.70f, 0.86f};
        s.sky.hazeDensity = 0.0008f;
        s.sky.hazeMax = 0.58f;
        s.sky.ambient = 0.40f;

        s.camera.pos = {102.0f, 58.0f, 142.0f};
        s.camera.target = {0.0f, 36.0f, -3.0f};
        s.camera.fov = 56.0f;

        Material quartz = matSimple({0.76f, 0.64f, 0.46f}, {0.26f, 0.20f, 0.14f}, (int)TexType::Marble, 0.12f, 2.8f);
        quartz.specular = 0.30f;
        Material sandstone = matSimple({0.56f, 0.38f, 0.18f}, {0.22f, 0.13f, 0.05f}, (int)TexType::Strata, 0.11f, 3.0f);
        sandstone.specular = 0.14f;
        Material mirror = matMirror({0.60f, 0.74f, 0.86f}, {0.75f, 0.90f, 1.00f}, 0.88f);
        Material glass = matGlass({0.55f, 0.85f, 1.00f}, 1.45f, 0.20f);
        Primitive p1 = makePrim(PrimType::Box, {-32.0f, 66.0f, 0.0f}, {9.0f, 20.0f, 7.0f}, quartz, 0, PrimOp::Add, {8, 18, 5}, "Floating Monolith A");
        Primitive p2 = makePrim(PrimType::Box, {-32.0f, 78.0f, 0.0f}, {4.0f, 5.0f, 4.0f}, quartz, 0, PrimOp::Subtract, {8, 18, 5}, "Monolith A Crown Cut");
        Primitive p3 = makePrim(PrimType::Box, {-32.0f, 54.0f, 0.0f}, {12.0f, 4.0f, 10.0f}, quartz, 0, PrimOp::Add, {8, 18, 5}, "Monolith A Base");
        Primitive p4 = makePrim(PrimType::Cylinder, {30.0f, 70.0f, -10.0f}, {10.0f, 23.0f, 10.0f}, sandstone, 1, PrimOp::Add, {12, 0, -6}, "Hollow Monolith B");
        Primitive p5 = makePrim(PrimType::Cylinder, {30.0f, 70.0f, -10.0f}, {6.0f, 26.0f, 6.0f}, sandstone, 1, PrimOp::Subtract, {12, 0, -6}, "Hollow Monolith Bore");
        Primitive p6 = makePrim(PrimType::Sphere, {2.0f, 42.0f, 28.0f}, {8.0f, 8.0f, 8.0f}, mirror, 2, PrimOp::Add, {0, 0, 0}, "Mirror Orb");
        Primitive p7 = makePrim(PrimType::Sphere, {-6.0f, 53.0f, -26.0f}, {6.0f, 6.0f, 6.0f}, glass, 3, PrimOp::Add, {0, 0, 0}, "Glass Orb");
        s.prims = {p1, p2, p3, p4, p5, p6, p7};

        s.anim.mode = AnimMode::Turntable;
        s.anim.speed = 0.085f;
        s.anim.center = {0.0f, 32.0f, 0.0f};
        s.anim.radius = 140.0f;
        s.anim.height = 52.0f;
        s.anim.bob = 6.0f;
        s.anim.baseAngle = 0.66f;
    }
    return s;
}

// ---------------------------------------------------------------------------
// Scene serialization (simple human-readable key=value text format)
// ---------------------------------------------------------------------------

static std::string trimStr(const std::string& v) {
    size_t a = 0, b = v.size();
    while (a < b && (v[a] == ' ' || v[a] == '\t' || v[a] == '\r' || v[a] == '\n')) ++a;
    while (b > a && (v[b - 1] == ' ' || v[b - 1] == '\t' || v[b - 1] == '\r' || v[b - 1] == '\n')) --b;
    return v.substr(a, b - a);
}

static void putF(std::ostream& os, const std::string& k, float v) {
    os << k << '=' << std::setprecision(8) << v << '\n';
}
static void putI(std::ostream& os, const std::string& k, int v) { os << k << '=' << v << '\n'; }
static void putB(std::ostream& os, const std::string& k, bool v) { os << k << '=' << (v ? 1 : 0) << '\n'; }
static void putV(std::ostream& os, const std::string& k, const Vec3& v) {
    os << k << '=' << std::setprecision(8) << v.x << ' ' << v.y << ' ' << v.z << '\n';
}
static void putS(std::ostream& os, const std::string& k, const std::string& v) { os << k << '=' << v << '\n'; }

static void putMaterial(std::ostream& os, const std::string& p, const Material& m) {
    putV(os, p + "color1", m.color1);
    putV(os, p + "color2", m.color2);
    putI(os, p + "tex", m.tex);
    putF(os, p + "texScale", m.texScale);
    putF(os, p + "texAmp", m.texAmp);
    putF(os, p + "texContrast", m.texContrast);
    putF(os, p + "diffuse", m.diffuse);
    putF(os, p + "ambient", m.ambient);
    putF(os, p + "specular", m.specular);
    putF(os, p + "shininess", m.shininess);
    putV(os, p + "specColor", m.specColor);
    putF(os, p + "reflectivity", m.reflectivity);
    putV(os, p + "reflectTint", m.reflectTint);
    putF(os, p + "transparency", m.transparency);
    putV(os, p + "refractTint", m.refractTint);
    putF(os, p + "ior", m.ior);
    putV(os, p + "glow", m.glow);
    putF(os, p + "bump", m.bump);
    putF(os, p + "seedOffset", m.seedOffset);
}

bool saveScene(const Scene& s, const std::string& path) {
    std::ofstream os(path);
    if (!os) return false;
    os << "THRYCE 1\n";
    putS(os, "name", s.name);
    putI(os, "maxDepth", s.maxDepth);
    putF(os, "exposure", s.exposure);

    const TerrainParams& t = s.terrain;
    putB(os, "terrain.enabled", t.enabled);
    putI(os, "terrain.seed", t.seed);
    putI(os, "terrain.octaves", t.octaves);
    putF(os, "terrain.frequency", t.frequency);
    putF(os, "terrain.lacunarity", t.lacunarity);
    putF(os, "terrain.gain", t.gain);
    putF(os, "terrain.height", t.height);
    putF(os, "terrain.offset", t.offset);
    putF(os, "terrain.ridge", t.ridge);
    putF(os, "terrain.warp", t.warp);
    putF(os, "terrain.terrace", t.terrace);
    putF(os, "terrain.island", t.island);
    putF(os, "terrain.baseLevel", t.baseLevel);
    putI(os, "terrain.res", t.res);
    putF(os, "terrain.extent", t.extent);
    putV(os, "terrain.colorLow", t.colorLow);
    putV(os, "terrain.colorMid", t.colorMid);
    putV(os, "terrain.colorHigh", t.colorHigh);
    putV(os, "terrain.colorPeak", t.colorPeak);
    putF(os, "terrain.texScale", t.texScale);
    putF(os, "terrain.colorVariation", t.colorVariation);
    putF(os, "terrain.specular", t.specular);
    putF(os, "terrain.shininess", t.shininess);

    const SkyParams& k = s.sky;
    putV(os, "sky.zenith", k.zenith);
    putV(os, "sky.horizon", k.horizon);
    putV(os, "sky.ground", k.ground);
    putV(os, "sky.sunColor", k.sunColor);
    putF(os, "sky.sunAzimuth", k.sunAzimuth);
    putF(os, "sky.sunElevation", k.sunElevation);
    putF(os, "sky.sunSize", k.sunSize);
    putF(os, "sky.sunGlow", k.sunGlow);
    putF(os, "sky.glowPower", k.glowPower);
    putB(os, "sky.moonEnabled", k.moonEnabled);
    putF(os, "sky.moonAzimuth", k.moonAzimuth);
    putF(os, "sky.moonElevation", k.moonElevation);
    putF(os, "sky.moonSize", k.moonSize);
    putV(os, "sky.moonColor", k.moonColor);
    putV(os, "sky.cloudLight", k.cloudLight);
    putV(os, "sky.cloudDark", k.cloudDark);
    putB(os, "sky.clouds", k.clouds);
    putF(os, "sky.cloudCover", k.cloudCover);
    putF(os, "sky.cloudScale", k.cloudScale);
    putF(os, "sky.cloudSharp", k.cloudSharp);
    putF(os, "sky.cloudSpeed", k.cloudSpeed);
    putF(os, "sky.cloudOpacity", k.cloudOpacity);
    putI(os, "sky.cloudOctaves", k.cloudOctaves);
    putV(os, "sky.hazeColor", k.hazeColor);
    putF(os, "sky.hazeDensity", k.hazeDensity);
    putF(os, "sky.hazeMax", k.hazeMax);
    putF(os, "sky.ambient", k.ambient);
    putB(os, "sky.stars", k.stars);

    const WaterParams& w = s.water;
    putB(os, "water.enabled", w.enabled);
    putF(os, "water.level", w.level);
    putV(os, "water.color", w.color);
    putF(os, "water.reflectivity", w.reflectivity);
    putF(os, "water.transparency", w.transparency);
    putV(os, "water.underwaterTint", w.underwaterTint);
    putF(os, "water.rippleScale", w.rippleScale);
    putF(os, "water.rippleAmp", w.rippleAmp);
    putF(os, "water.rippleSpeed", w.rippleSpeed);
    putF(os, "water.specular", w.specular);
    putF(os, "water.shininess", w.shininess);
    putF(os, "water.depthAbsorb", w.depthAbsorb);
    putV(os, "water.glow", w.glow);

    putV(os, "camera.pos", s.camera.pos);
    putV(os, "camera.target", s.camera.target);
    putF(os, "camera.fov", s.camera.fov);

    const AnimParams& a = s.anim;
    putI(os, "anim.mode", (int)a.mode);
    putF(os, "anim.speed", a.speed);
    putV(os, "anim.center", a.center);
    putF(os, "anim.radius", a.radius);
    putF(os, "anim.height", a.height);
    putF(os, "anim.bob", a.bob);
    putF(os, "anim.baseAngle", a.baseAngle);
    putV(os, "anim.lookTarget", a.lookTarget);
    putI(os, "anim.pathCount", (int)a.path.size());
    for (size_t i = 0; i < a.path.size(); ++i) {
        putV(os, "anim.path." + std::to_string(i), a.path[i]);
    }

    putI(os, "prim.count", (int)s.prims.size());
    for (size_t i = 0; i < s.prims.size(); ++i) {
        const Primitive& pr = s.prims[i];
        std::string p = "prim." + std::to_string(i) + ".";
        putI(os, p + "type", (int)pr.type);
        putI(os, p + "op", (int)pr.op);
        putI(os, p + "group", pr.group);
        putB(os, p + "visible", pr.visible);
        putV(os, p + "pos", pr.pos);
        putV(os, p + "rot", pr.rot);
        putV(os, p + "scale", pr.scale);
        putS(os, p + "name", pr.name);
        putMaterial(os, p + "mat.", pr.mat);
    }
    return true;
}

struct Parser {
    std::map<std::string, std::string> kv;

    void getF(const std::string& k, float& out) const {
        auto it = kv.find(k);
        if (it == kv.end()) return;
        std::istringstream ss(it->second);
        float v;
        if (ss >> v) out = v;
    }
    void getI(const std::string& k, int& out) const {
        auto it = kv.find(k);
        if (it == kv.end()) return;
        std::istringstream ss(it->second);
        int v;
        if (ss >> v) out = v;
    }
    void getB(const std::string& k, bool& out) const {
        auto it = kv.find(k);
        if (it == kv.end()) return;
        std::istringstream ss(it->second);
        int v;
        if (ss >> v) out = (v != 0);
    }
    void getV(const std::string& k, Vec3& out) const {
        auto it = kv.find(k);
        if (it == kv.end()) return;
        std::istringstream ss(it->second);
        Vec3 v;
        if (ss >> v.x >> v.y >> v.z) out = v;
    }
    void getS(const std::string& k, std::string& out) const {
        auto it = kv.find(k);
        if (it == kv.end()) return;
        out = it->second;
    }
};

static void loadMaterial(const Parser& P, const std::string& p, Material& m) {
    P.getV(p + "color1", m.color1);
    P.getV(p + "color2", m.color2);
    P.getI(p + "tex", m.tex);
    P.getF(p + "texScale", m.texScale);
    P.getF(p + "texAmp", m.texAmp);
    P.getF(p + "texContrast", m.texContrast);
    P.getF(p + "diffuse", m.diffuse);
    P.getF(p + "ambient", m.ambient);
    P.getF(p + "specular", m.specular);
    P.getF(p + "shininess", m.shininess);
    P.getV(p + "specColor", m.specColor);
    P.getF(p + "reflectivity", m.reflectivity);
    P.getV(p + "reflectTint", m.reflectTint);
    P.getF(p + "transparency", m.transparency);
    P.getV(p + "refractTint", m.refractTint);
    P.getF(p + "ior", m.ior);
    P.getV(p + "glow", m.glow);
    P.getF(p + "bump", m.bump);
    P.getF(p + "seedOffset", m.seedOffset);
}

bool loadScene(Scene& s, const std::string& path) {
    std::ifstream in(path);
    if (!in) return false;
    std::string first;
    if (!std::getline(in, first) || first.rfind("THRYCE", 0) != 0) return false;
    Parser P;
    std::string line;
    while (std::getline(in, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trimStr(line.substr(0, eq));
        std::string val = trimStr(line.substr(eq + 1));
        if (!key.empty()) P.kv[key] = val;
    }

    Scene r;
    P.getS("name", r.name);
    P.getI("maxDepth", r.maxDepth);
    P.getF("exposure", r.exposure);

    TerrainParams& t = r.terrain;
    P.getB("terrain.enabled", t.enabled);
    P.getI("terrain.seed", t.seed);
    P.getI("terrain.octaves", t.octaves);
    P.getF("terrain.frequency", t.frequency);
    P.getF("terrain.lacunarity", t.lacunarity);
    P.getF("terrain.gain", t.gain);
    P.getF("terrain.height", t.height);
    P.getF("terrain.offset", t.offset);
    P.getF("terrain.ridge", t.ridge);
    P.getF("terrain.warp", t.warp);
    P.getF("terrain.terrace", t.terrace);
    P.getF("terrain.island", t.island);
    P.getF("terrain.baseLevel", t.baseLevel);
    P.getI("terrain.res", t.res);
    P.getF("terrain.extent", t.extent);
    P.getV("terrain.colorLow", t.colorLow);
    P.getV("terrain.colorMid", t.colorMid);
    P.getV("terrain.colorHigh", t.colorHigh);
    P.getV("terrain.colorPeak", t.colorPeak);
    P.getF("terrain.texScale", t.texScale);
    P.getF("terrain.colorVariation", t.colorVariation);
    P.getF("terrain.specular", t.specular);
    P.getF("terrain.shininess", t.shininess);

    SkyParams& k = r.sky;
    P.getV("sky.zenith", k.zenith);
    P.getV("sky.horizon", k.horizon);
    P.getV("sky.ground", k.ground);
    P.getV("sky.sunColor", k.sunColor);
    P.getF("sky.sunAzimuth", k.sunAzimuth);
    P.getF("sky.sunElevation", k.sunElevation);
    P.getF("sky.sunSize", k.sunSize);
    P.getF("sky.sunGlow", k.sunGlow);
    P.getF("sky.glowPower", k.glowPower);
    P.getB("sky.moonEnabled", k.moonEnabled);
    P.getF("sky.moonAzimuth", k.moonAzimuth);
    P.getF("sky.moonElevation", k.moonElevation);
    P.getF("sky.moonSize", k.moonSize);
    P.getV("sky.moonColor", k.moonColor);
    P.getV("sky.cloudLight", k.cloudLight);
    P.getV("sky.cloudDark", k.cloudDark);
    P.getB("sky.clouds", k.clouds);
    P.getF("sky.cloudCover", k.cloudCover);
    P.getF("sky.cloudScale", k.cloudScale);
    P.getF("sky.cloudSharp", k.cloudSharp);
    P.getF("sky.cloudSpeed", k.cloudSpeed);
    P.getF("sky.cloudOpacity", k.cloudOpacity);
    P.getI("sky.cloudOctaves", k.cloudOctaves);
    P.getV("sky.hazeColor", k.hazeColor);
    P.getF("sky.hazeDensity", k.hazeDensity);
    P.getF("sky.hazeMax", k.hazeMax);
    P.getF("sky.ambient", k.ambient);
    P.getB("sky.stars", k.stars);

    WaterParams& w = r.water;
    P.getB("water.enabled", w.enabled);
    P.getF("water.level", w.level);
    P.getV("water.color", w.color);
    P.getF("water.reflectivity", w.reflectivity);
    P.getF("water.transparency", w.transparency);
    P.getV("water.underwaterTint", w.underwaterTint);
    P.getF("water.rippleScale", w.rippleScale);
    P.getF("water.rippleAmp", w.rippleAmp);
    P.getF("water.rippleSpeed", w.rippleSpeed);
    P.getF("water.specular", w.specular);
    P.getF("water.shininess", w.shininess);
    P.getF("water.depthAbsorb", w.depthAbsorb);
    P.getV("water.glow", w.glow);

    P.getV("camera.pos", r.camera.pos);
    P.getV("camera.target", r.camera.target);
    P.getF("camera.fov", r.camera.fov);

    AnimParams& a = r.anim;
    int mode = (int)a.mode;
    P.getI("anim.mode", mode);
    a.mode = (AnimMode)mode;
    P.getF("anim.speed", a.speed);
    P.getV("anim.center", a.center);
    P.getF("anim.radius", a.radius);
    P.getF("anim.height", a.height);
    P.getF("anim.bob", a.bob);
    P.getF("anim.baseAngle", a.baseAngle);
    P.getV("anim.lookTarget", a.lookTarget);
    int pathCount = (int)a.path.size();
    P.getI("anim.pathCount", pathCount);
    a.path.clear();
    for (int i = 0; i < pathCount; ++i) {
        Vec3 pt{0, 30, 0};
        P.getV("anim.path." + std::to_string(i), pt);
        a.path.push_back(pt);
    }

    int primCount = (int)r.prims.size();
    P.getI("prim.count", primCount);
    r.prims.clear();
    for (int i = 0; i < primCount; ++i) {
        Primitive pr;
        std::string p = "prim." + std::to_string(i) + ".";
        int type = (int)pr.type, op = (int)pr.op;
        P.getI(p + "type", type);
        P.getI(p + "op", op);
        pr.type = (PrimType)type;
        pr.op = (PrimOp)op;
        P.getI(p + "group", pr.group);
        P.getB(p + "visible", pr.visible);
        P.getV(p + "pos", pr.pos);
        P.getV(p + "rot", pr.rot);
        P.getV(p + "scale", pr.scale);
        P.getS(p + "name", pr.name);
        loadMaterial(P, p + "mat.", pr.mat);
        r.prims.push_back(pr);
    }

    s = std::move(r);
    return true;
}
