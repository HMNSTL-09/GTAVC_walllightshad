// main.cpp - VC Wall Light  (GTA Vice City Android 1.09, ARM32, Android Mod Loader plugin)
// Headlight beams light up WALLS / PILLARS (not only the ground).
// Ported idea from the SA "Optimized Wall Light" plugin, re-written for libGTAVC.so.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <dlfcn.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <signal.h>
#include <setjmp.h>
#include <ucontext.h>
#ifdef __ANDROID__
#include <android/log.h>
#else
#define ANDROID_LOG_INFO 4
static inline int __android_log_print(int, const char*, const char*, ...) { return 0; }
#endif

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#include "stb_image.h"

#include "aml_min.h"
#include "wallcore.h"

using namespace wl;

#define EXPORT extern "C" __attribute__((visibility("default")))
#define MOD_GUID "net.user.vcwalllight"
#define MOD_NAME "VC Wall Light"

static IAML* aml = nullptr;
static Config g_cfg;

// ============================================================ logging
static FILE* g_logf = nullptr;
static int g_logLines = 0;
static void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void Log(const char* fmt, ...) {
    char buf[420];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    __android_log_print(ANDROID_LOG_INFO, "VCWallLight", "%s", buf);
    if (g_logf && g_logLines < 500) { fprintf(g_logf, "%s\n", buf); fflush(g_logf); g_logLines++; }
}

// ============================================================ helpers
static bool IsReadable(const void* p, size_t n) {
    uintptr_t a = (uintptr_t)p;
    if (a < 0x10000) return false;
    uintptr_t s = a & ~(uintptr_t)4095, e = (a + n + 4095) & ~(uintptr_t)4095;
    if (e - s > 4096 * 4) return false;
    unsigned char vec[8];
    return mincore((void*)s, e - s, vec) == 0;
}
static double NowMs() { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6; }
static bool DirExists(const char* p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static bool FileExists(const char* p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode); }
static void MkdirP(const char* path) {
    char tmp[600]; snprintf(tmp, sizeof tmp, "%s", path);
    for (char* p = tmp + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    mkdir(tmp, 0777);
}
static bool CiContains(const char* h, const char* n) {
    size_t hl = strlen(h), nl = strlen(n);
    for (size_t i = 0; i + nl <= hl; i++) if (strncasecmp(h + i, n, nl) == 0) return true;
    return false;
}
// RwTexture::name is at +0x10 (char[32])
static bool TexName(void* tex, char out[33]) {
    out[0] = 0;
    if (!tex || !IsReadable((uint8_t*)tex, 0x30)) return false;
    memcpy(out, (uint8_t*)tex + 0x10, 32); out[32] = 0;
    for (int i = 0; out[i]; i++) if ((unsigned char)out[i] < 0x20 || (unsigned char)out[i] > 0x7E) { out[0] = 0; return false; }
    return out[0] != 0;
}

// ============================================================ paths
static char g_filesDir[512], g_wallDir[560], g_iniPath[640], g_logPath[640];

static void InitPaths() {
    const char* dp = aml->GetAndroidDataPath();
    const char* cp = aml->GetConfigPath();
    char pkg[128] = "";
    FILE* f = fopen("/proc/self/cmdline", "rb");
    if (f) { size_t n = fread(pkg, 1, sizeof pkg - 1, f); pkg[n] = 0; fclose(f); }

    char cand[5][512]; int n = 0;
    if (dp && *dp) { snprintf(cand[n++], 512, "%s", dp); snprintf(cand[n++], 512, "%s/files", dp); }
    if (pkg[0]) {
        snprintf(cand[n++], 512, "/storage/emulated/0/Android/data/%s/files", pkg);
        snprintf(cand[n++], 512, "/sdcard/Android/data/%s/files", pkg);
    }
    g_filesDir[0] = 0;
    for (int i = 0; i < n; i++) {
        size_t L = strlen(cand[i]);
        if (L > 6 && strcmp(cand[i] + L - 6, "/files") == 0 && DirExists(cand[i])) { snprintf(g_filesDir, sizeof g_filesDir, "%s", cand[i]); break; }
    }
    if (!g_filesDir[0] && pkg[0]) snprintf(g_filesDir, sizeof g_filesDir, "/storage/emulated/0/Android/data/%s/files", pkg);
    if (!g_filesDir[0] && dp) snprintf(g_filesDir, sizeof g_filesDir, "%s", dp);

    snprintf(g_wallDir, sizeof g_wallDir, "%s/wallshad", g_filesDir);
    MkdirP(g_wallDir);                                   // files/wallshad is created automatically

    char cfgDir[512];
    if (cp && *cp) snprintf(cfgDir, sizeof cfgDir, "%s", cp); else snprintf(cfgDir, sizeof cfgDir, "%s", g_filesDir);
    size_t L = strlen(cfgDir); while (L > 1 && cfgDir[L - 1] == '/') cfgDir[--L] = 0;
    MkdirP(cfgDir);
    snprintf(g_iniPath, sizeof g_iniPath, "%s/%s.ini", cfgDir, MOD_GUID);
    snprintf(g_logPath, sizeof g_logPath, "%s/VCWallLight.log", g_wallDir);
    g_logf = fopen(g_logPath, "w");
    Log("%s starting. pkg=%s", MOD_NAME, pkg);
    Log("AML data path='%s' config path='%s'", dp ? dp : "(null)", cp ? cp : "(null)");
    Log("files dir = %s", g_filesDir);
    Log("wallshad  = %s", g_wallDir);
    Log("ini       = %s", g_iniPath);
}

// ============================================================ ini
struct KeyDef { const char* sec; const char* key; int type; void* ptr; const char* help; };
#define K_INT(sec,key,field,help)   {sec, key, 0, &g_cfg.field, help}
#define K_FLT(sec,key,field,help)   {sec, key, 1, &g_cfg.field, help}
static KeyDef g_keys2[] = {
    K_INT("General",   "Enabled",       enabled,      "1 = on, 0 = off"),
    K_FLT("WallLight", "Size",          size,         "patch size scale"),
    K_FLT("WallLight", "Brightness",    brightness,   "overall light intensity"),
    K_FLT("WallLight", "Range",         range,        "max beam length in meters"),
    K_FLT("WallLight", "ConeWidth",     coneW,        "horizontal spread of the beam"),
    K_FLT("WallLight", "ConeHeight",    coneH,        "vertical spread of the beam"),
    K_INT("WallLight", "TextureIndex",  textureIndex, "game corona texture used when there is no png in wallshad (4 = coronaheadlightline)"),
    K_INT("WallLight", "Rays",          rays,         "rays per axis (more = smoother, slower)"),
    K_FLT("WallLight", "RayGrowth",     rayGrowth,    "extra patch widening with distance"),
    K_FLT("WallLight", "PatchOverlap",  overlap,      "patch size relative to ray spacing"),
    K_INT("WallLight", "MaxRaysX",      maxRaysX,     "hard cap, horizontal rays"),
    K_INT("WallLight", "MaxRaysZ",      maxRaysZ,     "hard cap, vertical rays"),
    K_FLT("WallLight", "GroundNormalZ", groundZ,      "surfaces flatter than this are ground (no wall light)"),
    K_INT("WallLight", "ThinObjects",   thinObjects,  "1 = keep light on poles / thin objects"),
    K_INT("WallLight", "RayBudget",     rayBudget,    "max rays per update, all vehicles together"),
    K_INT("WallLight", "MaxLights",     maxLights,    "max vehicles lit at once (limit 16)"),
    K_FLT("WallLight", "MaxDistance",   maxDistance,  "only vehicles this close to the player get wall light"),
    K_INT("WallLight", "UpdateFrames",  updateFrames, "recompute every N frames (2 = faster, tiny lag)"),
    K_FLT("WallLight", "OriginForward", originForward,"lamp position: forward from vehicle centre"),
    K_FLT("WallLight", "OriginHeight",  originHeight, "lamp position: height above vehicle centre"),
    K_FLT("WallLight", "OriginSpread",  originSpread, "lamp position: left/right distance"),
    K_INT("VC",        "UseCustomTexture", useCustomTexture, "1 = load files/wallshad/coronaheadlightline.png"),
    K_INT("VC",        "SwapRB",        swapRB,       "set 1 if the png colours look wrong (red/blue swapped)"),
    K_INT("VC",        "AutoQuality",   autoQuality,  "1 = lower the ray count automatically when the game gets slow"),
    K_FLT("VC",        "MaxBuildMs",    maxBuildMs,   "AutoQuality target: CPU ms per update"),
    K_INT("VC",        "SkipDraw",      skipDraw,     "1 = build lights but do not draw them (for crash testing)"),
    K_INT("VC",        "Debug",         debug,        "1 = write extra info into VCWallLight.log"),
};
static const int NKEYS = (int)(sizeof(g_keys2) / sizeof(g_keys2[0]));

static void Sanitize() {
    Config& c = g_cfg;
    c.enabled = c.enabled ? 1 : 0;
    c.rays = clampi(c.rays, 3, 64); c.maxRaysX = clampi(c.maxRaysX, 3, 64); c.maxRaysZ = clampi(c.maxRaysZ, 3, 64);
    c.textureIndex = clampi(c.textureIndex, 0, 8);
    c.rayBudget = clampi(c.rayBudget, 16, 6000);
    c.maxLights = clampi(c.maxLights, 1, 16);
    c.updateFrames = clampi(c.updateFrames, 1, 10);
    if (!(c.range >= 3.0f)) c.range = 3.0f; if (c.range > 80.0f) c.range = 80.0f;
    if (!(c.coneW >= 0.02f)) c.coneW = 0.02f; if (c.coneW > 2.0f) c.coneW = 2.0f;
    if (!(c.coneH >= 0.01f)) c.coneH = 0.01f; if (c.coneH > 1.0f) c.coneH = 1.0f;
    if (!(c.size >= 0.1f)) c.size = 0.1f; if (c.size > 10.0f) c.size = 10.0f;
    if (!(c.overlap >= 0.5f)) c.overlap = 0.5f; if (c.overlap > 6.0f) c.overlap = 6.0f;
    if (!(c.brightness >= 0.0f)) c.brightness = 0.0f; if (c.brightness > 60.0f) c.brightness = 60.0f;
    if (!(c.groundZ >= 0.0f)) c.groundZ = 0.0f; if (c.groundZ > 1.0f) c.groundZ = 1.0f;
    if (!(c.maxDistance >= 5.0f)) c.maxDistance = 5.0f; if (c.maxDistance > 400.0f) c.maxDistance = 400.0f;
    if (!(c.maxBuildMs >= 0.5f)) c.maxBuildMs = 0.5f; if (c.maxBuildMs > 20.0f) c.maxBuildMs = 20.0f;
    if (!(c.rayGrowth >= 0.0f)) c.rayGrowth = 0.0f;
}

static void WriteIni() {
    FILE* f = fopen(g_iniPath, "w");
    if (!f) { Log("cannot write ini: %s (errno %d)", g_iniPath, errno); return; }
    const char* last = "";
    for (int i = 0; i < NKEYS; i++) {
        const KeyDef& k = g_keys2[i];
        if (strcmp(last, k.sec) != 0) { fprintf(f, "%s[%s]\n", i ? "\n" : "", k.sec); last = k.sec; }
        fprintf(f, "; %s\n", k.help);
        if (k.type == 0) fprintf(f, "%s = %d\n", k.key, *(int*)k.ptr);
        else             fprintf(f, "%s = %.6f\n", k.key, (double)*(float*)k.ptr);
    }
    fclose(f);
}

static void LoadIni() {
    FILE* f = fopen(g_iniPath, "rb");
    if (!f) { Log("ini not found -> creating default"); Sanitize(); WriteIni(); return; }
    static char buf[16384];
    size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f);
    bool seen[64] = {false};
    char sec[48] = "";
    for (char* line = strtok(buf, "\r\n"); line; line = strtok(nullptr, "\r\n")) {
        while (*line == ' ' || *line == '\t') line++;
        if (*line == ';' || *line == '#' || !*line) continue;
        if (*line == '[') { char* e = strchr(line, ']'); if (e) { *e = 0; snprintf(sec, sizeof sec, "%s", line + 1); } continue; }
        char* eq = strchr(line, '='); if (!eq) continue;
        *eq = 0; char* key = line; char* val = eq + 1;
        for (char* e = key + strlen(key); e > key && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        while (*val == ' ' || *val == '\t') val++;
        for (int i = 0; i < NKEYS; i++) {
            const KeyDef& k = g_keys2[i];
            if (strcasecmp(k.sec, sec) == 0 && strcasecmp(k.key, key) == 0) {
                if (k.type == 0) *(int*)k.ptr = atoi(val); else *(float*)k.ptr = (float)atof(val);
                seen[i] = true; break;
            }
        }
    }
    int missing = 0; for (int i = 0; i < NKEYS; i++) if (!seen[i]) missing++;
    Sanitize();
    if (missing) { Log("ini had %d missing keys -> rewriting with defaults for them", missing); WriteIni(); }
}

// ============================================================ game functions
typedef bool  (*LOS_t)(const void*, const void*, void*, void**, bool, bool, bool, bool, bool, bool, bool, bool);
typedef void* (*RwIm3DTransform_t)(void*, unsigned, void*, unsigned);
typedef int   (*RwIm3DRender_t)(int, void*, int);
typedef int   (*RwIm3DEnd_t)();
typedef int   (*RwRenderStateSet_t)(int, void*);
typedef int   (*RwRenderStateGet_t)(int, void*);
typedef void* (*RwRasterCreate_t)(int, int, int, int);
typedef uint8_t* (*RwRasterLock_t)(void*, uint8_t, int);
typedef void* (*RwRasterUnlock_t)(void*);
typedef void* (*RwTextureCreate_t)(void*);
typedef void  (*Coronas_t)();
typedef void  (*StoreCarLightShadow_t)(void*, int, void*, float*, float, float, float, float, uint8_t, uint8_t, uint8_t, float);
typedef void* (*FindPlayerCoors_t)(void*);

static LOS_t g_LOS; static RwIm3DTransform_t g_Transform; static RwIm3DRender_t g_Render; static RwIm3DEnd_t g_End;
static RwRenderStateSet_t g_RSSet; static RwRenderStateGet_t g_RSGet;
static RwRasterCreate_t g_RasterCreate; static RwRasterLock_t g_RasterLock; static RwRasterUnlock_t g_RasterUnlock; static RwTextureCreate_t g_TextureCreate;
static FindPlayerCoors_t g_FindPlayerCoors;
static void** g_gpCoronaTexture; static void** g_pHeadTex;
static Coronas_t g_CoronasOrig; static StoreCarLightShadow_t g_ShadowOrig;

enum { RS_RASTER = 1, RS_ZTEST = 6, RS_ZWRITE = 8, RS_SRC = 10, RS_DST = 11, RS_VALPHA = 12, RS_CULL = 20 };
enum { BLEND_ONE = 2, BLEND_SRCALPHA = 5, CULL_NONE = 1, IM3D_VERTEXUV = 1, PRIM_TRILIST = 3 };

// ============================================================ state
static QuadBuf g_qb;                    // last built quads
static Beam g_beams[16]; static int g_nBeams = 0;
static int g_frame = 0;
static bool g_disabled = false;
static MatLayout g_mat = {0, 0};
static int g_matFail = 0, g_matTries = 0;
static void* g_tex = nullptr;           // texture used for drawing
static float g_texMean = 0.30f;
static bool g_texInit = false; static bool g_usingCustom = false;
static float g_quality = 1.0f; static double g_msAvg = 0;
static int g_losCalls = 0, g_losHits = 0, g_totalQuadsBuilt = 0, g_beamsSeen = 0;
static int g_nOff = -1, g_badHits = 0;

// ------------------------------------------------------------ ray cast through CWorld::ProcessLineOfSight
static bool RayCb(void*, const Vec3& a, const Vec3& b, Vec3& p, Vec3& n) {
    alignas(16) uint8_t cp[256];
    memset(cp, 0, sizeof cp);
    void* ent = nullptr;
    g_losCalls++;
    // buildings, vehicles, no peds, objects, dummies, no see-through tricks
    if (!g_LOS(&a, &b, cp, &ent, true, true, false, true, true, false, false, false)) return false;
    const float* f = (const float*)cp;
    p = mk(f[0], f[1], f[2]);
    if (!__builtin_isfinite(p.x + p.y + p.z)) return false;
    if (g_nOff < 0) {                                   // learn where the normal lives in CColPoint
        static const int cands[3] = {0x10, 0x0C, 0x14};
        for (int i = 0; i < 3; i++) {
            Vec3 t = mk(f[cands[i] / 4], f[cands[i] / 4 + 1], f[cands[i] / 4 + 2]);
            if (fabsf(Len(t) - 1.0f) < 0.05f) { g_nOff = cands[i]; Log("CColPoint normal offset = 0x%x", g_nOff); break; }
        }
        if (g_nOff < 0) {
            if (++g_badHits > 40) { g_disabled = true; Log("ERROR: CColPoint layout not recognised -> plugin disabled"); }
            return false;
        }
    }
    n = mk(f[g_nOff / 4], f[g_nOff / 4 + 1], f[g_nOff / 4 + 2]);
    if (fabsf(Len(n) - 1.0f) > 0.1f) return false;
    if (Len(p - a) > Len(b - a) + 1.0f) return false;   // hit point must lie on our ray
    g_losHits++;
    return true;
}

// ------------------------------------------------------------ player position (works whether FindPlayerCoors
// returns a CVector by value or by reference)
static bool GetPlayerPos(Vec3& out) {
    if (!g_FindPlayerCoors) return false;
    const float S = 1234567.0f;
    float buf[4] = {S, S, S, S};
    void* r = g_FindPlayerCoors(buf);
    if (buf[0] != S || buf[1] != S || buf[2] != S) { out = mk(buf[0], buf[1], buf[2]); return __builtin_isfinite(out.x + out.y + out.z); }
    if (r && IsReadable(r, 12)) { const float* v = (const float*)r; out = mk(v[0], v[1], v[2]); return __builtin_isfinite(out.x + out.y + out.z); }
    return false;
}

// ------------------------------------------------------------ headlight hook
static struct { void* p; bool ok; } g_texCache[8]; static int g_nTexCache = 0;
static bool TexIsHeadlight(void* tex) {
    if (!tex) return false;
    if (g_pHeadTex && *g_pHeadTex == tex) return true;
    for (int i = 0; i < g_nTexCache; i++) if (g_texCache[i].p == tex) return g_texCache[i].ok;
    char nm[33]; bool ok = TexName(tex, nm) && CiContains(nm, "head");
    if (g_nTexCache < 8) { g_texCache[g_nTexCache].p = tex; g_texCache[g_nTexCache].ok = ok; g_nTexCache++; }
    Log("StoreCarLightShadow texture %p name='%s' -> %s", tex, nm, ok ? "headlight" : "ignored");
    return ok;
}

static const float* GetEntityMatrix(void* veh, const float* expect) {
    const uint8_t* ent = (const uint8_t*)veh;
    if (g_mat.mode) {
        const float* m = EntityMatrix(ent, g_mat, IsReadable);
        if (m && LooksLikeRwMatrix(m) && NearPos(m, expect, 25.0f)) { g_matFail = 0; return m; }
        if (++g_matFail > 40) { Log("matrix layout lost, re-detecting"); g_mat.mode = 0; g_matFail = 0; }
        return nullptr;
    }
    if (g_matTries > 400) return nullptr;
    g_matTries++;
    if (DetectMatrix(ent, expect, 25.0f, IsReadable, g_mat)) {
        const float* m = EntityMatrix(ent, g_mat, IsReadable);
        Log("vehicle matrix found: mode=%d offset=0x%x  pos=(%.1f %.1f %.1f) fwd=(%.2f %.2f %.2f)", g_mat.mode, g_mat.off,
            m[12], m[13], m[14], m[4], m[5], m[6]);
        return m;
    }
    if (g_matTries == 400) Log("ERROR: could not find the vehicle matrix -> no wall light");
    return nullptr;
}

static void Shadow_hook(void* veh, int id, void* tex, float* pos, float fx, float fy, float sx, float sy,
                        uint8_t r, uint8_t g, uint8_t b, float maxAngle)
{
    if (g_cfg.enabled && !g_disabled && veh && pos && g_nBeams < 16 && TexIsHeadlight(tex)) {
        bool dup = false;
        for (int i = 0; i < g_nBeams; i++) if (g_beams[i].veh == veh) { dup = true; break; }
        if (!dup) {
            const float* m = GetEntityMatrix(veh, pos);
            if (m) {
                Beam bm;
                bm.right = mk(m[0], m[1], m[2]); bm.fwd = mk(m[4], m[5], m[6]); bm.up = mk(m[8], m[9], m[10]);
                bm.pos = mk(m[12], m[13], m[14]); bm.veh = veh; bm.dist = 0;
                float fl = sqrtf(fx * fx + fy * fy);
                bool rear = fl > 0.01f && (fx * bm.fwd.x + fy * bm.fwd.y) < -0.2f * fl;   // tail-light shadow -> ignore
                if (!rear) { g_beams[g_nBeams++] = bm; g_beamsSeen++; }
            }
        }
    }
    g_ShadowOrig(veh, id, tex, pos, fx, fy, sx, sy, r, g, b, maxAngle);
}

// ============================================================ custom texture (files/wallshad/coronaheadlightline.png)
static uint8_t* ResizePOT(const uint8_t* src, int w, int h, int tw, int th) {
    uint8_t* dst = (uint8_t*)malloc((size_t)tw * th * 4);
    if (!dst) return nullptr;
    for (int y = 0; y < th; y++) {
        float fy = (y + 0.5f) * h / th - 0.5f; int y0 = (int)floorf(fy); float ty = fy - y0;
        int ya = clampi(y0, 0, h - 1), yb = clampi(y0 + 1, 0, h - 1);
        for (int x = 0; x < tw; x++) {
            float fx = (x + 0.5f) * w / tw - 0.5f; int x0 = (int)floorf(fx); float tx = fx - x0;
            int xa = clampi(x0, 0, w - 1), xb = clampi(x0 + 1, 0, w - 1);
            for (int c = 0; c < 4; c++) {
                float v = (src[(ya * w + xa) * 4 + c] * (1 - tx) + src[(ya * w + xb) * 4 + c] * tx) * (1 - ty) +
                          (src[(yb * w + xa) * 4 + c] * (1 - tx) + src[(yb * w + xb) * 4 + c] * tx) * ty;
                dst[(y * tw + x) * 4 + c] = (uint8_t)(v + 0.5f);
            }
        }
    }
    return dst;
}

static void* LoadCustomTexture(const char* path, float* meanOut) {
    if (!FileExists(path)) { Log("no custom texture at %s", path); return nullptr; }
    if (!g_RasterCreate || !g_RasterLock || !g_RasterUnlock || !g_TextureCreate) { Log("RW raster functions missing"); return nullptr; }
    FILE* f = fopen(path, "rb"); if (!f) return nullptr;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16 * 1024 * 1024) { fclose(f); Log("bad file size %ld", sz); return nullptr; }
    uint8_t* fb = (uint8_t*)malloc(sz);
    if (!fb || fread(fb, 1, sz, f) != (size_t)sz) { fclose(f); free(fb); return nullptr; }
    fclose(f);
    int w = 0, h = 0, ch = 0;
    uint8_t* px = stbi_load_from_memory(fb, (int)sz, &w, &h, &ch, 4);   // PNG *and* JPEG work, whatever the extension is
    free(fb);
    if (!px) { Log("image decode failed: %s", stbi_failure_reason()); return nullptr; }
    Log("decoded %s : %dx%d, %d channels", path, w, h, ch);
    int tw = 1, th = 1; while (tw < w) tw <<= 1; while (th < h) th <<= 1;
    if (tw > 512) tw = 512; if (th > 512) th = 512;
    uint8_t* use = px;
    if (tw != w || th != h) { use = ResizePOT(px, w, h, tw, th); stbi_image_free(px); if (!use) return nullptr; px = nullptr; }
    if (ch < 4) for (int i = 0; i < tw * th; i++) use[i * 4 + 3] = 255;     // no alpha in file -> opaque
    double sum = 0;
    for (int i = 0; i < tw * th; i++) {
        uint8_t* q = use + i * 4;
        if (g_cfg.swapRB) { uint8_t t = q[0]; q[0] = q[2]; q[2] = t; }
        sum += ((q[0] + q[1] + q[2]) / 765.0) * (q[3] / 255.0);
    }
    *meanOut = (float)(sum / (tw * th));

    void* ras = g_RasterCreate(tw, th, 32, 0x0504);       // rwRASTERTYPETEXTURE | rwRASTERFORMAT8888
    uint8_t* dst = ras ? g_RasterLock(ras, 0, 2) : nullptr;   // 2 = write lock
    void* tex = nullptr;
    if (dst) {
        int stride = *(int*)((uint8_t*)ras + 0x18);
        if (stride < tw * 4 || stride > tw * 8) stride = tw * 4;
        for (int y = 0; y < th; y++) memcpy(dst + (size_t)y * stride, use + (size_t)y * tw * 4, (size_t)tw * 4);
        g_RasterUnlock(ras);
        tex = g_TextureCreate(ras);
    }
    if (px) stbi_image_free(px); else free(use);
    if (!tex) Log("RwRaster/RwTexture creation failed");
    else Log("custom texture ready: %dx%d, mean=%.3f", tw, th, *meanOut);
    return tex;
}

static void UseGameTexture() {
    g_usingCustom = false;
    if (!g_gpCoronaTexture) { Log("ERROR: gpCoronaTexture not found"); g_tex = nullptr; return; }
    int headIdx = -1;
    for (int i = 0; i < 9; i++) {
        void* t = g_gpCoronaTexture[i]; char nm[33];
        if (t && TexName(t, nm)) { Log("gpCoronaTexture[%d] = %p '%s'", i, t, nm); if (headIdx < 0 && CiContains(nm, "headlightline")) headIdx = i; }
    }
    int idx = g_cfg.textureIndex; if (idx == 4 && headIdx >= 0) idx = headIdx;
    g_tex = g_gpCoronaTexture[idx]; g_texMean = 0.30f;
    Log("using game texture index %d (%p)", idx, g_tex);
}

static void InitTexture() {
    g_texInit = true;
    if (g_cfg.useCustomTexture) {
        char path[700]; snprintf(path, sizeof path, "%s/coronaheadlightline.png", g_wallDir);   // ONLY this exact name
        g_tex = LoadCustomTexture(path, &g_texMean);
        if (g_tex) { g_usingCustom = true; return; }
    }
    UseGameTexture();
}

// ============================================================ drawing
// ---- crash guard: a fault inside the renderer is caught, logged and survived
static sigjmp_buf g_jb; static volatile sig_atomic_t g_guard = 0;
static volatile uintptr_t g_faultPC = 0, g_faultAddr = 0; static volatile int g_faultSig = 0;
static struct sigaction g_oldSegv, g_oldBus;
static void FaultHandler(int sig, siginfo_t* si, void* ctx) {
    if (g_guard) {
        g_faultSig = sig; g_faultAddr = (uintptr_t)si->si_addr;
#ifdef __arm__
        g_faultPC = (uintptr_t)((ucontext_t*)ctx)->uc_mcontext.arm_pc;
#else
        (void)ctx;
#endif
        g_guard = 0; siglongjmp(g_jb, 1);
    }
    sigaction(sig, sig == SIGSEGV ? &g_oldSegv : &g_oldBus, nullptr);   // not ours: give back to the old handler
}
static void GuardBegin() {
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = FaultHandler; sa.sa_flags = SA_SIGINFO | SA_NODEFER; sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, &g_oldSegv); sigaction(SIGBUS, &sa, &g_oldBus);
    g_guard = 1;
}
static void GuardEnd() { g_guard = 0; sigaction(SIGSEGV, &g_oldSegv, nullptr); sigaction(SIGBUS, &g_oldBus, nullptr); }

static volatile int g_stage = 0;
static int s_oZT, s_oZW, s_oSrc, s_oDst, s_oVA, s_oCull; static void* s_oRas;

static void RestoreStates() {
    if (g_stage == 9 || g_stage == 10) g_End();
    g_RSSet(RS_RASTER, s_oRas);
    g_RSSet(RS_ZTEST, (void*)(intptr_t)s_oZT); g_RSSet(RS_ZWRITE, (void*)(intptr_t)s_oZW);
    g_RSSet(RS_SRC, (void*)(intptr_t)s_oSrc); g_RSSet(RS_DST, (void*)(intptr_t)s_oDst);
    g_RSSet(RS_VALPHA, (void*)(intptr_t)s_oVA); g_RSSet(RS_CULL, (void*)(intptr_t)s_oCull);
}

static void DrawInner(void* raster, bool trace) {
    g_stage = 0;
    g_RSGet(RS_ZTEST, &s_oZT); g_RSGet(RS_ZWRITE, &s_oZW); g_RSGet(RS_SRC, &s_oSrc); g_RSGet(RS_DST, &s_oDst);
    g_RSGet(RS_VALPHA, &s_oVA); g_RSGet(RS_CULL, &s_oCull); g_RSGet(RS_RASTER, &s_oRas);
    g_stage = 1; g_RSSet(RS_RASTER, raster);
    g_stage = 2; g_RSSet(RS_ZTEST, (void*)1);
    g_stage = 3; g_RSSet(RS_ZWRITE, (void*)0);
    g_stage = 4; g_RSSet(RS_SRC, (void*)(intptr_t)BLEND_SRCALPHA);
    g_stage = 5; g_RSSet(RS_DST, (void*)(intptr_t)BLEND_ONE);
    g_stage = 6; g_RSSet(RS_VALPHA, (void*)1);
    g_stage = 7; g_RSSet(RS_CULL, (void*)(intptr_t)CULL_NONE);
    g_stage = 8; void* tv = g_Transform(g_qb.verts, (unsigned)g_qb.quads * 4, nullptr, IM3D_VERTEXUV);
    if (tv) {
        g_stage = 9;  g_Render(PRIM_TRILIST, g_qb.idx, g_qb.quads * 6);
        g_stage = 10; g_End();
    }
    g_stage = 11; RestoreStates();
    g_stage = 12;
    (void)trace;
}

static int g_drawFaults = 0;
static void OnDrawFault() {
    g_drawFaults++;
    Dl_info di; memset(&di, 0, sizeof di);
    bool ok = g_faultPC && dladdr((void*)g_faultPC, &di);
    Log("!! FAULT #%d while drawing: stage=%d signal=%d addr=0x%lx pc=0x%lx (%s +0x%lx)", g_drawFaults, (int)g_stage, g_faultSig,
        (unsigned long)g_faultAddr, (unsigned long)g_faultPC, ok && di.dli_fname ? di.dli_fname : "?",
        ok ? (unsigned long)(g_faultPC - (uintptr_t)di.dli_fbase) : 0UL);
    if (g_stage >= 2) {                                   // try to put the renderer back
        GuardBegin();
        if (sigsetjmp(g_jb, 1) == 0) { RestoreStates(); GuardEnd(); } else { GuardEnd(); Log("!! restoring states faulted too"); }
    }
    if (g_usingCustom && g_gpCoronaTexture) { Log("-> switching to the game's own texture"); UseGameTexture(); }
    else if (g_drawFaults >= 3) { Log("-> drawing disabled (plugin keeps the game running)"); g_cfg.skipDraw = 1; }
}

static void DrawQuads() {
    if (!g_qb.quads || !g_tex || g_cfg.skipDraw) return;
    void* raster = *(void**)g_tex;
    static int calls = 0; calls++;
    if (calls <= 3) Log("draw#%d: tex=%p raster=%p quads=%d custom=%d", calls, g_tex, raster, g_qb.quads, (int)g_usingCustom);
    if (!raster) return;
    GuardBegin();
    if (sigsetjmp(g_jb, 1) == 0) { DrawInner(raster, calls <= 3); GuardEnd(); if (calls <= 3) Log("draw#%d: ok", calls); }
    else { GuardEnd(); OnDrawFault(); }
}

static void Coronas_hook() {
    g_CoronasOrig();                                   // let the game draw its own coronas first
    g_frame++;
    if (!g_cfg.enabled || g_disabled) { g_nBeams = 0; g_qb.quads = 0; return; }
    if (!g_texInit) InitTexture();
    if (!g_tex) { g_nBeams = 0; return; }

    if ((g_frame % g_cfg.updateFrames) == 0) {
        Vec3 pp; bool havePlayer = GetPlayerPos(pp);
        Beam sel[16]; int ns = 0;
        for (int i = 0; i < g_nBeams; i++) {
            Beam b = g_beams[i];
            b.dist = havePlayer ? Len(b.pos - pp) : 0.0f;
            if (havePlayer && b.dist > g_cfg.maxDistance) continue;
            int j = ns++;
            while (j > 0 && sel[j - 1].dist > b.dist) { sel[j] = sel[j - 1]; j--; }      // nearest first
            sel[j] = b;
        }
        if (ns > g_cfg.maxLights) ns = g_cfg.maxLights;

        double t0 = NowMs();
        BuildStats st;
        BuildQuads(g_cfg, sel, ns, RayCb, nullptr, g_texMean, g_quality, g_qb, &st);
        double ms = NowMs() - t0;
        if (ns > 0) {
            g_msAvg = g_msAvg * 0.9 + ms * 0.1;
            if (g_cfg.autoQuality) {
                if (g_msAvg > g_cfg.maxBuildMs * 1.15) g_quality *= 0.92f;
                else if (g_msAvg < g_cfg.maxBuildMs * 0.6) g_quality *= 1.03f;
                if (g_quality < 0.2f) g_quality = 0.2f; if (g_quality > 1.0f) g_quality = 1.0f;
            }
            if (g_totalQuadsBuilt == 0 && st.quads > 0) Log("first wall light built: %d quads from %d rays (grid %dx%d)", st.quads, st.rays, st.nx, st.nz);
            g_totalQuadsBuilt += st.quads;
        }
    }
    g_nBeams = 0;
    DrawQuads();

    if (g_frame == 900 || (g_cfg.debug && g_frame % 600 == 0))
        Log("frame %d: beamsSeen=%d rays=%d hits=%d quadsBuilt=%d quality=%.2f avgMs=%.2f", g_frame, g_beamsSeen, g_losCalls, g_losHits, g_totalQuadsBuilt, g_quality, g_msAvg);
}

// ============================================================ AML entry points
static ModInfo g_modinfo;

EXPORT ModInfo* __GetModInfo() {
    memset(&g_modinfo, 0, sizeof g_modinfo);
    snprintf(g_modinfo.szGUID, sizeof g_modinfo.szGUID, "%s", MOD_GUID);
    snprintf(g_modinfo.szName, sizeof g_modinfo.szName, "%s", MOD_NAME);
    snprintf(g_modinfo.szVersion, sizeof g_modinfo.szVersion, "1.0");
    snprintf(g_modinfo.szAuthor, sizeof g_modinfo.szAuthor, "VC port");
    g_modinfo.version.major = 1;
    return &g_modinfo;
}

typedef void* (*GetInterfaceFn)(const char*);
static void* GetAMLInterface(const char* name) {
    void* m = dlopen("libAML.so", RTLD_LAZY);
    if (!m) return nullptr;
    GetInterfaceFn f = (GetInterfaceFn)dlsym(m, "GetInterface");
    return f ? f(name) : nullptr;
}

static void* g_hGame = nullptr; static void* g_hGameDl = nullptr;
static void* Sym(const char* name) {
    void* r = nullptr;
    if (g_hGame) r = aml->GetSym(g_hGame, name);
    if (!r && g_hGameDl) r = dlsym(g_hGameDl, name);
    Log("  %-70s -> %p", name, r);
    return r;
}

EXPORT void OnModLoad() {
    aml = (IAML*)GetAMLInterface("AMLInterface");
    if (!aml) return;
    InitPaths();
    LoadIni();
    Log("config: enabled=%d rays=%d range=%.1f brightness=%.2f coneW=%.2f coneH=%.2f", g_cfg.enabled, g_cfg.rays, g_cfg.range, g_cfg.brightness, g_cfg.coneW, g_cfg.coneH);
    if (!g_cfg.enabled) { Log("disabled in ini"); return; }

    g_hGame = aml->GetLibHandle("libGTAVC.so");
    g_hGameDl = dlopen("libGTAVC.so", RTLD_NOW | RTLD_NOLOAD);
    if (!g_hGame && !g_hGameDl) { Log("ERROR: libGTAVC.so not found - is this GTA Vice City?"); return; }

    Log("resolving symbols:");
    void* aCor   = Sym("_ZN8CCoronas6RenderEv");
    void* aShad  = Sym("_ZN8CShadows19StoreCarLightShadowEP8CVehicleiP9RwTextureP7CVectorffffhhhf");
    g_LOS        = (LOS_t)Sym("_ZN6CWorld18ProcessLineOfSightERK7CVectorS2_R9CColPointRP7CEntitybbbbbbbb");
    g_Transform  = (RwIm3DTransform_t)Sym("_Z15RwIm3DTransformP18RxObjSpace3DVertexjP11RwMatrixTagj");
    g_Render     = (RwIm3DRender_t)Sym("_Z28RwIm3DRenderIndexedPrimitive15RwPrimitiveTypePti");
    g_End        = (RwIm3DEnd_t)Sym("_Z9RwIm3DEndv");
    g_RSSet      = (RwRenderStateSet_t)Sym("_Z16RwRenderStateSet13RwRenderStatePv");
    g_RSGet      = (RwRenderStateGet_t)Sym("_Z16RwRenderStateGet13RwRenderStatePv");
    g_RasterCreate = (RwRasterCreate_t)Sym("_Z14RwRasterCreateiiii");
    g_RasterLock   = (RwRasterLock_t)Sym("_Z12RwRasterLockP8RwRasterhi");
    g_RasterUnlock = (RwRasterUnlock_t)Sym("_Z14RwRasterUnlockP8RwRaster");
    g_TextureCreate = (RwTextureCreate_t)Sym("_Z15RwTextureCreateP8RwRaster");
    g_FindPlayerCoors = (FindPlayerCoors_t)Sym("_Z15FindPlayerCoorsv");
    g_gpCoronaTexture = (void**)Sym("gpCoronaTexture");
    g_pHeadTex        = (void**)Sym("gpShadowHeadLightsTex");

    if (!aCor || !aShad || !g_LOS || !g_Transform || !g_Render || !g_End || !g_RSSet || !g_RSGet) {
        Log("ERROR: missing game symbols, plugin disabled");
        return;
    }
    aml->Hook(aCor,  (void*)Coronas_hook, (void**)&g_CoronasOrig);
    aml->Hook(aShad, (void*)Shadow_hook,  (void**)&g_ShadowOrig);
    Log("%s v1.0 loaded, hooks installed", MOD_NAME);
}
