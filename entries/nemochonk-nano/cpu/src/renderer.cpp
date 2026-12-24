#include "renderer.hpp"

#include "noise.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <thread>

namespace thryce {

struct Renderer::TraceContext {
    const Scene* scene = nullptr;
    const std::vector<float>* heights = nullptr;
    const std::vector<std::vector<int>>* children = nullptr;
    const std::vector<int>* roots = nullptr;
    int gridSize = 192;
    float time = 0.0f;
};

namespace {

constexpr int TERRAIN_GRID = 192;
constexpr int MAX_TRACE_DEPTH = 3;
constexpr float INF = std::numeric_limits<float>::infinity();

enum class HitKind { None, Object, Terrain, Water };

struct Hit {
    float t = INF;
    Vec3 point;
    Vec3 normal{0.0f, 1.0f, 0.0f};
    const Material* material = nullptr;
    HitKind kind = HitKind::None;
    int object = -1;
};

struct PrimitiveHit {
    float t = 0.0f;
    Vec3 normal;
};

float component(const Vec3& value, int axis) {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

Vec3 axisVector(int axis, float value) {
    if (axis == 0) {
        return {value, 0.0f, 0.0f};
    }
    return axis == 1 ? Vec3{0.0f, value, 0.0f} : Vec3{0.0f, 0.0f, value};
}

float safeScale(float value) {
    if (std::fabs(value) < 1.0e-4f) {
        return value < 0.0f ? -1.0e-4f : 1.0e-4f;
    }
    return value;
}

Ray localRay(const Object& object, const Ray& world) {
    Ray result;
    result.origin = inverseRotateEuler(world.origin - object.position, object.rotation);
    result.direction = inverseRotateEuler(world.direction, object.rotation);
    result.origin.x /= safeScale(object.scale.x);
    result.origin.y /= safeScale(object.scale.y);
    result.origin.z /= safeScale(object.scale.z);
    result.direction.x /= safeScale(object.scale.x);
    result.direction.y /= safeScale(object.scale.y);
    result.direction.z /= safeScale(object.scale.z);
    return result;
}

Vec3 worldNormal(const Object& object, const Vec3& local) {
    Vec3 scaled{local.x / safeScale(object.scale.x), local.y / safeScale(object.scale.y),
                local.z / safeScale(object.scale.z)};
    return normalize(rotateEuler(scaled, object.rotation));
}

bool sphereHit(const Ray& ray, PrimitiveHit& hit) {
    const Vec3 offset = ray.origin;
    const float a = dot(ray.direction, ray.direction);
    if (a <= 1.0e-20f) {
        return false;
    }
    const float b = dot(offset, ray.direction);
    const float c = dot(offset, offset) - 1.0f;
    const float discriminant = b * b - a * c;
    if (discriminant < 0.0f) {
        return false;
    }
    const float root = std::sqrt(discriminant);
    const float nearT = (-b - root) / a;
    const float farT = (-b + root) / a;
    hit.t = nearT > EPSILON ? nearT : farT;
    if (hit.t <= EPSILON) {
        return false;
    }
    hit.normal = normalize(ray.origin + ray.direction * hit.t);
    return true;
}

bool boxHit(const Ray& ray, PrimitiveHit& hit) {
    float enter = -INF;
    float exit = INF;
    Vec3 enterNormal{0.0f, 1.0f, 0.0f};
    Vec3 exitNormal{0.0f, 1.0f, 0.0f};
    for (int axis = 0; axis < 3; ++axis) {
        const float origin = component(ray.origin, axis);
        const float direction = component(ray.direction, axis);
        if (std::fabs(direction) < 1.0e-8f) {
            if (origin < -1.0f || origin > 1.0f) {
                return false;
            }
            continue;
        }
        float first = (-1.0f - origin) / direction;
        float second = (1.0f - origin) / direction;
        // Low/high slab normals are independent of ray direction; swapping
        // the intervals below selects the correct entry and exit faces.
        Vec3 firstNormal = axisVector(axis, -1.0f);
        Vec3 secondNormal = axisVector(axis, 1.0f);
        if (first > second) {
            std::swap(first, second);
            std::swap(firstNormal, secondNormal);
        }
        if (first > enter) {
            enter = first;
            enterNormal = firstNormal;
        }
        if (second < exit) {
            exit = second;
            exitNormal = secondNormal;
        }
        if (enter > exit) {
            return false;
        }
    }
    if (exit <= EPSILON) {
        return false;
    }
    hit.t = enter > EPSILON ? enter : exit;
    hit.normal = enter > EPSILON ? enterNormal : exitNormal;
    return hit.t > EPSILON;
}

bool cylinderHit(const Ray& ray, PrimitiveHit& hit) {
    float best = INF;
    Vec3 bestNormal{0.0f, 1.0f, 0.0f};
    auto consider = [&](float t, const Vec3& normal) {
        if (t > EPSILON && t < best) {
            best = t;
            bestNormal = normal;
        }
    };
    const float a = ray.direction.x * ray.direction.x + ray.direction.z * ray.direction.z;
    if (a > 1.0e-12f) {
        const float b = 2.0f * (ray.origin.x * ray.direction.x + ray.origin.z * ray.direction.z);
        const float c = ray.origin.x * ray.origin.x + ray.origin.z * ray.origin.z - 1.0f;
        const float discriminant = b * b - 4.0f * a * c;
        if (discriminant >= 0.0f) {
            const float root = std::sqrt(discriminant);
            const float ts[2] = {(-b - root) / (2.0f * a), (-b + root) / (2.0f * a)};
            for (float t : ts) {
                const float y = ray.origin.y + ray.direction.y * t;
                if (y >= -1.0f && y <= 1.0f) {
                    const Vec3 p = ray.origin + ray.direction * t;
                    consider(t, normalize(Vec3{p.x, 0.0f, p.z}));
                }
            }
        }
    }
    if (std::fabs(ray.direction.y) > 1.0e-8f) {
        const float ts[2] = {(-1.0f - ray.origin.y) / ray.direction.y,
                             (1.0f - ray.origin.y) / ray.direction.y};
        for (int i = 0; i < 2; ++i) {
            const float t = ts[static_cast<size_t>(i)];
            const Vec3 p = ray.origin + ray.direction * t;
            if (p.x * p.x + p.z * p.z <= 1.0001f) {
                consider(t, Vec3{0.0f, i == 0 ? -1.0f : 1.0f, 0.0f});
            }
        }
    }
    if (best == INF) {
        return false;
    }
    hit.t = best;
    hit.normal = bestNormal;
    return true;
}

bool coneHit(const Ray& ray, PrimitiveHit& hit) {
    float best = INF;
    Vec3 bestNormal{0.0f, 1.0f, 0.0f};
    auto consider = [&](float t, const Vec3& normal) {
        if (t > EPSILON && t < best) {
            best = t;
            bestNormal = normal;
        }
    };
    const float a = ray.direction.x * ray.direction.x + ray.direction.z * ray.direction.z
                    - ray.direction.y * ray.direction.y * 0.25f;
    const float b = 2.0f * (ray.origin.x * ray.direction.x + ray.origin.z * ray.direction.z)
                    + (1.0f - ray.origin.y) * ray.direction.y * 0.5f;
    const float c = ray.origin.x * ray.origin.x + ray.origin.z * ray.origin.z
                    - (1.0f - ray.origin.y) * (1.0f - ray.origin.y) * 0.25f;
    if (std::fabs(a) > 1.0e-10f) {
        const float discriminant = b * b - 4.0f * a * c;
        if (discriminant >= 0.0f) {
            const float root = std::sqrt(discriminant);
            const float ts[2] = {(-b - root) / (2.0f * a), (-b + root) / (2.0f * a)};
            for (float t : ts) {
                const Vec3 p = ray.origin + ray.direction * t;
                if (p.y >= -1.0f && p.y <= 1.0f) {
                    consider(t, normalize(Vec3{p.x * 2.0f, (1.0f - p.y) * 0.5f, p.z * 2.0f}));
                }
            }
        }
    } else if (std::fabs(b) > 1.0e-10f) {
        const float t = -c / b;
        const Vec3 p = ray.origin + ray.direction * t;
        if (p.y >= -1.0f && p.y <= 1.0f) {
            consider(t, normalize(Vec3{p.x * 2.0f, (1.0f - p.y) * 0.5f, p.z * 2.0f}));
        }
    }
    if (std::fabs(ray.direction.y) > 1.0e-8f) {
        const float t = (-1.0f - ray.origin.y) / ray.direction.y;
        const Vec3 p = ray.origin + ray.direction * t;
        if (p.x * p.x + p.z * p.z <= 1.0001f) {
            consider(t, Vec3{0.0f, -1.0f, 0.0f});
        }
    }
    if (best == INF) {
        return false;
    }
    hit.t = best;
    hit.normal = bestNormal;
    return true;
}

bool primitiveHit(const Object& object, const Ray& local, PrimitiveHit& hit) {
    switch (object.primitive) {
    case Primitive::Sphere:
        return sphereHit(local, hit);
    case Primitive::Box:
        return boxHit(local, hit);
    case Primitive::Cylinder:
        return cylinderHit(local, hit);
    case Primitive::Cone:
        return coneHit(local, hit);
    case Primitive::Plane:
        if (std::fabs(local.direction.y) < 1.0e-8f) {
            return false;
        }
        hit.t = -local.origin.y / local.direction.y;
        if (hit.t <= EPSILON) {
            return false;
        }
        hit.normal = {0.0f, 1.0f, 0.0f};
        return true;
    }
    return false;
}

bool boxInterval(const Ray& ray, const Vec3& low, const Vec3& high, float& enter, float& exit) {
    enter = -INF;
    exit = INF;
    for (int axis = 0; axis < 3; ++axis) {
        const float origin = component(ray.origin, axis);
        const float direction = component(ray.direction, axis);
        const float minimum = component(low, axis);
        const float maximum = component(high, axis);
        if (std::fabs(direction) < 1.0e-8f) {
            if (origin < minimum || origin > maximum) {
                return false;
            }
            continue;
        }
        float first = (minimum - origin) / direction;
        float second = (maximum - origin) / direction;
        if (first > second) {
            std::swap(first, second);
        }
        enter = std::max(enter, first);
        exit = std::min(exit, second);
        if (enter > exit) {
            return false;
        }
    }
    return exit > EPSILON;
}

float rawTerrainHeight(const Terrain& terrain, float x, float z) {
    const float sample = fbm(Vec3{x * terrain.scale, static_cast<float>(terrain.seed) * 0.13f,
                                  z * terrain.scale},
                             terrain.octaves, terrain.seed, terrain.ridged);
    return terrain.baseHeight + sample * terrain.amplitude;
}

float gridHeight(const Renderer::TraceContext& context, float x, float z) {
    const Terrain& terrain = context.scene->terrain;
    if (context.heights == nullptr || context.heights->empty() || context.gridSize < 2) {
        return terrain.baseHeight;
    }
    const float half = terrain.size * 0.5f;
    const float gx = (x + half) / terrain.size * static_cast<float>(context.gridSize - 1);
    const float gz = (z + half) / terrain.size * static_cast<float>(context.gridSize - 1);
    if (gx < 0.0f || gz < 0.0f || gx > static_cast<float>(context.gridSize - 1)
        || gz > static_cast<float>(context.gridSize - 1)) {
        return terrain.baseHeight - std::fabs(terrain.amplitude);
    }
    const int x0 = static_cast<int>(gx);
    const int z0 = static_cast<int>(gz);
    const int x1 = std::min(x0 + 1, context.gridSize - 1);
    const int z1 = std::min(z0 + 1, context.gridSize - 1);
    const float tx = gx - static_cast<float>(x0);
    const float tz = gz - static_cast<float>(z0);
    const auto& heights = *context.heights;
    const float h00 = heights[static_cast<size_t>(z0) * static_cast<size_t>(context.gridSize) + static_cast<size_t>(x0)];
    const float h10 = heights[static_cast<size_t>(z0) * static_cast<size_t>(context.gridSize) + static_cast<size_t>(x1)];
    const float h01 = heights[static_cast<size_t>(z1) * static_cast<size_t>(context.gridSize) + static_cast<size_t>(x0)];
    const float h11 = heights[static_cast<size_t>(z1) * static_cast<size_t>(context.gridSize) + static_cast<size_t>(x1)];
    const float a = h00 + (h10 - h00) * tx;
    const float b = h01 + (h11 - h01) * tx;
    return a + (b - a) * tz;
}

Vec3 terrainNormal(const Renderer::TraceContext& context, float x, float z) {
    const float epsilon = std::max(0.015f, context.scene->terrain.size / static_cast<float>(context.gridSize) * 0.7f);
    const float left = gridHeight(context, x - epsilon, z);
    const float right = gridHeight(context, x + epsilon, z);
    const float down = gridHeight(context, x, z - epsilon);
    const float up = gridHeight(context, x, z + epsilon);
    return normalize(Vec3{left - right, 2.0f * epsilon, down - up});
}

bool terrainHit(const Renderer::TraceContext& context, const Ray& ray, Hit& hit) {
    const Terrain& terrain = context.scene->terrain;
    if (!terrain.enabled || context.heights == nullptr || context.heights->empty()) {
        return false;
    }
    const float half = terrain.size * 0.5f;
    const float padding = std::fabs(terrain.amplitude) * 2.0f + 2.0f;
    const Vec3 low{-half, terrain.baseHeight - padding, -half};
    const Vec3 high{half, terrain.baseHeight + padding, half};
    float enter = 0.0f;
    float exit = 0.0f;
    if (!boxInterval(ray, low, high, enter, exit)) {
        return false;
    }
    const float start = std::max(0.0f, enter);
    if (start >= exit) {
        return false;
    }
    constexpr int steps = 80;
    float previousT = start;
    Vec3 previous = ray.origin + ray.direction * start;
    float previousHeight = gridHeight(context, previous.x, previous.z);
    if (previous.y <= previousHeight) {
        hit.t = start;
        hit.point = previous;
        hit.normal = terrainNormal(context, previous.x, previous.z);
        hit.material = &terrain.material;
        hit.kind = HitKind::Terrain;
        return true;
    }
    for (int i = 1; i <= steps; ++i) {
        const float t = start + (exit - start) * static_cast<float>(i) / static_cast<float>(steps);
        const Vec3 point = ray.origin + ray.direction * t;
        const float height = gridHeight(context, point.x, point.z);
        if (point.y <= height) {
            float lowT = previousT;
            float highT = t;
            for (int iteration = 0; iteration < 7; ++iteration) {
                const float middle = (lowT + highT) * 0.5f;
                const Vec3 sample = ray.origin + ray.direction * middle;
                if (sample.y <= gridHeight(context, sample.x, sample.z)) {
                    highT = middle;
                } else {
                    lowT = middle;
                }
            }
            hit.t = highT;
            hit.point = ray.origin + ray.direction * hit.t;
            hit.normal = terrainNormal(context, hit.point.x, hit.point.z);
            hit.material = &terrain.material;
            hit.kind = HitKind::Terrain;
            return true;
        }
        previousT = t;
        previous = point;
        previousHeight = height;
    }
    (void)previousHeight;
    return false;
}

Vec3 waterNormal(const Renderer::TraceContext& context, const Vec3& point) {
    const Water& water = context.scene->water;
    const float frequency = std::max(0.01f, water.frequency);
    const float phase = point.x * frequency + point.z * frequency * 0.73f + context.time * water.speed;
    const float phase2 = point.x * frequency * 0.41f - point.z * frequency * 1.17f
                         + context.time * water.speed * 0.63f;
    const float dx = std::cos(phase) * water.ripple * frequency
                     + std::cos(phase2) * water.ripple * frequency * 0.41f;
    const float dz = std::cos(phase) * water.ripple * frequency * 0.73f
                     - std::cos(phase2) * water.ripple * frequency * 1.17f;
    return normalize(Vec3{-dx, 1.0f, -dz});
}

bool waterHit(const Renderer::TraceContext& context, const Ray& ray, Hit& hit) {
    const Water& water = context.scene->water;
    if (!water.enabled || std::fabs(ray.direction.y) < 1.0e-8f) {
        return false;
    }
    const float t = (water.level - ray.origin.y) / ray.direction.y;
    if (t <= EPSILON) {
        return false;
    }
    hit.t = t;
    hit.point = ray.origin + ray.direction * t;
    hit.normal = waterNormal(context, hit.point);
    hit.material = &water.material;
    hit.kind = HitKind::Water;
    return true;
}

bool intersectNode(const Renderer::TraceContext& context, int index, const Ray& ray,
                   int depth, Hit& result) {
    if (depth > 32 || index < 0 || index >= static_cast<int>(context.scene->objects.size())) {
        return false;
    }
    const Object& object = context.scene->objects[static_cast<size_t>(index)];
    if (!object.enabled) {
        return false;
    }
    PrimitiveHit primitive;
    const bool hasPrimitive = primitiveHit(object, localRay(object, ray), primitive);
    Hit best;
    if (hasPrimitive) {
        best.t = primitive.t;
        best.point = ray.origin + ray.direction * primitive.t;
        best.normal = worldNormal(object, primitive.normal);
        best.material = &object.material;
        best.kind = HitKind::Object;
        best.object = index;
    }

    if (object.csg == Csg::None) {
        if (hasPrimitive) {
            result = best;
            return true;
        }
        return false;
    }

    if (object.csg == Csg::Union) {
        bool found = hasPrimitive;
        if (found) {
            result = best;
        }
        for (int child : (*context.children)[static_cast<size_t>(index)]) {
            Hit childHit;
            if (intersectNode(context, child, ray, depth + 1, childHit)
                && (!found || childHit.t < result.t)) {
                result = childHit;
                found = true;
            }
        }
        return found;
    }

    if (!hasPrimitive) {
        return false;
    }
    if (object.csg == Csg::Subtract) {
        result = best;
        for (int child : (*context.children)[static_cast<size_t>(index)]) {
            Hit childHit;
            if (intersectNode(context, child, ray, depth + 1, childHit) && childHit.t < best.t + EPSILON) {
                return false;
            }
        }
        return true;
    }

    // Intersection CSG: the visible entry is the farthest of the entry planes.
    result = best;
    for (int child : (*context.children)[static_cast<size_t>(index)]) {
        Hit childHit;
        if (!intersectNode(context, child, ray, depth + 1, childHit)) {
            return false;
        }
        if (childHit.t > result.t) {
            result = childHit;
        }
    }
    return true;
}

void makeHierarchy(const Scene& scene, std::vector<std::vector<int>>& children, std::vector<int>& roots) {
    children.clear();
    children.resize(scene.objects.size());
    roots.clear();
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        const int parent = scene.objects[i].parent;
        if (parent >= 0 && parent < static_cast<int>(scene.objects.size()) && parent != static_cast<int>(i)) {
            children[static_cast<size_t>(parent)].push_back(static_cast<int>(i));
        } else {
            roots.push_back(static_cast<int>(i));
        }
    }
}

bool intersectScene(const Renderer::TraceContext& context, const Ray& ray, Hit& hit) {
    hit = Hit{};
    for (int root : *context.roots) {
        Hit objectHit;
        if (intersectNode(context, root, ray, 0, objectHit) && objectHit.t < hit.t) {
            hit = objectHit;
        }
    }
    Hit terrain;
    if (terrainHit(context, ray, terrain) && terrain.t < hit.t) {
        hit = terrain;
    }
    Hit water;
    if (waterHit(context, ray, water) && water.t < hit.t) {
        hit = water;
    }
    return hit.kind != HitKind::None;
}

bool occluded(const Renderer::TraceContext& context, const Ray& ray) {
    for (int root : *context.roots) {
        Hit hit;
        if (intersectNode(context, root, ray, 0, hit) && hit.t > EPSILON) {
            return true;
        }
    }
    Hit terrain;
    return terrainHit(context, ray, terrain);
}

Vec3 skyColor(const Renderer::TraceContext& context, const Vec3& direction) {
    const Sky& sky = context.scene->sky;
    const Vec3 d = normalize(direction);
    const float upward = std::max(0.0f, d.y);
    Vec3 color = mix(sky.horizon, sky.zenith, std::pow(upward, 0.48f));
    if (d.y < 0.0f) {
        color = mix(sky.horizon, sky.ground, clamp01(-d.y * 2.8f));
    }
    const Vec3 sunDirection = normalize(sky.sunDirection);
    const float sunDot = dot(d, sunDirection);
    const float disc = smoothstep(0.9992f, 0.9998f, sunDot);
    const float glow = std::pow(std::max(0.0f, sunDot), 48.0f) * 0.32f
                       + std::pow(std::max(0.0f, sunDot), 8.0f) * 0.08f;
    color += sky.sunColor * (disc * 2.2f + glow);

    if (sky.clouds && d.y > 0.015f) {
        const float cloudT = (34.0f - 2.0f) / d.y;
        if (cloudT > 0.0f) {
            const Vec3 cloudPoint = Vec3{0.0f, 2.0f, 0.0f} + d * cloudT;
            const Vec3 drift{context.time * sky.cloudSpeed, 0.0f, context.time * sky.cloudSpeed * 0.37f};
            const float n = fbm(cloudPoint * sky.cloudScale + drift, 5, 41, false) * 0.5f + 0.5f;
            const float threshold = 1.0f - clamp01(sky.cloudAmount);
            const float density = smoothstep(threshold, threshold + 0.30f, n);
            const float lit = clamp01(0.35f + sunDot * 0.65f + n * 0.25f);
            const Vec3 cloud = mix(sky.horizon * 0.38f + Vec3{0.08f, 0.09f, 0.12f},
                                   sky.sunColor * 1.15f + Vec3{0.15f, 0.15f, 0.15f}, lit);
            color = mix(color, cloud, density * 0.88f);
        }
    }

    if (sky.stars > 0.0f && d.y > -0.1f) {
        const Vec3 scaled = d * 260.0f;
        const Vec3 cell{std::floor(scaled.x), std::floor(scaled.y), std::floor(scaled.z)};
        const uint32_t hash = noiseHash(static_cast<int>(cell.x), static_cast<int>(cell.y),
                                        static_cast<int>(cell.z), 991);
        if ((hash & 1023u) == 0u) {
            color += Vec3{0.75f, 0.82f, 1.0f} * sky.stars;
        }
    }
    return color;
}

Vec3 materialColor(const Material& material, const Vec3& point) {
    const Vec3 p = point * std::max(0.001f, material.patternScale)
                   + Vec3{static_cast<float>(material.seed) * 0.17f, 0.0f,
                          static_cast<float>(material.seed) * 0.11f};
    switch (material.pattern) {
    case Pattern::Solid:
        return material.colorA;
    case Pattern::Perlin: {
        const float n = perlin(p, material.seed) * material.patternContrast;
        return mix(material.colorA, material.colorB, clamp01(0.5f + n * 0.5f));
    }
    case Pattern::Musgrave: {
        const float n = fbm(p, static_cast<int>(material.patternDetail), material.seed, true)
                        * material.patternContrast;
        return mix(material.colorA, material.colorB, clamp01(0.5f + n * 0.5f));
    }
    case Pattern::Checker: {
        const int x = static_cast<int>(std::floor(p.x));
        const int y = static_cast<int>(std::floor(p.y));
        const int z = static_cast<int>(std::floor(p.z));
        return ((x + y + z) & 1) == 0 ? material.colorA : material.colorB;
    }
    case Pattern::Stripes: {
        const float stripe = 0.5f + 0.5f * std::sin((p.x + p.y * 0.7f + p.z) * 3.0f);
        return mix(material.colorA, material.colorB, stripe);
    }
    }
    return material.colorA;
}

Vec3 bumpNormal(const Material& material, const Vec3& point, const Vec3& normal) {
    if (material.bump <= 0.0f || material.pattern == Pattern::Solid) {
        return normal;
    }
    const float scale = std::max(0.001f, material.patternScale);
    const float epsilon = 0.08f;
    const Vec3 p = point * scale;
    const float center = perlin(p, material.seed);
    const float dx = perlin(p + Vec3{epsilon, 0.0f, 0.0f}, material.seed) - center;
    const float dy = perlin(p + Vec3{0.0f, epsilon, 0.0f}, material.seed) - center;
    const float dz = perlin(p + Vec3{0.0f, 0.0f, epsilon}, material.seed) - center;
    return normalize(normal + Vec3{dx, dy, dz} * (material.bump * 5.0f));
}

Vec3 traceColor(const Renderer::TraceContext& context, const Ray& ray, int depth) {
    if (depth > MAX_TRACE_DEPTH) {
        return skyColor(context, ray.direction) * 0.25f;
    }
    Hit hit;
    if (!intersectScene(context, ray, hit)) {
        return skyColor(context, ray.direction);
    }
    const Material& material = *hit.material;
    Vec3 normal = hit.normal;
    Vec3 base = materialColor(material, hit.point);
    if (hit.kind == HitKind::Terrain) {
        const Terrain& terrain = context.scene->terrain;
        const float range = std::max(0.001f, std::fabs(terrain.amplitude) * 2.0f);
        const float height = clamp01((hit.point.y - terrain.baseHeight + std::fabs(terrain.amplitude)) / range);
        base = mix(base, material.colorB, height * 0.42f);
    }
    normal = bumpNormal(material, hit.point, normal);
    const Vec3 toSun = normalize(context.scene->sky.sunDirection);
    const float diffuse = std::max(0.0f, dot(normal, toSun));
    const bool shadowed = diffuse > 0.0f && occluded(context, {hit.point + normal * EPSILON, toSun});
    const float light = shadowed ? 0.0f : diffuse;
    Vec3 color = base * (0.16f + 0.07f * std::max(0.0f, normal.y));
    color += base * context.scene->sky.sunColor * (light * 0.88f);
    const Vec3 halfVector = normalize(toSun - ray.direction);
    const float specular = std::pow(std::max(0.0f, dot(normal, halfVector)),
                                    std::max(1.0f, material.shininess));
    color += context.scene->sky.sunColor * (material.specular * specular * (shadowed ? 0.0f : 1.0f));
    color += base * material.emission;

    if (material.reflectivity > 0.0f) {
        const Vec3 reflected = ray.direction - normal * (2.0f * dot(ray.direction, normal));
        const Ray reflectionRay{hit.point + normal * EPSILON, normalize(reflected)};
        color += traceColor(context, reflectionRay, depth + 1) * material.reflectivity;
    }
    if (material.refractivity > 0.0f) {
        const bool entering = dot(ray.direction, normal) < 0.0f;
        const Vec3 orientedNormal = entering ? normal : -normal;
        const float eta = entering ? 1.0f / std::max(1.001f, material.ior) : std::max(1.001f, material.ior);
        const float cosine = -dot(ray.direction, orientedNormal);
        const float k = 1.0f - eta * eta * (1.0f - cosine * cosine);
        if (k >= 0.0f) {
            const Vec3 refracted = ray.direction * eta
                                   + orientedNormal * (eta * cosine - std::sqrt(k));
            const Ray refractionRay{hit.point - orientedNormal * EPSILON, normalize(refracted)};
            const Vec3 transmission = traceColor(context, refractionRay, depth + 1);
            color += transmission * material.refractivity * mix(Vec3{1.0f, 1.0f, 1.0f}, base, 0.28f);
        } else {
            const Vec3 reflected = ray.direction - normal * (2.0f * dot(ray.direction, normal));
            color += traceColor(context, {hit.point + normal * EPSILON, normalize(reflected)}, depth + 1)
                     * material.refractivity;
        }
    }
    const float distance = std::max(0.0f, hit.t);
    const float haze = 1.0f - std::exp(-distance * std::max(0.0f, context.scene->sky.haze));
    color = mix(color, context.scene->sky.horizon, haze * 0.65f);
    return color;
}

Vec3 displayColor(Vec3 color, float exposure) {
    color.x = std::max(0.0f, color.x) * std::max(0.01f, exposure);
    color.y = std::max(0.0f, color.y) * std::max(0.01f, exposure);
    color.z = std::max(0.0f, color.z) * std::max(0.01f, exposure);
    color.x = std::pow(clamp01(1.0f - std::exp(-color.x)), 1.0f / 2.2f);
    color.y = std::pow(clamp01(1.0f - std::exp(-color.y)), 1.0f / 2.2f);
    color.z = std::pow(clamp01(1.0f - std::exp(-color.z)), 1.0f / 2.2f);
    return color;
}

} // namespace

Renderer::Renderer(const Scene& scene) : scene_(&scene) {}

void Renderer::setScene(const Scene& scene) {
    scene_ = &scene;
    cachedRevision_ = 0;
    heightGrid_.clear();
}

void Renderer::rebuildTerrain() {
    if (scene_ == nullptr || !scene_->terrain.enabled) {
        heightGrid_.clear();
        cachedRevision_ = scene_ != nullptr ? scene_->revision : 0;
        return;
    }
    const Terrain& terrain = scene_->terrain;
    heightGrid_.resize(static_cast<size_t>(TERRAIN_GRID) * static_cast<size_t>(TERRAIN_GRID));
    const float half = terrain.size * 0.5f;
    for (int z = 0; z < TERRAIN_GRID; ++z) {
        const float worldZ = -half + terrain.size * static_cast<float>(z) / static_cast<float>(TERRAIN_GRID - 1);
        for (int x = 0; x < TERRAIN_GRID; ++x) {
            const float worldX = -half + terrain.size * static_cast<float>(x) / static_cast<float>(TERRAIN_GRID - 1);
            heightGrid_[static_cast<size_t>(z) * static_cast<size_t>(TERRAIN_GRID) + static_cast<size_t>(x)] =
                rawTerrainHeight(terrain, worldX, worldZ);
        }
    }
    cachedRevision_ = scene_->revision;
}

RenderImage Renderer::render(int width, int height, int samples, float time) {
    RenderImage image;
    image.width = width;
    image.height = height;
    if (scene_ == nullptr || width <= 0 || height <= 0) {
        return image;
    }
    image.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    if (cachedRevision_ != scene_->revision || (scene_->terrain.enabled && heightGrid_.empty())) {
        rebuildTerrain();
    }
    std::vector<std::vector<int>> children;
    std::vector<int> roots;
    makeHierarchy(*scene_, children, roots);
    TraceContext context;
    context.scene = scene_;
    context.heights = &heightGrid_;
    context.children = &children;
    context.roots = &roots;
    context.gridSize = TERRAIN_GRID;
    context.time = time;

    unsigned workers = std::thread::hardware_concurrency();
    if (workers == 0u) {
        workers = 1u;
    }
    const size_t pixelCount = image.pixels.size();
    workers = std::max(1u, std::min(workers, static_cast<unsigned>(std::max<size_t>(1, pixelCount / 2048))));
    workers = std::min(workers, static_cast<unsigned>(height));
    const int sampleSide = samples <= 1 ? 1 : 2;
    const int sampleCount = sampleSide * sampleSide;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);

    auto renderBand = [&](unsigned band) {
        const int begin = static_cast<int>((static_cast<uint64_t>(height) * band) / workers);
        const int end = static_cast<int>((static_cast<uint64_t>(height) * (band + 1u)) / workers);
        for (int y = begin; y < end; ++y) {
            for (int x = 0; x < width; ++x) {
                Vec3 sum;
                for (int sy = 0; sy < sampleSide; ++sy) {
                    for (int sx = 0; sx < sampleSide; ++sx) {
                        const float offsetX = sampleSide == 1 ? 0.5f : (static_cast<float>(sx) + 0.5f) / 2.0f;
                        const float offsetY = sampleSide == 1 ? 0.5f : (static_cast<float>(sy) + 0.5f) / 2.0f;
                        const float ndcX = 2.0f * (static_cast<float>(x) + offsetX) / static_cast<float>(width) - 1.0f;
                        const float ndcY = 1.0f - 2.0f * (static_cast<float>(y) + offsetY) / static_cast<float>(height);
                        sum += traceColor(context, scene_->camera.ray(ndcX, ndcY, aspect), 0);
                    }
                }
                image.pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] =
                    displayColor(sum / static_cast<float>(sampleCount), scene_->sky.exposure);
            }
        }
    };
    if (workers == 1u) {
        renderBand(0);
    } else {
        std::vector<std::thread> threads;
        threads.reserve(workers);
        for (unsigned band = 0; band < workers; ++band) {
            threads.emplace_back(renderBand, band);
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
    }
    return image;
}

} // namespace thryce
