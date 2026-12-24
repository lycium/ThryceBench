#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <string_view>

namespace thryce {
namespace {

template <typename T>
void writePod(std::ostream& out, const T& value) {
    out.write(reinterpret_cast<const char*>(&value), static_cast<std::streamsize>(sizeof(T)));
}

template <typename T>
void readPod(std::istream& in, T& value) {
    in.read(reinterpret_cast<char*>(&value), static_cast<std::streamsize>(sizeof(T)));
}

void writeVec(std::ostream& out, const Vec3& value) {
    writePod(out, value.x);
    writePod(out, value.y);
    writePod(out, value.z);
}

void readVec(std::istream& in, Vec3& value) {
    readPod(in, value.x);
    readPod(in, value.y);
    readPod(in, value.z);
}

void writeMaterial(std::ostream& out, const Material& value) {
    writeVec(out, value.colorA);
    writeVec(out, value.colorB);
    writePod(out, static_cast<uint8_t>(value.pattern));
    writePod(out, value.patternScale);
    writePod(out, value.patternDetail);
    writePod(out, value.patternContrast);
    writePod(out, value.bump);
    writePod(out, value.specular);
    writePod(out, value.shininess);
    writePod(out, value.reflectivity);
    writePod(out, value.refractivity);
    writePod(out, value.ior);
    writePod(out, value.emission);
    writePod(out, value.seed);
}

void readMaterial(std::istream& in, Material& value) {
    readVec(in, value.colorA);
    readVec(in, value.colorB);
    uint8_t pattern = 0;
    readPod(in, pattern);
    value.pattern = static_cast<Pattern>(pattern);
    readPod(in, value.patternScale);
    readPod(in, value.patternDetail);
    readPod(in, value.patternContrast);
    readPod(in, value.bump);
    readPod(in, value.specular);
    readPod(in, value.shininess);
    readPod(in, value.reflectivity);
    readPod(in, value.refractivity);
    readPod(in, value.ior);
    readPod(in, value.emission);
    readPod(in, value.seed);
}

void writeObject(std::ostream& out, const Object& value) {
    const uint32_t nameSize = static_cast<uint32_t>(value.name.size());
    writePod(out, nameSize);
    out.write(value.name.data(), static_cast<std::streamsize>(nameSize));
    writePod(out, static_cast<uint8_t>(value.primitive));
    writePod(out, static_cast<uint8_t>(value.csg));
    writeVec(out, value.position);
    writeVec(out, value.rotation);
    writeVec(out, value.scale);
    writeMaterial(out, value.material);
    writePod(out, static_cast<int32_t>(value.parent));
    writePod(out, static_cast<uint8_t>(value.enabled ? 1 : 0));
}

void readObject(std::istream& in, Object& value) {
    uint32_t nameSize = 0;
    readPod(in, nameSize);
    if (nameSize > 256u) {
        in.setstate(std::ios::failbit);
        return;
    }
    value.name.resize(nameSize);
    in.read(value.name.data(), static_cast<std::streamsize>(nameSize));
    uint8_t primitive = 0;
    uint8_t csg = 0;
    readPod(in, primitive);
    readPod(in, csg);
    value.primitive = static_cast<Primitive>(primitive);
    value.csg = static_cast<Csg>(csg);
    readVec(in, value.position);
    readVec(in, value.rotation);
    readVec(in, value.scale);
    readMaterial(in, value.material);
    int32_t parent = -1;
    readPod(in, parent);
    value.parent = parent;
    uint8_t enabled = 0;
    readPod(in, enabled);
    value.enabled = enabled != 0;
}

void writeTerrain(std::ostream& out, const Terrain& value) {
    writePod(out, static_cast<uint8_t>(value.enabled ? 1 : 0));
    writePod(out, value.size);
    writePod(out, value.amplitude);
    writePod(out, value.baseHeight);
    writePod(out, value.scale);
    writePod(out, static_cast<int32_t>(value.octaves));
    writePod(out, value.seed);
    writePod(out, static_cast<uint8_t>(value.ridged ? 1 : 0));
    writeMaterial(out, value.material);
}

void readTerrain(std::istream& in, Terrain& value) {
    uint8_t enabled = 0;
    readPod(in, enabled);
    value.enabled = enabled != 0;
    readPod(in, value.size);
    readPod(in, value.amplitude);
    readPod(in, value.baseHeight);
    readPod(in, value.scale);
    int32_t octaves = 1;
    readPod(in, octaves);
    value.octaves = octaves;
    readPod(in, value.seed);
    uint8_t ridged = 0;
    readPod(in, ridged);
    value.ridged = ridged != 0;
    readMaterial(in, value.material);
}

void writeSky(std::ostream& out, const Sky& value) {
    writeVec(out, value.zenith);
    writeVec(out, value.horizon);
    writeVec(out, value.ground);
    writeVec(out, value.sunColor);
    writeVec(out, value.sunDirection);
    writePod(out, value.cloudAmount);
    writePod(out, value.cloudScale);
    writePod(out, value.cloudSpeed);
    writePod(out, value.haze);
    writePod(out, value.exposure);
    writePod(out, value.stars);
    writePod(out, static_cast<uint8_t>(value.clouds ? 1 : 0));
}

void readSky(std::istream& in, Sky& value) {
    readVec(in, value.zenith);
    readVec(in, value.horizon);
    readVec(in, value.ground);
    readVec(in, value.sunColor);
    readVec(in, value.sunDirection);
    readPod(in, value.cloudAmount);
    readPod(in, value.cloudScale);
    readPod(in, value.cloudSpeed);
    readPod(in, value.haze);
    readPod(in, value.exposure);
    readPod(in, value.stars);
    uint8_t clouds = 0;
    readPod(in, clouds);
    value.clouds = clouds != 0;
}

void writeWater(std::ostream& out, const Water& value) {
    writePod(out, static_cast<uint8_t>(value.enabled ? 1 : 0));
    writePod(out, value.level);
    writePod(out, value.ripple);
    writePod(out, value.frequency);
    writePod(out, value.speed);
    writeMaterial(out, value.material);
}

void readWater(std::istream& in, Water& value) {
    uint8_t enabled = 0;
    readPod(in, enabled);
    value.enabled = enabled != 0;
    readPod(in, value.level);
    readPod(in, value.ripple);
    readPod(in, value.frequency);
    readPod(in, value.speed);
    readMaterial(in, value.material);
}

void writeCamera(std::ostream& out, const Camera& value) {
    writeVec(out, value.target);
    writePod(out, value.yaw);
    writePod(out, value.pitch);
    writePod(out, value.distance);
    writePod(out, value.fov);
    writePod(out, value.moveSpeed);
}

void readCamera(std::istream& in, Camera& value) {
    readVec(in, value.target);
    readPod(in, value.yaw);
    readPod(in, value.pitch);
    readPod(in, value.distance);
    readPod(in, value.fov);
    readPod(in, value.moveSpeed);
}

Material texturedMaterial(const Vec3& a, const Vec3& b, Pattern pattern = Pattern::Perlin) {
    Material material;
    material.colorA = a;
    material.colorB = b;
    material.pattern = pattern;
    material.patternScale = 0.35f;
    material.patternDetail = 5.0f;
    material.patternContrast = 1.0f;
    material.bump = 0.08f;
    material.specular = 0.22f;
    material.shininess = 24.0f;
    return material;
}

} // namespace

const char* presetName(int index) {
    static constexpr std::array<const char*, PRESET_COUNT> names{
        "Alpine Dawn", "Desert Monolith", "Crystal Lake", "Storm Forge",
        "Neon Planet", "Jungle Ruins", "Ice Cathedral", "Sunset Canyon"};
    return index >= 0 && index < PRESET_COUNT ? names[static_cast<size_t>(index)] : "Unknown";
}

Object makeObject(Primitive primitive, const Vec3& position, const Vec3& scale,
                  const Vec3& color, const std::string& name) {
    Object object;
    object.name = name;
    object.primitive = primitive;
    object.position = position;
    object.scale = scale;
    object.material.colorA = color;
    object.material.colorB = color * 0.35f;
    object.material.specular = 0.35f;
    object.material.shininess = 36.0f;
    return object;
}

Scene makePreset(int index) {
    const int selected = std::clamp(index, 0, PRESET_COUNT - 1);
    Scene scene;
    scene.preset = selected;
    scene.terrain.material = texturedMaterial({0.20f, 0.34f, 0.12f}, {0.48f, 0.42f, 0.30f});
    scene.water.material.colorA = {0.05f, 0.24f, 0.38f};
    scene.water.material.colorB = {0.02f, 0.08f, 0.16f};
    scene.water.material.specular = 0.9f;
    scene.water.material.shininess = 90.0f;
    scene.water.material.reflectivity = 0.48f;
    scene.water.material.refractivity = 0.22f;
    scene.water.material.ior = 1.333f;

    switch (selected) {
    case 0:
        scene.terrain.size = 38.0f;
        scene.terrain.amplitude = 4.2f;
        scene.terrain.baseHeight = -1.7f;
        scene.terrain.scale = 0.105f;
        scene.terrain.octaves = 6;
        scene.terrain.material.colorA = {0.12f, 0.28f, 0.10f};
        scene.terrain.material.colorB = {0.52f, 0.48f, 0.36f};
        scene.sky.zenith = {0.06f, 0.20f, 0.52f};
        scene.sky.horizon = {0.98f, 0.43f, 0.18f};
        scene.sky.sunColor = {1.0f, 0.67f, 0.32f};
        scene.sky.sunDirection = normalize(Vec3{-0.55f, 0.48f, -0.35f});
        scene.water.level = -0.45f;
        scene.objects.push_back(makeObject(Primitive::Sphere, {-3.2f, 1.0f, 0.5f}, {1.35f, 1.35f, 1.35f}, {0.78f, 0.16f, 0.08f}, "Ruby Sphere"));
        scene.objects.push_back(makeObject(Primitive::Cylinder, {2.6f, 1.4f, -1.0f}, {0.8f, 1.8f, 0.8f}, {0.72f, 0.58f, 0.32f}, "Sand Column"));
        scene.objects.push_back(makeObject(Primitive::Box, {0.0f, 2.0f, 2.8f}, {1.5f, 1.5f, 1.5f}, {0.32f, 0.48f, 0.62f}, "Cut Cube"));
        scene.objects.back().csg = Csg::Subtract;
        scene.objects.push_back(makeObject(Primitive::Sphere, {0.0f, 2.0f, 2.8f}, {0.85f, 0.85f, 0.85f}, {0.1f, 0.1f, 0.1f}, "Cube Cavity"));
        scene.objects.back().parent = 2;
        break;
    case 1:
        scene.terrain.enabled = true;
        scene.terrain.size = 34.0f;
        scene.terrain.amplitude = 2.4f;
        scene.terrain.baseHeight = -1.1f;
        scene.terrain.scale = 0.16f;
        scene.terrain.ridged = false;
        scene.terrain.material = texturedMaterial({0.62f, 0.28f, 0.08f}, {0.92f, 0.62f, 0.25f});
        scene.water.enabled = false;
        scene.sky.zenith = {0.05f, 0.22f, 0.62f};
        scene.sky.horizon = {0.95f, 0.72f, 0.38f};
        scene.sky.cloudAmount = 0.18f;
        scene.objects.push_back(makeObject(Primitive::Box, {0.0f, 2.2f, 0.0f}, {1.1f, 2.8f, 1.1f}, {0.30f, 0.12f, 0.06f}, "Monolith"));
        scene.objects.push_back(makeObject(Primitive::Sphere, {-3.0f, 0.8f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.85f, 0.42f, 0.10f}, "Sun Stone"));
        scene.objects.push_back(makeObject(Primitive::Cone, {3.0f, 1.0f, -1.0f}, {1.2f, 1.5f, 1.2f}, {0.48f, 0.20f, 0.08f}, "Mesa"));
        break;
    case 2:
        scene.terrain.size = 40.0f;
        scene.terrain.amplitude = 5.0f;
        scene.terrain.baseHeight = -2.0f;
        scene.terrain.scale = 0.09f;
        scene.terrain.material.colorA = {0.10f, 0.25f, 0.20f};
        scene.terrain.material.colorB = {0.60f, 0.72f, 0.78f};
        scene.water.level = -0.25f;
        scene.water.ripple = 0.11f;
        scene.sky.zenith = {0.03f, 0.16f, 0.48f};
        scene.sky.horizon = {0.42f, 0.72f, 0.88f};
        scene.sky.cloudAmount = 0.32f;
        scene.objects.push_back(makeObject(Primitive::Sphere, {-2.0f, 1.2f, 0.0f}, {1.4f, 1.4f, 1.4f}, {0.20f, 0.65f, 0.82f}, "Ice Orb"));
        scene.objects.back().material.refractivity = 0.72f;
        scene.objects.back().material.reflectivity = 0.18f;
        scene.objects.back().material.ior = 1.45f;
        scene.objects.push_back(makeObject(Primitive::Cylinder, {2.4f, 1.0f, 1.0f}, {0.65f, 1.5f, 0.65f}, {0.36f, 0.72f, 0.75f}, "Glass Column"));
        scene.objects.back().material.refractivity = 0.62f;
        scene.objects.push_back(makeObject(Primitive::Box, {0.0f, 0.8f, -3.0f}, {1.0f, 1.0f, 1.0f}, {0.55f, 0.75f, 0.82f}, "Crystal"));
        break;
    case 3:
        scene.terrain.amplitude = 5.5f;
        scene.terrain.baseHeight = -1.8f;
        scene.terrain.scale = 0.14f;
        scene.terrain.material = texturedMaterial({0.08f, 0.07f, 0.09f}, {0.30f, 0.25f, 0.24f}, Pattern::Musgrave);
        scene.water.enabled = false;
        scene.sky.zenith = {0.025f, 0.035f, 0.07f};
        scene.sky.horizon = {0.24f, 0.20f, 0.25f};
        scene.sky.ground = {0.04f, 0.035f, 0.05f};
        scene.sky.sunColor = {0.85f, 0.32f, 0.12f};
        scene.sky.sunDirection = normalize(Vec3{0.4f, 0.35f, -0.5f});
        scene.sky.cloudAmount = 0.85f;
        scene.sky.cloudScale = 0.11f;
        scene.sky.haze = 0.025f;
        scene.objects.push_back(makeObject(Primitive::Box, {0.0f, 2.0f, 0.0f}, {1.8f, 1.8f, 1.8f}, {0.22f, 0.24f, 0.28f}, "Forged Cube"));
        scene.objects.back().csg = Csg::Subtract;
        scene.objects.back().material.specular = 0.85f;
        scene.objects.back().material.shininess = 70.0f;
        scene.objects.push_back(makeObject(Primitive::Sphere, {0.0f, 2.0f, 0.0f}, {1.05f, 1.05f, 1.05f}, {0.03f, 0.03f, 0.04f}, "Forge Hole"));
        scene.objects.back().parent = 0;
        scene.objects.push_back(makeObject(Primitive::Cone, {-3.0f, 1.0f, 1.0f}, {1.0f, 1.8f, 1.0f}, {0.38f, 0.12f, 0.06f}, "Ember Spire"));
        scene.objects.back().material.emission = 0.35f;
        break;
    case 4:
        scene.terrain.enabled = false;
        scene.water.enabled = false;
        scene.sky.zenith = {0.005f, 0.005f, 0.025f};
        scene.sky.horizon = {0.16f, 0.025f, 0.25f};
        scene.sky.ground = {0.01f, 0.005f, 0.03f};
        scene.sky.sunColor = {0.65f, 0.25f, 1.0f};
        scene.sky.sunDirection = normalize(Vec3{0.3f, 0.7f, -0.4f});
        scene.sky.cloudAmount = 0.12f;
        scene.sky.stars = 1.0f;
        scene.sky.haze = 0.004f;
        scene.camera.target = {0.0f, 2.0f, 0.0f};
        scene.camera.distance = 12.0f;
        scene.objects.push_back(makeObject(Primitive::Sphere, {0.0f, 2.0f, 0.0f}, {1.6f, 1.6f, 1.6f}, {0.35f, 0.08f, 0.65f}, "Neon Planet"));
        scene.objects.back().material.emission = 0.22f;
        scene.objects.back().material.pattern = Pattern::Perlin;
        scene.objects.back().material.patternScale = 0.8f;
        scene.objects.back().material.colorB = {0.05f, 0.65f, 0.85f};
        scene.objects.push_back(makeObject(Primitive::Sphere, {-3.0f, 2.5f, 1.0f}, {0.65f, 0.65f, 0.65f}, {0.95f, 0.25f, 0.08f}, "Moon"));
        scene.objects.back().material.emission = 0.5f;
        scene.objects.push_back(makeObject(Primitive::Cylinder, {3.0f, 1.5f, -1.0f}, {0.45f, 1.8f, 0.45f}, {0.08f, 0.65f, 0.75f}, "Beacon"));
        scene.objects.back().material.emission = 0.4f;
        break;
    case 5:
        scene.terrain.size = 36.0f;
        scene.terrain.amplitude = 3.0f;
        scene.terrain.baseHeight = -1.2f;
        scene.terrain.scale = 0.18f;
        scene.terrain.ridged = false;
        scene.terrain.material = texturedMaterial({0.04f, 0.24f, 0.06f}, {0.30f, 0.48f, 0.10f});
        scene.water.enabled = false;
        scene.sky.zenith = {0.08f, 0.30f, 0.55f};
        scene.sky.horizon = {0.65f, 0.82f, 0.48f};
        scene.sky.cloudAmount = 0.38f;
        scene.objects.push_back(makeObject(Primitive::Cylinder, {-2.0f, 1.6f, 0.0f}, {0.65f, 2.0f, 0.65f}, {0.42f, 0.32f, 0.18f}, "Ruined Column"));
        scene.objects.push_back(makeObject(Primitive::Box, {1.5f, 1.0f, 1.0f}, {1.3f, 0.8f, 1.3f}, {0.32f, 0.38f, 0.20f}, "Moss Block"));
        scene.objects.back().csg = Csg::Union;
        scene.objects.push_back(makeObject(Primitive::Sphere, {1.5f, 2.0f, 1.0f}, {0.65f, 0.65f, 0.65f}, {0.24f, 0.42f, 0.16f}, "Moss Cap"));
        scene.objects.back().parent = 2;
        scene.objects.push_back(makeObject(Primitive::Cone, {3.0f, 1.0f, -2.0f}, {1.0f, 1.5f, 1.0f}, {0.12f, 0.35f, 0.08f}, "Tree"));
        break;
    case 6:
        scene.terrain.amplitude = 4.5f;
        scene.terrain.baseHeight = -1.8f;
        scene.terrain.scale = 0.12f;
        scene.terrain.material = texturedMaterial({0.32f, 0.52f, 0.68f}, {0.82f, 0.92f, 1.0f}, Pattern::Musgrave);
        scene.water.level = -0.4f;
        scene.water.material.colorA = {0.12f, 0.42f, 0.68f};
        scene.sky.zenith = {0.04f, 0.16f, 0.42f};
        scene.sky.horizon = {0.62f, 0.82f, 0.95f};
        scene.sky.sunColor = {0.75f, 0.88f, 1.0f};
        scene.sky.cloudAmount = 0.55f;
        scene.objects.push_back(makeObject(Primitive::Box, {0.0f, 2.0f, 0.0f}, {1.4f, 2.0f, 1.4f}, {0.42f, 0.72f, 0.88f}, "Ice Cathedral"));
        scene.objects.back().material.refractivity = 0.48f;
        scene.objects.back().material.reflectivity = 0.25f;
        scene.objects.back().material.ior = 1.31f;
        scene.objects.push_back(makeObject(Primitive::Sphere, {-3.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.65f, 0.88f, 1.0f}, "Frozen Orb"));
        scene.objects.back().material.refractivity = 0.65f;
        scene.objects.push_back(makeObject(Primitive::Cone, {3.0f, 1.4f, -1.0f}, {1.0f, 2.0f, 1.0f}, {0.72f, 0.90f, 1.0f}, "Ice Spire"));
        break;
    case 7:
        scene.terrain.size = 42.0f;
        scene.terrain.amplitude = 5.0f;
        scene.terrain.baseHeight = -1.6f;
        scene.terrain.scale = 0.10f;
        scene.terrain.material = texturedMaterial({0.38f, 0.055f, 0.025f}, {0.82f, 0.28f, 0.08f}, Pattern::Musgrave);
        scene.water.enabled = false;
        scene.sky.zenith = {0.10f, 0.08f, 0.25f};
        scene.sky.horizon = {1.0f, 0.30f, 0.08f};
        scene.sky.ground = {0.16f, 0.04f, 0.04f};
        scene.sky.sunColor = {1.0f, 0.42f, 0.12f};
        scene.sky.sunDirection = normalize(Vec3{-0.65f, 0.25f, -0.25f});
        scene.sky.cloudAmount = 0.62f;
        scene.sky.haze = 0.018f;
        scene.objects.push_back(makeObject(Primitive::Box, {0.0f, 2.0f, 0.0f}, {1.7f, 1.7f, 1.7f}, {0.42f, 0.10f, 0.04f}, "Canyon Cube"));
        scene.objects.back().csg = Csg::Intersect;
        scene.objects.push_back(makeObject(Primitive::Sphere, {0.0f, 2.0f, 0.0f}, {1.25f, 1.25f, 1.25f}, {0.20f, 0.04f, 0.02f}, "Canyon Core"));
        scene.objects.back().parent = 0;
        scene.objects.push_back(makeObject(Primitive::Cone, {-3.0f, 1.2f, 1.0f}, {1.2f, 2.0f, 1.2f}, {0.65f, 0.18f, 0.04f}, "Red Spire"));
        scene.objects.push_back(makeObject(Primitive::Sphere, {3.0f, 0.8f, -1.0f}, {0.8f, 0.8f, 0.8f}, {0.85f, 0.38f, 0.08f}, "Sun Rock"));
        break;
    default:
        break;
    }
    scene.camera.target = selected == 4 ? Vec3{0.0f, 2.0f, 0.0f} : Vec3{0.0f, 1.0f, 0.0f};
    scene.camera.distance = selected == 4 ? 12.0f : 14.0f;
    scene.camera.pitch = selected == 4 ? 0.18f : 0.28f;
    return scene;
}

bool saveScene(const std::string& path, const Scene& scene) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write("THRYCE01", 8);
    writePod(out, static_cast<uint32_t>(1));
    writePod(out, static_cast<int32_t>(scene.preset));
    writePod(out, static_cast<uint32_t>(scene.objects.size()));
    for (const Object& object : scene.objects) {
        writeObject(out, object);
    }
    writeTerrain(out, scene.terrain);
    writeSky(out, scene.sky);
    writeWater(out, scene.water);
    writeCamera(out, scene.camera);
    out.flush();
    return static_cast<bool>(out);
}

bool loadScene(const std::string& path, Scene& scene) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    char magic[8]{};
    in.read(magic, 8);
    if (!in || std::string_view(magic, 8) != "THRYCE01") {
        return false;
    }
    uint32_t version = 0;
    readPod(in, version);
    if (version != 1u) {
        return false;
    }
    Scene candidate;
    int32_t preset = 0;
    uint32_t objectCount = 0;
    readPod(in, preset);
    readPod(in, objectCount);
    if (objectCount > 4096u) {
        return false;
    }
    candidate.preset = preset;
    candidate.objects.resize(objectCount);
    for (Object& object : candidate.objects) {
        readObject(in, object);
    }
    readTerrain(in, candidate.terrain);
    readSky(in, candidate.sky);
    readWater(in, candidate.water);
    readCamera(in, candidate.camera);
    if (!in || candidate.objects.size() != objectCount) {
        return false;
    }
    for (const Object& object : candidate.objects) {
        if (object.parent >= static_cast<int>(candidate.objects.size()) || object.parent == static_cast<int>(&object - candidate.objects.data())) {
            return false;
        }
    }
    candidate.revision = 1;
    scene = std::move(candidate);
    return true;
}

} // namespace thryce
