#include "scene.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace thryce {

namespace {

int addMat(Scene& s, Material m) {
    s.materials.push_back(std::move(m));
    return static_cast<int>(s.materials.size()) - 1;
}

int addPrim(Scene& s, const std::string& name, PrimType prim, int matId,
            const Vec3& pos, const Vec3& scale, const Vec3& rotDeg = {0, 0, 0},
            bool isRoot = true, float torusMinor = 0.28f) {
    SceneNode n;
    n.name = name;
    n.prim = prim;
    n.csgOp = CSGOp::Solid;
    n.materialId = matId;
    n.isRoot = isRoot;
    n.torusMinor = torusMinor;
    n.xform.pos = pos;
    n.xform.scale = scale;
    n.xform.rotDeg = rotDeg;
    n.xform.update();
    s.nodes.push_back(std::move(n));
    return static_cast<int>(s.nodes.size()) - 1;
}

int addCSG(Scene& s, const std::string& name, CSGOp op, int childA, int childB,
           bool useCutterMat = false) {
    if (childA >= 0 && childA < static_cast<int>(s.nodes.size())) s.nodes[childA].isRoot = false;
    if (childB >= 0 && childB < static_cast<int>(s.nodes.size())) s.nodes[childB].isRoot = false;
    SceneNode n;
    n.name = name;
    n.csgOp = op;
    n.childA = childA;
    n.childB = childB;
    n.isRoot = true;
    n.useCutterMat = useCutterMat;
    n.xform.update();
    s.nodes.push_back(std::move(n));
    return static_cast<int>(s.nodes.size()) - 1;
}

Material makeChrome(const std::string& name = "Chrome") {
    Material m;
    m.name = name;
    m.colorA = {0.92f, 0.94f, 0.97f};
    m.ambient = 0.08f;
    m.diffuse = 0.14f;
    m.specular = 1.45f;
    m.shininess = 320.0f;
    m.specColor = {1.0f, 1.0f, 1.0f};
    m.reflectivity = 0.88f;
    return m;
}

Material makeGold(const std::string& name = "Gold") {
    Material m;
    m.name = name;
    m.colorA = {0.98f, 0.78f, 0.34f};
    m.ambient = 0.12f;
    m.diffuse = 0.34f;
    m.specular = 1.35f;
    m.shininess = 200.0f;
    m.specColor = {1.0f, 0.88f, 0.56f};
    m.reflectivity = 0.70f;
    return m;
}

Material makeGlass(const std::string& name, const Vec3& tint, float ior = 1.52f) {
    Material m;
    m.name = name;
    m.colorA = tint;
    m.absorbColor = tint;
    m.ambient = 0.04f;
    m.diffuse = 0.08f;
    m.specular = 1.5f;
    m.shininess = 360.0f;
    m.specColor = {1.0f, 1.0f, 1.0f};
    m.reflectivity = 0.22f;
    m.transparency = 0.76f;
    m.ior = ior;
    m.castShadow = false;
    return m;
}

Material makeMarble(const std::string& name, const Vec3& a, const Vec3& b, const Vec3& vein) {
    Material m;
    m.name = name;
    m.pattern = TexPattern::Marble;
    m.colorA = a;
    m.colorB = b;
    m.colorC = vein;
    m.scale = 0.55f;
    m.octaves = 4;
    m.turb = 1.25f;
    m.ambient = 0.18f;
    m.diffuse = 0.74f;
    m.specular = 0.42f;
    m.shininess = 64.0f;
    m.reflectivity = 0.18f;
    return m;
}

Material makeEmissive(const std::string& name, const Vec3& col, float power = 1.35f) {
    Material m;
    m.name = name;
    m.colorA = col;
    m.emissive = power;
    m.ambient = 0.2f;
    m.diffuse = 0.4f;
    m.specular = 0.6f;
    m.shininess = 64.0f;
    m.castShadow = false;
    return m;
}

} // namespace

const char* presetName(int id) {
    static const char* kNames[kPresetCount] = {
        "Alpine Mirror",
        "Crimson Mesa",
        "Emerald Lagoon",
        "Astral Spire",
        "Checkered Dream",
        "Caldera Dawn",
        "Crystal Oasis",
        "Temple of Saturn",
    };
    return (id >= 0 && id < kPresetCount) ? kNames[id] : kNames[0];
}

AABB Scene::computeNodeBounds(int idx) const {
    if (idx < 0 || idx >= static_cast<int>(nodes.size())) return {};
    const SceneNode& n = nodes[idx];
    if (n.csgOp != CSGOp::Solid) {
        AABB a = computeNodeBounds(n.childA);
        if (n.csgOp == CSGOp::Subtract) return a;
        AABB b = computeNodeBounds(n.childB);
        if (n.csgOp == CSGOp::Union) {
            if (!a.valid()) return b;
            if (!b.valid()) return a;
            a.expand(b);
            return a;
        }
        // Intersect
        if (!a.valid() || !b.valid()) return {};
        AABB r;
        r.lo = maxV(a.lo, b.lo);
        r.hi = minV(a.hi, b.hi);
        return r;
    }
    switch (n.prim) {
        case PrimType::Torus: {
            float e = 1.0f + clampf(n.torusMinor, 0.05f, 0.95f) + 0.02f;
            float ey = clampf(n.torusMinor, 0.05f, 0.95f) + 0.02f;
            return n.xform.transformBox({-e, -ey, -e}, {e, ey, e});
        }
        case PrimType::Plane:
            return {};
        default:
            return n.xform.transformBox({-1.01f, -1.01f, -1.01f}, {1.01f, 1.01f, 1.01f});
    }
}

void Scene::updateTransforms() {
    for (auto& n : nodes) n.xform.update();
    for (size_t i = 0; i < nodes.size(); ++i) {
        auto& n = nodes[i];
        n.unbounded = false;
        if (n.csgOp == CSGOp::Solid && n.prim == PrimType::Plane) {
            n.unbounded = true;
            continue;
        }
        if (n.csgOp != CSGOp::Solid) {
            bool ua = (n.childA >= 0 && nodes[n.childA].csgOp == CSGOp::Solid && nodes[n.childA].prim == PrimType::Plane);
            bool ub = (n.childB >= 0 && nodes[n.childB].csgOp == CSGOp::Solid && nodes[n.childB].prim == PrimType::Plane);
            if (ua || (n.csgOp == CSGOp::Union && ub)) { n.unbounded = true; continue; }
        }
        n.bounds = computeNodeBounds(static_cast<int>(i));
    }
}

void Scene::applyAnimationTime(float tSec) {
    time = tSec;
    float p = (animDuration > 0.01f) ? (tSec / animDuration) : 0.0f;
    float u = p - std::floor(p);
    float ang = u * kTwoPi;

    switch (presetId) {
        case 0: { // Alpine Mirror: graceful lakeside arc gazing past chrome/arch sculpture to sunset peaks
            float r = 20.5f - 4.0f * std::sin(u * kPi);
            float theta = (u - 0.5f) * 0.72f;
            cam.pos = {std::sin(theta) * r, 3.8f + 1.1f * std::sin(u * kPi), -3.5f - std::cos(theta) * r};
            cam.target = {0.0f, 3.6f + 0.4f * std::sin(u * kPi), 6.0f};
            // Gently spin orbiting gold torus & float chrome orb
            if (nodes.size() > 4) {
                nodes[4].xform.rotDeg = {28.0f + 14.0f * std::sin(ang), tSec * 36.0f, 18.0f * std::cos(ang)};
                nodes[4].xform.update();
            }
            if (nodes.size() > 3) {
                nodes[3].xform.pos.y = 3.75f + 0.35f * std::sin(ang * 2.0f);
                nodes[3].xform.update();
            }
            updateTransforms();
            break;
        }
        case 1: { // Crimson Mesa
            float theta = -0.35f + u * 0.7f;
            cam.pos = {std::sin(theta) * 21.0f, 4.6f + 1.0f * std::sin(ang), -2.0f - std::cos(theta) * 20.0f};
            cam.target = {0.0f, 4.8f, 12.0f};
            break;
        }
        case 2: { // Emerald Lagoon
            float theta = u * 0.85f - 0.42f;
            cam.pos = {std::sin(theta) * 24.0f, 6.2f + 1.2f * std::sin(ang), -4.0f - std::cos(theta) * 22.0f};
            cam.target = {0.0f, 3.2f, 10.0f};
            break;
        }
        case 3: { // Astral Spire
            float theta = -0.5f + u * 1.0f;
            cam.pos = {std::sin(theta) * 20.0f, 4.4f + 0.9f * std::sin(ang), -1.0f - std::cos(theta) * 19.0f};
            cam.target = {0.0f, 5.2f, 14.0f};
            break;
        }
        default: {
            float theta = (u - 0.5f) * 0.78f;
            cam.pos = {std::sin(theta) * 20.0f, 4.8f + 1.0f * std::sin(ang), -2.0f - std::cos(theta) * 19.0f};
            cam.target = {0.0f, 4.2f, 8.0f};
            break;
        }
    }
}

Scene createPreset(int id) {
    Scene s;
    s.presetId = std::clamp(id, 0, kPresetCount - 1);
    s.name = presetName(s.presetId);
    s.time = 0.0f;
    s.animDuration = 5.0f;

    switch (s.presetId) {
        case 0: {
            // 0: Alpine Mirror — signature 1990s Bryce sunset lake + snow peaks + CSG arch + chrome orb + gold torus
            s.description = "Classic Musgrave ridged alpine peaks reflected in a rippled lake with CSG marble arch, hovering chrome orb, gold ring, and crystal sphere.";
            s.cam.pos = {0.8f, 4.2f, -21.5f};
            s.cam.target = {0.0f, 4.1f, 8.0f};
            s.cam.fovDeg = 46.0f;

            s.sky.zenithColor = {0.04f, 0.16f, 0.56f};
            s.sky.midColor = {0.16f, 0.44f, 0.88f};
            s.sky.horizonColor = {0.96f, 0.72f, 0.54f};
            s.sky.nadirColor = {0.05f, 0.12f, 0.28f};
            s.sky.horizonPower = 7.8f;
            s.sky.sunDir = normalize({0.82f, 0.38f, 0.42f});
            s.sky.sunColor = {1.0f, 0.92f, 0.72f};
            s.sky.sunSize = 0.032f;
            s.sky.sunGlow = 0.58f;
            s.sky.sunGlowPower = 26.0f;
            s.sky.ambientLight = {0.36f, 0.44f, 0.64f};
            s.sky.hazeDensity = 0.0022f;
            s.sky.hazeColor = {0.62f, 0.76f, 0.92f};
            s.sky.hazeSunBlend = 0.35f;
            s.sky.valleyFogDensity = 0.0038f;
            s.sky.valleyFogHeight = 2.0f;
            s.sky.valleyFogFalloff = 0.65f;
            s.sky.valleyFogColor = {0.76f, 0.82f, 0.92f};
            s.sky.cloudsEnabled = true;
            s.sky.cloudHeight = 115.0f;
            s.sky.cloudScale = 0.0086f;
            s.sky.cloudCoverage = 0.28f;
            s.sky.cloudDensity = 0.96f;
            s.sky.cloudSoftness = 0.16f;
            s.sky.cloudOctaves = 5;
            s.sky.cloudColor = {1.0f, 0.95f, 0.86f};
            s.sky.cloudShadowColor = {0.24f, 0.36f, 0.66f};
            s.sky.cirrusEnabled = true;
            s.sky.cirrusDensity = 0.26f;

            s.water.enabled = true;
            s.water.level = 0.0f;
            s.water.rippleAmp = 0.038f;
            s.water.rippleFreq = 0.78f;
            s.water.rippleSpeed = 1.15f;
            s.water.reflectivity = 0.52f;
            s.water.angleBoost = 0.40f;
            s.water.transparency = 0.56f;
            s.water.shallowColor = {0.10f, 0.58f, 0.72f};
            s.water.deepColor = {0.03f, 0.14f, 0.36f};
            s.water.depthScale = 0.30f;
            s.water.foamDepth = 0.55f;
            s.water.specular = 1.45f;
            s.water.shininess = 280.0f;

            Material mTerrain;
            mTerrain.name = "Alpine Peaks";
            mTerrain.pattern = TexPattern::Alpine;
            mTerrain.colorA = {0.16f, 0.40f, 0.18f}; // rich alpine pine
            mTerrain.colorB = {0.48f, 0.44f, 0.44f}; // sunlit granite
            mTerrain.colorC = {0.98f, 0.98f, 1.0f};  // gleaming snow cap
            mTerrain.colorD = {0.18f, 0.22f, 0.32f}; // cool slate cliff
            mTerrain.ambient = 0.34f;
            mTerrain.diffuse = 0.96f;
            mTerrain.specular = 0.16f;
            mTerrain.shininess = 24.0f;
            mTerrain.shoreHeight = 0.9f;
            mTerrain.grassHeight = 7.0f;
            mTerrain.snowHeight = 11.5f;
            mTerrain.snowSlope = 0.56f;
            int idTerr = addMat(s, mTerrain);

            int idMarble = addMat(s, makeMarble("Alabaster Marble", {0.96f, 0.94f, 0.92f}, {0.50f, 0.50f, 0.58f}, {1.0f, 1.0f, 1.0f}));
            s.materials[idMarble].reflectivity = 0.12f;
            int idChrome = addMat(s, makeChrome("Mirror Chrome"));
            int idGold = addMat(s, makeGold("Polished Gold"));
            s.materials[idGold].colorA = {1.0f, 0.76f, 0.22f};
            s.materials[idGold].ambient = 0.20f;
            s.materials[idGold].diffuse = 0.58f;
            s.materials[idGold].reflectivity = 0.46f;
            int idGlass = addMat(s, makeGlass("Aqua Crystal", {0.40f, 0.90f, 1.0f}, 1.48f));
            Material mObsidian = makeMarble("Obsidian Base", {0.20f, 0.24f, 0.32f}, {0.07f, 0.10f, 0.16f}, {0.38f, 0.56f, 0.72f});
            mObsidian.reflectivity = 0.42f;
            int idObs = addMat(s, mObsidian);
            int idAmber = addMat(s, makeEmissive("Amber Beacon", {1.0f, 0.64f, 0.16f}, 0.36f));
            s.materials[idAmber].diffuse = 0.85f;
            s.materials[idAmber].specular = 0.95f;
            s.materials[idAmber].shininess = 120.0f;
            s.materials[idAmber].reflectivity = 0.18f;

            TerrainDef t;
            t.name = "Alpine Range";
            t.type = TerrainType::Ridged;
            t.seed = 42;
            t.resolution = 512;
            t.octaves = 7;
            t.lacunarity = 2.08f;
            t.gain = 0.52f;
            t.offset = 1.0f;
            t.sharpness = 2.25f;
            t.smoothPasses = 1;
            t.freq = 3.15f;
            t.heightScale = 31.0f;
            t.heightOffset = -2.2f;
            t.sizeX = 240.0f;
            t.sizeZ = 240.0f;
            t.center = {0.0f, 0.0f, 58.0f};
            t.edgeFalloff = 0.22f;
            t.basinRadius = 0.30f;
            t.basinDepth = 12.5f;
            t.basinCenter = {0.0f, 0.0f, -10.0f};
            t.materialId = idTerr;
            s.terrains.push_back(t);

            // Plinth rising out of water + CSG carved marble arch framing the sun & mountain pass
            int archA = addPrim(s, "Arch Slab", PrimType::Box, idMarble, {0.0f, 3.1f, -2.0f}, {3.8f, 3.1f, 0.90f}, {0, 0, 0}, false);
            int archB = addPrim(s, "Arch Cutout", PrimType::Cylinder, idMarble, {0.0f, 2.3f, -2.0f}, {2.2f, 1.5f, 2.2f}, {90, 0, 0}, false);
            addCSG(s, "CSG Marble Arch", CSGOp::Subtract, archA, archB);
            addPrim(s, "Obsidian Plinth", PrimType::Cylinder, idObs, {0.0f, 0.25f, -2.0f}, {5.2f, 0.45f, 3.2f});

            // Node 3: floating chrome sphere cleanly framed in front of the arch
            addPrim(s, "Chrome Orb", PrimType::Sphere, idChrome, {0.0f, 3.75f, -6.2f}, {1.28f, 1.28f, 1.28f});
            // Node 4: tilted gold orbital torus
            addPrim(s, "Gold Orbital Ring", PrimType::Torus, idGold, {0.0f, 3.75f, -6.2f}, {2.22f, 2.22f, 2.22f}, {28.0f, 22.0f, 18.0f}, true, 0.14f);

            // Flanking crystal sphere + smaller chrome pearl + cleanly hovering amber pyramid
            addPrim(s, "Crystal Sphere", PrimType::Sphere, idGlass, {-5.5f, 2.05f, -7.2f}, {1.38f, 1.38f, 1.38f});
            addPrim(s, "Obsidian Pedestal", PrimType::Cylinder, idObs, {-5.5f, 0.35f, -7.2f}, {1.25f, 0.55f, 1.25f});
            addPrim(s, "Right Pillar", PrimType::Box, idObs, {5.6f, 1.25f, -6.4f}, {0.95f, 1.45f, 0.95f}, {0, 24, 0});
            addPrim(s, "Floating Pyramid", PrimType::Pyramid, idAmber, {5.6f, 4.75f, -6.4f}, {0.92f, 1.32f, 0.92f}, {0, 35, 0});
            addPrim(s, "Small Chrome Pearl", PrimType::Sphere, idChrome, {3.5f, 1.05f, -10.8f}, {0.82f, 0.82f, 0.82f});

            s.pointLights.push_back({{5.6f, 4.9f, -6.4f}, {1.0f, 0.72f, 0.30f}, 1.4f, 22.0f, false});
            // Unshadowed cool sky-fill bounce from camera side (zero extra ray cost!)
            s.pointLights.push_back({{-42.0f, 38.0f, -55.0f}, {0.82f, 0.90f, 1.0f}, 0.85f, 240.0f, false});
            break;
        }
        case 1: {
            // 1: Crimson Mesa — terraced Monument Valley canyon + CSG geode + desert dusk
            s.description = "Terraced red-rock Musgrave mesas glowing under a fiery magenta dusk sky with a hollowed sandstone geode and desert oasis pool.";
            s.cam.pos = {-2.2f, 4.4f, -21.0f};
            s.cam.target = {0.0f, 5.2f, 14.0f};
            s.cam.fovDeg = 48.0f;

            s.sky.zenithColor = {0.16f, 0.08f, 0.30f};
            s.sky.midColor = {0.58f, 0.22f, 0.38f};
            s.sky.horizonColor = {1.0f, 0.56f, 0.26f};
            s.sky.horizonPower = 2.6f;
            s.sky.sunDir = normalize({-0.28f, 0.14f, 0.95f});
            s.sky.sunColor = {1.0f, 0.74f, 0.36f};
            s.sky.sunSize = 0.040f;
            s.sky.sunGlow = 1.05f;
            s.sky.sunGlowPower = 12.0f;
            s.sky.ambientLight = {0.42f, 0.28f, 0.30f};
            s.sky.hazeDensity = 0.0036f;
            s.sky.hazeColor = {0.82f, 0.44f, 0.30f};
            s.sky.valleyFogDensity = 0.0052f;
            s.sky.valleyFogHeight = 2.2f;
            s.sky.valleyFogFalloff = 0.55f;
            s.sky.valleyFogColor = {0.92f, 0.52f, 0.34f};
            s.sky.sunGlow = 0.72f;
            s.sky.sunGlowPower = 22.0f;
            s.sky.cloudsEnabled = true;
            s.sky.cloudColor = {1.0f, 0.76f, 0.54f};
            s.sky.cloudShadowColor = {0.36f, 0.18f, 0.34f};
            s.sky.cloudCoverage = 0.44f;

            s.water.level = 0.0f;
            s.water.rippleAmp = 0.025f;
            s.water.reflectivity = 0.52f;
            s.water.shallowColor = {0.62f, 0.38f, 0.22f};
            s.water.deepColor = {0.20f, 0.10f, 0.18f};
            s.water.foamDepth = 0.28f;

            Material mSand;
            mSand.name = "Red Sandstone";
            mSand.pattern = TexPattern::Strata;
            mSand.colorA = {0.78f, 0.36f, 0.20f};
            mSand.colorB = {0.48f, 0.19f, 0.12f};
            mSand.colorC = {0.92f, 0.62f, 0.36f};
            mSand.colorD = {0.24f, 0.11f, 0.10f};
            mSand.scale = 0.62f;
            mSand.turb = 0.65f;
            mSand.ambient = 0.22f;
            mSand.diffuse = 0.85f;
            mSand.specular = 0.08f;
            int idTerr = addMat(s, mSand);

            int idGold = addMat(s, makeGold("Desert Brass"));
            int idCore = addMat(s, makeEmissive("Solar Core", {1.0f, 0.72f, 0.22f}, 1.45f));
            int idChrome = addMat(s, makeChrome("Mirror Orb"));
            Material mStone = mSand;
            mStone.name = "Carved Sandstone";
            mStone.scale = 0.9f;
            mStone.reflectivity = 0.10f;
            int idStone = addMat(s, mStone);

            TerrainDef t;
            t.name = "Crimson Mesas";
            t.type = TerrainType::Canyon;
            t.seed = 108;
            t.resolution = 512;
            t.octaves = 6;
            t.terraceSteps = 6.5f;
            t.freq = 2.6f;
            t.heightScale = 28.0f;
            t.heightOffset = -2.0f;
            t.sizeX = 240.0f;
            t.sizeZ = 240.0f;
            t.center = {0, 0, 50.0f};
            t.basinRadius = 0.26f;
            t.basinDepth = 10.0f;
            t.basinCenter = {0, 0, -10.0f};
            t.materialId = idTerr;
            s.terrains.push_back(t);

            // Hollowed CSG geode sphere revealing glowing solar core!
            int outer = addPrim(s, "Geode Shell", PrimType::Sphere, idStone, {0.0f, 3.8f, -3.8f}, {2.8f, 2.8f, 2.8f}, {0, 0, 0}, false);
            int cutter = addPrim(s, "Geode Cut", PrimType::Sphere, idGold, {-0.8f, 4.4f, -5.8f}, {2.1f, 2.1f, 2.1f}, {0, 0, 0}, false);
            addCSG(s, "CSG Carved Geode", CSGOp::Subtract, outer, cutter, true);
            addPrim(s, "Inner Solar Core", PrimType::Sphere, idCore, {-0.15f, 3.9f, -4.1f}, {1.05f, 1.05f, 1.05f});
            addPrim(s, "Tilted Brass Ring", PrimType::Torus, idGold, {0.0f, 3.8f, -3.8f}, {3.85f, 3.85f, 3.85f}, {72, 18, -12}, true, 0.08f);
            addPrim(s, "Mesa Obelisk L", PrimType::Pyramid, idStone, {-6.2f, 2.6f, -1.5f}, {1.4f, 4.2f, 1.4f}, {0, 18, 0});
            addPrim(s, "Mesa Mirror Orb", PrimType::Sphere, idChrome, {5.5f, 2.1f, -6.5f}, {1.45f, 1.45f, 1.45f});
            s.pointLights.push_back({{-0.3f, 4.1f, -4.6f}, {1.0f, 0.68f, 0.28f}, 2.2f, 26.0f});
            break;
        }
        case 2: {
            // 2: Emerald Lagoon — tropical volcanic caldera island + glass pyramid + ringed sky planet
            s.description = "Bright tropical caldera island rising from crystalline turquoise water beneath sunlit cumulus clouds and a faint ringed planet.";
            s.cam.pos = {2.5f, 6.2f, -24.5f};
            s.cam.target = {0.0f, 3.4f, 12.0f};
            s.cam.fovDeg = 46.0f;

            s.sky.zenithColor = {0.06f, 0.26f, 0.66f};
            s.sky.midColor = {0.22f, 0.56f, 0.86f};
            s.sky.horizonColor = {0.72f, 0.88f, 0.96f};
            s.sky.horizonPower = 3.6f;
            s.sky.sunDir = normalize({0.78f, 0.44f, 0.44f});
            s.sky.sunColor = {1.0f, 0.97f, 0.86f};
            s.sky.sunGlow = 0.52f;
            s.sky.ambientLight = {0.42f, 0.48f, 0.58f};
            s.sky.hazeDensity = 0.0028f;
            s.sky.hazeColor = {0.66f, 0.86f, 0.96f};
            s.sky.valleyFogDensity = 0.003f;
            s.sky.valleyFogColor = {0.82f, 0.92f, 0.96f};
            s.sky.cloudColor = {1.0f, 0.99f, 0.96f};
            s.sky.cloudShadowColor = {0.36f, 0.52f, 0.72f};
            s.sky.cloudCoverage = 0.50f;
            s.sky.planet.enabled = true;
            s.sky.planet.dir = normalize({-0.36f, 0.28f, 0.89f});
            s.sky.planet.angularRadius = 0.11f;
            s.sky.planet.colorA = {0.56f, 0.88f, 0.86f};
            s.sky.planet.colorB = {0.26f, 0.56f, 0.68f};
            s.sky.planet.ringColorA = {0.82f, 0.96f, 0.94f};
            s.sky.planet.ringColorB = {0.42f, 0.70f, 0.76f};

            s.water.level = 0.0f;
            s.water.rippleAmp = 0.062f;
            s.water.rippleFreq = 0.68f;
            s.water.reflectivity = 0.30f;
            s.water.angleBoost = 0.44f;
            s.water.transparency = 0.84f;
            s.water.shallowColor = {0.08f, 0.80f, 0.74f};
            s.water.deepColor = {0.02f, 0.24f, 0.46f};
            s.water.depthScale = 0.26f;
            s.water.foamDepth = 0.85f;
            s.water.specular = 1.4f;
            s.water.sunColor = {1.0f, 0.98f, 0.90f};

            Material mIsl;
            mIsl.name = "Volcanic Jungle";
            mIsl.pattern = TexPattern::Alpine;
            mIsl.colorA = {0.14f, 0.48f, 0.18f};
            mIsl.colorB = {0.34f, 0.36f, 0.28f};
            mIsl.colorC = {0.54f, 0.52f, 0.46f};
            mIsl.colorD = {0.22f, 0.22f, 0.20f};
            mIsl.ambient = 0.24f;
            mIsl.diffuse = 0.88f;
            mIsl.shoreHeight = 1.4f;
            mIsl.grassHeight = 12.0f;
            mIsl.snowHeight = 32.0f;
            int idTerr = addMat(s, mIsl);
            int idGlass = addMat(s, makeGlass("Lagoon Crystal", {0.52f, 0.96f, 0.88f}, 1.50f));
            int idChrome = addMat(s, makeChrome("Silver Chrome"));
            int idMarble = addMat(s, makeMarble("Coral Marble", {0.92f, 0.90f, 0.86f}, {0.38f, 0.62f, 0.62f}, {1.0f, 1.0f, 1.0f}));

            TerrainDef t;
            t.name = "Caldera Island";
            t.type = TerrainType::CraterDunes;
            t.seed = 256;
            t.resolution = 512;
            t.octaves = 6;
            t.freq = 3.0f;
            t.heightScale = 26.0f;
            t.heightOffset = -2.2f;
            t.sizeX = 110.0f;
            t.sizeZ = 110.0f;
            t.center = {0, 0, 56.0f};
            t.edgeFalloff = 0.28f;
            t.basinRadius = 0.0f;
            t.materialId = idTerr;
            s.terrains.push_back(t);

            addPrim(s, "Crystal Pyramid", PrimType::Pyramid, idGlass, {0.0f, 2.8f, -6.2f}, {2.9f, 3.6f, 2.9f}, {0, 28, 0});
            addPrim(s, "Lagoon Ring", PrimType::Torus, idChrome, {0.0f, 4.4f, -6.2f}, {2.8f, 2.8f, 2.8f}, {18, 0, -24}, true, 0.10f);
            addPrim(s, "Pearl Orb 1", PrimType::Sphere, idChrome, {-4.8f, 1.9f, -8.8f}, {1.3f, 1.3f, 1.3f});
            addPrim(s, "Pearl Orb 2", PrimType::Sphere, idMarble, {4.6f, 1.4f, -9.2f}, {1.05f, 1.05f, 1.05f});
            break;
        }
        case 3: {
            // 3: Astral Spire — iconic 90s sci-fi starry night + giant ringed Saturn + obsidian mirror lake!
            s.description = "Deep indigo starry night crowned by a massive ringed gas giant, icy crystalline ridges, mirror-black lake, and glowing cyan portal.";
            s.cam.pos = {0.0f, 4.2f, -21.0f};
            s.cam.target = {0.0f, 5.4f, 12.0f};
            s.cam.fovDeg = 48.0f;

            s.sky.zenithColor = {0.02f, 0.02f, 0.09f};
            s.sky.midColor = {0.07f, 0.06f, 0.22f};
            s.sky.horizonColor = {0.26f, 0.16f, 0.42f};
            s.sky.nadirColor = {0.02f, 0.02f, 0.06f};
            s.sky.sunDir = normalize({0.56f, 0.28f, 0.78f});
            s.sky.sunColor = {0.82f, 0.88f, 1.0f};
            s.sky.sunSize = 0.020f;
            s.sky.sunGlow = 0.65f;
            s.sky.sunGlowPower = 20.0f;
            s.sky.ambientLight = {0.22f, 0.24f, 0.42f};
            s.sky.stars = true;
            s.sky.starDensity = 0.011f;
            s.sky.hazeDensity = 0.0028f;
            s.sky.hazeColor = {0.16f, 0.14f, 0.36f};
            s.sky.valleyFogDensity = 0.0055f;
            s.sky.valleyFogHeight = 2.6f;
            s.sky.valleyFogFalloff = 0.55f;
            s.sky.valleyFogColor = {0.26f, 0.28f, 0.58f};
            s.sky.cloudsEnabled = true;
            s.sky.cloudCoverage = 0.30f;
            s.sky.cloudColor = {0.46f, 0.48f, 0.80f};
            s.sky.cloudShadowColor = {0.06f, 0.05f, 0.18f};
            s.sky.cirrusColor = {0.48f, 0.38f, 0.78f};
            s.sky.planet.enabled = true;
            s.sky.planet.dir = normalize({0.22f, 0.26f, 0.94f});
            s.sky.planet.angularRadius = 0.16f;
            s.sky.planet.colorA = {0.72f, 0.62f, 0.94f};
            s.sky.planet.colorB = {0.24f, 0.32f, 0.66f};
            s.sky.planet.ringColorA = {0.88f, 0.82f, 0.98f};
            s.sky.planet.ringColorB = {0.38f, 0.54f, 0.86f};
            s.sky.planet.ringTiltDeg = 22.0f;

            s.water.level = 0.0f;
            s.water.rippleAmp = 0.022f;
            s.water.reflectivity = 0.68f;
            s.water.angleBoost = 0.24f;
            s.water.transparency = 0.25f;
            s.water.shallowColor = {0.06f, 0.12f, 0.28f};
            s.water.deepColor = {0.02f, 0.02f, 0.07f};
            s.water.foamDepth = 0.0f;

            Material mIce;
            mIce.name = "Astral Peaks";
            mIce.pattern = TexPattern::Alpine;
            mIce.colorA = {0.14f, 0.16f, 0.30f};
            mIce.colorB = {0.28f, 0.30f, 0.52f};
            mIce.colorC = {0.78f, 0.86f, 1.0f};
            mIce.colorD = {0.08f, 0.08f, 0.16f};
            mIce.reflectivity = 0.10f;
            mIce.snowHeight = 12.0f;
            int idTerr = addMat(s, mIce);

            int idChrome = addMat(s, makeChrome("Liquid Chrome"));
            int idCyan = addMat(s, makeEmissive("Cyan Conduit", {0.20f, 0.95f, 1.0f}, 1.45f));
            int idMag = addMat(s, makeEmissive("Magenta Core", {1.0f, 0.28f, 0.78f}, 1.4f));
            int idGlass = addMat(s, makeGlass("Void Crystal", {0.72f, 0.64f, 1.0f}, 1.62f));

            TerrainDef t;
            t.name = "Obsidian Range";
            t.type = TerrainType::Ridged;
            t.seed = 777;
            t.resolution = 512;
            t.octaves = 7;
            t.freq = 3.2f;
            t.heightScale = 30.0f;
            t.heightOffset = -2.2f;
            t.sizeX = 250.0f;
            t.sizeZ = 250.0f;
            t.center = {0, 0, 56.0f};
            t.basinRadius = 0.30f;
            t.basinDepth = 11.0f;
            t.basinCenter = {0, 0, -10.0f};
            t.materialId = idTerr;
            s.terrains.push_back(t);

            // Vertical chrome portal ring framing a glowing magenta core + cyan crystal spires
            addPrim(s, "Portal Ring", PrimType::Torus, idChrome, {0.0f, 4.2f, -4.5f}, {3.6f, 3.6f, 3.6f}, {90, 0, 0}, true, 0.13f);
            addPrim(s, "Core Orb", PrimType::Sphere, idMag, {0.0f, 4.2f, -4.5f}, {1.25f, 1.25f, 1.25f});
            addPrim(s, "Spire Left", PrimType::Cone, idCyan, {-6.2f, 3.2f, -1.5f}, {0.95f, 4.8f, 0.95f});
            addPrim(s, "Spire Right", PrimType::Cone, idCyan, {6.2f, 3.2f, -1.5f}, {0.95f, 4.8f, 0.95f});
            addPrim(s, "Astral Prism", PrimType::Sphere, idGlass, {3.8f, 1.7f, -9.2f}, {1.35f, 1.35f, 1.35f});
            s.pointLights.push_back({{0.0f, 4.2f, -4.5f}, {1.0f, 0.35f, 0.85f}, 2.4f, 26.0f});
            s.pointLights.push_back({{-6.2f, 4.8f, -1.5f}, {0.25f, 0.95f, 1.0f}, 1.8f, 22.0f});
            break;
        }
        case 4: {
            // 4: Checkered Dream — pure retro Whitted ray tracing homage!
            s.description = "Classic 90s reflective checkered marble plane, hollow CSG die, jewel-toned glass spheres, fluted columns, and stacked chrome rings.";
            s.cam.pos = {0.0f, 4.2f, -17.5f};
            s.cam.target = {0.0f, 2.8f, 2.0f};
            s.cam.fovDeg = 46.0f;

            s.sky.zenithColor = {0.06f, 0.14f, 0.42f};
            s.sky.midColor = {0.22f, 0.34f, 0.68f};
            s.sky.horizonColor = {0.90f, 0.66f, 0.82f};
            s.sky.sunDir = normalize({0.58f, 0.44f, 0.68f});
            s.sky.sunColor = {1.0f, 0.94f, 0.86f};
            s.sky.hazeDensity = 0.011f;
            s.sky.hazeColor = {0.72f, 0.62f, 0.78f};
            s.sky.valleyFogDensity = 0.0f;
            s.water.enabled = false;

            Material mCheck;
            mCheck.name = "Checkered Marble";
            mCheck.pattern = TexPattern::Checker3D;
            mCheck.colorA = {0.94f, 0.92f, 0.88f};
            mCheck.colorB = {0.08f, 0.10f, 0.16f};
            mCheck.scale = 0.42f;
            mCheck.objectSpace = false;
            mCheck.ambient = 0.16f;
            mCheck.diffuse = 0.65f;
            mCheck.specular = 0.65f;
            mCheck.shininess = 120.0f;
            mCheck.reflectivity = 0.44f;
            int idCheck = addMat(s, mCheck);
            int idChrome = addMat(s, makeChrome("Chrome"));
            int idGold = addMat(s, makeGold("Gold"));
            int idRuby = addMat(s, makeGlass("Ruby Glass", {1.0f, 0.24f, 0.30f}, 1.54f));
            int idSaph = addMat(s, makeGlass("Sapphire Glass", {0.24f, 0.56f, 1.0f}, 1.58f));
            int idEmer = addMat(s, makeGlass("Emerald Glass", {0.20f, 0.96f, 0.52f}, 1.52f));
            int idMarble = addMat(s, makeMarble("Pillar Marble", {0.92f, 0.90f, 0.88f}, {0.42f, 0.46f, 0.54f}, {1.0f, 1.0f, 1.0f}));

            addPrim(s, "Checkered Floor", PrimType::Plane, idCheck, {0, 0, 0}, {1, 1, 1});
            // Hollow CSG Cube minus Sphere!
            int b = addPrim(s, "Hollow Box", PrimType::Box, idGold, {0.0f, 2.6f, -1.5f}, {2.05f, 2.05f, 2.05f}, {14, 34, 0}, false);
            int sp = addPrim(s, "Hollow Cut", PrimType::Sphere, idChrome, {0.0f, 2.6f, -1.5f}, {2.62f, 2.62f, 2.62f}, {0, 0, 0}, false);
            addCSG(s, "CSG Hollow Die", CSGOp::Subtract, b, sp, true);
            addPrim(s, "Core Chrome", PrimType::Sphere, idChrome, {0.0f, 2.6f, -1.5f}, {1.25f, 1.25f, 1.25f});

            addPrim(s, "Ruby Sphere", PrimType::Sphere, idRuby, {-5.0f, 1.65f, -4.5f}, {1.65f, 1.65f, 1.65f});
            addPrim(s, "Sapphire Sphere", PrimType::Sphere, idSaph, {5.0f, 1.65f, -4.5f}, {1.65f, 1.65f, 1.65f});
            addPrim(s, "Emerald Sphere", PrimType::Sphere, idEmer, {-2.8f, 1.15f, -8.2f}, {1.15f, 1.15f, 1.15f});
            addPrim(s, "Gyro Ring A", PrimType::Torus, idChrome, {0.0f, 2.6f, -1.5f}, {3.3f, 3.3f, 3.3f}, {35, 20, 0}, true, 0.08f);
            addPrim(s, "Column L", PrimType::Cylinder, idMarble, {-9.0f, 4.5f, 4.5f}, {1.1f, 4.5f, 1.1f});
            addPrim(s, "Column R", PrimType::Cylinder, idMarble, {9.0f, 4.5f, 4.5f}, {1.1f, 4.5f, 1.1f});
            break;
        }
        case 5: {
            // 5: Caldera Dawn — volcanic basalt lake + molten amber spheres + crimson clouds
            s.description = "Moody basaltic volcanic caldera at sunrise with molten ember spheres, obsidian rings, and dense pink-purple sunlit clouds.";
            s.cam.pos = {0.0f, 4.8f, -22.5f};
            s.cam.target = {0.0f, 4.0f, 14.0f};
            s.cam.fovDeg = 46.0f;

            s.sky.zenithColor = {0.14f, 0.08f, 0.24f};
            s.sky.midColor = {0.54f, 0.18f, 0.34f};
            s.sky.horizonColor = {1.0f, 0.44f, 0.22f};
            s.sky.sunDir = normalize({-0.14f, 0.12f, 0.98f});
            s.sky.sunColor = {1.0f, 0.62f, 0.28f};
            s.sky.sunSize = 0.044f;
            s.sky.sunGlow = 1.1f;
            s.sky.sunGlowPower = 11.0f;
            s.sky.ambientLight = {0.34f, 0.22f, 0.28f};
            s.sky.hazeDensity = 0.0038f;
            s.sky.hazeColor = {0.64f, 0.30f, 0.26f};
            s.sky.valleyFogDensity = 0.0075f;
            s.sky.valleyFogHeight = 2.8f;
            s.sky.valleyFogFalloff = 0.50f;
            s.sky.valleyFogColor = {0.90f, 0.44f, 0.28f};
            s.sky.sunGlow = 0.76f;
            s.sky.sunGlowPower = 20.0f;
            s.sky.cloudCoverage = 0.56f;
            s.sky.cloudColor = {1.0f, 0.64f, 0.44f};
            s.sky.cloudShadowColor = {0.22f, 0.12f, 0.26f};

            s.water.level = 0.0f;
            s.water.rippleAmp = 0.036f;
            s.water.reflectivity = 0.58f;
            s.water.shallowColor = {0.42f, 0.16f, 0.10f};
            s.water.deepColor = {0.08f, 0.04f, 0.08f};
            s.water.sunColor = {1.0f, 0.64f, 0.30f};

            Material mBasalt;
            mBasalt.name = "Basalt Crag";
            mBasalt.pattern = TexPattern::Alpine;
            mBasalt.colorA = {0.22f, 0.16f, 0.14f};
            mBasalt.colorB = {0.16f, 0.14f, 0.16f};
            mBasalt.colorC = {0.44f, 0.28f, 0.24f};
            mBasalt.colorD = {0.07f, 0.06f, 0.08f};
            mBasalt.snowHeight = 19.0f;
            int idTerr = addMat(s, mBasalt);

            int idLava = addMat(s, makeEmissive("Molten Amber", {1.0f, 0.48f, 0.10f}, 1.5f));
            Material mObs = makeChrome("Dark Obsidian");
            mObs.colorA = {0.26f, 0.22f, 0.28f};
            mObs.reflectivity = 0.72f;
            int idObs = addMat(s, mObs);

            TerrainDef t;
            t.name = "Volcanic Caldera";
            t.type = TerrainType::CraterDunes;
            t.seed = 909;
            t.resolution = 512;
            t.octaves = 7;
            t.sharpness = 2.4f;
            t.freq = 3.1f;
            t.heightScale = 32.0f;
            t.heightOffset = -3.4f;
            t.sizeX = 240.0f;
            t.sizeZ = 240.0f;
            t.center = {0, 0, 44.0f};
            t.materialId = idTerr;
            s.terrains.push_back(t);

            addPrim(s, "Obsidian Halo", PrimType::Torus, idObs, {0.0f, 3.6f, -5.0f}, {3.3f, 3.3f, 3.3f}, {22, 18, -14}, true, 0.20f);
            addPrim(s, "Ember Orb", PrimType::Sphere, idLava, {0.0f, 3.6f, -5.0f}, {1.6f, 1.6f, 1.6f});
            addPrim(s, "Ember Satellite L", PrimType::Sphere, idLava, {-5.5f, 1.5f, -7.5f}, {0.85f, 0.85f, 0.85f});
            addPrim(s, "Ember Satellite R", PrimType::Sphere, idLava, {5.2f, 2.1f, -6.5f}, {0.95f, 0.95f, 0.95f});
            s.pointLights.push_back({{0.0f, 3.6f, -5.0f}, {1.0f, 0.45f, 0.14f}, 2.8f, 32.0f});
            break;
        }
        case 6: {
            // 6: Crystal Oasis — bright glacial ice canyon + Voronoi ice + translucent sapphire arches
            s.description = "Sunlit glacial canyon carved in Voronoi-cracked ice with towering sapphire glass CSG arches and sparkling cerulean water.";
            s.cam.pos = {1.8f, 4.8f, -21.5f};
            s.cam.target = {0.0f, 4.2f, 12.0f};
            s.cam.fovDeg = 46.0f;

            s.sky.zenithColor = {0.04f, 0.18f, 0.52f};
            s.sky.midColor = {0.18f, 0.48f, 0.84f};
            s.sky.horizonColor = {0.72f, 0.88f, 0.98f};
            s.sky.sunDir = normalize({0.46f, 0.36f, 0.81f});
            s.sky.sunColor = {1.0f, 0.98f, 0.90f};
            s.sky.sunGlow = 0.45f;
            s.sky.sunGlowPower = 26.0f;
            s.sky.ambientLight = {0.32f, 0.42f, 0.58f};
            s.sky.hazeDensity = 0.0028f;
            s.sky.hazeColor = {0.66f, 0.84f, 0.98f};
            s.sky.valleyFogDensity = 0.0045f;
            s.sky.valleyFogHeight = 2.2f;
            s.sky.valleyFogFalloff = 0.58f;
            s.sky.valleyFogColor = {0.82f, 0.92f, 1.0f};
            s.sky.cloudColor = {1.0f, 1.0f, 1.0f};
            s.sky.cloudShadowColor = {0.38f, 0.54f, 0.78f};

            s.water.level = 0.0f;
            s.water.rippleAmp = 0.038f;
            s.water.reflectivity = 0.50f;
            s.water.shallowColor = {0.16f, 0.74f, 0.96f};
            s.water.deepColor = {0.04f, 0.18f, 0.46f};
            s.water.foamDepth = 0.65f;

            Material mGlacier;
            mGlacier.name = "Glacial Ice";
            mGlacier.pattern = TexPattern::Voronoi;
            mGlacier.colorA = {0.86f, 0.94f, 1.0f};
            mGlacier.colorB = {0.26f, 0.52f, 0.84f};
            mGlacier.colorC = {0.98f, 1.0f, 1.0f};
            mGlacier.scale = 0.14f;
            mGlacier.turb = 0.68f;
            mGlacier.objectSpace = false;
            mGlacier.ambient = 0.24f;
            mGlacier.diffuse = 0.88f;
            mGlacier.reflectivity = 0.14f;
            mGlacier.specular = 0.65f;
            mGlacier.shininess = 90.0f;
            int idTerr = addMat(s, mGlacier);
            int idSapph = addMat(s, makeGlass("Glacier Sapphire", {0.34f, 0.76f, 1.0f}, 1.46f));
            int idChrome = addMat(s, makeChrome("Frost Chrome"));

            TerrainDef t;
            t.name = "Ice Peaks";
            t.type = TerrainType::Ridged;
            t.seed = 314;
            t.resolution = 512;
            t.octaves = 7;
            t.freq = 3.0f;
            t.heightScale = 40.0f;
            t.heightOffset = -1.8f;
            t.sizeX = 240.0f;
            t.sizeZ = 240.0f;
            t.center = {0, 0, 50.0f};
            t.basinRadius = 0.35f;
            t.basinDepth = 13.5f;
            t.basinCenter = {0, 0, -14.0f};
            t.materialId = idTerr;
            s.terrains.push_back(t);

            int a = addPrim(s, "Ice Arch Slab", PrimType::Box, idSapph, {0, 3.3f, -4.5f}, {4.2f, 3.3f, 1.1f}, {0, 0, 0}, false);
            int b = addPrim(s, "Ice Arch Cut", PrimType::Cylinder, idSapph, {0, 2.2f, -4.5f}, {2.4f, 2.0f, 2.4f}, {90, 0, 0}, false);
            addCSG(s, "CSG Sapphire Arch", CSGOp::Subtract, a, b);
            addPrim(s, "Floating Diamond", PrimType::Pyramid, idChrome, {0, 3.4f, -4.5f}, {1.2f, 1.8f, 1.2f}, {0, 40, 0});
            addPrim(s, "Ice Orb L", PrimType::Sphere, idSapph, {-6.2f, 2.0f, -7.2f}, {1.6f, 1.6f, 1.6f});
            addPrim(s, "Ice Orb R", PrimType::Sphere, idChrome, {6.0f, 1.7f, -7.0f}, {1.35f, 1.35f, 1.35f});
            break;
        }
        case 7: {
            // 7: Temple of Saturn — ancient golden colonnade & stepped pyramid under massive ringed Saturn
            s.description = "Golden sandstone temple colonnade and stepped pyramid poised above a tranquil sunset pool beneath a colossal ringed Saturn.";
            s.cam.pos = {-1.8f, 4.4f, -23.0f};
            s.cam.target = {0.0f, 4.6f, 10.0f};
            s.cam.fovDeg = 46.0f;

            s.sky.zenithColor = {0.08f, 0.14f, 0.36f};
            s.sky.midColor = {0.42f, 0.32f, 0.48f};
            s.sky.horizonColor = {0.98f, 0.72f, 0.40f};
            s.sky.sunDir = normalize({0.74f, 0.30f, -0.60f});
            s.sky.sunColor = {1.0f, 0.88f, 0.56f};
            s.sky.ambientLight = {0.44f, 0.38f, 0.34f};
            s.sky.hazeDensity = 0.0028f;
            s.sky.hazeColor = {0.84f, 0.64f, 0.44f};
            s.sky.valleyFogDensity = 0.0045f;
            s.sky.valleyFogHeight = 2.2f;
            s.sky.valleyFogFalloff = 0.55f;
            s.sky.valleyFogColor = {0.92f, 0.72f, 0.48f};
            s.sky.sunGlow = 0.62f;
            s.sky.sunGlowPower = 22.0f;
            s.sky.planet.enabled = true;
            s.sky.planet.dir = normalize({-0.32f, 0.30f, 0.90f});
            s.sky.planet.angularRadius = 0.14f;
            s.sky.planet.colorA = {0.96f, 0.82f, 0.56f};
            s.sky.planet.colorB = {0.66f, 0.48f, 0.30f};
            s.sky.planet.ringColorA = {0.98f, 0.90f, 0.70f};
            s.sky.planet.ringColorB = {0.68f, 0.54f, 0.38f};
            s.sky.planet.ringTiltDeg = 20.0f;
            s.sky.cloudsEnabled = true;
            s.sky.cloudCoverage = 0.38f;
            s.sky.cloudColor = {1.0f, 0.88f, 0.66f};
            s.sky.cloudShadowColor = {0.42f, 0.32f, 0.42f};

            s.water.level = 0.0f;
            s.water.rippleAmp = 0.028f;
            s.water.reflectivity = 0.52f;
            s.water.shallowColor = {0.58f, 0.46f, 0.24f};
            s.water.deepColor = {0.14f, 0.12f, 0.20f};

            Material mDune;
            mDune.name = "Golden Sandstone";
            mDune.pattern = TexPattern::Strata;
            mDune.colorA = {0.86f, 0.68f, 0.42f};
            mDune.colorB = {0.62f, 0.42f, 0.24f};
            mDune.colorC = {0.96f, 0.84f, 0.62f};
            mDune.colorD = {0.36f, 0.24f, 0.14f};
            mDune.scale = 0.52f;
            int idTerr = addMat(s, mDune);
            Material mBrick = mDune;
            mBrick.name = "Temple Masonry";
            mBrick.pattern = TexPattern::Brick;
            mBrick.scale = 1.1f;
            int idBrick = addMat(s, mBrick);
            int idGold = addMat(s, makeGold("Temple Gold"));
            int idGlass = addMat(s, makeGlass("Amber Crystal", {1.0f, 0.82f, 0.42f}, 1.50f));

            TerrainDef t;
            t.name = "Desert Dunes";
            t.type = TerrainType::Hetero;
            t.seed = 1997;
            t.resolution = 512;
            t.octaves = 6;
            t.freq = 2.5f;
            t.heightScale = 22.0f;
            t.heightOffset = -2.5f;
            t.sizeX = 240.0f;
            t.sizeZ = 240.0f;
            t.center = {0, 0, 52.0f};
            t.basinRadius = 0.28f;
            t.basinDepth = 10.0f;
            t.basinCenter = {0, 0, -10.0f};
            t.materialId = idTerr;
            s.terrains.push_back(t);

            // Stepped temple platform + columns + CSG portal + golden pyramid capstone
            addPrim(s, "Temple Base", PrimType::Box, idBrick, {0, 0.4f, -4.0f}, {7.5f, 0.65f, 4.2f});
            addPrim(s, "Column L1", PrimType::Cylinder, idBrick, {-5.8f, 3.0f, -4.0f}, {0.65f, 2.4f, 0.65f});
            addPrim(s, "Column L2", PrimType::Cylinder, idBrick, {-3.4f, 3.0f, -4.0f}, {0.65f, 2.4f, 0.65f});
            addPrim(s, "Column R1", PrimType::Cylinder, idBrick, {3.4f, 3.0f, -4.0f}, {0.65f, 2.4f, 0.65f});
            addPrim(s, "Column R2", PrimType::Cylinder, idBrick, {5.8f, 3.0f, -4.0f}, {0.65f, 2.4f, 0.65f});
            addPrim(s, "Lintel", PrimType::Box, idBrick, {0, 5.7f, -4.0f}, {6.9f, 0.45f, 1.4f});
            addPrim(s, "Gold Pyramid", PrimType::Pyramid, idGold, {0, 2.35f, -4.0f}, {2.0f, 1.65f, 2.0f});
            addPrim(s, "Solar Orb", PrimType::Sphere, idGlass, {0, 4.35f, -4.0f}, {0.95f, 0.95f, 0.95f});
            addPrim(s, "Orbit Ring", PrimType::Torus, idGold, {0, 4.35f, -4.0f}, {1.65f, 1.65f, 1.65f}, {32, 0, -24}, true, 0.08f);
            break;
        }
    }

    s.updateTransforms();
    return s;
}

// Minimal human-readable .thryce scene serializer & parser (zero external JSON library!)
namespace {
void writeVec(std::ostream& os, const char* k, const Vec3& v) {
    os << k << ' ' << v.x << ' ' << v.y << ' ' << v.z << '\n';
}
bool readVec(std::istringstream& ss, Vec3& v) {
    return static_cast<bool>(ss >> v.x >> v.y >> v.z);
}
} // namespace

bool saveScene(const Scene& s, const std::string& path) {
    std::ofstream os(path);
    if (!os) return false;
    os << "THRYCE 1\n";
    os << "preset " << s.presetId << '\n';
    os << "time " << s.time << '\n';
    writeVec(os, "cam_pos", s.cam.pos);
    writeVec(os, "cam_target", s.cam.target);
    os << "cam_fov " << s.cam.fovDeg << '\n';
    os << "render " << s.settings.maxDepth << ' ' << s.settings.aaMode << ' '
       << s.settings.ditherMode << ' ' << s.settings.blueNoiseStrength << ' '
       << s.settings.errorDamping << ' ' << (s.settings.enableShadows ? 1 : 0) << ' '
       << (s.settings.enableReflections ? 1 : 0) << ' ' << (s.settings.enableRefractions ? 1 : 0) << ' '
       << (s.settings.enableClouds ? 1 : 0) << ' ' << (s.settings.enableFog ? 1 : 0) << '\n';
    writeVec(os, "sky_zenith", s.sky.zenithColor);
    writeVec(os, "sky_mid", s.sky.midColor);
    writeVec(os, "sky_horizon", s.sky.horizonColor);
    writeVec(os, "sun_dir", s.sky.sunDir);
    writeVec(os, "sun_color", s.sky.sunColor);
    os << "clouds " << (s.sky.cloudsEnabled ? 1 : 0) << ' ' << s.sky.cloudCoverage << ' '
       << s.sky.cloudDensity << ' ' << s.sky.cloudScale << ' ' << s.sky.cloudHeight << '\n';
    os << "fog " << s.sky.hazeDensity << ' ' << s.sky.valleyFogDensity << ' ' << s.sky.valleyFogHeight << '\n';
    os << "water " << (s.water.enabled ? 1 : 0) << ' ' << s.water.level << ' ' << s.water.rippleAmp << ' '
       << s.water.reflectivity << ' ' << s.water.transparency << '\n';
    if (!s.terrains.empty()) {
        const auto& t = s.terrains[0];
        os << "terrain0 " << (t.enabled ? 1 : 0) << ' ' << static_cast<int>(t.type) << ' ' << t.seed << ' '
           << t.octaves << ' ' << t.freq << ' ' << t.heightScale << ' ' << t.heightOffset << ' '
           << t.terraceSteps << ' ' << t.sharpness << '\n';
    }
    os << "materials " << s.materials.size() << '\n';
    for (const auto& m : s.materials) {
        os << "mat " << static_cast<int>(m.pattern) << ' ' << m.scale << ' ' << m.octaves << ' '
           << m.ambient << ' ' << m.diffuse << ' ' << m.specular << ' ' << m.shininess << ' '
           << m.reflectivity << ' ' << m.transparency << ' ' << m.ior << ' ' << m.emissive << '\n';
        writeVec(os, "mat_a", m.colorA);
        writeVec(os, "mat_b", m.colorB);
        writeVec(os, "mat_c", m.colorC);
        writeVec(os, "mat_d", m.colorD);
    }
    os << "nodes " << s.nodes.size() << '\n';
    for (const auto& n : s.nodes) {
        os << "node " << (n.visible ? 1 : 0) << ' ' << (n.isRoot ? 1 : 0) << ' '
           << static_cast<int>(n.csgOp) << ' ' << static_cast<int>(n.prim) << ' '
           << n.materialId << ' ' << n.childA << ' ' << n.childB << ' ' << n.torusMinor << ' '
           << (n.useCutterMat ? 1 : 0) << '\n';
        writeVec(os, "node_pos", n.xform.pos);
        writeVec(os, "node_rot", n.xform.rotDeg);
        writeVec(os, "node_scale", n.xform.scale);
    }
    return true;
}

bool loadScene(const std::string& path, Scene& out) {
    std::ifstream is(path);
    if (!is) return false;
    std::string line, tag;
    if (!std::getline(is, line) || line.rfind("THRYCE", 0) != 0) return false;

    Scene s = createPreset(0);
    std::vector<Material> loadedMats;
    std::vector<SceneNode> loadedNodes;
    int curMat = -1, curNode = -1;

    while (std::getline(is, line)) {
        std::istringstream ss(line);
        if (!(ss >> tag)) continue;
        if (tag == "preset") { int pid = 0; ss >> pid; s = createPreset(pid); }
        else if (tag == "time") ss >> s.time;
        else if (tag == "cam_pos") readVec(ss, s.cam.pos);
        else if (tag == "cam_target") readVec(ss, s.cam.target);
        else if (tag == "cam_fov") ss >> s.cam.fovDeg;
        else if (tag == "render") {
            int sh = 1, rf = 1, tr = 1, cl = 1, fg = 1;
            ss >> s.settings.maxDepth >> s.settings.aaMode >> s.settings.ditherMode
               >> s.settings.blueNoiseStrength >> s.settings.errorDamping >> sh >> rf >> tr >> cl >> fg;
            s.settings.enableShadows = sh != 0;
            s.settings.enableReflections = rf != 0;
            s.settings.enableRefractions = tr != 0;
            s.settings.enableClouds = cl != 0;
            s.settings.enableFog = fg != 0;
        }
        else if (tag == "sky_zenith") readVec(ss, s.sky.zenithColor);
        else if (tag == "sky_mid") readVec(ss, s.sky.midColor);
        else if (tag == "sky_horizon") readVec(ss, s.sky.horizonColor);
        else if (tag == "sun_dir") readVec(ss, s.sky.sunDir);
        else if (tag == "sun_color") readVec(ss, s.sky.sunColor);
        else if (tag == "clouds") {
            int en = 1;
            ss >> en >> s.sky.cloudCoverage >> s.sky.cloudDensity >> s.sky.cloudScale >> s.sky.cloudHeight;
            s.sky.cloudsEnabled = en != 0;
        }
        else if (tag == "fog") ss >> s.sky.hazeDensity >> s.sky.valleyFogDensity >> s.sky.valleyFogHeight;
        else if (tag == "water") {
            int en = 1;
            ss >> en >> s.water.level >> s.water.rippleAmp >> s.water.reflectivity >> s.water.transparency;
            s.water.enabled = en != 0;
        }
        else if (tag == "terrain0" && !s.terrains.empty()) {
            int en = 1, ty = 1;
            auto& t = s.terrains[0];
            ss >> en >> ty >> t.seed >> t.octaves >> t.freq >> t.heightScale >> t.heightOffset >> t.terraceSteps >> t.sharpness;
            t.enabled = en != 0;
            t.type = static_cast<TerrainType>(std::clamp(ty, 0, static_cast<int>(TerrainType::Count) - 1));
        }
        else if (tag == "mat") {
            Material m;
            int pat = 0;
            ss >> pat >> m.scale >> m.octaves >> m.ambient >> m.diffuse >> m.specular >> m.shininess
               >> m.reflectivity >> m.transparency >> m.ior >> m.emissive;
            m.pattern = static_cast<TexPattern>(std::clamp(pat, 0, static_cast<int>(TexPattern::Count) - 1));
            m.name = "Material " + std::to_string(loadedMats.size());
            loadedMats.push_back(std::move(m));
            curMat = static_cast<int>(loadedMats.size()) - 1;
        }
        else if (tag == "mat_a" && curMat >= 0) readVec(ss, loadedMats[curMat].colorA);
        else if (tag == "mat_b" && curMat >= 0) readVec(ss, loadedMats[curMat].colorB);
        else if (tag == "mat_c" && curMat >= 0) readVec(ss, loadedMats[curMat].colorC);
        else if (tag == "mat_d" && curMat >= 0) readVec(ss, loadedMats[curMat].colorD);
        else if (tag == "node") {
            SceneNode n;
            int vis = 1, root = 1, op = 0, pr = 0, cut = 0;
            ss >> vis >> root >> op >> pr >> n.materialId >> n.childA >> n.childB >> n.torusMinor >> cut;
            n.visible = vis != 0;
            n.isRoot = root != 0;
            n.csgOp = static_cast<CSGOp>(std::clamp(op, 0, static_cast<int>(CSGOp::Count) - 1));
            n.prim = static_cast<PrimType>(std::clamp(pr, 0, static_cast<int>(PrimType::Count) - 1));
            n.useCutterMat = cut != 0;
            n.name = (n.csgOp == CSGOp::Solid) ? primTypeName(n.prim) : csgOpName(n.csgOp);
            loadedNodes.push_back(std::move(n));
            curNode = static_cast<int>(loadedNodes.size()) - 1;
        }
        else if (tag == "node_pos" && curNode >= 0) readVec(ss, loadedNodes[curNode].xform.pos);
        else if (tag == "node_rot" && curNode >= 0) readVec(ss, loadedNodes[curNode].xform.rotDeg);
        else if (tag == "node_scale" && curNode >= 0) readVec(ss, loadedNodes[curNode].xform.scale);
    }

    if (!loadedMats.empty()) s.materials = std::move(loadedMats);
    if (!loadedNodes.empty()) s.nodes = std::move(loadedNodes);
    s.updateTransforms();
    out = std::move(s);
    return true;
}

} // namespace thryce
