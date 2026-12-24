#include "tracer.hpp"
#include "dither.hpp"
#include "noise.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#if defined(__AVX512F__)
#include <immintrin.h>
#endif

namespace thryce {

// ---------------------------------------------------------------------------
// ThreadPool
// ---------------------------------------------------------------------------

ThreadPool::ThreadPool(int numThreads) {
    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    int total = (numThreads > 0) ? numThreads : hw;
    workers_.reserve(std::max(0, total - 1));
    for (int i = 0; i < total - 1; ++i) {
        workers_.emplace_back(&ThreadPool::workerLoop, this, i);
    }
}

ThreadPool::~ThreadPool() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        stopping_ = true;
        ++generation_;
    }
    cvStart_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
}

void ThreadPool::workerLoop(int /*id*/) {
    uint64_t seenGen = 0;
    for (;;) {
        const std::function<void(int, int)>* fn = nullptr;
        int total = 0;
        int grain = 1;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cvStart_.wait(lock, [&] { return stopping_ || generation_ != seenGen; });
            if (stopping_) return;
            seenGen = generation_;
            fn = jobFn_;
            total = totalCount_;
            grain = grain_;
        }

        for (;;) {
            int start = nextIdx_.fetch_add(grain, std::memory_order_relaxed);
            if (start >= total) break;
            int end = std::min(start + grain, total);
            (*fn)(start, end);
        }

        if (activeWorkers_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            std::lock_guard<std::mutex> lock(mu_);
            cvDone_.notify_one();
        }
    }
}

void ThreadPool::parallelFor(int count, int grain, const std::function<void(int, int)>& fn) {
    if (count <= 0) return;
    if (workers_.empty() || count <= grain) {
        fn(0, count);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        jobFn_ = &fn;
        totalCount_ = count;
        grain_ = std::max(1, grain);
        nextIdx_.store(0, std::memory_order_relaxed);
        activeWorkers_.store(static_cast<int>(workers_.size()), std::memory_order_relaxed);
        ++generation_;
    }
    cvStart_.notify_all();

    // Calling thread participates in work stealing
    for (;;) {
        int start = nextIdx_.fetch_add(grain_, std::memory_order_relaxed);
        if (start >= count) break;
        int end = std::min(start + grain_, count);
        fn(start, end);
    }

    std::unique_lock<std::mutex> lock(mu_);
    cvDone_.wait(lock, [&] { return activeWorkers_.load(std::memory_order_acquire) == 0; });
}

// ---------------------------------------------------------------------------
// Analytic Primitives + Exact Interval CSG
// ---------------------------------------------------------------------------

namespace {

struct Interval {
    float t0, t1;
    Vec3 n0, n1;
    int mat0, mat1;
    Vec3 lp0, lp1;
};

constexpr int kMaxIv = 16;

struct IvList {
    Interval v[kMaxIv];
    int n = 0;

    void push(const Interval& iv) {
        if (n < kMaxIv && iv.t1 > iv.t0 + 1e-6f) {
            v[n++] = iv;
        }
    }
};

// Double-precision real cubic solver for depressed/general cubic x^3 + a x^2 + b x + c = 0
int solveCubicD(double a, double b, double c, double r[3]) {
    const double sqA = a * a;
    const double p = (1.0 / 3.0) * (-(1.0 / 3.0) * sqA + b);
    const double q = 0.5 * ((2.0 / 27.0) * a * sqA - (1.0 / 3.0) * a * b + c);
    const double cbP = p * p * p;
    const double D = q * q + cbP;
    const double sub = a * (1.0 / 3.0);

    if (std::fabs(D) < 1e-14) {
        if (std::fabs(q) < 1e-14) {
            r[0] = -sub;
            return 1;
        }
        double u = std::cbrt(-q);
        r[0] = 2.0 * u - sub;
        r[1] = -u - sub;
        return 2;
    } else if (D < 0.0) {
        double phi = (1.0 / 3.0) * std::acos(std::clamp(-q / std::sqrt(-cbP), -1.0, 1.0));
        double t = 2.0 * std::sqrt(-p);
        r[0] = t * std::cos(phi) - sub;
        r[1] = -t * std::cos(phi + 1.0471975511965976) - sub;
        r[2] = -t * std::cos(phi - 1.0471975511965976) - sub;
        return 3;
    } else {
        double sD = std::sqrt(D);
        double u = std::cbrt(sD - q);
        double v = -std::cbrt(sD + q);
        r[0] = u + v - sub;
        return 1;
    }
}

int solveQuadD(double b, double c, double r[2]) {
    double disc = b * b - 4.0 * c;
    if (disc < 0.0) return 0;
    if (disc < 1e-14) {
        r[0] = -0.5 * b;
        return 1;
    }
    double s = std::sqrt(disc);
    r[0] = 0.5 * (-b - s);
    r[1] = 0.5 * (-b + s);
    return 2;
}

// Ferrari quartic solver for x^4 + c3 x^3 + c2 x^2 + c1 x + c0 = 0
int solveQuarticD(double c3, double c2, double c1, double c0, double roots[4]) {
    const double sqA = c3 * c3;
    const double p = -0.375 * sqA + c2;
    const double q = 0.125 * sqA * c3 - 0.5 * c3 * c2 + c1;
    const double r = -(3.0 / 256.0) * sqA * sqA + (1.0 / 16.0) * sqA * c2 - 0.25 * c3 * c1 + c0;

    int num = 0;
    double sub = 0.25 * c3;

    if (std::fabs(r) < 1e-12) {
        double cr[3];
        int cn = solveCubicD(0.0, p, q, cr);
        for (int i = 0; i < cn; ++i) roots[num++] = cr[i] - sub;
        roots[num++] = -sub;
    } else {
        double cr[3];
        solveCubicD(-0.5 * p, -r, 0.5 * r * p - 0.125 * q * q, cr);
        double z = cr[0];
        double u = z * z - r;
        double v = 2.0 * z - p;
        if (u < 0.0 && u > -1e-11) u = 0.0;
        if (v < 0.0 && v > -1e-11) v = 0.0;
        if (u < 0.0 || v < 0.0) return 0;
        u = std::sqrt(u);
        v = std::sqrt(v);
        double qr[2];
        int n1 = solveQuadD(q < 0.0 ? -v : v, z - u, qr);
        for (int i = 0; i < n1; ++i) roots[num++] = qr[i] - sub;
        int n2 = solveQuadD(q < 0.0 ? v : -v, z + u, qr);
        for (int i = 0; i < n2; ++i) roots[num++] = qr[i] - sub;
    }
    for (int i = 1; i < num; ++i) {
        double key = roots[i];
        int j = i - 1;
        while (j >= 0 && roots[j] > key) {
            roots[j + 1] = roots[j];
            --j;
        }
        roots[j + 1] = key;
    }
    return num;
}

void intersectPrimitiveLocal(const SceneNode& node, const Vec3& o, const Vec3& d, IvList& out) {
    out.n = 0;
    const int mat = node.materialId;

    switch (node.prim) {
        case PrimType::Sphere: {
            float a = dot(d, d);
            float b = dot(o, d);
            float c = dot(o, o) - 1.0f;
            float disc = b * b - a * c;
            if (disc <= 0.0f) return;
            float sd = std::sqrt(disc);
            float invA = 1.0f / a;
            float t0 = (-b - sd) * invA;
            float t1 = (-b + sd) * invA;
            Vec3 p0 = o + d * t0;
            Vec3 p1 = o + d * t1;
            out.push({t0, t1, p0, -p1, mat, mat, p0, p1});
            return;
        }
        case PrimType::Box: {
            float t0 = -kInf, t1 = kInf;
            Vec3 n0{0, 1, 0}, n1{0, -1, 0};
            for (int axis = 0; axis < 3; ++axis) {
                float oa = o[axis], da = d[axis];
                if (std::fabs(da) < 1e-10f) {
                    if (oa < -1.0f || oa > 1.0f) return;
                } else {
                    float inv = 1.0f / da;
                    float s0 = (-1.0f - oa) * inv;
                    float s1 = (1.0f - oa) * inv;
                    Vec3 na{0, 0, 0}, nb{0, 0, 0};
                    na[axis] = -1.0f;
                    nb[axis] = 1.0f;
                    if (s0 > s1) {
                        std::swap(s0, s1);
                        std::swap(na, nb);
                    }
                    if (s0 > t0) { t0 = s0; n0 = na; }
                    if (s1 < t1) { t1 = s1; n1 = -nb; }
                    if (t0 > t1) return;
                }
            }
            out.push({t0, t1, n0, n1, mat, mat, o + d * t0, o + d * t1});
            return;
        }
        case PrimType::Cylinder: {
            // Finite capped cylinder: x^2 + z^2 <= 1, y in [-1, 1]
            float a = d.x * d.x + d.z * d.z;
            float t0 = -kInf, t1 = kInf;
            Vec3 n0{0, 1, 0}, n1{0, -1, 0};
            if (a < 1e-10f) {
                if (o.x * o.x + o.z * o.z > 1.0f) return;
            } else {
                float b = o.x * d.x + o.z * d.z;
                float c = o.x * o.x + o.z * o.z - 1.0f;
                float disc = b * b - a * c;
                if (disc <= 0.0f) return;
                float sd = std::sqrt(disc);
                float invA = 1.0f / a;
                t0 = (-b - sd) * invA;
                t1 = (-b + sd) * invA;
                Vec3 p0 = o + d * t0;
                Vec3 p1 = o + d * t1;
                n0 = {p0.x, 0.0f, p0.z};
                n1 = {-p1.x, 0.0f, -p1.z};
            }
            if (std::fabs(d.y) < 1e-10f) {
                if (o.y < -1.0f || o.y > 1.0f) return;
            } else {
                float inv = 1.0f / d.y;
                float sy0 = (-1.0f - o.y) * inv;
                float sy1 = (1.0f - o.y) * inv;
                Vec3 ny0{0, -1, 0}, ny1{0, 1, 0};
                if (sy0 > sy1) { std::swap(sy0, sy1); std::swap(ny0, ny1); }
                if (sy0 > t0) { t0 = sy0; n0 = ny0; }
                if (sy1 < t1) { t1 = sy1; n1 = -ny1; }
                if (t0 > t1) return;
            }
            out.push({t0, t1, n0, n1, mat, mat, o + d * t0, o + d * t1});
            return;
        }
        case PrimType::Cone: {
            // Finite capped cone: base radius 1 at y=-1, apex at y=+1
            // Inside iff y in [-1, 1] && x^2 + z^2 <= 0.25 * (1 - y)^2
            float ts[8];
            int nt = 0;
            // Plane intersections y=-1 and y=+1
            if (std::fabs(d.y) > 1e-10f) {
                ts[nt++] = (-1.0f - o.y) / d.y;
                ts[nt++] = (1.0f - o.y) / d.y;
            }
            // Quadratic cone surface: x^2 + z^2 - 0.25*(1-y)^2 = 0
            float ox = o.x, oz = o.z, oy1 = 1.0f - o.y;
            float a = d.x * d.x + d.z * d.z - 0.25f * d.y * d.y;
            float b = ox * d.x + oz * d.z + 0.25f * oy1 * d.y;
            float c = ox * ox + oz * oz - 0.25f * oy1 * oy1;
            if (std::fabs(a) < 1e-9f) {
                if (std::fabs(b) > 1e-9f) ts[nt++] = -c / (2.0f * b);
            } else {
                float disc = b * b - a * c;
                if (disc >= 0.0f) {
                    float sd = std::sqrt(disc);
                    ts[nt++] = (-b - sd) / a;
                    ts[nt++] = (-b + sd) / a;
                }
            }
            if (nt < 2) return;
            for (int i = 1; i < nt; ++i) {
                float key = ts[i];
                int j = i - 1;
                while (j >= 0 && ts[j] > key) {
                    ts[j + 1] = ts[j];
                    --j;
                }
                ts[j + 1] = key;
            }

            auto inside = [&](float t) -> bool {
                Vec3 p = o + d * t;
                if (p.y < -1.0f || p.y > 1.0f) return false;
                float r = 0.5f * (1.0f - p.y);
                return p.x * p.x + p.z * p.z <= r * r + 1e-5f;
            };
            auto surfNormal = [&](float t) -> Vec3 {
                Vec3 p = o + d * t;
                if (std::fabs(p.y + 1.0f) < 1e-3f) return {0, -1, 0};
                if (std::fabs(p.y - 1.0f) < 1e-3f) return {0, 1, 0};
                float radial = std::sqrt(p.x * p.x + p.z * p.z);
                if (radial < 1e-5f) return {0, 1, 0};
                return normalize(Vec3{p.x, radial * 0.5f, p.z});
            };

            bool found = false;
            float best0 = 0.0f, best1 = 0.0f;
            for (int i = 0; i + 1 < nt; ++i) {
                if (ts[i + 1] - ts[i] < 1e-6f) continue;
                float mid = 0.5f * (ts[i] + ts[i + 1]);
                if (inside(mid)) {
                    if (!found) {
                        best0 = ts[i];
                        best1 = ts[i + 1];
                        found = true;
                    } else {
                        best1 = ts[i + 1];
                    }
                }
            }
            if (found) {
                Vec3 n0 = surfNormal(best0);
                Vec3 n1 = -surfNormal(best1);
                out.push({best0, best1, n0, n1, mat, mat, o + d * best0, o + d * best1});
            }
            return;
        }
        case PrimType::Pyramid: {
            // Convex 5-half-space square pyramid: base y=-1, apex (0,1,0), base corners (+-1, -1, +-1)
            static const Vec3 kPlanes[5] = {
                {0.0f, -1.0f, 0.0f},          // y >= -1 -> -y <= 1
                {2.0f, 1.0f, 0.0f},           // 2x + y <= 1
                {-2.0f, 1.0f, 0.0f},          // -2x + y <= 1
                {0.0f, 1.0f, 2.0f},           // 2z + y <= 1
                {0.0f, 1.0f, -2.0f},          // -2z + y <= 1
            };
            float t0 = -kInf, t1 = kInf;
            Vec3 n0{0, 1, 0}, n1{0, -1, 0};
            for (int i = 0; i < 5; ++i) {
                float num = 1.0f - dot(kPlanes[i], o);
                float den = dot(kPlanes[i], d);
                if (std::fabs(den) < 1e-10f) {
                    if (num < 0.0f) return;
                } else {
                    float t = num / den;
                    if (den < 0.0f) {
                        if (t > t0) { t0 = t; n0 = kPlanes[i]; }
                    } else {
                        if (t < t1) { t1 = t; n1 = -kPlanes[i]; }
                    }
                    if (t0 > t1) return;
                }
            }
            out.push({t0, t1, normalize(n0), normalize(n1), mat, mat, o + d * t0, o + d * t1});
            return;
        }
        case PrimType::Torus: {
            // Major radius R=1.0, minor radius r=torusMinor, lying in XZ plane
            const double R = 1.0;
            const double r = static_cast<double>(clampf(node.torusMinor, 0.05f, 0.95f));
            // Bounding box slab reject first
            float bx = static_cast<float>(R + r) + 0.01f;
            float by = static_cast<float>(r) + 0.01f;
            float bt0 = -kInf, bt1 = kInf;
            float ext[3] = {bx, by, bx};
            for (int axis = 0; axis < 3; ++axis) {
                float oa = o[axis], da = d[axis];
                if (std::fabs(da) < 1e-10f) {
                    if (std::fabs(oa) > ext[axis]) return;
                } else {
                    float inv = 1.0f / da;
                    float s0 = (-ext[axis] - oa) * inv;
                    float s1 = (ext[axis] - oa) * inv;
                    if (s0 > s1) std::swap(s0, s1);
                    if (s0 > bt0) bt0 = s0;
                    if (s1 < bt1) bt1 = s1;
                    if (bt0 > bt1) return;
                }
            }

            // Normalize direction for better numerical conditioning in quartic
            double dLen = std::sqrt(double(d.x) * d.x + double(d.y) * d.y + double(d.z) * d.z);
            if (dLen < 1e-12) return;
            double invLen = 1.0 / dLen;
            double dx = d.x * invLen, dy = d.y * invLen, dz = d.z * invLen;
            double ox = o.x, oy = o.y, oz = o.z;

            // Shift ray origin close to torus center to preserve precision when camera is far
            double shift = -(ox * dx + oy * dy + oz * dz);
            double sx = ox + dx * shift;
            double sy = oy + dy * shift;
            double sz = oz + dz * shift;

            double sumDSq = 1.0; // normalized
            double e = sx * sx + sy * sy + sz * sz - R * R - r * r;
            double f = sx * dx + sy * dy + sz * dz;
            double fourR2 = 4.0 * R * R;

            double c3 = 4.0 * f;
            double c2 = 2.0 * e + 4.0 * f * f + fourR2 * dy * dy;
            double c1 = 4.0 * f * e + 2.0 * fourR2 * sy * dy;
            double c0 = e * e - fourR2 * (r * r - sy * sy);
            (void)sumDSq;

            double roots[4];
            int nr = solveQuarticD(c3, c2, c1, c0, roots);
            if (nr < 2) return;

            auto torusN = [&](const Vec3& p) -> Vec3 {
                float radXZ = std::sqrt(p.x * p.x + p.z * p.z);
                if (radXZ < 1e-6f) return {0, 1, 0};
                float k = static_cast<float>(R) / radXZ;
                return normalize(Vec3{p.x - p.x * k, p.y, p.z - p.z * k});
            };

            // Pair roots into inside intervals (0-1, 2-3)
            for (int i = 0; i + 1 < nr; i += 2) {
                float t0 = static_cast<float>((roots[i] + shift) * invLen);
                float t1 = static_cast<float>((roots[i + 1] + shift) * invLen);
                if (t1 - t0 > 1e-5f) {
                    Vec3 p0 = o + d * t0;
                    Vec3 p1 = o + d * t1;
                    out.push({t0, t1, torusN(p0), -torusN(p1), mat, mat, p0, p1});
                }
            }
            return;
        }
        case PrimType::Plane: {
            // Half-space y <= 0
            if (std::fabs(d.y) < 1e-10f) {
                if (o.y <= 0.0f) {
                    out.push({-kInf, kInf, {0, 1, 0}, {0, -1, 0}, mat, mat, o, o});
                }
                return;
            }
            float t = -o.y / d.y;
            if (d.y < 0.0f) {
                Vec3 p = o + d * t;
                out.push({t, kInf, {0, 1, 0}, {0, -1, 0}, mat, mat, p, p});
            } else {
                Vec3 p = o + d * t;
                out.push({-kInf, t, {0, 1, 0}, {0, -1, 0}, mat, mat, p, p});
            }
            return;
        }
        default:
            return;
    }
}

void csgMergeUnion(const IvList& a, const IvList& b, IvList& out) {
    Interval all[kMaxIv * 2];
    int m = 0;
    for (int i = 0; i < a.n; ++i) all[m++] = a.v[i];
    for (int i = 0; i < b.n; ++i) all[m++] = b.v[i];
    for (int i = 1; i < m; ++i) {
        Interval key = all[i];
        int j = i - 1;
        while (j >= 0 && all[j].t0 > key.t0) {
            all[j + 1] = all[j];
            --j;
        }
        all[j + 1] = key;
    }
    out.n = 0;
    for (int i = 0; i < m; ++i) {
        if (out.n == 0 || all[i].t0 > out.v[out.n - 1].t1) {
            out.push(all[i]);
        } else if (all[i].t1 > out.v[out.n - 1].t1) {
            out.v[out.n - 1].t1 = all[i].t1;
            out.v[out.n - 1].n1 = all[i].n1;
            out.v[out.n - 1].mat1 = all[i].mat1;
            out.v[out.n - 1].lp1 = all[i].lp1;
        }
    }
}

void csgMergeIntersect(const IvList& a, const IvList& b, IvList& out) {
    out.n = 0;
    for (int i = 0; i < a.n; ++i) {
        for (int j = 0; j < b.n; ++j) {
            float t0 = a.v[i].t0 > b.v[j].t0 ? a.v[i].t0 : b.v[j].t0;
            float t1 = a.v[i].t1 < b.v[j].t1 ? a.v[i].t1 : b.v[j].t1;
            if (t1 > t0 + 1e-6f) {
                bool pickA0 = a.v[i].t0 >= b.v[j].t0;
                bool pickA1 = a.v[i].t1 <= b.v[j].t1;
                out.push({
                    t0, t1,
                    pickA0 ? a.v[i].n0 : b.v[j].n0,
                    pickA1 ? a.v[i].n1 : b.v[j].n1,
                    pickA0 ? a.v[i].mat0 : b.v[j].mat0,
                    pickA1 ? a.v[i].mat1 : b.v[j].mat1,
                    pickA0 ? a.v[i].lp0 : b.v[j].lp0,
                    pickA1 ? a.v[i].lp1 : b.v[j].lp1,
                });
            }
        }
    }
}

void csgMergeSubtract(const IvList& a, const IvList& b, bool useCutterMat, IvList& out) {
    out.n = 0;
    for (int i = 0; i < a.n; ++i) {
        IvList cur;
        cur.push(a.v[i]);
        for (int j = 0; j < b.n; ++j) {
            const Interval& cut = b.v[j];
            IvList next;
            for (int k = 0; k < cur.n; ++k) {
                const Interval& s = cur.v[k];
                if (cut.t1 <= s.t0 + 1e-6f || cut.t0 >= s.t1 - 1e-6f) {
                    next.push(s);
                } else {
                    // Left remainder [s.t0, cut.t0]
                    if (cut.t0 > s.t0 + 1e-6f) {
                        next.push({
                            s.t0, cut.t0,
                            s.n0, cut.n0,
                            s.mat0, useCutterMat ? cut.mat0 : s.mat0,
                            s.lp0, cut.lp0,
                        });
                    }
                    // Right remainder [cut.t1, s.t1]
                    if (cut.t1 < s.t1 - 1e-6f) {
                        next.push({
                            cut.t1, s.t1,
                            cut.n1, s.n1,
                            useCutterMat ? cut.mat1 : s.mat1, s.mat1,
                            cut.lp1, s.lp1,
                        });
                    }
                }
            }
            cur = next;
            if (cur.n == 0) break;
        }
        for (int k = 0; k < cur.n; ++k) out.push(cur.v[k]);
    }
}

void evalNodeIntervals(const Scene& scene, int nodeIdx, const Ray& worldRay, IvList& out) {
    out.n = 0;
    if (nodeIdx < 0 || nodeIdx >= static_cast<int>(scene.nodes.size())) return;
    const SceneNode& node = scene.nodes[nodeIdx];
    if (!node.visible) return;

    if (node.csgOp == CSGOp::Solid) {
        Vec3 lo = node.xform.toLocalPoint(worldRay.o);
        Vec3 ld = node.xform.toLocalDir(worldRay.d);
        intersectPrimitiveLocal(node, lo, ld, out);
        // Convert local normals to world normals
        for (int i = 0; i < out.n; ++i) {
            out.v[i].n0 = node.xform.toWorldNormal(out.v[i].n0);
            out.v[i].n1 = node.xform.toWorldNormal(out.v[i].n1);
        }
        return;
    }

    IvList a, b;
    evalNodeIntervals(scene, node.childA, worldRay, a);
    evalNodeIntervals(scene, node.childB, worldRay, b);
    if (node.csgOp == CSGOp::Union) csgMergeUnion(a, b, out);
    else if (node.csgOp == CSGOp::Intersect) csgMergeIntersect(a, b, out);
    else if (node.csgOp == CSGOp::Subtract) csgMergeSubtract(a, b, node.useCutterMat, out);
}

// Fast AVX-512 polynomial exp2/exp for vectorized sky/clouds
#if defined(__AVX512F__)
inline __m512 fastExp512(__m512 x) {
    x = _mm512_max_ps(x, _mm512_set1_ps(-32.0f));
    x = _mm512_min_ps(x, _mm512_set1_ps(32.0f));
    const __m512 log2e = _mm512_set1_ps(1.4426950408889634f);
    __m512 z = _mm512_mul_ps(x, log2e);
    __m512 kf = _mm512_roundscale_ps(z, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
    __m512 f = _mm512_sub_ps(z, kf);
    // Degree-4 minimax approximation to 2^f on [-0.5, 0.5]
    __m512 p = _mm512_set1_ps(0.009618129f);
    p = _mm512_fmadd_ps(p, f, _mm512_set1_ps(0.055504109f));
    p = _mm512_fmadd_ps(p, f, _mm512_set1_ps(0.240226507f));
    p = _mm512_fmadd_ps(p, f, _mm512_set1_ps(0.693147181f));
    p = _mm512_fmadd_ps(p, f, _mm512_set1_ps(1.0f));
    return _mm512_scalef_ps(p, kf);
}

inline __m512 fastPow512(__m512 x, float e) {
    __m512 xc = _mm512_max_ps(x, _mm512_set1_ps(1e-6f));
    __m512 m = _mm512_getmant_ps(xc, _MM_MANT_NORM_1_2, _MM_MANT_SIGN_src);
    // Minimax log2(m) on [1, 2]: (-0.344848*m + 2.024666)*m - 1.674878
    __m512 lm = _mm512_fmadd_ps(_mm512_fmadd_ps(_mm512_set1_ps(-0.344848f), m, _mm512_set1_ps(2.024666f)),
                                m, _mm512_set1_ps(-1.674878f));
    __m512 log2x = _mm512_add_ps(_mm512_getexp_ps(xc), lm);
    return fastExp512(_mm512_mul_ps(_mm512_set1_ps(e * 0.693147181f), log2x));
}

inline __m512 smoothstep512(__m512 e0, __m512 e1, __m512 x) {
    __m512 t = _mm512_div_ps(_mm512_sub_ps(x, e0), _mm512_sub_ps(e1, e0));
    t = _mm512_max_ps(_mm512_setzero_ps(), _mm512_min_ps(_mm512_set1_ps(1.0f), t));
    return _mm512_mul_ps(_mm512_mul_ps(t, t), _mm512_fnmadd_ps(_mm512_set1_ps(2.0f), t, _mm512_set1_ps(3.0f)));
}
#endif

// Evaluate optional ringed alien gas giant planet on sky miss ray
bool evalSkyPlanet(const PlanetDef& p, const Vec3& dir, const Vec3& sunDir, Vec3& outCol, float& outAlpha) {
    if (!p.enabled) return false;
    Vec3 pDir = normalize(p.dir);
    float dDot = dot(dir, pDir);
    if (dDot < 0.1f) return false;

    // Local planet orthonormal basis
    Vec3 up = std::fabs(pDir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    Vec3 right = normalize(cross(up, pDir));
    Vec3 pUp = cross(pDir, right);

    // Tilt ring plane: roll around view axis AND pitch toward camera (~22 deg) so rings open up gloriously!
    float roll = p.ringTiltDeg * kDegToRad;
    float pitch = 0.38f;
    Vec3 rolledUp = normalize(pUp * std::cos(roll) + right * std::sin(roll));
    Vec3 ringN = normalize(rolledUp * std::cos(pitch) + pDir * std::sin(pitch));

    // Place planet sphere at distance D=10 with radius R = D * tan(angularRadius)
    const float D = 10.0f;
    const float R = D * std::tan(clampf(p.angularRadius, 0.02f, 0.6f));
    Vec3 center = pDir * D;

    // Ray-sphere test
    Vec3 oc = -center;
    float b = dot(oc, dir);
    float c = dot(oc, oc) - R * R;
    float disc = b * b - c;
    float tPlanet = kInf;
    bool hitPlanet = false;
    if (disc >= 0.0f) {
        float t = -b - std::sqrt(disc);
        if (t > 0.0f) { tPlanet = t; hitPlanet = true; }
    }

    // Ray-ring plane test
    bool hitRing = false;
    float tRing = kInf;
    float ringRadNorm = 0.0f;
    Vec3 ringPos{};
    if (p.hasRings) {
        float den = dot(dir, ringN);
        if (std::fabs(den) > 1e-4f) {
            float tr = dot(center, ringN) / den;
            if (tr > 0.0f) {
                ringPos = dir * tr - center;
                float dist = length(ringPos) / R;
                if (dist >= p.ringInner && dist <= p.ringOuter) {
                    tRing = tr;
                    ringRadNorm = dist;
                    hitRing = true;
                }
            }
        }
    }

    if (!hitPlanet && !hitRing) return false;

    auto shadePlanet = [&](float t) -> Vec3 {
        Vec3 pos = dir * t - center;
        Vec3 n = normalize(pos);
        // Crisp gas giant latitude bands + sunlit crescent/gibbous phase
        float lat = dot(n, ringN);
        float swirl = 0.12f * noise::fbm2D(dot(n, right) * 2.5f, lat * 6.0f, 3, 2.0f, 0.5f, 77u);
        float band = 0.5f + 0.5f * std::sin((lat + swirl) * 22.0f);
        float band2 = 0.5f + 0.5f * std::sin((lat * 2.3f - swirl * 1.4f) * 14.0f);
        Vec3 albedo = lerp(p.colorB, p.colorA, clampf(0.62f * band + 0.38f * band2, 0.0f, 1.0f));
        // Classic Bryce 3/4 side-lit giant planet (mix true sunDir with subtle front key so night face keeps mood!)
        Vec3 pLight = normalize(sunDir * 0.6f + right * 0.55f - pDir * 0.45f);
        float lit = smoothstep(-0.18f, 0.48f, dot(n, pLight));
        // Ring shadow cast onto planet
        if (p.hasRings && std::fabs(dot(pLight, ringN)) > 1e-4f) {
            float ts = dot(-pos, ringN) / dot(pLight, ringN);
            if (ts > 0.0f) {
                Vec3 sp = pos + pLight * ts;
                float sd = length(sp) / R;
                if (sd >= p.ringInner && sd <= p.ringOuter) {
                    float gap = std::fabs(sd - (p.ringInner + p.ringOuter) * 0.55f);
                    if (gap > 0.06f) lit *= 0.38f;
                }
            }
        }
        float rim = std::pow(saturate(1.0f - std::fabs(dot(n, dir))), 2.8f);
        return albedo * (0.16f + 0.98f * lit) + lerp(p.colorA, Vec3{0.90f, 0.94f, 1.0f}, 0.5f) * rim * lit * 0.34f;
    };

    auto shadeRing = [&](float& alpha) -> Vec3 {
        float u = (ringRadNorm - p.ringInner) / std::max(0.05f, p.ringOuter - p.ringInner);
        float fine = 0.5f + 0.5f * std::sin(u * 52.0f) * std::cos(u * 21.0f);
        float band = 0.6f + 0.4f * std::sin(u * 14.0f);
        // Sharp Cassini division gap
        float cassini = 1.0f - std::exp(-std::pow((u - 0.62f) * 28.0f, 2.0f)) * 0.94f;
        float edgeFade = smoothstep(0.0f, 0.06f, u) * smoothstep(1.0f, 0.92f, u);
        alpha = clampf((0.48f + 0.46f * fine * band) * cassini * edgeFade, 0.0f, 0.94f);
        Vec3 pLight = normalize(sunDir * 0.6f + right * 0.55f - pDir * 0.45f);
        float sb = dot(ringPos, pLight);
        float shadow = 1.0f;
        if (sb < 0.0f) {
            float d2 = lengthSq(ringPos - pLight * sb);
            if (d2 < R * R) shadow = 0.22f;
        }
        Vec3 rc = lerp(p.ringColorB, p.ringColorA, clampf(fine * 0.7f + band * 0.3f, 0.0f, 1.0f));
        return rc * shadow * (0.82f + 0.25f * saturate(dot(ringN, pLight) + 0.35f));
    };

    if (hitPlanet && (!hitRing || tPlanet < tRing)) {
        outCol = shadePlanet(tPlanet);
        outAlpha = 0.92f;
        return true;
    }
    if (hitRing) {
        float ra = 0.0f;
        Vec3 rc = shadeRing(ra);
        if (hitPlanet) {
            Vec3 pc = shadePlanet(tPlanet);
            outCol = lerp(pc, rc, ra);
            outAlpha = 0.92f;
        } else {
            outCol = rc;
            outAlpha = ra * 0.88f;
        }
        return true;
    }
    return false;
}

Vec3 evalWaterNormal(const WaterDef& w, float wx, float wz, float dist, float time) {
    float fade = 1.0f / (1.0f + dist * dist * 0.00045f);
    float amp = w.rippleAmp * fade;
    if (amp < 1e-4f) return {0, 1, 0};

    float f = w.rippleFreq;
    float t = time * w.rippleSpeed;

    // 4 rotated non-collinear wave octaves + subtle animated gradient noise
    float dHx = 0.0f, dHz = 0.0f;
    auto wave = [&](float kx, float kz, float speed, float weight) {
        float phase = (wx * kx + wz * kz) * f + t * speed;
        float c = std::cos(phase) * weight;
        dHx += c * kx * f;
        dHz += c * kz * f;
    };
    wave(1.0f, 0.35f, 1.3f, 0.55f);
    wave(-0.62f, 1.48f, 1.9f, 0.38f);
    wave(2.35f, -1.72f, 2.7f, 0.22f);
    wave(-3.1f, -2.2f, 3.6f, 0.14f);

    float nf = f * 0.48f;
    float nx = noise::perlin2D(wx * nf + t * 0.35f, wz * nf - t * 0.22f, 11u);
    float nxX = noise::perlin2D((wx + 0.15f) * nf + t * 0.35f, wz * nf - t * 0.22f, 11u);
    float nxZ = noise::perlin2D(wx * nf + t * 0.35f, (wz + 0.15f) * nf - t * 0.22f, 11u);
    dHx += (nxX - nx) * (1.0f / 0.15f) * 0.9f;
    dHz += (nxZ - nx) * (1.0f / 0.15f) * 0.9f;

    return normalize(Vec3{-dHx * amp, 1.0f, -dHz * amp});
}

} // namespace

// ---------------------------------------------------------------------------
// RayTracer
// ---------------------------------------------------------------------------

RayTracer::RayTracer(int numThreads) : pool_(numThreads) {}

void RayTracer::syncScene(const Scene& scene, bool rebuildTerrains) {
    if (rebuildTerrains || heightfields_.size() != scene.terrains.size()) {
        heightfields_.resize(scene.terrains.size());
        for (size_t i = 0; i < scene.terrains.size(); ++i) {
            if (scene.terrains[i].enabled) {
                heightfields_[i].build(scene.terrains[i], &pool_);
            }
        }
    }
}

bool RayTracer::intersectScene(const Scene& scene, const Ray& r, const Vec3& invD,
                               float tMin, float tMax, bool allowWater, HitInfo& hit) const {
    hit.t = tMax;
    hit.objectId = -1;

    // 1. Water plane (1 divide early-tighten!)
    if (allowWater && scene.water.enabled && std::fabs(r.d.y) > 1e-8f) {
        float tw = (scene.water.level - r.o.y) / r.d.y;
        if (tw > tMin && tw < hit.t) {
            hit.t = tw;
            hit.point = r.o + r.d * tw;
            hit.normal = {0, 1, 0};
            hit.objectId = -2;
            hit.materialId = -1;
            hit.frontFace = (r.d.y < 0.0f);
        }
    }

    // 2. Analytic primitives & CSG trees FIRST (tiny AABBs shrink hit.t before terrain traversal!)
    const int nNodes = static_cast<int>(scene.nodes.size());
    for (int i = 0; i < nNodes; ++i) {
        const SceneNode& node = scene.nodes[i];
        if (!node.isRoot || !node.visible) continue;
        if (!node.unbounded) {
            float bt0, bt1;
            if (!node.bounds.intersect(r.o, invD, hit.t, bt0, bt1)) continue;
        }
        IvList ivs;
        evalNodeIntervals(scene, i, r, ivs);
        for (int k = 0; k < ivs.n; ++k) {
            const Interval& iv = ivs.v[k];
            if (iv.t0 > tMin && iv.t0 < hit.t) {
                hit.t = iv.t0;
                hit.point = r.o + r.d * iv.t0;
                hit.normal = normalize(iv.n0);
                hit.localPoint = iv.lp0;
                hit.materialId = iv.mat0;
                hit.objectId = i;
                hit.frontFace = true;
                break;
            }
            if (iv.t1 > tMin && iv.t1 < hit.t) {
                hit.t = iv.t1;
                hit.point = r.o + r.d * iv.t1;
                hit.normal = normalize(-iv.n1);
                hit.localPoint = iv.lp1;
                hit.materialId = iv.mat1;
                hit.objectId = i;
                hit.frontFace = false;
                break;
            }
        }
    }

    // 3. Heightfield terrains (hierarchical 3-level 2D Amanatides-Woo DDA with already-tightened hit.t!)
    for (size_t i = 0; i < heightfields_.size(); ++i) {
        if (!scene.terrains[i].enabled || !heightfields_[i].isValid()) continue;
        TerrainHit th;
        if (heightfields_[i].intersect(r, invD, tMin, hit.t, th)) {
            if (th.t < hit.t) {
                hit.t = th.t;
                hit.point = r.o + r.d * th.t;
                hit.normal = th.normal;
                hit.localPoint = hit.point;
                hit.materialId = th.materialId;
                hit.objectId = -100 - static_cast<int>(i);
                hit.frontFace = dot(r.d, th.normal) < 0.0f;
                if (!hit.frontFace) hit.normal = -hit.normal;
            }
        }
    }

    return hit.objectId != -1;
}

bool RayTracer::occludesScene(const Scene& scene, const Ray& r, const Vec3& invD, float tMin, float tMax) const {
    // 1. Scene objects & CSG first (cheap AABB early-hit!)
    const int nNodes = static_cast<int>(scene.nodes.size());
    for (int i = 0; i < nNodes; ++i) {
        const SceneNode& node = scene.nodes[i];
        if (!node.isRoot || !node.visible || !node.castShadow) continue;
        if (!node.unbounded) {
            float bt0, bt1;
            if (!node.bounds.intersect(r.o, invD, tMax, bt0, bt1)) continue;
        }
        IvList ivs;
        evalNodeIntervals(scene, i, r, ivs);
        for (int k = 0; k < ivs.n; ++k) {
            const Interval& iv = ivs.v[k];
            if ((iv.t0 > tMin && iv.t0 < tMax) || (iv.t1 > tMin && iv.t1 < tMax)) {
                int mid = (iv.t0 > tMin) ? iv.mat0 : iv.mat1;
                if (mid >= 0 && mid < static_cast<int>(scene.materials.size())) {
                    const Material& mat = scene.materials[mid];
                    if (!mat.castShadow || mat.transparency > 0.85f) continue;
                }
                return true;
            }
        }
    }

    // 2. Heightfields
    for (size_t i = 0; i < heightfields_.size(); ++i) {
        if (!scene.terrains[i].enabled || !heightfields_[i].isValid()) continue;
        if (heightfields_[i].occludes(r, invD, tMin, tMax)) return true;
    }
    return false;
}

Vec3 RayTracer::evalSkySingle(const SkyDef& sky, const Vec3& dIn, float time, bool enableClouds) const {
    Vec3 d = normalize(dIn);
    Vec3 sunDir = normalize(sky.sunDir);
    Vec3 col;

    if (d.y >= 0.0f) {
        float h = saturate(d.y);
        float tMid = smoothstep(0.0f, 0.34f, h);
        float tZen = smoothstep(0.20f, 0.92f, h);
        col = lerp(sky.horizonColor, sky.midColor, tMid);
        col = lerp(col, sky.zenithColor, tZen);
        float hzGlow = std::pow(1.0f - h, sky.horizonPower);
        col = lerp(col, sky.horizonColor, hzGlow * 0.65f);
    } else {
        float h = saturate(-d.y * 2.5f);
        col = lerp(sky.horizonColor * 0.72f, sky.nadirColor, h);
    }

    // Sun halo + crisp solar disc
    float sDot = saturate(dot(d, sunDir));
    float halo = std::pow(sDot, sky.sunGlowPower) * sky.sunGlow;
    float wideGlow = std::pow(sDot, 4.0f) * sky.sunGlow * 0.28f;
    col += sky.sunColor * (halo + wideGlow);

    // Optional pinpoint starfield (crisp sub-cell dots!)
    if (sky.stars && d.y > 0.01f) {
        Vec3 sp = d * 240.0f;
        int ix = noise::fastFloor(sp.x);
        int iy = noise::fastFloor(sp.y);
        int iz = noise::fastFloor(sp.z);
        uint32_t h = static_cast<uint32_t>(ix) * 73856093u ^ static_cast<uint32_t>(iy) * 19349663u ^ static_cast<uint32_t>(iz) * 83492791u;
        float r = hashFloat(h);
        if (r > 1.0f - sky.starDensity) {
            float fx = sp.x - static_cast<float>(ix) - 0.5f;
            float fy = sp.y - static_cast<float>(iy) - 0.5f;
            float fz = sp.z - static_cast<float>(iz) - 0.5f;
            float d2 = fx * fx + fy * fy + fz * fz;
            float pinpoint = smoothstep(0.28f, 0.02f, d2);
            float bright = ((r - (1.0f - sky.starDensity)) / std::max(sky.starDensity, 1e-4f));
            bright = bright * pinpoint * smoothstep(0.01f, 0.14f, d.y);
            Vec3 tint = lerp(Vec3{0.76f, 0.86f, 1.0f}, Vec3{1.0f, 0.92f, 0.78f}, hashFloat(h + 991u));
            col += tint * bright * 1.45f;
        }
    }

    // Optional ringed gas giant planet (behind clouds)
    if (sky.planet.enabled) {
        Vec3 pc;
        float pa = 0.0f;
        if (evalSkyPlanet(sky.planet, d, sunDir, pc, pa)) {
            float hzFade = smoothstep(-0.02f, 0.12f, d.y);
            col = lerp(col, pc, pa * hzFade);
        }
    }

    // Crisp sun disc
    float cosOuter = std::cos(sky.sunSize * 1.35f);
    float cosInner = std::cos(sky.sunSize * 0.85f);
    float disc = smoothstep(cosOuter, cosInner, dot(d, sunDir));
    if (disc > 0.0f) {
        col = lerp(col, sky.sunColor * 1.35f + Vec3{0.25f, 0.25f, 0.22f}, disc);
    }

    // Procedural Bryce dual-layer curved cloud deck
    if (enableClouds && d.y > 0.015f) {
        const float domeR = 2400.0f;
        const float drift = time * sky.cloudSpeed;

        if (sky.cirrusEnabled && sky.cirrusDensity > 0.01f) {
            float b = domeR * d.y;
            float H = sky.cirrusHeight;
            float t = -b + std::sqrt(b * b + 2.0f * domeR * H + H * H);
            Vec3 p = d * t;
            float u = p.x * sky.cirrusScale + drift * 0.0005f;
            float v = p.z * sky.cirrusScale * 2.4f + drift * 0.0002f;
            float n = noise::fbm2D(u + 13.7f, v - 5.2f, 3, 2.1f, 0.5f, 307u);
            float wisp = smoothstep(0.08f, 0.58f, n) * sky.cirrusDensity;
            float fade = smoothstep(0.02f, 0.22f, d.y);
            Vec3 cCol = lerp(sky.cirrusColor, sky.sunColor, std::pow(sDot, 6.0f) * 0.45f);
            col = lerp(col, cCol, saturate(wisp * fade));
        }

        if (sky.cloudsEnabled && sky.cloudDensity > 0.01f) {
            float b = domeR * d.y;
            float H = sky.cloudHeight;
            float t = -b + std::sqrt(b * b + 2.0f * domeR * H + H * H);
            Vec3 p = d * t;
            float px = (p.x + drift * 1.8f) * sky.cloudScale;
            float pz = (p.z + drift * 0.7f) * sky.cloudScale;
            float n = noise::fbm2D(px, pz, sky.cloudOctaves, 2.07f, 0.52f, 17u);
            float threshold = 0.55f - sky.cloudCoverage * 0.78f;
            float cov = smoothstep(threshold, threshold + sky.cloudSoftness, n * 0.5f + 0.5f);
            if (cov > 0.001f) {
                // Cheap directional self-shadow toward the sun for iconic 3D Bryce cumulus volume!
                float sOff = sky.cloudShadowDist * sky.cloudScale;
                float nSun = noise::fbm2D(px + sunDir.x * sOff, pz + sunDir.z * sOff,
                                          std::max(2, sky.cloudOctaves - 2), 2.07f, 0.5f, 17u);
                float sunOcc = smoothstep(threshold, threshold + sky.cloudSoftness, nSun * 0.5f + 0.5f);
                float lit = saturate(1.0f - sunOcc * 0.85f + 0.22f);
                float rim = std::pow(sDot, 5.0f) * (1.0f - cov * 0.55f) * 0.65f;
                Vec3 cCol = lerp(sky.cloudShadowColor, sky.cloudColor, lit) + sky.sunColor * rim;
                float fade = smoothstep(0.015f, 0.20f, d.y);
                col = lerp(col, cCol, saturate(cov * sky.cloudDensity * fade));
            }
        }
    }

    return clamp01(col);
}

void RayTracer::evalSkyBatch16(const SkyDef& sky, const float* dx, const float* dy, const float* dz,
                               int count, float time, bool enableClouds,
                               float* outR, float* outG, float* outB) const {
#if defined(__AVX512F__)
    if (count < 4) {
        for (int i = 0; i < count; ++i) {
            Vec3 c = evalSkySingle(sky, {dx[i], dy[i], dz[i]}, time, enableClouds);
            outR[i] = c.x; outG[i] = c.y; outB[i] = c.z;
        }
        return;
    }

    alignas(64) float vx[16], vy[16], vz[16];
    for (int i = 0; i < 16; ++i) {
        int j = (i < count) ? i : (count - 1);
        vx[i] = dx[j]; vy[i] = dy[j]; vz[i] = dz[j];
    }

    __m512 ddx = _mm512_load_ps(vx);
    __m512 ddy = _mm512_load_ps(vy);
    __m512 ddz = _mm512_load_ps(vz);
    __m512 invL = _mm512_rsqrt14_ps(_mm512_max_ps(
        _mm512_fmadd_ps(ddx, ddx, _mm512_fmadd_ps(ddy, ddy, _mm512_mul_ps(ddz, ddz))),
        _mm512_set1_ps(1e-12f)));
    ddx = _mm512_mul_ps(ddx, invL);
    ddy = _mm512_mul_ps(ddy, invL);
    ddz = _mm512_mul_ps(ddz, invL);

    const __m512 zero = _mm512_setzero_ps();
    const __m512 one = _mm512_set1_ps(1.0f);
    Vec3 sunDir = normalize(sky.sunDir);

    __m512 h = _mm512_max_ps(zero, _mm512_min_ps(one, ddy));
    __m512 tMid = smoothstep512(zero, _mm512_set1_ps(0.34f), h);
    __m512 tZen = smoothstep512(_mm512_set1_ps(0.20f), _mm512_set1_ps(0.92f), h);

    auto blend = [](__m512 a, __m512 b, __m512 t) { return _mm512_fmadd_ps(_mm512_sub_ps(b, a), t, a); };

    __m512 r = blend(_mm512_set1_ps(sky.horizonColor.x), _mm512_set1_ps(sky.midColor.x), tMid);
    __m512 g = blend(_mm512_set1_ps(sky.horizonColor.y), _mm512_set1_ps(sky.midColor.y), tMid);
    __m512 b = blend(_mm512_set1_ps(sky.horizonColor.z), _mm512_set1_ps(sky.midColor.z), tMid);
    r = blend(r, _mm512_set1_ps(sky.zenithColor.x), tZen);
    g = blend(g, _mm512_set1_ps(sky.zenithColor.y), tZen);
    b = blend(b, _mm512_set1_ps(sky.zenithColor.z), tZen);

    __m512 hzGlow = _mm512_mul_ps(fastPow512(_mm512_sub_ps(one, h), sky.horizonPower), _mm512_set1_ps(0.65f));
    r = blend(r, _mm512_set1_ps(sky.horizonColor.x), hzGlow);
    g = blend(g, _mm512_set1_ps(sky.horizonColor.y), hzGlow);
    b = blend(b, _mm512_set1_ps(sky.horizonColor.z), hzGlow);

    // Below-horizon nadir blend
    __mmask16 below = _mm512_cmp_ps_mask(ddy, zero, _CMP_LT_OQ);
    if (below) {
        __m512 nh = _mm512_max_ps(zero, _mm512_min_ps(one, _mm512_mul_ps(ddy, _mm512_set1_ps(-2.5f))));
        r = _mm512_mask_mov_ps(r, below, blend(_mm512_set1_ps(sky.horizonColor.x * 0.72f), _mm512_set1_ps(sky.nadirColor.x), nh));
        g = _mm512_mask_mov_ps(g, below, blend(_mm512_set1_ps(sky.horizonColor.y * 0.72f), _mm512_set1_ps(sky.nadirColor.y), nh));
        b = _mm512_mask_mov_ps(b, below, blend(_mm512_set1_ps(sky.horizonColor.z * 0.72f), _mm512_set1_ps(sky.nadirColor.z), nh));
    }

    // Sun halo
    __m512 sDotRaw = _mm512_fmadd_ps(ddx, _mm512_set1_ps(sunDir.x),
                     _mm512_fmadd_ps(ddy, _mm512_set1_ps(sunDir.y),
                                     _mm512_mul_ps(ddz, _mm512_set1_ps(sunDir.z))));
    __m512 sDot = _mm512_max_ps(zero, _mm512_min_ps(one, sDotRaw));
    __m512 halo = _mm512_mul_ps(fastPow512(sDot, sky.sunGlowPower), _mm512_set1_ps(sky.sunGlow));
    __m512 wGlow = _mm512_mul_ps(_mm512_mul_ps(_mm512_mul_ps(sDot, sDot), _mm512_mul_ps(sDot, sDot)),
                                 _mm512_set1_ps(sky.sunGlow * 0.28f));
    __m512 sg = _mm512_add_ps(halo, wGlow);
    r = _mm512_fmadd_ps(sg, _mm512_set1_ps(sky.sunColor.x), r);
    g = _mm512_fmadd_ps(sg, _mm512_set1_ps(sky.sunColor.y), g);
    b = _mm512_fmadd_ps(sg, _mm512_set1_ps(sky.sunColor.z), b);

    // Optional stars & planet overlay (sparse!)
    if (sky.stars || sky.planet.enabled) {
        alignas(64) float rr[16], gg[16], bb[16], sx[16], sy[16], sz[16];
        _mm512_store_ps(rr, r); _mm512_store_ps(gg, g); _mm512_store_ps(bb, b);
        _mm512_store_ps(sx, ddx); _mm512_store_ps(sy, ddy); _mm512_store_ps(sz, ddz);
        for (int i = 0; i < count; ++i) {
            Vec3 d{sx[i], sy[i], sz[i]};
            if (sky.stars && d.y > 0.01f) {
                Vec3 sp = d * 240.0f;
                int ix = noise::fastFloor(sp.x), iy = noise::fastFloor(sp.y), iz = noise::fastFloor(sp.z);
                uint32_t hh = static_cast<uint32_t>(ix) * 73856093u ^ static_cast<uint32_t>(iy) * 19349663u ^ static_cast<uint32_t>(iz) * 83492791u;
                float rv = hashFloat(hh);
                if (rv > 1.0f - sky.starDensity) {
                    float fx = sp.x - static_cast<float>(ix) - 0.5f;
                    float fy = sp.y - static_cast<float>(iy) - 0.5f;
                    float fz = sp.z - static_cast<float>(iz) - 0.5f;
                    float pin = smoothstep(0.28f, 0.02f, fx * fx + fy * fy + fz * fz);
                    float br = ((rv - (1.0f - sky.starDensity)) / std::max(sky.starDensity, 1e-4f)) * pin;
                    br *= smoothstep(0.01f, 0.14f, d.y) * 1.45f;
                    Vec3 tint = lerp(Vec3{0.76f, 0.86f, 1.0f}, Vec3{1.0f, 0.92f, 0.78f}, hashFloat(hh + 991u));
                    rr[i] += tint.x * br; gg[i] += tint.y * br; bb[i] += tint.z * br;
                }
            }
            if (sky.planet.enabled) {
                Vec3 pc; float pa = 0.0f;
                if (evalSkyPlanet(sky.planet, d, sunDir, pc, pa)) {
                    float hf = smoothstep(-0.02f, 0.12f, d.y) * pa;
                    rr[i] = lerpf(rr[i], pc.x, hf);
                    gg[i] = lerpf(gg[i], pc.y, hf);
                    bb[i] = lerpf(bb[i], pc.z, hf);
                }
            }
        }
        r = _mm512_load_ps(rr); g = _mm512_load_ps(gg); b = _mm512_load_ps(bb);
    }

    // Crisp sun disc
    __m512 disc = smoothstep512(_mm512_set1_ps(std::cos(sky.sunSize * 1.35f)),
                                _mm512_set1_ps(std::cos(sky.sunSize * 0.85f)), sDotRaw);
    r = blend(r, _mm512_set1_ps(sky.sunColor.x * 1.35f + 0.25f), disc);
    g = blend(g, _mm512_set1_ps(sky.sunColor.y * 1.35f + 0.25f), disc);
    b = blend(b, _mm512_set1_ps(sky.sunColor.z * 1.35f + 0.22f), disc);

    // AVX-512 Dual-Layer Bryce Clouds!
    __mmask16 aboveCloud = _mm512_cmp_ps_mask(ddy, _mm512_set1_ps(0.015f), _CMP_GT_OQ);
    if (enableClouds && aboveCloud) {
        const __m512 domeR = _mm512_set1_ps(2400.0f);
        const float drift = time * sky.cloudSpeed;

        if (sky.cirrusEnabled && sky.cirrusDensity > 0.01f) {
            __m512 cb = _mm512_mul_ps(domeR, _mm512_max_ps(ddy, zero));
            float H = sky.cirrusHeight;
            __m512 t = _mm512_sub_ps(_mm512_sqrt_ps(_mm512_fmadd_ps(cb, cb, _mm512_set1_ps(2.0f * 2400.0f * H + H * H))), cb);
            __m512 u = _mm512_fmadd_ps(_mm512_mul_ps(ddx, t), _mm512_set1_ps(sky.cirrusScale), _mm512_set1_ps(drift * 0.0005f + 13.7f));
            __m512 v = _mm512_fmadd_ps(_mm512_mul_ps(ddz, t), _mm512_set1_ps(sky.cirrusScale * 2.4f), _mm512_set1_ps(drift * 0.0002f - 5.2f));
            __m512 n = noise::fbm2D_x16(u, v, 3, 2.1f, 0.5f, 307u);
            __m512 wisp = _mm512_mul_ps(smoothstep512(_mm512_set1_ps(0.08f), _mm512_set1_ps(0.58f), n),
                                        _mm512_set1_ps(sky.cirrusDensity));
            __m512 fade = smoothstep512(_mm512_set1_ps(0.02f), _mm512_set1_ps(0.22f), ddy);
            __m512 a = _mm512_max_ps(zero, _mm512_min_ps(one, _mm512_mul_ps(wisp, fade)));
            __m512 sf = _mm512_mul_ps(fastPow512(sDot, 6.0f), _mm512_set1_ps(0.45f));
            __m512 cr = blend(_mm512_set1_ps(sky.cirrusColor.x), _mm512_set1_ps(sky.sunColor.x), sf);
            __m512 cg = blend(_mm512_set1_ps(sky.cirrusColor.y), _mm512_set1_ps(sky.sunColor.y), sf);
            __m512 cbCol = blend(_mm512_set1_ps(sky.cirrusColor.z), _mm512_set1_ps(sky.sunColor.z), sf);
            r = _mm512_mask_mov_ps(r, aboveCloud, blend(r, cr, a));
            g = _mm512_mask_mov_ps(g, aboveCloud, blend(g, cg, a));
            b = _mm512_mask_mov_ps(b, aboveCloud, blend(b, cbCol, a));
        }

        if (sky.cloudsEnabled && sky.cloudDensity > 0.01f) {
            __m512 cb = _mm512_mul_ps(domeR, _mm512_max_ps(ddy, zero));
            float H = sky.cloudHeight;
            __m512 t = _mm512_sub_ps(_mm512_sqrt_ps(_mm512_fmadd_ps(cb, cb, _mm512_set1_ps(2.0f * 2400.0f * H + H * H))), cb);
            __m512 px = _mm512_mul_ps(_mm512_fmadd_ps(ddx, t, _mm512_set1_ps(drift * 1.8f)), _mm512_set1_ps(sky.cloudScale));
            __m512 pz = _mm512_mul_ps(_mm512_fmadd_ps(ddz, t, _mm512_set1_ps(drift * 0.7f)), _mm512_set1_ps(sky.cloudScale));
            __m512 n = noise::fbm2D_x16(px, pz, sky.cloudOctaves, 2.07f, 0.52f, 17u);
            float thr = 0.55f - sky.cloudCoverage * 0.78f;
            __m512 vThr = _mm512_set1_ps(thr);
            __m512 vThrHi = _mm512_set1_ps(thr + sky.cloudSoftness);
            __m512 cov = smoothstep512(vThr, vThrHi, _mm512_fmadd_ps(n, _mm512_set1_ps(0.5f), _mm512_set1_ps(0.5f)));
            __mmask16 hasCloud = _mm512_kand(aboveCloud, _mm512_cmp_ps_mask(cov, _mm512_set1_ps(0.002f), _CMP_GT_OQ));
            if (hasCloud) {
                float sOff = sky.cloudShadowDist * sky.cloudScale;
                __m512 nSun = noise::fbm2D_x16(
                    _mm512_add_ps(px, _mm512_set1_ps(sunDir.x * sOff)),
                    _mm512_add_ps(pz, _mm512_set1_ps(sunDir.z * sOff)),
                    std::max(2, sky.cloudOctaves - 2), 2.07f, 0.5f, 17u);
                __m512 sunOcc = smoothstep512(vThr, vThrHi, _mm512_fmadd_ps(nSun, _mm512_set1_ps(0.5f), _mm512_set1_ps(0.5f)));
                __m512 lit = _mm512_max_ps(zero, _mm512_min_ps(one, _mm512_fnmadd_ps(sunOcc, _mm512_set1_ps(0.85f), _mm512_set1_ps(1.22f))));
                __m512 rim = _mm512_mul_ps(fastPow512(sDot, 5.0f),
                             _mm512_mul_ps(_mm512_fnmadd_ps(cov, _mm512_set1_ps(0.55f), one), _mm512_set1_ps(0.65f)));
                __m512 cr = _mm512_fmadd_ps(rim, _mm512_set1_ps(sky.sunColor.x),
                            blend(_mm512_set1_ps(sky.cloudShadowColor.x), _mm512_set1_ps(sky.cloudColor.x), lit));
                __m512 cg = _mm512_fmadd_ps(rim, _mm512_set1_ps(sky.sunColor.y),
                            blend(_mm512_set1_ps(sky.cloudShadowColor.y), _mm512_set1_ps(sky.cloudColor.y), lit));
                __m512 cbCol = _mm512_fmadd_ps(rim, _mm512_set1_ps(sky.sunColor.z),
                               blend(_mm512_set1_ps(sky.cloudShadowColor.z), _mm512_set1_ps(sky.cloudColor.z), lit));
                __m512 fade = smoothstep512(_mm512_set1_ps(0.015f), _mm512_set1_ps(0.20f), ddy);
                __m512 a = _mm512_max_ps(zero, _mm512_min_ps(one, _mm512_mul_ps(_mm512_mul_ps(cov, _mm512_set1_ps(sky.cloudDensity)), fade)));
                r = _mm512_mask_mov_ps(r, hasCloud, blend(r, cr, a));
                g = _mm512_mask_mov_ps(g, hasCloud, blend(g, cg, a));
                b = _mm512_mask_mov_ps(b, hasCloud, blend(b, cbCol, a));
            }
        }
    }

    r = _mm512_max_ps(zero, _mm512_min_ps(one, r));
    g = _mm512_max_ps(zero, _mm512_min_ps(one, g));
    b = _mm512_max_ps(zero, _mm512_min_ps(one, b));

    alignas(64) float rr[16], gg[16], bb[16];
    _mm512_store_ps(rr, r);
    _mm512_store_ps(gg, g);
    _mm512_store_ps(bb, b);
    for (int i = 0; i < count; ++i) {
        outR[i] = rr[i]; outG[i] = gg[i]; outB[i] = bb[i];
    }
#else
    for (int i = 0; i < count; ++i) {
        Vec3 c = evalSkySingle(sky, {dx[i], dy[i], dz[i]}, time, enableClouds);
        outR[i] = c.x; outG[i] = c.y; outB[i] = c.z;
    }
#endif
}

Vec3 RayTracer::applyAtmosphere(const Scene& scene, const Vec3& col, const Vec3& ro, const Vec3& rd, float dist) const {
    if (!scene.settings.enableFog) return col;
    const SkyDef& sky = scene.sky;
    Vec3 out = col;

    // 1. Exponential Bryce distance haze (blends warmly toward backlit sun!)
    if (sky.hazeDensity > 1e-6f) {
        float hazeAmt = 1.0f - fastExp(-dist * sky.hazeDensity);
        float sDot = saturate(dot(rd, normalize(sky.sunDir)));
        Vec3 hCol = lerp(sky.hazeColor, sky.sunColor, std::pow(sDot, 5.0f) * sky.hazeSunBlend);
        out = lerp(out, hCol, saturate(hazeAmt));
    }

    // 2. Analytic height-stratified valley mist (hugs lakes & mountain bases!)
    if (sky.valleyFogDensity > 1e-6f) {
        float y0 = ro.y - sky.valleyFogHeight;
        float k = sky.valleyFogFalloff;
        float optical = 0.0f;
        if (std::fabs(rd.y * k) > 1e-4f) {
            float e0 = fastExp(-k * y0);
            float e1 = fastExp(-k * (y0 + rd.y * dist));
            optical = sky.valleyFogDensity * (e0 - e1) / (k * rd.y);
        } else {
            optical = sky.valleyFogDensity * fastExp(-k * y0) * dist;
        }
        float fogAmt = saturate(1.0f - fastExp(-std::max(0.0f, optical)));
        float sDot = saturate(dot(rd, normalize(sky.sunDir)));
        Vec3 fCol = lerp(sky.valleyFogColor, sky.sunColor, std::pow(sDot, 4.0f) * 0.42f);
        out = lerp(out, fCol, fogAmt);
    }

    return clamp01(out);
}

Vec3 RayTracer::evalMaterialColor(const Scene& scene, const Material& mat, const HitInfo& hit, Vec3& outN) const {
    outN = hit.normal;
    Vec3 p = (mat.objectSpace ? hit.localPoint : hit.point) * mat.scale;

    // Optional procedural bump mapping (skip on Solid unless bumpStrength > 0)
    if (mat.bumpStrength > 0.001f) {
        Vec3 bp = hit.point * (mat.bumpFreq * (mat.objectSpace ? mat.scale : 1.0f));
        float eps = 0.04f;
        float c0 = noise::fbm3D(bp.x, bp.y, bp.z, std::min(3, mat.octaves), 2.1f, 0.5f, 61u);
        float cx = noise::fbm3D(bp.x + eps, bp.y, bp.z, std::min(3, mat.octaves), 2.1f, 0.5f, 61u);
        float cy = noise::fbm3D(bp.x, bp.y + eps, bp.z, std::min(3, mat.octaves), 2.1f, 0.5f, 61u);
        float cz = noise::fbm3D(bp.x, bp.y, bp.z + eps, std::min(3, mat.octaves), 2.1f, 0.5f, 61u);
        Vec3 grad{(cx - c0) / eps, (cy - c0) / eps, (cz - c0) / eps};
        outN = normalize(outN - grad * mat.bumpStrength);
    }

    switch (mat.pattern) {
        case TexPattern::Solid:
            return mat.colorA;
        case TexPattern::Checker3D: {
            int cx = noise::fastFloor(p.x + 1e-4f);
            int cy = noise::fastFloor(p.y + 1e-4f);
            int cz = noise::fastFloor(p.z + 1e-4f);
            return ((cx + cy + cz) & 1) ? mat.colorB : mat.colorA;
        }
        case TexPattern::Marble: {
            float t = noise::turbulence3D(p.x, p.y, p.z, mat.octaves, 19u);
            float v = 0.5f + 0.5f * std::sin((p.x * 2.2f + p.y * 1.4f + t * 5.2f * mat.turb) * kPi);
            v = std::pow(v, 0.72f);
            Vec3 c = lerp(mat.colorB, mat.colorA, smoothstep(0.08f, 0.85f, v));
            return lerp(c, mat.colorC, smoothstep(0.82f, 0.99f, v));
        }
        case TexPattern::Wood: {
            float w = noise::fbm3D(p.x * 0.6f, p.y * 0.25f, p.z * 0.6f, std::min(4, mat.octaves), 2.0f, 0.5f, 43u) * mat.turb;
            float r = std::sqrt(p.x * p.x + p.z * p.z) * 4.0f + w * 2.4f;
            float ring = r - std::floor(r);
            return lerp(mat.colorB, mat.colorA, smoothstep(0.1f, 0.65f, ring) * (1.0f - smoothstep(0.8f, 1.0f, ring)));
        }
        case TexPattern::Granite: {
            float f = noise::fbm3D(p.x * 2.1f, p.y * 2.1f, p.z * 2.1f, mat.octaves, 2.15f, 0.52f, 71u);
            float t = saturate(0.5f + f * 0.85f * mat.turb);
            if (t < 0.5f) return lerp(mat.colorB, mat.colorA, t * 2.0f);
            return lerp(mat.colorA, mat.colorC, (t - 0.5f) * 2.0f);
        }
        case TexPattern::Strata: {
            float warp = noise::fbm3D(p.x * 0.5f, p.y * 0.2f, p.z * 0.5f, std::min(4, mat.octaves), 2.0f, 0.5f, 89u) * mat.turb;
            float y = (hit.point.y * mat.scale * 0.45f) + warp * 1.8f;
            float b1 = 0.5f + 0.5f * std::sin(y * 5.2f);
            float b2 = 0.5f + 0.5f * std::sin(y * 13.7f + 1.3f);
            Vec3 c = lerp(mat.colorB, mat.colorA, b1);
            c = lerp(c, mat.colorC, smoothstep(0.62f, 0.96f, b2) * 0.65f);
            // Dark rock crevices on vertical cliffs
            float steep = smoothstep(0.4f, 0.88f, 1.0f - std::fabs(hit.normal.y));
            return lerp(c, mat.colorD, steep * 0.45f);
        }
        case TexPattern::Agate: {
            float t = noise::turbulence3D(p.x, p.y, p.z, mat.octaves, 127u) * mat.turb;
            float r = std::sin((std::sqrt(dot(p, p)) * 3.0f + t * 5.5f) * kPi) * 0.5f + 0.5f;
            if (r < 0.45f) return lerp(mat.colorB, mat.colorA, r / 0.45f);
            if (r < 0.78f) return lerp(mat.colorA, mat.colorC, (r - 0.45f) / 0.33f);
            return lerp(mat.colorC, mat.colorD, (r - 0.78f) / 0.22f);
        }
        case TexPattern::Turbulence: {
            float t = saturate(noise::turbulence3D(p.x, p.y, p.z, mat.octaves, 151u) * 1.35f * mat.turb);
            if (t < 0.5f) return lerp(mat.colorB, mat.colorA, t * 2.0f);
            return lerp(mat.colorA, mat.colorC, (t - 0.5f) * 2.0f);
        }
        case TexPattern::Alpine: {
            // Classic Bryce altitude + slope + Perlin rock/snow/moss/shore splatting!
            float h = hit.point.y - (scene.water.enabled ? scene.water.level : 0.0f);
            float nMacro = noise::perlin2D(hit.point.x * 0.055f, hit.point.z * 0.055f, 313u);
            float nDetail = (hit.t < 110.0f) ? noise::perlin2D(hit.point.x * 0.28f, hit.point.z * 0.28f, 401u) : 0.0f;
            float slope = saturate(hit.normal.y);

            // Base rock with subtle stratified horizontal bands
            float strata = 0.5f + 0.5f * std::sin((hit.point.y * 1.15f + nMacro * 3.5f) * 1.9f);
            Vec3 rock = lerp(mat.colorD, mat.colorB, 0.35f + 0.5f * strata + 0.2f * nDetail);

            // Lowland grass / alpine moss / sandy shore
            Vec3 valley = lerp(mat.colorA * 0.78f, mat.colorA * 1.15f, saturate(0.5f + nDetail * 0.7f));
            float hPert = h + nMacro * 2.8f;

            // Blend shore sand near water level
            Vec3 col = rock;
            float grassMask = (1.0f - smoothstep(mat.grassHeight - 3.5f, mat.grassHeight + 3.0f, hPert))
                            * smoothstep(0.58f, 0.84f, slope);
            col = lerp(col, valley, grassMask);

            // Wet sandy/pebble shore right around waterline
            if (scene.water.enabled && h < mat.shoreHeight + 1.4f) {
                float shoreMask = 1.0f - smoothstep(mat.shoreHeight - 0.3f, mat.shoreHeight + 1.2f + nMacro * 0.5f, h);
                Vec3 sand = lerp(mat.colorD, Vec3{0.66f, 0.58f, 0.44f}, 0.55f);
                if (h < 0.05f) sand *= 0.62f; // wet darkened shoreline
                col = lerp(col, sand, shoreMask * 0.82f);
            }

            // Crisp Bryce snow caps on high elevations & gentle slopes
            float snowAmt = smoothstep(mat.snowHeight - 3.0f, mat.snowHeight + 2.8f, hPert)
                          * smoothstep(mat.snowSlope - 0.22f, mat.snowSlope + 0.08f, slope);
            // Wind-drifted snow pockets in rock gullies
            float snowDrift = smoothstep(mat.snowHeight + 3.5f, mat.snowHeight + 11.0f, hPert) * smoothstep(0.32f, 0.62f, slope);
            snowAmt = saturate(std::max(snowAmt, snowDrift * 0.88f));
            col = lerp(col, mat.colorC, snowAmt);
            return clamp01(col);
        }
        case TexPattern::Voronoi: {
            float f1 = 0.0f, edge = 0.0f;
            noise::voronoi3D(p.x, p.y, p.z, 233u, f1, edge);
            float crack = 1.0f - smoothstep(0.02f, 0.14f, edge);
            Vec3 base = lerp(mat.colorA, mat.colorB, saturate(f1 * 1.1f));
            return lerp(base, mat.colorC, crack * mat.turb);
        }
        case TexPattern::Brick: {
            float fy = p.y * 2.0f;
            int row = noise::fastFloor(fy);
            float fx = p.x * 1.2f + ((row & 1) ? 0.5f : 0.0f);
            float fz = p.z * 1.2f + ((row & 1) ? 0.5f : 0.0f);
            float lx = fx - std::floor(fx);
            float ly = fy - std::floor(fy);
            float lz = fz - std::floor(fz);
            bool mortar = (ly < 0.09f) || (lx < 0.06f) || (lz < 0.06f);
            if (mortar) return mat.colorC;
            float n = noise::perlin3D(p.x * 2.5f, p.y * 2.5f, p.z * 2.5f, 37u) * 0.5f + 0.5f;
            return lerp(mat.colorB, mat.colorA, n);
        }
        default:
            return mat.colorA;
    }
}

Vec3 RayTracer::shadeSurface(const Scene& scene, const Ray& r, const HitInfo& hit, int depth) const {
    const Material& mat = (hit.materialId >= 0 && hit.materialId < static_cast<int>(scene.materials.size()))
                        ? scene.materials[hit.materialId]
                        : scene.materials[0];

    Vec3 N = hit.normal;
    Vec3 albedo = evalMaterialColor(scene, mat, hit, N);
    if (dot(N, r.d) > 0.0f) N = -N;

    Vec3 V = -r.d;
    Vec3 sunDir = normalize(scene.sky.sunDir);
    Vec3 local = albedo * (mat.ambient * scene.sky.ambientLight + Vec3{mat.emissive, mat.emissive, mat.emissive});
    Vec3 specAccum{0.0f, 0.0f, 0.0f};

    // Primary sun directional light (classic crisp Whitted shadow & Phong specular)
    float ndl = dot(N, sunDir);
    if (ndl > 0.0f) {
        bool inShadow = false;
        if (scene.settings.enableShadows) {
            Ray sRay{hit.point + N * 0.025f, sunDir};
            inShadow = occludesScene(scene, sRay, safeInvDir(sunDir), 0.02f, 400.0f);
        }
        if (!inShadow) {
            local += albedo * (scene.sky.sunColor * (mat.diffuse * ndl));
            if (mat.specular > 0.0f) {
                Vec3 H = normalize(sunDir + V);
                float sp = std::pow(saturate(dot(N, H)), mat.shininess);
                specAccum += mat.specColor * scene.sky.sunColor * (mat.specular * sp);
            }
        }
    }

    // Optional point lights (glowing orbs, lava cores, temple sconces)
    for (const auto& pl : scene.pointLights) {
        if (pl.intensity <= 0.001f) continue;
        Vec3 toL = pl.pos - hit.point;
        float dist = length(toL);
        if (dist > pl.radius || dist < 1e-4f) continue;
        Vec3 L = toL * (1.0f / dist);
        float pndl = dot(N, L);
        if (pndl <= 0.0f) continue;
        float atten = 1.0f - dist / pl.radius;
        atten = atten * atten * pl.intensity;
        bool inShadow = false;
        if (scene.settings.enableShadows && pl.castShadow) {
            Ray sRay{hit.point + N * 0.025f, L};
            inShadow = occludesScene(scene, sRay, safeInvDir(L), 0.02f, dist - 0.05f);
        }
        if (!inShadow) {
            local += albedo * (pl.color * (mat.diffuse * pndl * atten));
            if (mat.specular > 0.0f) {
                Vec3 H = normalize(L + V);
                float sp = std::pow(saturate(dot(N, H)), mat.shininess);
                specAccum += mat.specColor * pl.color * (mat.specular * sp * atten);
            }
        }
    }

    // Classic non-PBR, non-Fresnel constant-mix Whitted reflection & refraction!
    float reflW = (scene.settings.enableReflections && depth < scene.settings.maxDepth) ? saturate(mat.reflectivity) : 0.0f;
    float refrW = (scene.settings.enableRefractions && depth < scene.settings.maxDepth) ? saturate(mat.transparency) : 0.0f;
    float totalW = reflW + refrW;
    if (totalW > 1.0f) { reflW /= totalW; refrW /= totalW; totalW = 1.0f; }

    Vec3 reflCol{0, 0, 0};
    Vec3 refrCol{0, 0, 0};
    int dummyId = -1;
    float dummyT = kInf;

    if (reflW > 0.002f) {
        Vec3 rd = normalize(reflect(r.d, N));
        reflCol = traceRay(scene, {hit.point + N * 0.025f, rd}, depth + 1, dummyId, dummyT, true);
    }

    if (refrW > 0.002f) {
        float eta = hit.frontFace ? (1.0f / std::max(mat.ior, 1.01f)) : std::max(mat.ior, 1.01f);
        Vec3 td;
        if (refractRay(r.d, N, eta, td)) {
            td = normalize(td);
            refrCol = traceRay(scene, {hit.point - N * 0.03f, td}, depth + 1, dummyId, dummyT, true);
            // Classic tinted glass absorption
            if (!hit.frontFace || dummyT < 40.0f) {
                float distFactor = saturate(dummyT * 0.14f);
                Vec3 tint = lerp(Vec3{1, 1, 1}, mat.absorbColor, 0.35f + 0.65f * distFactor);
                refrCol *= tint;
            }
        } else {
            // Total internal reflection
            Vec3 rd = normalize(reflect(r.d, N));
            refrCol = traceRay(scene, {hit.point + N * 0.025f, rd}, depth + 1, dummyId, dummyT, true);
        }
    }

    // Specular sits crisply on top of classic Bryce chrome & glass!
    Vec3 finalCol = local * (1.0f - totalW) + reflCol * reflW + refrCol * refrW + specAccum;
    return clamp01(finalCol);
}

Vec3 RayTracer::shadeWater(const Scene& scene, const Ray& r, const HitInfo& hit, int depth,
                           bool deferSky, Vec3& outReflDir, float& outReflWeight) const {
    const WaterDef& w = scene.water;
    Vec3 N = evalWaterNormal(w, hit.point.x, hit.point.z, hit.t, scene.time);
    if (dot(N, r.d) > 0.0f) N = -N;

    Vec3 V = -r.d;
    float ndv = saturate(dot(N, V));
    // Tunable classic Bryce reflection mix (optional gentle angle boost, NOT Fresnel PBR)
    float reflW = clampf(w.reflectivity + w.angleBoost * std::pow(1.0f - ndv, 2.6f), 0.0f, 0.94f);
    if (!scene.settings.enableReflections || depth >= scene.settings.maxDepth) reflW = 0.0f;

    Vec3 reflDir = normalize(reflect(r.d, N));
    if (reflDir.y < 0.02f) reflDir.y = 0.02f;
    reflDir = normalize(reflDir);
    outReflDir = reflDir;
    outReflWeight = reflW;

    // Reflection ray: check terrain/objects first; if it misses everything, optionally defer sky to AVX-512 batch!
    Vec3 reflCol{0, 0, 0};
    bool deferredHitSky = false;
    if (reflW > 0.002f) {
        HitInfo rHit;
        Ray rRay{hit.point + Vec3{0, 0.04f, 0}, reflDir};
        if (intersectScene(scene, rRay, safeInvDir(reflDir), 0.03f, 500.0f, false, rHit)) {
            Vec3 sc = shadeSurface(scene, rRay, rHit, depth + 1);
            reflCol = applyAtmosphere(scene, sc, rRay.o, reflDir, rHit.t);
        } else if (deferSky) {
            deferredHitSky = true;
        } else {
            reflCol = evalSkySingle(scene.sky, reflDir, scene.time, scene.settings.enableClouds);
        }
    }

    // Underwater transmission / depth tint + shoreline foam
    Vec3 underCol = w.deepColor;
    float foam = 0.0f;
    if (scene.settings.enableRefractions && w.transparency > 0.01f) {
        Vec3 td;
        if (!refractRay(r.d, N, 1.0f / std::max(w.ior, 1.01f), td)) td = r.d;
        td = normalize(td);
        HitInfo uHit;
        Ray uRay{hit.point - Vec3{0, 0.03f, 0}, td};
        float uDepth = 18.0f;
        if (intersectScene(scene, uRay, safeInvDir(td), 0.02f, 22.0f, false, uHit)) {
            uDepth = uHit.t;
            float absorb = 1.0f - fastExp(-uDepth * w.depthScale);
            Vec3 waterTint = lerp(w.shallowColor, w.deepColor, saturate(uDepth * w.depthScale * 0.6f));
            if (absorb < 0.94f) {
                Vec3 floorCol = shadeSurface(scene, uRay, uHit, scene.settings.maxDepth);
                underCol = lerp(floorCol * w.shallowColor * 1.15f, waterTint, saturate(absorb));
            } else {
                underCol = waterTint;
            }
            if (w.foamDepth > 0.01f && uDepth < w.foamDepth) {
                float fn = 0.5f + 0.5f * noise::perlin2D(hit.point.x * 2.2f + scene.time * 0.4f, hit.point.z * 2.2f, 59u);
                foam = smoothstep(w.foamDepth, 0.04f, uDepth) * smoothstep(0.35f, 0.85f, fn) * 0.65f;
            }
        }
        underCol = lerp(w.deepColor, underCol, w.transparency);
    }

    // Sparkling sun glint path across animated wavelets
    Vec3 sunDir = normalize(scene.sky.sunDir);
    Vec3 specCol{0, 0, 0};
    if (w.specular > 0.0f && sunDir.y > 0.0f) {
        bool inShadow = false;
        if (scene.settings.enableShadows) {
            Ray sRay{hit.point + Vec3{0, 0.05f, 0}, sunDir};
            inShadow = occludesScene(scene, sRay, safeInvDir(sunDir), 0.05f, 350.0f);
        }
        if (!inShadow) {
            Vec3 H = normalize(sunDir + V);
            float sp = std::pow(saturate(dot(N, H)), w.shininess);
            specCol = w.sunColor * (w.specular * sp);
        } else {
            underCol *= 0.62f;
        }
    }

    // If sky reflection is deferred, encode -1 sentinel into outReflWeight sign? No — caller checks!
    if (!deferredHitSky) outReflWeight = 0.0f;

    Vec3 col = underCol * (1.0f - reflW) + reflCol * reflW + specCol;
    col = lerp(col, Vec3{0.92f, 0.96f, 0.98f}, foam);
    return clamp01(col);
}

Vec3 RayTracer::traceRay(const Scene& scene, const Ray& r, int depth, int& outObjId, float& outFirstT,
                         bool allowWater) const {
    HitInfo hit;
    if (!intersectScene(scene, r, safeInvDir(r.d), 0.01f, 800.0f, allowWater, hit)) {
        outObjId = -1;
        outFirstT = 800.0f;
        return evalSkySingle(scene.sky, r.d, scene.time, scene.settings.enableClouds);
    }

    outObjId = hit.objectId;
    outFirstT = hit.t;
    Vec3 col;
    if (hit.objectId == -2) {
        Vec3 dummyDir;
        float dummyW = 0.0f;
        col = shadeWater(scene, r, hit, depth, false, dummyDir, dummyW);
    } else {
        col = shadeSurface(scene, r, hit, depth);
    }
    return applyAtmosphere(scene, col, r.o, r.d, hit.t);
}

void RayTracer::tracePrimaryTile(const Scene& scene, int x0, int y0, int x1, int y1, Framebuffer& fb,
                                 const Vec3& camPos, const Vec3& fwd, const Vec3& right, const Vec3& up,
                                 float halfW, float halfH) const {
    const int W = fb.width;
    const int H = fb.height;
    const float invW = 1.0f / static_cast<float>(W);
    const float invH = 1.0f / static_cast<float>(H);

    // Tile-local AVX-512 sky ray batch (collects primary sky AND water-reflected sky!)
    constexpr int kMaxQueue = 256;
    struct PendingSky {
        int pixIdx;
        float weight;
        float fogDist; // >= 0 if water reflection needs post-atmosphere blending
        float fogBlend;
        Vec3 fogAdd;
    };
    PendingSky queue[kMaxQueue];
    alignas(64) float qdx[kMaxQueue], qdy[kMaxQueue], qdz[kMaxQueue];
    int qn = 0;

    auto flushSky = [&]() {
        int off = 0;
        while (off < qn) {
            int batch = std::min(16, qn - off);
            alignas(64) float sr[16], sg[16], sb[16];
            evalSkyBatch16(scene.sky, qdx + off, qdy + off, qdz + off, batch,
                           scene.time, scene.settings.enableClouds, sr, sg, sb);
            for (int i = 0; i < batch; ++i) {
                const PendingSky& ps = queue[off + i];
                float* dst = fb.rgbFloat.data() + static_cast<size_t>(ps.pixIdx) * 3;
                if (ps.fogDist < 0.0f) {
                    dst[0] = sr[i];
                    dst[1] = sg[i];
                    dst[2] = sb[i];
                } else {
                    // Add deferred water reflection * weight * (1 - fog) into already-fogged base
                    dst[0] = clampf(dst[0] + sr[i] * ps.weight * ps.fogBlend, 0.0f, 1.0f);
                    dst[1] = clampf(dst[1] + sg[i] * ps.weight * ps.fogBlend, 0.0f, 1.0f);
                    dst[2] = clampf(dst[2] + sb[i] * ps.weight * ps.fogBlend, 0.0f, 1.0f);
                    (void)ps.fogAdd;
                }
            }
            off += batch;
        }
        qn = 0;
    };

    for (int y = y0; y < y1; ++y) {
        float sy = (1.0f - 2.0f * ((static_cast<float>(y) + 0.5f) * invH)) * halfH;
        Vec3 rowBase = fwd + up * sy;
        for (int x = x0; x < x1; ++x) {
            float sx = (2.0f * ((static_cast<float>(x) + 0.5f) * invW) - 1.0f) * halfW;
            Vec3 rd = normalize(rowBase + right * sx);
            Ray ray{camPos, rd};
            int pixIdx = y * W + x;

            HitInfo hit;
            if (!intersectScene(scene, ray, safeInvDir(rd), 0.01f, 800.0f, true, hit)) {
                fb.pickId[pixIdx] = -1;
                queue[qn] = {pixIdx, 1.0f, -1.0f, 1.0f, {0, 0, 0}};
                qdx[qn] = rd.x; qdy[qn] = rd.y; qdz[qn] = rd.z;
                ++qn;
                if (qn == kMaxQueue) flushSky();
                continue;
            }

            fb.pickId[pixIdx] = hit.objectId;
            float* dst = fb.rgbFloat.data() + static_cast<size_t>(pixIdx) * 3;
            if (hit.objectId == -2) {
                Vec3 reflDir;
                float deferredW = 0.0f;
                Vec3 base = shadeWater(scene, ray, hit, 0, true, reflDir, deferredW);
                Vec3 fogged = applyAtmosphere(scene, base, camPos, rd, hit.t);
                dst[0] = fogged.x;
                dst[1] = fogged.y;
                dst[2] = fogged.z;
                if (deferredW > 0.001f) {
                    // Compute exact multiplicative attenuation of haze + valley fog for the deferred sky term
                    float atten = 1.0f;
                    if (scene.settings.enableFog) {
                        const SkyDef& sky = scene.sky;
                        if (sky.hazeDensity > 1e-6f) {
                            atten *= fastExp(-hit.t * sky.hazeDensity);
                        }
                        if (sky.valleyFogDensity > 1e-6f) {
                            float vy0 = camPos.y - sky.valleyFogHeight;
                            float k = sky.valleyFogFalloff;
                            float opt = (std::fabs(rd.y * k) > 1e-4f)
                                ? sky.valleyFogDensity * (fastExp(-k * vy0) - fastExp(-k * (vy0 + rd.y * hit.t))) / (k * rd.y)
                                : sky.valleyFogDensity * fastExp(-k * vy0) * hit.t;
                            atten *= fastExp(-std::max(0.0f, opt));
                        }
                    }
                    queue[qn] = {pixIdx, deferredW, hit.t, atten, {0, 0, 0}};
                    qdx[qn] = reflDir.x; qdy[qn] = reflDir.y; qdz[qn] = reflDir.z;
                    ++qn;
                    if (qn == kMaxQueue) flushSky();
                }
            } else {
                Vec3 sc = shadeSurface(scene, ray, hit, 0);
                Vec3 col = applyAtmosphere(scene, sc, camPos, rd, hit.t);
                dst[0] = col.x;
                dst[1] = col.y;
                dst[2] = col.z;
            }
        }
    }

    if (qn > 0) flushSky();
}

void RayTracer::render(const Scene& scene, Framebuffer& fb, RenderStats& stats, bool skipDither) {
    auto t0 = std::chrono::steady_clock::now();

    const int W = fb.width;
    const int H = fb.height;
    const float aspect = static_cast<float>(W) / static_cast<float>(std::max(1, H));
    const float halfH = std::tan(scene.cam.fovDeg * 0.5f * kDegToRad);
    const float halfW = halfH * aspect;
    Vec3 fwd, right, up;
    scene.cam.basis(fwd, right, up);
    const Vec3 camPos = scene.cam.pos;

    const int aa = scene.settings.aaMode;
    std::atomic<uint64_t> extraRays{0};

    if (aa == 2 || aa == 3) {
        // Uniform 2x2 or 3x3 SSAA
        const int spp = aa;
        const float invSpp = 1.0f / static_cast<float>(spp);
        const float invW = 1.0f / static_cast<float>(W);
        const float invH = 1.0f / static_cast<float>(H);
        const float norm = 1.0f / static_cast<float>(spp * spp);

        pool_.parallelFor(H, 4, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < W; ++x) {
                    Vec3 acc{0, 0, 0};
                    int centerId = -1;
                    float dummyT = 0.0f;
                    for (int syi = 0; syi < spp; ++syi) {
                        float fy = (static_cast<float>(y) + (static_cast<float>(syi) + 0.5f) * invSpp) * invH;
                        float sy = (1.0f - 2.0f * fy) * halfH;
                        for (int sxi = 0; sxi < spp; ++sxi) {
                            float fx = (static_cast<float>(x) + (static_cast<float>(sxi) + 0.5f) * invSpp) * invW;
                            float sx = (2.0f * fx - 1.0f) * halfW;
                            Vec3 rd = normalize(fwd + right * sx + up * sy);
                            int oid = -1;
                            acc += traceRay(scene, {camPos, rd}, 0, oid, dummyT, true);
                            if (syi == spp / 2 && sxi == spp / 2) centerId = oid;
                        }
                    }
                    int idx = y * W + x;
                    fb.pickId[idx] = centerId;
                    fb.rgbFloat[idx * 3 + 0] = acc.x * norm;
                    fb.rgbFloat[idx * 3 + 1] = acc.y * norm;
                    fb.rgbFloat[idx * 3 + 2] = acc.z * norm;
                }
            }
        });
        stats.primaryRays = static_cast<uint64_t>(W) * H * spp * spp;
        stats.aaSamplesAvg = spp * spp;
    } else {
        // Primary 1x pass in 16x16 tiles with batched AVX-512 sky/clouds
        constexpr int kTile = 16;
        const int txCount = (W + kTile - 1) / kTile;
        const int tyCount = (H + kTile - 1) / kTile;
        const int totalTiles = txCount * tyCount;

        pool_.parallelFor(totalTiles, 1, [&](int t0Idx, int t1Idx) {
            for (int ti = t0Idx; ti < t1Idx; ++ti) {
                int ty = ti / txCount;
                int tx = ti - ty * txCount;
                int x0 = tx * kTile;
                int y0 = ty * kTile;
                tracePrimaryTile(scene, x0, y0, std::min(W, x0 + kTile), std::min(H, y0 + kTile),
                                 fb, camPos, fwd, right, up, halfW, halfH);
            }
        });

        stats.primaryRays = static_cast<uint64_t>(W) * H;
        stats.aaSamplesAvg = 1;

        // Adaptive 4x edge supersampling (rotated grid) — zero full-frame copy!
        if (aa == 1 && W > 2 && H > 2) {
            const float invW = 1.0f / static_cast<float>(W);
            const float invH = 1.0f / static_cast<float>(H);
            static const float kOff[4][2] = {
                {-0.375f, -0.125f},
                {0.125f, -0.375f},
                {0.375f, 0.125f},
                {-0.125f, 0.375f},
            };

            struct EdgePix { int idx; float r, g, b; };
            std::vector<std::vector<EdgePix>> buckets(static_cast<size_t>((H + 7) / 8));

            pool_.parallelFor(static_cast<int>(buckets.size()), 1, [&](int b0, int b1) {
                uint64_t localExtra = 0;
                for (int bi = b0; bi < b1; ++bi) {
                    int y0 = bi * 8;
                    int y1 = std::min(H, y0 + 8);
                    auto& out = buckets[bi];
                    for (int y = y0; y < y1; ++y) {
                        int ym = std::max(0, y - 1), yp = std::min(H - 1, y + 1);
                        for (int x = 0; x < W; ++x) {
                            int xm = std::max(0, x - 1), xp = std::min(W - 1, x + 1);
                            int idx = y * W + x;
                            int idC = fb.pickId[idx];
                            bool edge = (fb.pickId[y * W + xm] != idC) ||
                                        (fb.pickId[y * W + xp] != idC) ||
                                        (fb.pickId[ym * W + x] != idC) ||
                                        (fb.pickId[yp * W + x] != idC);
                            if (!edge) {
                                auto lAt = [&](int i) {
                                    return luminance({fb.rgbFloat[i * 3], fb.rgbFloat[i * 3 + 1], fb.rgbFloat[i * 3 + 2]});
                                };
                                float lC = lAt(idx);
                                float dMax = std::max(std::max(std::fabs(lAt(y * W + xm) - lC), std::fabs(lAt(y * W + xp) - lC)),
                                                      std::max(std::fabs(lAt(ym * W + x) - lC), std::fabs(lAt(yp * W + x) - lC)));
                                if (dMax > 0.14f) edge = true;
                            }
                            if (!edge) continue;

                            Vec3 acc{fb.rgbFloat[idx * 3], fb.rgbFloat[idx * 3 + 1], fb.rgbFloat[idx * 3 + 2]};
                            int dummyId = -1;
                            float dummyT = 0.0f;
                            for (int s = 0; s < 4; ++s) {
                                float fx = (static_cast<float>(x) + 0.5f + kOff[s][0]) * invW;
                                float fy = (static_cast<float>(y) + 0.5f + kOff[s][1]) * invH;
                                float sx = (2.0f * fx - 1.0f) * halfW;
                                float sy = (1.0f - 2.0f * fy) * halfH;
                                Vec3 rd = normalize(fwd + right * sx + up * sy);
                                acc += traceRay(scene, {camPos, rd}, 0, dummyId, dummyT, true);
                            }
                            acc *= 0.2f;
                            out.push_back({idx, acc.x, acc.y, acc.z});
                            localExtra += 4;
                        }
                    }
                }
                extraRays.fetch_add(localExtra, std::memory_order_relaxed);
            });
            for (const auto& bkt : buckets) {
                for (const auto& ep : bkt) {
                    fb.rgbFloat[ep.idx * 3 + 0] = ep.r;
                    fb.rgbFloat[ep.idx * 3 + 1] = ep.g;
                    fb.rgbFloat[ep.idx * 3 + 2] = ep.b;
                }
            }
            stats.primaryRays += extraRays.load();
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    stats.rtMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    stats.threads = pool_.threadCount();

    if (!skipDither) {
        auto td0 = std::chrono::steady_clock::now();
        dither_.process(fb.rgbFloat.data(), W, H, fb.rgb565.data(), fb.rgb8.data(),
                        scene.settings.ditherMode, scene.settings.blueNoiseStrength,
                        scene.settings.errorDamping, &pool_);
        auto td1 = std::chrono::steady_clock::now();
        stats.ditherMs = std::chrono::duration<double, std::milli>(td1 - td0).count();
    } else {
        stats.ditherMs = 0.0;
    }
}

PickResult RayTracer::pick(const Scene& scene, float nx, float ny) const {
    PickResult res;
    Vec3 fwd, right, up;
    scene.cam.basis(fwd, right, up);
    // nx, ny in [0, 1] with (0,0) top-left
    float halfH = std::tan(scene.cam.fovDeg * 0.5f * kDegToRad);
    float aspect = 16.0f / 9.0f;
    float sx = (2.0f * nx - 1.0f) * halfH * aspect;
    float sy = (1.0f - 2.0f * ny) * halfH;
    Vec3 rd = normalize(fwd + right * sx + up * sy);
    HitInfo hit;
    if (intersectScene(scene, {scene.cam.pos, rd}, safeInvDir(rd), 0.01f, 800.0f, true, hit)) {
        res.hit = true;
        res.nodeId = hit.objectId;
        res.t = hit.t;
        res.point = hit.point;
        res.normal = hit.normal;
    }
    return res;
}

} // namespace thryce
