#include "render.h"
#include "noise.h"
#include "png.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <cstring>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

// Explicit SSE2 fast path for RGB565 -> RGBA8 expansion (4 pixels per iteration).
static inline void expandRowRGBA(const uint16_t* src, uint8_t* dst, int w) {
#if defined(__SSE2__)
    const __m128i zero = _mm_setzero_si128();
    const __m128i mask5 = _mm_set1_epi32(31);
    const __m128i mask6 = _mm_set1_epi32(63);
    const __m128i alpha = _mm_set1_epi32((int)0xff000000u);
    int x = 0;
    for (; x + 4 <= w; x += 4) {
        uint64_t raw64 = 0;
        std::memcpy(&raw64, src + x, 8);
        __m128i raw = _mm_cvtsi64_si128((long long)raw64);
        __m128i v = _mm_unpacklo_epi16(raw, zero);
        __m128i r5 = _mm_and_si128(_mm_srli_epi32(v, 11), mask5);
        __m128i g6 = _mm_and_si128(_mm_srli_epi32(v, 5), mask6);
        __m128i b5 = _mm_and_si128(v, mask5);
        __m128i r8 = _mm_or_si128(_mm_slli_epi32(r5, 3), _mm_srli_epi32(r5, 2));
        __m128i g8 = _mm_or_si128(_mm_slli_epi32(g6, 2), _mm_srli_epi32(g6, 4));
        __m128i b8 = _mm_or_si128(_mm_slli_epi32(b5, 3), _mm_srli_epi32(b5, 2));
        __m128i rg = _mm_or_si128(r8, _mm_slli_epi32(g8, 8));
        __m128i ba = _mm_or_si128(_mm_slli_epi32(b8, 16), alpha);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + (size_t)x * 4u), _mm_or_si128(rg, ba));
    }
    for (; x < w; ++x) {
        uint8_t r, g, b;
        expand565(src[x], r, g, b);
        uint8_t* d = dst + (size_t)x * 4u;
        d[0] = r;
        d[1] = g;
        d[2] = b;
        d[3] = 255;
    }
#else
    for (int x = 0; x < w; ++x) {
        uint8_t r, g, b;
        expand565(src[x], r, g, b);
        uint8_t* d = dst + (size_t)x * 4u;
        d[0] = r;
        d[1] = g;
        d[2] = b;
        d[3] = 255;
    }
#endif
}

// ===========================================================================
// Persistent work-stealing-ish thread pool (dynamic task counter per parallel call)
// ===========================================================================
class ThreadPool {
public:
    explicit ThreadPool(int totalThreads) {
        int n = totalThreads > 0 ? totalThreads : (int)std::thread::hardware_concurrency();
        if (n <= 0) n = 4;
        if (n > 64) n = 64;
        callerAndWorkers_ = n;
        int workerCount = n - 1;
        workers_.reserve((size_t)workerCount);
        for (int i = 0; i < workerCount; ++i) {
            workers_.emplace_back([this]() { workerLoop(); });
        }
    }

    ~ThreadPool() {
        {
            std::lock_guard<std::mutex> lk(m_);
            stop_ = true;
            ++generation_;
        }
        cv_.notify_all();
        for (auto& t : workers_) {
            if (t.joinable()) t.join();
        }
    }

    int size() const { return callerAndWorkers_; }

    template <class F>
    void parallelFor(int count, F&& fn, const std::atomic<bool>* cancel = nullptr) {
        if (count <= 0) return;
        if (workers_.empty() || count == 1) {
            for (int i = 0; i < count; ++i) {
                if (cancel && cancel->load(std::memory_order_relaxed)) return;
                fn(i);
            }
            return;
        }
        auto job = std::make_shared<Job>();
        job->fn = std::forward<F>(fn);
        job->count = count;
        job->next.store(0, std::memory_order_relaxed);
        job->remaining = (int)workers_.size();
        job->cancel = cancel;
        {
            std::lock_guard<std::mutex> lk(m_);
            currentJob_ = job;
            ++generation_;
        }
        cv_.notify_all();
        runJob(*job);
        {
            std::unique_lock<std::mutex> wl(waitM_);
            waitCv_.wait(wl, [&]() { return job->remaining == 0; });
        }
        {
            std::lock_guard<std::mutex> lk(m_);
            if (currentJob_ == job) currentJob_.reset();
        }
    }

private:
    struct Job {
        std::function<void(int)> fn;
        int count = 0;
        std::atomic<int> next{0};
        int remaining = 0;
        const std::atomic<bool>* cancel = nullptr;
    };

    void runJob(Job& job) {
        for (;;) {
            if (job.cancel && job.cancel->load(std::memory_order_relaxed)) break;
            int i = job.next.fetch_add(1, std::memory_order_relaxed);
            if (i >= job.count) break;
            job.fn(i);
        }
    }

    void workerLoop() {
        uint64_t seen = 0;
        std::unique_lock<std::mutex> lk(m_);
        for (;;) {
            cv_.wait(lk, [&]() { return stop_ || (currentJob_ && generation_ != seen); });
            if (stop_) break;
            seen = generation_;
            std::shared_ptr<Job> job = currentJob_;
            lk.unlock();
            if (job) runJob(*job);
            if (job) {
                std::lock_guard<std::mutex> wl(waitM_);
                int r = --job->remaining;
                if (r == 0) waitCv_.notify_all();
            }
            lk.lock();
        }
    }

    std::vector<std::thread> workers_;
    std::mutex m_;
    std::condition_variable cv_;
    std::shared_ptr<Job> currentJob_;
    uint64_t generation_ = 0;
    bool stop_ = false;
    int callerAndWorkers_ = 1;

    std::mutex waitM_;
    std::condition_variable waitCv_;
};

// ===========================================================================
// Interval sets and CSG
// ===========================================================================
struct Interval {
    float a = 0.0f, b = 0.0f;
};

struct IntervalSet {
    Interval iv[16];
    int n = 0;

    void clear() { n = 0; }
    void push(float a, float b) {
        if (b - a <= 1e-7f || n >= 16) return;
        iv[n].a = a;
        iv[n].b = b;
        ++n;
    }

    void normalize() {
        for (int i = 1; i < n; ++i) {
            Interval key = iv[i];
            int j = i - 1;
            while (j >= 0 && iv[j].a > key.a) {
                iv[j + 1] = iv[j];
                --j;
            }
            iv[j + 1] = key;
        }
        int out = 0;
        for (int i = 0; i < n; ++i) {
            if (out > 0 && iv[i].a <= iv[out - 1].b + 1e-7f) {
                iv[out - 1].b = std::max(iv[out - 1].b, iv[i].b);
            } else {
                iv[out++] = iv[i];
            }
        }
        n = out;
    }
};

static IntervalSet csgUnion(const IntervalSet& a, const IntervalSet& b) {
    IntervalSet r;
    for (int i = 0; i < a.n && r.n < 16; ++i) r.iv[r.n++] = a.iv[i];
    for (int i = 0; i < b.n && r.n < 16; ++i) r.iv[r.n++] = b.iv[i];
    r.normalize();
    return r;
}

static IntervalSet csgIntersect(const IntervalSet& a, const IntervalSet& b) {
    IntervalSet r;
    for (int i = 0; i < a.n; ++i) {
        for (int j = 0; j < b.n; ++j) {
            float lo = std::max(a.iv[i].a, b.iv[j].a);
            float hi = std::min(a.iv[i].b, b.iv[j].b);
            r.push(lo, hi);
            if (r.n >= 16) break;
        }
        if (r.n >= 16) break;
    }
    r.normalize();
    return r;
}

static IntervalSet csgSubtract(const IntervalSet& a, const IntervalSet& b) {
    IntervalSet r;
    for (int i = 0; i < a.n; ++i) {
        float ca = a.iv[i].a;
        float cb = a.iv[i].b;
        bool alive = true;
        for (int j = 0; j < b.n; ++j) {
            if (b.iv[j].b <= ca) continue;
            if (b.iv[j].a >= cb) break;
            if (b.iv[j].a > ca) r.push(ca, std::min(b.iv[j].a, cb));
            ca = std::max(ca, b.iv[j].b);
            if (ca >= cb) {
                alive = false;
                break;
            }
        }
        if (alive) r.push(ca, cb);
        if (r.n >= 16) break;
    }
    r.normalize();
    return r;
}

static IntervalSet combineSet(const IntervalSet& cur, const IntervalSet& other, PrimOp op) {
    if (op == PrimOp::Add) return csgUnion(cur, other);
    if (op == PrimOp::Subtract) return csgSubtract(cur, other);
    return csgIntersect(cur, other);
}

static bool slab1D(float o, float d, float lo, float hi, float& t0, float& t1) {
    if (std::fabs(d) < 1e-12f) {
        return o >= lo && o <= hi;
    }
    float inv = 1.0f / d;
    float ta = (lo - o) * inv;
    float tb = (hi - o) * inv;
    if (ta > tb) std::swap(ta, tb);
    t0 = std::max(t0, ta);
    t1 = std::min(t1, tb);
    return t0 <= t1;
}

static IntervalSet primCanonicalIntervals(PrimType type, const Vec3& lo, const Vec3& ld) {
    IntervalSet r;
    if (type == PrimType::Sphere) {
        float A = dot(ld, ld);
        if (A < 1e-12f) return r;
        float B = 2.0f * dot(lo, ld);
        float C = dot(lo, lo) - 1.0f;
        float disc = B * B - 4.0f * A * C;
        if (disc < 0.0f) return r;
        float s = std::sqrt(disc);
        float t0 = (-B - s) / (2.0f * A);
        float t1 = (-B + s) / (2.0f * A);
        r.push(t0, t1);
        return r;
    }
    if (type == PrimType::Box) {
        float t0 = -1e30f, t1 = 1e30f;
        if (!slab1D(lo.x, ld.x, -1.0f, 1.0f, t0, t1)) return r;
        if (!slab1D(lo.y, ld.y, -1.0f, 1.0f, t0, t1)) return r;
        if (!slab1D(lo.z, ld.z, -1.0f, 1.0f, t0, t1)) return r;
        r.push(t0, t1);
        return r;
    }
    if (type == PrimType::Cylinder) {
        float y0 = -1e30f, y1 = 1e30f;
        if (!slab1D(lo.y, ld.y, -1.0f, 1.0f, y0, y1)) return r;
        float A = ld.x * ld.x + ld.z * ld.z;
        float B = 2.0f * (lo.x * ld.x + lo.z * ld.z);
        float C = lo.x * lo.x + lo.z * lo.z - 1.0f;
        if (A < 1e-12f) {
            if (C > 0.0f) return r;
            r.push(y0, y1);
            return r;
        }
        float disc = B * B - 4.0f * A * C;
        if (disc < 0.0f) return r;
        float s = std::sqrt(disc);
        float a = (-B - s) / (2.0f * A);
        float b = (-B + s) / (2.0f * A);
        r.push(std::max(a, y0), std::min(b, y1));
        return r;
    }
    if (type == PrimType::Cone) {
        float y0 = -1e30f, y1 = 1e30f;
        if (!slab1D(lo.y, ld.y, -1.0f, 1.0f, y0, y1)) return r;
        // q(t) = x^2 + z^2 - ((1 - y)/2)^2 <= 0
        float A = ld.x * ld.x + ld.z * ld.z - 0.25f * ld.y * ld.y;
        float B = 2.0f * (lo.x * ld.x + lo.z * ld.z) + 0.5f * (1.0f - lo.y) * ld.y;
        float C = lo.x * lo.x + lo.z * lo.z - 0.25f * (1.0f - lo.y) * (1.0f - lo.y);
        if (std::fabs(A) < 1e-9f) {
            if (std::fabs(B) < 1e-9f) {
                if (C <= 0.0f) r.push(y0, y1);
            } else {
                float root = -C / B;
                if (B > 0.0f) {
                    r.push(y0, std::min(y1, root));
                } else {
                    r.push(std::max(y0, root), y1);
                }
            }
        } else {
            float disc = B * B - 4.0f * A * C;
            if (disc < 0.0f) {
                if (A < 0.0f) r.push(y0, y1);
            } else {
                float s = std::sqrt(disc);
                float r0 = (-B - s) / (2.0f * A);
                float r1 = (-B + s) / (2.0f * A);
                if (r0 > r1) std::swap(r0, r1);
                if (A > 0.0f) {
                    r.push(std::max(y0, r0), std::min(y1, r1));
                } else {
                    if (y0 < r0) r.push(y0, std::min(y1, r0));
                    if (y1 > r1) r.push(std::max(y0, r1), y1);
                }
            }
        }
        r.normalize();
        return r;
    }
    return r;
}

static bool primCanonicalInside(PrimType type, const Vec3& p) {
    if (type == PrimType::Sphere) return dot(p, p) <= 1.0f;
    if (type == PrimType::Box) {
        return std::fabs(p.x) <= 1.0f && std::fabs(p.y) <= 1.0f && std::fabs(p.z) <= 1.0f;
    }
    if (type == PrimType::Cylinder) {
        return p.y >= -1.0f && p.y <= 1.0f && (p.x * p.x + p.z * p.z) <= 1.0f;
    }
    if (type == PrimType::Cone) {
        if (p.y < -1.0f || p.y > 1.0f) return false;
        float rr = (1.0f - p.y) * 0.5f;
        return (p.x * p.x + p.z * p.z) <= rr * rr;
    }
    return false;
}

static Vec3 primCanonicalNormal(PrimType type, const Vec3& p) {
    if (type == PrimType::Sphere) {
        return normalize(p);
    }
    if (type == PrimType::Box) {
        float ax = std::fabs(p.x), ay = std::fabs(p.y), az = std::fabs(p.z);
        if (ax >= ay && ax >= az) return {p.x >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f};
        if (ay >= ax && ay >= az) return {0.0f, p.y >= 0.0f ? 1.0f : -1.0f, 0.0f};
        return {0.0f, 0.0f, p.z >= 0.0f ? 1.0f : -1.0f};
    }
    if (type == PrimType::Cylinder) {
        if (std::fabs(p.y) >= 0.9999f) {
            return {0.0f, p.y >= 0.0f ? 1.0f : -1.0f, 0.0f};
        }
        Vec3 n{p.x, 0.0f, p.z};
        if (dot(n, n) < 1e-12f) return {0.0f, 1.0f, 0.0f};
        return normalize(n);
    }
    if (type == PrimType::Cone) {
        if (p.y <= -0.999f) return {0.0f, -1.0f, 0.0f};
        Vec3 n{2.0f * p.x, 0.5f * (1.0f - p.y), 2.0f * p.z};
        if (dot(n, n) < 1e-12f) return {0.0f, 1.0f, 0.0f};
        return normalize(n);
    }
    return {0.0f, 1.0f, 0.0f};
}

// ===========================================================================
// Terrain heightfield cache with quadtree min/max acceleration
// ===========================================================================
struct TerrainHit {
    float t = 0.0f;
    Vec3 p;
    Vec3 n;
};

struct TerrainCache {
    TerrainParams params;
    bool valid = false;
    bool built = false;
    int res = 0;
    int levels = 0;
    float extent = 0.0f;
    float cell = 0.0f;
    float originX = 0.0f;
    float originZ = 0.0f;
    float minH = 0.0f;
    float maxH = 0.0f;
    std::vector<float> heights; // (res+1)*(res+1), z-major
    std::vector<std::vector<float>> minLv;
    std::vector<std::vector<float>> maxLv;
    Noise noise;

    static bool sameParams(const TerrainParams& a, const TerrainParams& b) {
        // Only geometry-affecting fields require heightfield/quadtree regeneration.
        return a.enabled == b.enabled && a.seed == b.seed && a.octaves == b.octaves &&
               a.frequency == b.frequency && a.lacunarity == b.lacunarity && a.gain == b.gain &&
               a.height == b.height && a.offset == b.offset && a.ridge == b.ridge && a.warp == b.warp &&
               a.terrace == b.terrace && a.island == b.island && a.baseLevel == b.baseLevel &&
               a.res == b.res && a.extent == b.extent;
    }

    static float evalHeight(const TerrainParams& tp, const Noise& n, const Vec3& off, float x, float z) {
        float wx = x * tp.frequency;
        float wz = z * tp.frequency;
        Vec3 p{wx + off.x, off.y, wz + off.z};
        if (tp.warp > 0.001f) {
            float w1 = n.perlin3(p.x * 0.55f, p.y * 0.55f, p.z * 0.55f);
            float w2 = n.perlin3(p.x * 0.55f + 5.2f, p.y * 0.55f + 1.3f, p.z * 0.55f + 9.7f);
            p.x += w1 * tp.warp;
            p.z += w2 * tp.warp;
        }
        float base = 0.5f + 0.5f * n.fbm(p, tp.octaves, tp.lacunarity, tp.gain);
        float rd = n.ridged(p, tp.octaves, tp.lacunarity, tp.gain);
        float v = mixf(base, rd, saturate(tp.ridge));
        if (tp.terrace > 0.5f) {
            float steps = tp.terrace;
            float scaled = v * steps;
            float fl = std::floor(scaled);
            float frac = scaled - fl;
            float sm = smoothstep(0.0f, 0.38f, frac);
            v = (fl + sm) / steps;
        }
        v = saturate(v);
        if (tp.island > 0.001f) {
            float rad = std::sqrt(x * x + z * z) / (tp.extent * 0.5f);
            float fall = saturate(1.0f - rad * (0.70f + tp.island));
            fall = fall * fall * (3.0f - 2.0f * fall);
            v *= fall;
        }
        return (v - tp.offset) * tp.height + tp.baseLevel;
    }

    void configure(const TerrainParams& tp, ThreadPool& pool) {
        if (valid && sameParams(tp, params)) return;
        params = tp;
        valid = true;
        built = false;
        if (!tp.enabled) return;

        int r = tp.res;
        if (r < 64) r = 64;
        if (r > 512) r = 512;
        // Force power of two.
        int p2 = 64;
        while (p2 * 2 <= r) p2 *= 2;
        r = p2;
        res = r;
        extent = std::max(16.0f, tp.extent);
        cell = extent / (float)res;
        originX = -extent * 0.5f;
        originZ = -extent * 0.5f;

        noise.reseed(tp.seed);
        Vec3 off = hashColorOffset(tp.seed);
        int stride = res + 1;
        heights.assign((size_t)stride * (size_t)stride, 0.0f);
        pool.parallelFor(stride, [&](int j) {
            float z = originZ + (float)j * cell;
            float* row = heights.data() + (size_t)j * (size_t)stride;
            for (int i = 0; i < stride; ++i) {
                float x = originX + (float)i * cell;
                row[i] = evalHeight(tp, noise, off, x, z);
            }
        });

        minH = 1e30f;
        maxH = -1e30f;
        for (float hh : heights) {
            minH = std::min(minH, hh);
            maxH = std::max(maxH, hh);
        }

        levels = 1;
        int tmp = res;
        while (tmp > 1) {
            tmp >>= 1;
            ++levels;
        }
        minLv.clear();
        maxLv.clear();
        minLv.resize((size_t)levels);
        maxLv.resize((size_t)levels);

        // Level 0: per-cell min/max over the four corner heights.
        minLv[0].assign((size_t)res * (size_t)res, 0.0f);
        maxLv[0].assign((size_t)res * (size_t)res, 0.0f);
        for (int j = 0; j < res; ++j) {
            const float* r0 = heights.data() + (size_t)j * (size_t)stride;
            const float* r1 = heights.data() + (size_t)(j + 1) * (size_t)stride;
            for (int i = 0; i < res; ++i) {
                float h00 = r0[i], h10 = r0[i + 1], h01 = r1[i], h11 = r1[i + 1];
                float mn = std::min(std::min(h00, h10), std::min(h01, h11));
                float mx = std::max(std::max(h00, h10), std::max(h01, h11));
                minLv[0][(size_t)j * (size_t)res + (size_t)i] = mn;
                maxLv[0][(size_t)j * (size_t)res + (size_t)i] = mx;
            }
        }
        for (int l = 1; l < levels; ++l) {
            int n = res >> l;
            int np = n << 1;
            minLv[l].assign((size_t)n * (size_t)n, 0.0f);
            maxLv[l].assign((size_t)n * (size_t)n, 0.0f);
            for (int j = 0; j < n; ++j) {
                for (int i = 0; i < n; ++i) {
                    float mn = 1e30f, mx = -1e30f;
                    for (int cz = 0; cz < 2; ++cz) {
                        for (int cx = 0; cx < 2; ++cx) {
                            int ci = i * 2 + cx;
                            int cj = j * 2 + cz;
                            size_t idx = (size_t)cj * (size_t)np + (size_t)ci;
                            mn = std::min(mn, minLv[l - 1][idx]);
                            mx = std::max(mx, maxLv[l - 1][idx]);
                        }
                    }
                    minLv[l][(size_t)j * (size_t)n + (size_t)i] = mn;
                    maxLv[l][(size_t)j * (size_t)n + (size_t)i] = mx;
                }
            }
        }
        built = true;
    }

    float sampleHeight(float x, float z) const {
        float fx = (x - originX) / cell;
        float fz = (z - originZ) / cell;
        int maxI = res;
        if (fx < 0.0f) fx = 0.0f;
        if (fx > (float)maxI) fx = (float)maxI;
        if (fz < 0.0f) fz = 0.0f;
        if (fz > (float)maxI) fz = (float)maxI;
        int ix = (int)fx;
        int iz = (int)fz;
        if (ix >= res) ix = res - 1;
        if (iz >= res) iz = res - 1;
        float u = fx - (float)ix;
        float v = fz - (float)iz;
        int stride = res + 1;
        const float* rA = heights.data() + (size_t)iz * (size_t)stride;
        const float* rB = heights.data() + (size_t)(iz + 1) * (size_t)stride;
        float h00 = rA[ix], h10 = rA[ix + 1], h01 = rB[ix], h11 = rB[ix + 1];
        float a = mixf(h00, h10, u);
        float b = mixf(h01, h11, u);
        return mixf(a, b, v);
    }

    static bool rayTriangle(const Vec3& o, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c,
                            float& t) {
        Vec3 e1 = b - a;
        Vec3 e2 = c - a;
        Vec3 pvec = cross(d, e2);
        float det = dot(e1, pvec);
        if (std::fabs(det) < 1e-10f) return false;
        float inv = 1.0f / det;
        Vec3 tvec = o - a;
        float u = dot(tvec, pvec) * inv;
        if (u < -1e-5f || u > 1.0f + 1e-5f) return false;
        Vec3 qvec = cross(tvec, e1);
        float v = dot(d, qvec) * inv;
        if (v < -1e-5f || u + v > 1.0f + 1e-5f) return false;
        t = dot(e2, qvec) * inv;
        return true;
    }

    bool traverse(int l, int ix, int iz, const Vec3& o, const Vec3& d, float tMin, float& bestT, bool any,
                  TerrainHit& out) const {
        int n = res >> l;
        float span = cell * (float)(1 << l);
        float x0 = originX + (float)ix * span;
        float x1 = x0 + span;
        float z0 = originZ + (float)iz * span;
        float z1 = z0 + span;

        float t0 = tMin, t1 = bestT;
        if (std::fabs(d.x) < 1e-12f) {
            if (o.x < x0 || o.x > x1) return false;
        } else {
            float inv = 1.0f / d.x;
            float ta = (x0 - o.x) * inv;
            float tb = (x1 - o.x) * inv;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            if (t0 > t1) return false;
        }
        if (std::fabs(d.z) < 1e-12f) {
            if (o.z < z0 || o.z > z1) return false;
        } else {
            float inv = 1.0f / d.z;
            float ta = (z0 - o.z) * inv;
            float tb = (z1 - o.z) * inv;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            if (t0 > t1) return false;
        }

        size_t idx = (size_t)iz * (size_t)n + (size_t)ix;
        float mn = minLv[l][idx];
        float mx = maxLv[l][idx];
        float ya = o.y + d.y * t0;
        float yb = o.y + d.y * t1;
        float ylo = std::min(ya, yb), yhi = std::max(ya, yb);
        if (yhi < mn || ylo > mx) return false;

        if (l == 0) {
            int stride = res + 1;
            const float* rA = heights.data() + (size_t)iz * (size_t)stride;
            const float* rB = heights.data() + (size_t)(iz + 1) * (size_t)stride;
            float h00 = rA[ix], h10 = rA[ix + 1], h01 = rB[ix], h11 = rB[ix + 1];
            Vec3 v00{x0, h00, z0};
            Vec3 v10{x1, h10, z0};
            Vec3 v11{x1, h11, z1};
            Vec3 v01{x0, h01, z1};
            float tt = 0.0f;
            bool hitA = rayTriangle(o, d, v00, v10, v11, tt);
            if (hitA && tt > tMin && tt < bestT) {
                bestT = tt;
            } else {
                hitA = false;
            }
            float tt2 = 0.0f;
            bool hitB = rayTriangle(o, d, v00, v11, v01, tt2);
            if (hitB && tt2 > tMin && tt2 < bestT) {
                bestT = tt2;
                hitA = true;
                tt = tt2;
            } else {
                hitB = false;
            }
            if (!hitA && !hitB) return false;
            if (any) return true;
            float th = hitA ? tt : tt2;
            Vec3 p = o + d * th;
            float delta = cell * 0.75f;
            float hx1 = sampleHeight(p.x + delta, p.z);
            float hx0 = sampleHeight(p.x - delta, p.z);
            float hz1 = sampleHeight(p.x, p.z + delta);
            float hz0 = sampleHeight(p.x, p.z - delta);
            float dhdx = (hx1 - hx0) / (2.0f * delta);
            float dhdz = (hz1 - hz0) / (2.0f * delta);
            Vec3 nn = normalize(Vec3{-dhdx, 1.0f, -dhdz});
            if (dot(nn, d) > 0.0f) nn = -nn;
            out.t = th;
            out.p = p;
            out.n = nn;
            return true;
        }

        int cl = l - 1;
        bool hitAny = false;
        for (int cz = 0; cz < 2; ++cz) {
            for (int cx = 0; cx < 2; ++cx) {
                if (traverse(cl, ix * 2 + cx, iz * 2 + cz, o, d, tMin, bestT, any, out)) {
                    hitAny = true;
                    if (any) return true;
                }
            }
        }
        return hitAny;
    }

    bool intersect(const Vec3& o, const Vec3& d, float tmin, float tmax, bool any, TerrainHit& hit) const {
        if (!built) return false;
        float bestT = tmax;
        return traverse(levels - 1, 0, 0, o, d, tmin, bestT, any, hit);
    }
};

static bool refractDir(const Vec3& I, const Vec3& N, float eta, Vec3& out) {
    float cosi = -dot(N, I);
    if (cosi < 0.0f) cosi = -cosi; // N should face incident ray
    float k = 1.0f - eta * eta * (1.0f - cosi * cosi);
    if (k < 0.0f) return false;
    out = I * eta + N * (eta * cosi - std::sqrt(k));
    return true;
}

// ===========================================================================
// Prepared scene structures
// ===========================================================================
struct PreparedPrim {
    const Primitive* src = nullptr;
    PrimType type = PrimType::Sphere;
    PrimOp op = PrimOp::Add;
    Mat3 rot;
    Vec3 pos;
    Vec3 invScale{1.0f, 1.0f, 1.0f};
};

struct PreparedGroup {
    int start = 0;
    int count = 0;
};

struct PreparedScene {
    const Scene* scene = nullptr;
    std::vector<PreparedPrim> prims;
    std::vector<PreparedGroup> groups;
    Vec3 sunDir{0.0f, 1.0f, 0.0f};
    Vec3 hazeColor{0.7f, 0.7f, 0.7f};
    float time = 0.0f;
    int maxDepth = 4;
};

struct ObjectHit {
    float t = 0.0f;
    Vec3 p;
    Vec3 n;
    const Material* mat = nullptr;
};

struct HitInfo {
    int kind = -1; // 0 terrain, 1 object, 2 water
    float t = 0.0f;
    Vec3 p;
    Vec3 n;
    const Material* mat = nullptr;
};

static bool pointInsideGroup(const PreparedScene& ps, const PreparedGroup& g, const Vec3& p) {
    bool inside = false;
    bool first = true;
    int end = std::min(g.start + g.count, (int)ps.prims.size());
    for (int k = g.start; k < end; ++k) {
        const PreparedPrim& pr = ps.prims[(size_t)k];
        Vec3 local = mul(pr.rot.transposeMul(p - pr.pos), pr.invScale);
        bool in = primCanonicalInside(pr.type, local);
        if (first) {
            inside = in;
            first = false;
        } else if (pr.op == PrimOp::Add) {
            inside = inside || in;
        } else if (pr.op == PrimOp::Subtract) {
            inside = inside && !in;
        } else {
            inside = inside && in;
        }
    }
    return inside;
}

static IntervalSet groupIntervals(const PreparedScene& ps, const PreparedGroup& g, const Vec3& o, const Vec3& d) {
    IntervalSet cur;
    int end = std::min(g.start + g.count, (int)ps.prims.size());
    bool first = true;
    for (int k = g.start; k < end; ++k) {
        const PreparedPrim& pr = ps.prims[(size_t)k];
        Vec3 lo = mul(pr.rot.transposeMul(o - pr.pos), pr.invScale);
        Vec3 ld = mul(pr.rot.transposeMul(d), pr.invScale);
        IntervalSet iv = primCanonicalIntervals(pr.type, lo, ld);
        if (first) {
            cur = iv;
            first = false;
        } else {
            cur = combineSet(cur, iv, pr.op);
        }
        if (cur.n == 0 && pr.op != PrimOp::Add) {
            // Could still become non-empty later for union; keep going.
        }
    }
    return cur;
}

// ===========================================================================
// Renderer implementation
// ===========================================================================
static constexpr int MAX_GROUP_PRIMS = 24;
static constexpr int TILE = 16;

struct Renderer::Impl {
    mutable ThreadPool pool;
    TerrainCache terrain;
    Noise skyNoise{1337};
    Noise matNoise{4242};
    std::array<float, 4096> gammaLut{};

    explicit Impl(int threads) : pool(threads) {
        for (int i = 0; i < 4096; ++i) {
            float x = (float)i / 4095.0f;
            float g = std::pow(x, 1.0f / 2.2f);
            gammaLut[(size_t)i] = g * 255.0f;
        }
    }

    Vec3 skyColor(const SkyParams& sk, const Vec3& dirIn, float time) const {
        Vec3 d = normalize(dirIn);
        float h = d.y;
        Vec3 col;
        if (h >= 0.0f) {
            float t = std::pow(saturate(h), 0.52f);
            col = mix(sk.horizon, sk.zenith, t);
            float hz = std::pow(1.0f - saturate(h), 9.0f) * 0.55f;
            col = mix(col, sk.hazeColor, hz);
        } else {
            col = mix(sk.horizon, sk.ground, saturate(-h * 5.0f));
        }

        Vec3 L = sunDir(sk);
        float sd = dot(d, L);
        if (sd > 0.0f) {
            float glow = std::pow(sd, sk.glowPower) * sk.sunGlow;
            float cosA = std::cos(radians(sk.sunSize));
            float disc = smoothstep(cosA - 0.0007f, cosA + 0.0007f, sd);
            float wide = std::pow(sd, 7.0f) * 0.09f * sk.sunGlow;
            col += sk.sunColor * (glow * 0.72f + disc * 1.45f + wide);
        }
        if (sk.moonEnabled) {
            Vec3 MD = moonDir(sk);
            float md = dot(d, MD);
            if (md > 0.0f) {
                float cosM = std::cos(radians(sk.moonSize));
                float mdisc = smoothstep(cosM - 0.0012f, cosM + 0.0012f, md);
                float mhalo = std::pow(md, 180.0f) * 0.30f + std::pow(md, 12.0f) * 0.08f;
                col += sk.moonColor * (mhalo + mdisc * 1.15f);
            }
        }
        if (sk.stars && h > 0.01f) {
            Vec3 q = d * 210.0f;
            int ix = (int)std::floor(q.x), iy = (int)std::floor(q.y), iz = (int)std::floor(q.z);
            uint32_t hs = hashU32((uint32_t)ix * 73856093u ^ (uint32_t)iy * 19349663u ^
                                  (uint32_t)iz * 83492791u);
            float rnd = (float)(hs & 0xffffu) / 65535.0f;
            if (rnd < 0.025f) {
                float jx = (float)((hs >> 16) & 255u) / 255.0f;
                float jy = (float)((hs >> 8) & 255u) / 255.0f;
                float jz = (float)((hs >> 24) & 255u) / 255.0f;
                Vec3 center{(float)ix + 0.25f + 0.5f * jx, (float)iy + 0.25f + 0.5f * jy,
                            (float)iz + 0.25f + 0.5f * jz};
                float d2 = lengthSq(q - center);
                if (d2 < 0.032f) {
                    float br = 1.0f - std::sqrt(d2) * (1.0f / 0.179f);
                    br = br * br * smoothstep(0.01f, 0.22f, h);
                    col += Vec3{0.85f, 0.92f, 1.0f} * (br * 1.7f);
                }
            }
        }

        if (sk.clouds && h > 0.012f) {
            float inv = 1.0f / (h + 0.16f);
            float drift = time * sk.cloudSpeed;
            float cs = sk.cloudScale;
            float sc = 0.58f * inv * cs;
            Vec3 cp{d.x * sc + drift * 1.7f, d.z * sc - drift * 0.9f, 0.37f + drift * 0.18f};
            float fraw = skyNoise.fbm(cp, sk.cloudOctaves, 2.05f, 0.52f);
            float n1 = saturate(0.5f + fraw * 2.2f);
            float thresh = 0.82f - sk.cloudCover * 0.62f;
            float alpha = smoothstep(thresh, thresh + sk.cloudSharp, n1);
            if (alpha > 0.002f) {
                Vec3 cpL = cp + Vec3{L.x, L.z, 0.0f} * 0.22f;
                int octL = std::max(2, sk.cloudOctaves - 2);
                float fL = skyNoise.fbm(cpL, octL, 2.05f, 0.54f);
                float nL = saturate(0.5f + fL * 2.2f);
                float lit = saturate(0.55f + (n1 - nL) * 3.4f);
                Vec3 ccol = mix(sk.cloudDark, sk.cloudLight, lit);
                float facing = saturate(sd);
                ccol += sk.sunColor * (std::pow(facing, 8.0f) * 0.22f);
                float fade = smoothstep(0.0f, 0.11f, h) * sk.cloudOpacity;
                alpha = saturate(alpha * fade);
                col = mix(col, ccol, alpha);
            }
        }
        return col;
    }

    Vec3 ambientSky(const SkyParams& sk, const Vec3& n) const {
        Vec3 grad;
        if (n.y >= 0.0f) {
            grad = mix(sk.horizon, sk.zenith, std::pow(saturate(n.y), 2.2f));
        } else {
            grad = mix(sk.horizon, sk.ground, saturate(-n.y));
        }
        return grad * sk.ambient;
    }

    float materialScalar(const Material& m, const Vec3& p) const {
        Vec3 q = p * m.texScale + Vec3{m.seedOffset, m.seedOffset * 1.37f, m.seedOffset * 0.71f};
        switch ((TexType)m.tex) {
            case TexType::Solid: return 0.0f;
            case TexType::Marble: return matNoise.fbm(q * 0.65f, 3, 2.0f, 0.5f);
            case TexType::Wood: return matNoise.fbm(q * 0.75f, 3, 2.0f, 0.5f);
            case TexType::Granite: return matNoise.turbulence(q, 3, 2.0f, 0.5f);
            case TexType::Mottled: return matNoise.fbm(q, 3, 2.0f, 0.5f);
            case TexType::Checker: return matNoise.fbm(q, 2, 2.0f, 0.5f);
            case TexType::Strata: return matNoise.fbm(q * 0.6f, 3, 2.0f, 0.5f);
            case TexType::Ridged: return matNoise.ridged(q, 3, 2.0f, 0.5f) - 0.5f;
        }
        return 0.0f;
    }

    Vec3 materialAlbedo(const Material& m, const Vec3& p) const {
        TexType tt = (TexType)m.tex;
        if (tt == TexType::Solid) return m.color1;
        Vec3 q = p * m.texScale + Vec3{m.seedOffset, m.seedOffset * 1.37f, m.seedOffset * 0.71f};
        float t = 0.5f;
        switch (tt) {
            case TexType::Marble: {
                float turb = matNoise.turbulence(q * 0.55f, 4, 2.0f, 0.5f);
                float v = std::sin((q.x * 0.65f + q.z * 0.25f + q.y * 0.15f) * m.texAmp +
                                   turb * m.texAmp * 2.2f);
                t = 0.5f + 0.5f * v;
                break;
            }
            case TexType::Wood: {
                float r = std::sqrt(q.x * q.x + q.z * q.z);
                float turb = matNoise.fbm(q * 0.5f, 4, 2.0f, 0.5f);
                float v = std::sin(r * m.texAmp * 2.0f + turb * m.texAmp * 2.0f);
                t = 0.5f + 0.5f * v;
                break;
            }
            case TexType::Granite: {
                float v = matNoise.turbulence(q, 4, 2.0f, 0.5f);
                t = saturate(v * 1.35f);
                break;
            }
            case TexType::Mottled: {
                float v = matNoise.fbm(q, 4, 2.0f, 0.5f);
                t = saturate(0.5f + 0.5f * v);
                break;
            }
            case TexType::Checker: {
                int cx = (int)std::floor(q.x), cy = (int)std::floor(q.y), cz = (int)std::floor(q.z);
                t = ((cx + cy + cz) & 1) ? 1.0f : 0.0f;
                break;
            }
            case TexType::Strata: {
                float turb = matNoise.fbm(q * 0.5f, 4, 2.0f, 0.5f);
                float v = std::sin(q.y * m.texAmp * 1.6f + turb * m.texAmp * 1.8f);
                t = 0.5f + 0.5f * v;
                break;
            }
            case TexType::Ridged: {
                t = matNoise.ridged(q, 4, 2.0f, 0.5f);
                break;
            }
            default: break;
        }
        t = saturate((t - 0.5f) * m.texContrast + 0.5f);
        return mix(m.color1, m.color2, t);
    }

    Vec3 terrainAlbedo(const TerrainParams& tp, const Vec3& p, const Vec3& n) const {
        float t = saturate((p.y - terrain.minH) / std::max(0.001f, terrain.maxH - terrain.minH));
        Vec3 c;
        if (t < 0.38f) {
            c = mix(tp.colorLow, tp.colorMid, smoothstep(0.0f, 0.38f, t));
        } else if (t < 0.70f) {
            c = mix(tp.colorMid, tp.colorHigh, smoothstep(0.38f, 0.70f, t));
        } else {
            c = mix(tp.colorHigh, tp.colorPeak, smoothstep(0.70f, 1.0f, t));
        }
        float slope = 1.0f - n.y;
        float rockMix = smoothstep(0.22f, 0.72f, slope) * 0.45f;
        c = mix(c, tp.colorHigh * 0.90f, rockMix);
        float detail = terrain.noise.fbm(Vec3{p.x * tp.texScale, p.y * tp.texScale * 1.7f, p.z * tp.texScale},
                                         4, 2.0f, 0.5f);
        float band = std::sin(p.y * tp.texScale * 5.5f + detail * 2.4f);
        c *= (1.0f + detail * tp.colorVariation + band * 0.085f);
        return {saturate(c.x), saturate(c.y), saturate(c.z)};
    }

    Vec3 waterNormal(const WaterParams& wp, const Vec3& p, float time, float dist) const {
        struct Wave {
            float dx, dz, k, w, a;
        };
        static const Wave waves[5] = {
            {0.94f, 0.34f, 0.34f, 1.10f, 1.00f},
            {-0.42f, 0.91f, 0.63f, 1.70f, 0.56f},
            {0.71f, -0.70f, 1.05f, 2.30f, 0.30f},
            {-0.82f, -0.57f, 1.75f, 3.10f, 0.15f},
            {0.17f, -0.98f, 2.65f, 4.10f, 0.085f},
        };
        float dhdx = 0.0f, dhdz = 0.0f;
        float sc = wp.rippleScale;
        float amp = wp.rippleAmp;
        float ph0 = time * wp.rippleSpeed;
        for (int i = 0; i < 5; ++i) {
            const Wave& w = waves[i];
            float k = w.k * sc;
            float phase = (p.x * w.dx + p.z * w.dz) * k + ph0 * w.w;
            float slope = amp * w.a * k * std::cos(phase);
            // Attenuate fine waves with distance to avoid far-field shimmer aliasing.
            float att = 1.0f / (1.0f + dist * k * 0.042f);
            dhdx += slope * w.dx * att;
            dhdz += slope * w.dz * att;
        }
        return normalize(Vec3{-dhdx, 1.0f, -dhdz});
    }

    bool occluded(const PreparedScene& ps, const Vec3& o, const Vec3& d, float maxT) const {
        TerrainHit tmp;
        if (terrain.intersect(o, d, 1e-4f, maxT, true, tmp)) return true;
        for (const PreparedGroup& g : ps.groups) {
            IntervalSet cur = groupIntervals(ps, g, o, d);
            for (int i = 0; i < cur.n; ++i) {
                if (cur.iv[i].a < maxT && cur.iv[i].b > 1e-4f) return true;
            }
        }
        return false;
    }

    bool intersectObjects(const PreparedScene& ps, const Vec3& o, const Vec3& d, float tmin, float tmax,
                          ObjectHit& out) const {
        bool found = false;
        float bestT = tmax;
        for (const PreparedGroup& g : ps.groups) {
            int end = std::min(g.start + g.count, (int)ps.prims.size());
            int cnt = end - g.start;
            if (cnt <= 0 || cnt > MAX_GROUP_PRIMS) continue;
            IntervalSet leaves[MAX_GROUP_PRIMS];
            IntervalSet cur;
            bool first = true;
            for (int k = 0; k < cnt; ++k) {
                const PreparedPrim& pr = ps.prims[(size_t)(g.start + k)];
                Vec3 lo = mul(pr.rot.transposeMul(o - pr.pos), pr.invScale);
                Vec3 ld = mul(pr.rot.transposeMul(d), pr.invScale);
                leaves[k] = primCanonicalIntervals(pr.type, lo, ld);
                if (first) {
                    cur = leaves[k];
                    first = false;
                } else {
                    cur = combineSet(cur, leaves[k], pr.op);
                }
            }
            float tCand = -1.0f;
            for (int i = 0; i < cur.n; ++i) {
                if (cur.iv[i].a >= tmin) {
                    tCand = cur.iv[i].a;
                    break;
                }
                if (cur.iv[i].b > tmin) {
                    tCand = cur.iv[i].b;
                    break;
                }
            }
            if (tCand <= 0.0f || tCand >= bestT) continue;

            Vec3 p = o + d * tCand;
            float tol = 1e-3f * std::max(1.0f, std::fabs(tCand));
            int bestLeaf = -1;
            float bestDist = 1e30f;
            for (int k = 0; k < cnt; ++k) {
                for (int i = 0; i < leaves[k].n; ++i) {
                    float da = std::fabs(leaves[k].iv[i].a - tCand);
                    float db = std::fabs(leaves[k].iv[i].b - tCand);
                    float dist = std::min(da, db);
                    if (dist < bestDist) {
                        bestDist = dist;
                        bestLeaf = k;
                    }
                }
            }
            Vec3 nn{0.0f, 1.0f, 0.0f};
            const Material* m = nullptr;
            if (bestLeaf >= 0 && bestDist <= tol * 4.0f + 1e-4f) {
                const PreparedPrim& pr = ps.prims[(size_t)(g.start + bestLeaf)];
                Vec3 lp = mul(pr.rot.transposeMul(p - pr.pos), pr.invScale);
                Vec3 ln = primCanonicalNormal(pr.type, lp);
                nn = normalize(pr.rot * mul(ln, pr.invScale));
                m = &pr.src->mat;
            } else {
                const PreparedPrim& pr = ps.prims[(size_t)(g.start + (bestLeaf >= 0 ? bestLeaf : 0))];
                Vec3 lp = mul(pr.rot.transposeMul(p - pr.pos), pr.invScale);
                Vec3 ln = primCanonicalNormal(pr.type, lp);
                nn = normalize(pr.rot * mul(ln, pr.invScale));
                m = &pr.src->mat;
            }
            Vec3 testP = p - nn * 0.0018f;
            if (!pointInsideGroup(ps, g, testP)) nn = -nn;

            bestT = tCand;
            found = true;
            out.t = tCand;
            out.p = p;
            out.n = nn;
            out.mat = m;
        }
        return found;
    }

    Vec3 traceRay(const PreparedScene& ps, const Vec3& ro, const Vec3& rd, int depth, bool underwater) const;

    Vec3 shadeWater(const PreparedScene& ps, const Vec3& ro, const Vec3& rd, float t, int depth) const {
        const Scene* sc = ps.scene;
        const SkyParams& sk = sc->sky;
        const WaterParams& wp = sc->water;
        Vec3 p = ro + rd * t;
        Vec3 n = waterNormal(wp, p, ps.time, t);
        Vec3 V = -rd;
        Vec3 L = ps.sunDir;

        Vec3 reflDir = reflectDir(rd, n);
        if (reflDir.y < 0.01f) reflDir.y = 0.01f;
        reflDir = normalize(reflDir);
        Vec3 reflCol;
        if (depth < ps.maxDepth) {
            Vec3 o2 = p + reflDir * 0.004f;
            reflCol = traceRay(ps, o2, reflDir, depth + 1, false);
        } else {
            reflCol = skyColor(sk, reflDir, ps.time);
        }

        Vec3 glowTerm = wp.glow;
        if (glowTerm.x + glowTerm.y + glowTerm.z > 0.01f) {
            float lv = skyNoise.fbm(Vec3{p.x * 0.085f, 0.37f, p.z * 0.085f}, 4, 2.05f, 0.55f);
            float hot = saturate(0.5f + lv * 2.0f);
            hot = hot * hot;
            glowTerm = glowTerm * (0.30f + 2.1f * hot);
        }
        Vec3 traced = wp.color + glowTerm;
        if (wp.transparency > 0.001f && depth < ps.maxDepth) {
            Vec3 refrDir;
            float eta = 1.0f / 1.33f;
            if (refractDir(rd, n, eta, refrDir)) {
                Vec3 o2 = p + refrDir * 0.004f;
                Vec3 uc = traceRay(ps, o2, refrDir, depth + 1, true);
                traced = mix(wp.color + wp.glow, mul(uc, wp.underwaterTint), saturate(wp.transparency));
            }
        }
        float R = saturate(wp.reflectivity);
        Vec3 col = reflCol * R + traced * (1.0f - R);

        if (wp.specular > 0.0f) {
            Vec3 H = normalize(L + V);
            float sp = std::pow(std::max(dot(n, H), 0.0f), wp.shininess);
            col += sk.sunColor * (sp * wp.specular * 1.6f);
        }
        float fog = sk.hazeMax * (1.0f - std::exp(-t * sk.hazeDensity));
        col = mix(col, ps.hazeColor, saturate(fog));
        return col;
    }

    Vec3 shadeHit(const PreparedScene& ps, const Vec3& ro, const Vec3& rd, const HitInfo& hit, int depth) const {
        (void)ro;
        const Scene* sc = ps.scene;
        const SkyParams& sk = sc->sky;
        Vec3 p = hit.p;
        Vec3 n = hit.n;
        Vec3 V = -rd;
        Vec3 L = ps.sunDir;

        Vec3 albedo;
        float diffuse = 0.9f, ambient = 0.4f, specular = 0.1f, shininess = 32.0f;
        float reflectivity = 0.0f, transparency = 0.0f, ior = 1.5f;
        Vec3 specColor{1.0f, 1.0f, 1.0f}, reflectTint{1.0f, 1.0f, 1.0f}, refractTint{1.0f, 1.0f, 1.0f};
        Vec3 glow{0.0f, 0.0f, 0.0f};

        if (hit.kind == 0) {
            const TerrainParams& tp = sc->terrain;
            albedo = terrainAlbedo(tp, p, n);
            diffuse = 0.94f;
            ambient = 1.10f;
            specular = tp.specular;
            shininess = tp.shininess;
        } else {
            const Material& m = *hit.mat;
            albedo = materialAlbedo(m, p);
            diffuse = m.diffuse;
            ambient = m.ambient;
            specular = m.specular;
            shininess = m.shininess;
            specColor = m.specColor;
            reflectivity = m.reflectivity;
            transparency = m.transparency;
            ior = m.ior;
            reflectTint = m.reflectTint;
            refractTint = m.refractTint;
            glow = m.glow;
            if (m.bump > 0.001f) {
                Vec3 t1 = normalize(cross(n, std::fabs(n.y) < 0.9f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f}));
                Vec3 t2 = cross(n, t1);
                float h0 = materialScalar(m, p);
                float h1 = materialScalar(m, p + t1 * 0.25f);
                float h2 = materialScalar(m, p + t2 * 0.25f);
                n = normalize(n - (t1 * (h1 - h0) + t2 * (h2 - h0)) * (m.bump * 3.0f));
            }
        }

        Vec3 sn = n;
        if (dot(sn, rd) > 0.0f) sn = -sn; // lighting normal should face the viewer side
        // Note: for refraction we still need the geometric outward normal; kept in n.

        float ndl = dot(sn, L);
        float diff = std::max(ndl, 0.0f);
        float shadow = 1.0f;
        if (diff > 0.0f && diffuse > 0.0f) {
            Vec3 shadowOrigin = p + n * 0.008f + L * 0.002f;
            if (occluded(ps, shadowOrigin, L, 1e6f)) shadow = 0.0f;
        }
        Vec3 col = mul(albedo, ambientSky(sk, sn) * ambient + sk.sunColor * (diff * shadow * diffuse));
        if (specular > 0.0f && shadow > 0.0f && ndl > 0.0f) {
            Vec3 H = normalize(L + V);
            float sp = std::pow(std::max(dot(sn, H), 0.0f), shininess);
            col += mul(specColor, sk.sunColor) * (sp * specular * shadow);
        }

        float R = saturate(reflectivity);
        float T = saturate(transparency);
        Vec3 out = col * std::max(0.0f, 1.0f - R - T);

        if (R > 0.001f && depth < ps.maxDepth) {
            Vec3 rdir = reflectDir(rd, n);
            Vec3 o2 = p + rdir * 0.0035f;
            Vec3 rc = traceRay(ps, o2, rdir, depth + 1, false);
            out += mul(rc, reflectTint) * R;
        }
        if (T > 0.001f && depth < ps.maxDepth) {
            bool entering = dot(rd, n) < 0.0f;
            Vec3 nr = entering ? n : -n;
            float eta = entering ? (1.0f / std::max(1.001f, ior)) : std::max(1.001f, ior);
            Vec3 rdir;
            bool ok = refractDir(rd, nr, eta, rdir);
            if (!ok) {
                rdir = reflectDir(rd, n);
                Vec3 o2 = p + rdir * 0.0035f;
                out += mul(traceRay(ps, o2, rdir, depth + 1, false), refractTint) * T;
            } else {
                Vec3 o2 = p + rdir * 0.0035f;
                out += mul(traceRay(ps, o2, rdir, depth + 1, false), refractTint) * T;
            }
        }
        out += glow;

        float fog = sk.hazeMax * (1.0f - std::exp(-hit.t * sk.hazeDensity));
        out = mix(out, ps.hazeColor, saturate(fog));
        return out;
    }

    void prepareScene(const Scene& scene, float time, PreparedScene& ps) const {
        ps.scene = &scene;
        ps.sunDir = sunDir(scene.sky);
        ps.hazeColor = scene.sky.hazeColor;
        ps.time = time;
        ps.maxDepth = std::max(1, std::min(8, scene.maxDepth));
        ps.prims.clear();
        ps.groups.clear();

        int lastGroup = 0;
        bool haveGroup = false;
        PreparedGroup curGroup;
        for (const Primitive& pr : scene.prims) {
            if (!pr.visible) continue;
            float sx = std::max(1e-4f, std::fabs(pr.scale.x));
            float sy = std::max(1e-4f, std::fabs(pr.scale.y));
            float sz = std::max(1e-4f, std::fabs(pr.scale.z));
            PreparedPrim pp;
            pp.src = &pr;
            pp.type = pr.type;
            pp.op = pr.op;
            pp.rot = rotationEuler(pr.rot);
            pp.pos = pr.pos;
            pp.invScale = {1.0f / sx, 1.0f / sy, 1.0f / sz};
            bool newGroup = !haveGroup || pr.group != lastGroup || curGroup.count >= MAX_GROUP_PRIMS;
            if (newGroup) {
                if (haveGroup) ps.groups.push_back(curGroup);
                curGroup.start = (int)ps.prims.size();
                curGroup.count = 0;
                lastGroup = pr.group;
                haveGroup = true;
                pp.op = PrimOp::Add; // first primitive seeds the CSG group
            }
            ps.prims.push_back(pp);
            ++curGroup.count;
        }
        if (haveGroup) ps.groups.push_back(curGroup);
    }

    void render(const Scene& scene, const Camera& cam, int width, int height, int ssaa, float time,
                RenderOutput& out, std::atomic<bool>* cancel, bool wantRgba) {
        using Clock = std::chrono::steady_clock;
        auto t0 = Clock::now();

        int w = std::max(1, width);
        int h = std::max(1, height);
        int aa = std::max(1, std::min(4, ssaa));
        out.width = w;
        out.height = h;
        out.rtMs = 0.0;
        out.ditherMs = 0.0;

        PreparedScene ps;
        prepareScene(scene, time, ps);
        terrain.configure(scene.terrain, pool);

        Vec3 fwd = normalize(cam.target - cam.pos);
        Vec3 upWorld{0.0f, 1.0f, 0.0f};
        if (std::fabs(dot(fwd, upWorld)) > 0.999f) upWorld = {0.0f, 0.0f, 1.0f};
        Vec3 right = normalize(cross(fwd, upWorld));
        Vec3 up = cross(right, fwd);
        float aspect = (float)w / (float)h;
        float halfH = std::tan(radians(clampf(cam.fov, 5.0f, 140.0f)) * 0.5f);
        float halfW = halfH * aspect;

        std::vector<float> hdr((size_t)w * (size_t)h * 3u, 0.0f);

        int nx = (w + TILE - 1) / TILE;
        int ny = (h + TILE - 1) / TILE;
        int tasks = nx * ny;
        pool.parallelFor(
            tasks,
            [&](int task) {
                if (cancel && cancel->load(std::memory_order_relaxed)) return;
                int tx = task % nx;
                int ty = task / nx;
                int x0 = tx * TILE;
                int y0 = ty * TILE;
                int x1 = std::min(w, x0 + TILE);
                int y1 = std::min(h, y0 + TILE);
                for (int y = y0; y < y1; ++y) {
                    for (int x = x0; x < x1; ++x) {
                        Vec3 acc{0.0f, 0.0f, 0.0f};
                        for (int j = 0; j < aa; ++j) {
                            for (int i = 0; i < aa; ++i) {
                                float sx = ((float)x + ((float)i + 0.5f) / (float)aa) / (float)w;
                                float sy = ((float)y + ((float)j + 0.5f) / (float)aa) / (float)h;
                                float ndcX = (2.0f * sx - 1.0f) * halfW;
                                float ndcY = (1.0f - 2.0f * sy) * halfH;
                                Vec3 dir = normalize(fwd + right * ndcX + up * ndcY);
                                acc += traceRay(ps, cam.pos, dir, 0, false);
                            }
                        }
                        float inv = 1.0f / (float)(aa * aa);
                        size_t idx = ((size_t)y * (size_t)w + (size_t)x) * 3u;
                        hdr[idx + 0] = acc.x * inv;
                        hdr[idx + 1] = acc.y * inv;
                        hdr[idx + 2] = acc.z * inv;
                    }
                }
            },
            cancel);

        auto t1 = Clock::now();
        out.rtMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        if (cancel && cancel->load(std::memory_order_relaxed)) {
            out.rgb565.clear();
            out.rgba8.clear();
            return;
        }

        ditherTo565(hdr, w, h, scene.exposure, out.rgb565);
        auto t2 = Clock::now();
        out.ditherMs = std::chrono::duration<double, std::milli>(t2 - t1).count();

        if (wantRgba) {
            out.rgba8.resize((size_t)w * (size_t)h * 4u);
            const uint16_t* src = out.rgb565.data();
            uint8_t* dst = out.rgba8.data();
            for (int y = 0; y < h; ++y) {
                expandRowRGBA(src + (size_t)y * (size_t)w, dst + (size_t)y * (size_t)w * 4u, w);
            }
        } else {
            out.rgba8.clear();
        }
    }

    void ditherTo565(const std::vector<float>& hdr, int w, int h, float exposure, std::vector<uint16_t>& out) const {
        out.resize((size_t)w * (size_t)h);
        float ex = exposure;
        int bands = std::min(pool.size(), std::max(1, h / 32));
        if (bands < 1) bands = 1;
        const int halo = 8;
        struct BandCtx {
            const std::vector<float>* hdr;
            const std::array<float, 4096>* lut;
            std::vector<uint16_t>* out;
            int w, h, bands, halo;
            float ex;
        };
        BandCtx ctx{&hdr, &gammaLut, &out, w, h, bands, halo, ex};
        pool.parallelFor(bands, [&](int b) {
            int y0 = (int)((int64_t)b * ctx.h / ctx.bands);
            int y1 = (int)((int64_t)(b + 1) * ctx.h / ctx.bands);
            int yStart = std::max(0, y0 - ctx.halo);
            std::vector<float> errCur((size_t)ctx.w * 3u, 0.0f);
            std::vector<float> errNxt((size_t)ctx.w * 3u, 0.0f);

            constexpr float w5 = 255.0f / 31.0f;
            constexpr float w6 = 255.0f / 63.0f;

            auto sampleChannel = [&](size_t base, int c) -> float {
                float v = (*ctx.hdr)[base + (size_t)c] * ctx.ex;
                if (v < 0.0f) v = 0.0f;
                if (v > 1.0f) v = 1.0f;
                int idx = (int)(v * 4095.0f + 0.5f);
                if (idx < 0) idx = 0;
                if (idx > 4095) idx = 4095;
                return (*ctx.lut)[(size_t)idx];
            };

            for (int y = yStart; y < y1; ++y) {
                bool ltr = (y & 1) == 0;
                size_t rowBase = (size_t)y * (size_t)ctx.w * 3u;
                if (ltr) {
                    for (int x = 0; x < ctx.w; ++x) {
                        size_t eb = (size_t)x * 3u;
                        size_t pb = rowBase + eb;
                        float vr = sampleChannel(pb, 0) + errCur[eb + 0];
                        float vg = sampleChannel(pb, 1) + errCur[eb + 1];
                        float vb = sampleChannel(pb, 2) + errCur[eb + 2];
                        vr = clampf(vr, 0.0f, 255.0f);
                        vg = clampf(vg, 0.0f, 255.0f);
                        vb = clampf(vb, 0.0f, 255.0f);
                        int qr = (int)(vr * (31.0f / 255.0f) + 0.5f);
                        int qg = (int)(vg * (63.0f / 255.0f) + 0.5f);
                        int qb = (int)(vb * (31.0f / 255.0f) + 0.5f);
                        if (qr > 31) qr = 31;
                        if (qg > 63) qg = 63;
                        if (qb > 31) qb = 31;
                        float er = vr - (float)qr * w5;
                        float eg = vg - (float)qg * w6;
                        float ebv = vb - (float)qb * w5;
                        if (x + 1 < ctx.w) {
                            size_t e1 = (size_t)(x + 1) * 3u;
                            errCur[e1 + 0] += er * (7.0f / 16.0f);
                            errCur[e1 + 1] += eg * (7.0f / 16.0f);
                            errCur[e1 + 2] += ebv * (7.0f / 16.0f);
                        }
                        if (x > 0) {
                            size_t e1 = (size_t)(x - 1) * 3u;
                            errNxt[e1 + 0] += er * (3.0f / 16.0f);
                            errNxt[e1 + 1] += eg * (3.0f / 16.0f);
                            errNxt[e1 + 2] += ebv * (3.0f / 16.0f);
                        }
                        errNxt[eb + 0] += er * (5.0f / 16.0f);
                        errNxt[eb + 1] += eg * (5.0f / 16.0f);
                        errNxt[eb + 2] += ebv * (5.0f / 16.0f);
                        if (x + 1 < ctx.w) {
                            size_t e1 = (size_t)(x + 1) * 3u;
                            errNxt[e1 + 0] += er * (1.0f / 16.0f);
                            errNxt[e1 + 1] += eg * (1.0f / 16.0f);
                            errNxt[e1 + 2] += ebv * (1.0f / 16.0f);
                        }
                        if (y >= y0) {
                            uint16_t px = (uint16_t)((qr << 11) | (qg << 5) | qb);
                            (*ctx.out)[(size_t)y * (size_t)ctx.w + (size_t)x] = px;
                        }
                    }
                } else {
                    for (int x = ctx.w - 1; x >= 0; --x) {
                        size_t eb = (size_t)x * 3u;
                        size_t pb = rowBase + eb;
                        float vr = sampleChannel(pb, 0) + errCur[eb + 0];
                        float vg = sampleChannel(pb, 1) + errCur[eb + 1];
                        float vb = sampleChannel(pb, 2) + errCur[eb + 2];
                        vr = clampf(vr, 0.0f, 255.0f);
                        vg = clampf(vg, 0.0f, 255.0f);
                        vb = clampf(vb, 0.0f, 255.0f);
                        int qr = (int)(vr * (31.0f / 255.0f) + 0.5f);
                        int qg = (int)(vg * (63.0f / 255.0f) + 0.5f);
                        int qb = (int)(vb * (31.0f / 255.0f) + 0.5f);
                        if (qr > 31) qr = 31;
                        if (qg > 63) qg = 63;
                        if (qb > 31) qb = 31;
                        float er = vr - (float)qr * w5;
                        float eg = vg - (float)qg * w6;
                        float ebv = vb - (float)qb * w5;
                        if (x > 0) {
                            size_t e1 = (size_t)(x - 1) * 3u;
                            errCur[e1 + 0] += er * (7.0f / 16.0f);
                            errCur[e1 + 1] += eg * (7.0f / 16.0f);
                            errCur[e1 + 2] += ebv * (7.0f / 16.0f);
                        }
                        if (x + 1 < ctx.w) {
                            size_t e1 = (size_t)(x + 1) * 3u;
                            errNxt[e1 + 0] += er * (3.0f / 16.0f);
                            errNxt[e1 + 1] += eg * (3.0f / 16.0f);
                            errNxt[e1 + 2] += ebv * (3.0f / 16.0f);
                        }
                        errNxt[eb + 0] += er * (5.0f / 16.0f);
                        errNxt[eb + 1] += eg * (5.0f / 16.0f);
                        errNxt[eb + 2] += ebv * (5.0f / 16.0f);
                        if (x > 0) {
                            size_t e1 = (size_t)(x - 1) * 3u;
                            errNxt[e1 + 0] += er * (1.0f / 16.0f);
                            errNxt[e1 + 1] += eg * (1.0f / 16.0f);
                            errNxt[e1 + 2] += ebv * (1.0f / 16.0f);
                        }
                        if (y >= y0) {
                            uint16_t px = (uint16_t)((qr << 11) | (qg << 5) | qb);
                            (*ctx.out)[(size_t)y * (size_t)ctx.w + (size_t)x] = px;
                        }
                    }
                }
                errCur.swap(errNxt);
                std::fill(errNxt.begin(), errNxt.end(), 0.0f);
            }
        });
    }
};

Vec3 Renderer::Impl::traceRay(const PreparedScene& ps, const Vec3& ro, const Vec3& rd, int depth, bool underwater) const {
    const Scene* sc = ps.scene;
    const float tmin = 0.001f;
    const float tmax = 1e8f;

    TerrainHit th;
    bool hasTerrain = terrain.intersect(ro, rd, tmin, tmax, false, th);
    HitInfo hit;
    float bestT = tmax;
    if (hasTerrain) {
        bestT = th.t;
        hit.kind = 0;
        hit.t = th.t;
        hit.p = th.p;
        hit.n = th.n;
    }

    ObjectHit oh;
    if (intersectObjects(ps, ro, rd, tmin, bestT, oh)) {
        bestT = oh.t;
        hit.kind = 1;
        hit.t = oh.t;
        hit.p = oh.p;
        hit.n = oh.n;
        hit.mat = oh.mat;
    }

    const WaterParams& wp = sc->water;
    if (wp.enabled && !underwater && rd.y < -1e-6f && ro.y > wp.level + 1e-4f) {
        float tw = (wp.level - ro.y) / rd.y;
        if (tw > tmin && tw < bestT) {
            bestT = tw;
            hit.kind = 2;
            hit.t = tw;
        }
    }

    if (hit.kind < 0) return skyColor(sc->sky, rd, ps.time);
    if (hit.kind == 2) return shadeWater(ps, ro, rd, hit.t, depth);
    return shadeHit(ps, ro, rd, hit, depth);
}

Renderer::Renderer(int threads) : impl_(std::make_unique<Impl>(threads)) {}
Renderer::~Renderer() = default;

void Renderer::render(const Scene& scene, const Camera& cam, int width, int height, int ssaa, float time,
                      RenderOutput& out, std::atomic<bool>* cancel, bool wantRgba) {
    impl_->render(scene, cam, width, height, ssaa, time, out, cancel, wantRgba);
}
