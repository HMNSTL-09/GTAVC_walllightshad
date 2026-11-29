// wallcore.h  -  VC Wall Light : pure math + quad generation.
// No Android / game dependencies, so it can be unit-tested on a PC.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace wl {

// ------------------------------------------------------------------ math
struct Vec3 { float x, y, z; };
static inline Vec3 mk(float x, float y, float z) { Vec3 r; r.x = x; r.y = y; r.z = z; return r; }
static inline Vec3 operator+(const Vec3& a, const Vec3& b) { return mk(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline Vec3 operator-(const Vec3& a, const Vec3& b) { return mk(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline Vec3 operator*(const Vec3& a, float s)       { return mk(a.x * s, a.y * s, a.z * s); }
static inline float Dot(const Vec3& a, const Vec3& b)      { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline Vec3 Cross(const Vec3& a, const Vec3& b)     { return mk(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float Len(const Vec3& a)                     { return sqrtf(Dot(a, a)); }
static inline Vec3 Norm(const Vec3& a) { float l = Len(a); return l > 1e-6f ? a * (1.0f / l) : mk(0, 0, 1); }
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline uint8_t Clamp255(float v) { return v <= 0.0f ? 0 : (v >= 255.0f ? 255 : (uint8_t)(v + 0.5f)); }

// ------------------------------------------------------------------ config
// Same keys / meaning as the SA "Optimized Wall Light" ini (+ a few VC extras)
struct Config {
    int   enabled       = 1;
    float size          = 2.0f;     // patch size scale (2.0 = default look)
    float brightness    = 4.0f;     // overall intensity
    float range         = 25.0f;    // max ray length (m)
    float coneW         = 0.45f;    // horizontal spread (tan of half angle)
    float coneH         = 0.16f;    // vertical spread   (tan of half angle)
    int   textureIndex  = 4;        // gpCoronaTexture[] index used when no custom png
    int   rays          = 30;       // rays per axis
    float rayGrowth     = 0.85f;    // extra patch widening with distance
    float overlap       = 1.9f;     // patch size relative to ray spacing
    int   maxRaysX      = 64;
    int   maxRaysZ      = 64;
    float groundZ       = 0.88f;    // normal.z above this = ground -> no wall light
    int   thinObjects   = 1;        // keep light on poles / thin objects
    int   rayBudget     = 1000;     // max rays per update (all vehicles)
    int   maxLights     = 200;      // max vehicles lit (hard cap 16)
    float maxDistance   = 70.0f;    // only vehicles this close to the player
    int   updateFrames  = 1;        // rebuild every N frames
    float originForward = 1.9f;     // lamp position relative to vehicle centre
    float originHeight  = 0.55f;
    float originSpread  = 0.65f;
    // --- VC extras
    int   useCustomTexture = 1;     // load files/wallshad/coronaheadlightline.png
    int   swapRB           = 0;     // set 1 if png colours look swapped
    int   autoQuality      = 1;     // lower ray count automatically if frame time grows
    float maxBuildMs       = 3.0f;  // target CPU time per update (ms)
    int   debug            = 0;
    int   skipDraw         = 0;     // 1 = do not draw (testing)
};

// ------------------------------------------------------------------ data
struct Beam {
    Vec3 pos, fwd, right, up;       // vehicle matrix (world)
    const void* veh;
    float dist;                     // distance to player (for sorting)
};

struct Vertex3D {                   // == RxObjSpace3DVertex (36 bytes)
    float x, y, z;
    float nx, ny, nz;
    uint32_t color;                 // R | G<<8 | B<<16 | A<<24
    float u, v;
};

static const int MAX_QUADS = 400;
struct QuadBuf {
    Vertex3D verts[MAX_QUADS * 4];
    uint16_t idx[MAX_QUADS * 6];
    int quads;
};

typedef bool (*RayFn)(void* user, const Vec3& from, const Vec3& to, Vec3& outPoint, Vec3& outNormal);

struct BuildStats { int rays; int quads; int beams; int nx; int nz; };

struct Hit { bool valid; Vec3 p, n; float dist, facing; };

static inline bool SimilarHit(const Hit& a, const Hit& b) {
    if (!a.valid || !b.valid) return false;
    float tol = 0.35f + 0.16f * a.dist;
    if (fabsf(a.dist - b.dist) > tol) return false;
    return Dot(a.n, b.n) > 0.85f;
}

// is the neighbour (dx,dz) of cell (ix,iz) part of the same surface?
// outside the grid counts as "continuous" (so the cone edge stays soft)
static inline bool Continuous(const Hit* hits, int nx, int nz, int ix, int iz, int dx, int dz) {
    int jx = ix + dx, jz = iz + dz;
    if (jx < 0 || jx >= nx || jz < 0 || jz >= nz) return true;
    return SimilarHit(hits[iz * nx + ix], hits[jz * nx + jx]);
}

// ------------------------------------------------------------------ main builder
// For every beam: shoot a grid of rays inside the cone, keep hits that are NOT
// ground (walls, pillars, other vehicles), and put one soft textured patch on each.
static inline int BuildQuads(const Config& c, const Beam* beams, int nb, RayFn ray, void* user,
                             float texMean, float quality, QuadBuf& qb, BuildStats* st)
{
    qb.quads = 0;
    int raysUsed = 0, gx = 0, gz = 0;

    if (nb > 0 && ray) {
        if (quality < 0.1f) quality = 0.1f;
        if (quality > 1.0f) quality = 1.0f;
        int budget = (int)((float)c.rayBudget * quality);
        if (budget < 16) budget = 16;
        int per = budget / nb;
        if (per < 9) per = 9;

        int nx = clampi(imin(c.rays, c.maxRaysX), 3, 64);
        int nz = clampi(imin(c.rays, c.maxRaysZ), 3, 64);
        if (nx * nz > per) {
            float s = sqrtf((float)per / (float)(nx * nz));
            nx = imax(3, (int)((float)nx * s));
            nz = imax(3, (int)((float)nz * s));
        }
        gx = nx; gz = nz;

        static Hit hits[64 * 64];
        const float stepX = 2.0f * c.coneW / (float)(nx - 1);
        const float stepZ = 2.0f * c.coneH / (float)(nz - 1);
        const float halfBase0 = 0.5f * c.overlap * (0.5f * c.size);
        const float meanT = texMean > 0.02f ? texMean : 0.30f;
        const Vec3 worldUp = mk(0, 0, 1);
        (void)worldUp;

        for (int b = 0; b < nb && qb.quads < MAX_QUADS; b++) {
            const Beam& B = beams[b];
            const Vec3 O = B.pos + B.fwd * c.originForward + B.up * c.originHeight;

            // ---- 1) cast the ray grid
            int valid = 0;
            for (int iz = 0; iz < nz; iz++) {
                const float tz = ((float)iz / (float)(nz - 1)) * 2.0f - 1.0f;
                for (int ix = 0; ix < nx; ix++) {
                    const float tx = ((float)ix / (float)(nx - 1)) * 2.0f - 1.0f;
                    Hit& h = hits[iz * nx + ix];
                    h.valid = false;

                    Vec3 dir = Norm(B.fwd + B.right * (tx * c.coneW) + B.up * (tz * c.coneH));
                    const float lamp = ((ix + iz) & 1) ? 1.0f : -1.0f;      // left / right lamp
                    Vec3 org = O + B.right * (lamp * c.originSpread);
                    Vec3 to  = org + dir * c.range;

                    Vec3 p, n;
                    raysUsed++;
                    if (!ray(user, org, to, p, n)) continue;
                    if (!(__builtin_isfinite(p.x) && __builtin_isfinite(p.y) && __builtin_isfinite(p.z))) continue;
                    float nl = Len(n);
                    if (!(nl > 0.5f) || !__builtin_isfinite(nl)) continue;
                    n = n * (1.0f / nl);

                    float facing = -Dot(n, dir);
                    if (facing < 0.0f) { n = n * -1.0f; facing = -facing; }
                    float d = Len(p - org);
                    if (d < 0.4f || facing < 0.06f) continue;
                    if (n.z >= c.groundZ) continue;                          // ground -> skip

                    h.valid = true; h.p = p; h.n = n; h.dist = d; h.facing = facing;
                    valid++;
                }
            }
            if (valid == 0) continue;

            // ---- 2) how many quads may this beam use?
            int cap = (MAX_QUADS - qb.quads) / (nb - b);
            if (cap < 1) cap = 1;
            int stride = 1;
            if (valid > cap) stride = (valid + cap - 1) / cap;
            const float skipK = sqrtf((float)stride);

            // ---- 3) one patch per hit
            for (int iz = 0; iz < nz; iz++) {
                const float tz = ((float)iz / (float)(nz - 1)) * 2.0f - 1.0f;
                for (int ix = 0; ix < nx; ix++) {
                    const Hit& h = hits[iz * nx + ix];
                    if (!h.valid) continue;
                    if (stride > 1 && ((ix + iz) % stride) != 0) continue;
                    if (qb.quads >= MAX_QUADS) break;
                    const float tx = ((float)ix / (float)(nx - 1)) * 2.0f - 1.0f;

                    // direction of this ray (needed for the footprint)
                    Vec3 dir = Norm(B.fwd + B.right * (tx * c.coneW) + B.up * (tz * c.coneH));
                    float fcl = h.facing < 0.1f ? 0.1f : h.facing;

                    // footprint of one ray cell projected onto the surface
                    Vec3 a  = B.right * (stepX * h.dist);
                    Vec3 bb = B.up    * (stepZ * h.dist);
                    Vec3 aS = a  + dir * (Dot(a,  h.n) / fcl);
                    Vec3 bS = bb + dir * (Dot(bb, h.n) / fcl);
                    float la = Len(aS), lb = Len(bS);
                    float ma = 4.0f * Len(a), mb = 4.0f * Len(bb);
                    if (la > ma && la > 0) aS = aS * (ma / la);
                    if (lb > mb && lb > 0) bS = bS * (mb / lb);

                    // soft edges unless the neighbour is a different surface (thin objects)
                    const float growth = 1.0f + c.rayGrowth * 0.35f * (h.dist / c.range);
                    const float full = halfBase0 * growth * skipK;
                    const float thin = 0.30f * skipK;
                    bool thinOn = c.thinObjects != 0;
                    float exL = (!thinOn || Continuous(hits, nx, nz, ix, iz, -1, 0)) ? full : thin;
                    float exR = (!thinOn || Continuous(hits, nx, nz, ix, iz, +1, 0)) ? full : thin;
                    float exD = (!thinOn || Continuous(hits, nx, nz, ix, iz, 0, -1)) ? full : thin;
                    float exU = (!thinOn || Continuous(hits, nx, nz, ix, iz, 0, +1)) ? full : thin;

                    // brightness: normalised by how many patches overlap each other
                    float u = (h.dist - 0.35f * c.range) / (0.65f * c.range);
                    u = u < 0 ? 0 : (u > 1 ? 1 : u);
                    float fall = 1.0f - u * u * (3.0f - 2.0f * u);
                    float win  = (1.0f - 0.45f * tx * tx) * (1.0f - 0.45f * tz * tz);
                    float I0   = c.brightness * 0.10f * fall * (0.35f + 0.65f * h.facing) * win;
                    float cover = 4.0f * halfBase0 * growth * halfBase0 * growth;
                    float A = I0 / (cover * meanT);
                    if (A > 1.0f) A = 1.0f;
                    uint8_t a8 = Clamp255(A * 255.0f);
                    if (a8 == 0) continue;
                    const uint32_t col = 235u | (245u << 8) | (255u << 16) | ((uint32_t)a8 << 24);

                    const Vec3 pc = h.p + h.n * (0.03f + 0.004f * h.dist);   // lift off the wall
                    Vec3 cs[4] = {
                        pc - aS * exL - bS * exD,
                        pc + aS * exR - bS * exD,
                        pc + aS * exR + bS * exU,
                        pc - aS * exL + bS * exU
                    };
                    static const float us[4] = {0, 1, 1, 0};
                    static const float vs[4] = {0, 0, 1, 1};

                    Vertex3D* vt = &qb.verts[qb.quads * 4];
                    for (int k = 0; k < 4; k++) {
                        vt[k].x = cs[k].x; vt[k].y = cs[k].y; vt[k].z = cs[k].z;
                        vt[k].nx = h.n.x;  vt[k].ny = h.n.y;  vt[k].nz = h.n.z;
                        vt[k].color = col; vt[k].u = us[k]; vt[k].v = vs[k];
                    }
                    uint16_t base = (uint16_t)(qb.quads * 4);
                    uint16_t* q = &qb.idx[qb.quads * 6];
                    q[0] = base; q[1] = base + 1; q[2] = base + 2;
                    q[3] = base; q[4] = base + 2; q[5] = base + 3;
                    qb.quads++;
                }
            }
        }
    }
    if (st) { st->rays = raysUsed; st->quads = qb.quads; st->beams = nb; st->nx = gx; st->nz = gz; }
    return qb.quads;
}

// ------------------------------------------------------------------ entity matrix detection
// We do not know the exact CVehicle layout of the VC android build, so we *find* the
// matrix: RenderWare layout = right(3) flags | forward(3) pad | up(3) pad | pos(3) pad.
static inline bool LooksLikeRwMatrix(const float* m) {
    for (int i = 0; i < 15; i++) if (!__builtin_isfinite(m[i])) return false;
    Vec3 r = mk(m[0], m[1], m[2]), f = mk(m[4], m[5], m[6]), u = mk(m[8], m[9], m[10]);
    if (fabsf(Len(r) - 1.0f) > 0.03f || fabsf(Len(f) - 1.0f) > 0.03f || fabsf(Len(u) - 1.0f) > 0.03f) return false;
    if (fabsf(Dot(r, f)) > 0.06f || fabsf(Dot(r, u)) > 0.06f || fabsf(Dot(f, u)) > 0.06f) return false;
    if (Dot(Cross(r, f), u) < 0.9f) return false;                       // right-handed: r x f = up
    if (fabsf(m[12]) > 20000.0f || fabsf(m[13]) > 20000.0f || fabsf(m[14]) > 20000.0f) return false;
    return true;
}

struct MatLayout { int mode; int off; };       // mode 0 = unknown, 1 = inline, 2 = pointer

typedef bool (*ReadableFn)(const void* p, size_t n);

static inline bool NearPos(const float* m, const float* expect, float maxErr) {
    if (!expect) return true;
    float dx = m[12] - expect[0], dy = m[13] - expect[1], dz = m[14] - expect[2];
    return dx * dx + dy * dy + dz * dz < maxErr * maxErr;
}

static inline const float* EntityMatrix(const uint8_t* ent, const MatLayout& L, ReadableFn readable) {
    if (L.mode == 1) return (const float*)(ent + L.off);
    if (L.mode == 2) {
        const uint8_t* p = *(const uint8_t* const*)(ent + L.off);
        if (!p || ((uintptr_t)p & 3) || !readable || !readable(p, 64)) return 0;
        return (const float*)p;
    }
    return 0;
}

static inline bool DetectMatrix(const uint8_t* ent, const float* expectPos, float maxErr,
                                ReadableFn readable, MatLayout& out)
{
    for (int off = 4; off <= 0x1E0; off += 4) {
        const float* m = (const float*)(ent + off);
        if (LooksLikeRwMatrix(m) && NearPos(m, expectPos, maxErr)) { out.mode = 1; out.off = off; return true; }
    }
    if (readable) {
        for (int off = 4; off <= 0x1E0; off += (int)sizeof(void*)) {
            const uint8_t* p = *(const uint8_t* const*)(ent + off);
            if (!p || ((uintptr_t)p & 3) || (uintptr_t)p < 0x10000) continue;
            if (!readable(p, 64)) continue;
            const float* m = (const float*)p;
            if (LooksLikeRwMatrix(m) && NearPos(m, expectPos, maxErr)) { out.mode = 2; out.off = off; return true; }
        }
    }
    return false;
}

} // namespace wl
