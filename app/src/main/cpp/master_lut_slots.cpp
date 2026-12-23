// Master LUT slots: two tables of the module's own, composed into the stock master BasicTone chain.
//
// The stock chain (libBasicTonePhoto, libCombineLut) merges, per frame, the style LMT, the SC table
// (影调 Cont / 饱和度 Sat) and the CWCM table (冷暖 CoWa / 青品 CyMa) into one table:
// CWCM(SC(LMT(x))). Capture then applies ODT (when on) and the vignette; preview applies nothing more.
// The slots make it Post(CWCM(SC(Pre(LMT(x))))):
//   * Pre, before every stock adjustment: shaping (对比度, later 高光 / 暗部亮度).
//   * Post, after them: colouring on the final colours (彩色 Fx 蓝, later 分离色调, 片基).
// A middle slot (between SC and CWCM) is not built: it would be the CWCM fuse's output, as Pre is
// for SC.
//
// Each slot is an ordered list of stages, each a function of HLG-coded P3 RGB in 0..1 that is the
// identity at its zero parameter. Stages run on the stock table's own entries, so there is no
// resampling beyond the stock merges.
//
// Capture (libBasicTonePhotoX9.so, BasicTone_OGL::loadContext): the merges go through
// BasicTone::MergeLutTet_resize(src, lut, dst, nSrc, nLut), planar tables, channel 0 fastest.
//   resize(LMT, SC∘CWCM, dst)   stock adjustments set        -> src Pre(LMT), dst Post(dst)
//   resize(LMT, ODT, dst)       stock adjustments all zero  -> src Post(Pre(LMT))
//   resize(dst, ODT, dst)       the ODT pass                -> untouched
//   load3DLut(LMT)              all zero, ODT off           -> src Post(Pre(LMT))
// The LMT buffer is cached across frames, so the slots work on copies.
// Preview (libCombineLut.so, Param_BasicTone_CPU::BasicToneProcessNext): MergeLutTet_resize2rgb(LMT,
// SC∘CWCM, dst, nSrc, nLut, begin, end), four threads over [begin, end), dst interleaved RGB. With
// every stock adjustment at zero the stock copies the LMT without a call; the Java half then applies
// Post(Pre()) to the returned table (MasterLutSlots.java).
//
// Preview on MTK (P2, GPU texture path): libCombineLut.so does not exist, and MergeLutTet_resize is
// never called in the HDRTransform preview path (P1 confirmed infeasible). The preview LUT reaches
// the screen as a GLTexture3D: BasicTone_OGL::loadContext / GPUPreviewLut::loadLut convert the
// planar float32 table to interleaved float16 RGB (n^3 entries, 6 bytes each) and upload it via
// GLTexture3D::GLTexture3D(n, n, n, GL_RGB16F, GL_RGB, GL_HALF_FLOAT, GL_LINEAR, data), which
// uploads synchronously (set -> glTexImage3D). The P2 hook intercepts the constructor, applies
// Pre then Post to a copy of the float16 data, and passes the copy to the original.
#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "master_fx_blue.h"
#include "native_hooks.h"

namespace {

constexpr char kTag[] = "MuseLutSlots";
constexpr char kRicohLmt[] = "/data/user/0/com.oplus.camera/files/ricoh_gr/lmt";

// BasicTone (libBasicTonePhotoX9.so, X9U stock libBasicTonePhoto md5 827ff5d7…) table pointers.
constexpr size_t kLmtTable = 0xd48;
constexpr size_t kOdtTable = 0xd50;
constexpr size_t kScCwcmTable = 0xd58;

// Slot parameters, in MasterLutSlots.Param order.
enum Param { kContrast, kFxBlue, kParamCount };

/** A cube of n³ RGB entries, planar, channel 0 fastest, as the stock tables. */
struct Cube {
    int n = 0;
    std::vector<float> v;

    // Tetrahedral interpolation, as BasicTone::MergeLutTet.
    void lookup(const float in[3], float out[3]) const {
        const int last = n - 1, plane = n * n * n;
        float f[3];
        int i0[3], i1[3];
        for (int c = 0; c < 3; ++c) {
            float x = std::clamp(in[c], 0.0f, 1.0f) * last;
            i0[c] = std::min(static_cast<int>(x), last);
            i1[c] = std::min(i0[c] + 1, last);
            f[c] = x - i0[c];
        }
        auto at = [&](int r, int g, int b, int c) { return v[c * plane + b * n * n + g * n + r]; };
        // Order the fractions; walk the cube's diagonal through the matching tetrahedron.
        int order[3] = {0, 1, 2};
        std::sort(order, order + 3, [&](int a, int b) { return f[a] > f[b]; });
        int idx[3] = {i0[0], i0[1], i0[2]};
        float weight = 1.0f - f[order[0]];
        for (int c = 0; c < 3; ++c) out[c] = weight * at(idx[0], idx[1], idx[2], c);
        for (int k = 0; k < 3; ++k) {
            idx[order[k]] = i1[order[k]];
            float w = f[order[k]] - (k < 2 ? f[order[k + 1]] : 0.0f);
            for (int c = 0; c < 3; ++c) out[c] += w * at(idx[0], idx[1], idx[2], c);
        }
    }
};

using Stage = std::function<void(float rgb[3])>;

struct Slots {
    std::vector<Stage> pre, post;
};

std::mutex slotsMutex;
std::shared_ptr<const Slots> current = std::make_shared<Slots>();

std::shared_ptr<const Slots> slots() {
    std::lock_guard<std::mutex> lock(slotsMutex);
    return current;
}

bool readCube(const std::string &path, int n, Cube &cube) {
    cube.n = n;
    cube.v.assign(3 * n * n * n, 0.0f);
    FILE *file = std::fopen(path.c_str(), "re");
    if (!file) return false;
    size_t read = std::fread(cube.v.data(), sizeof(float), cube.v.size(), file);
    std::fclose(file);
    return read == cube.v.size();
}

// 对比度: the Ricoh GR contrast, the Cont axis of the GR SC tables at Sat 0 (Lut3 / Lut4 / Lut5 for
// -100 / 0 / 100), blended between nodes as BasicTone::fuseUtilLut does.
bool contrastStage(int value, Stage &stage) {
    static std::mutex cacheMutex;
    static Cube low, zero, high;
    static bool loaded = false;
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        if (!loaded) {
            std::string root = kRicohLmt;
            loaded = readCube(root + "/SC16Lut3", 16, low) && readCube(root + "/SC16Lut4", 16, zero)
                     && readCube(root + "/SC16Lut5", 16, high);
            if (!loaded) {
                __android_log_print(ANDROID_LOG_ERROR, kTag, "GR SC tables missing under %s", kRicohLmt);
                return false;
            }
        }
    }
    float t = std::min(std::abs(value), 100) / 100.0f;
    auto blended = std::make_shared<Cube>(zero);
    const Cube &end = value < 0 ? low : high;
    for (size_t i = 0; i < blended->v.size(); ++i) blended->v[i] += t * (end.v[i] - zero.v[i]);
    stage = [blended](float rgb[3]) {
        float out[3];
        blended->lookup(rgb, out);
        std::copy(out, out + 3, rgb);
    };
    return true;
}

std::shared_ptr<const Slots> build(const int values[kParamCount]) {
    auto built = std::make_shared<Slots>();
    Stage stage;
    if (values[kContrast] != 0 && contrastStage(values[kContrast], stage)) built->pre.push_back(stage);
    // 彩色 Fx 蓝: 0..100 (Fujifilm 弱 / 强 at about 50 / 100).
    if (values[kFxBlue] > 0) {
        float amount = static_cast<float>(std::min(values[kFxBlue], 100));
        built->post.push_back([amount](float rgb[3]) { fxblue::apply(amount, rgb); });
    }
    return built;
}

void run(const std::vector<Stage> &stages, float rgb[3]) {
    for (const Stage &stage : stages) stage(rgb);
}

// Applies the stages to entries [begin, end) of a planar cube of `count` entries, src to dst.
void applyPlanar(const std::vector<const std::vector<Stage> *> &chain, const float *src, float *dst,
                 int count, int begin, int end) {
    for (int i = begin; i < end; ++i) {
        float rgb[3] = {src[i], src[i + count], src[i + 2 * count]};
        for (const auto *stages : chain) run(*stages, rgb);
        dst[i] = rgb[0];
        dst[i + count] = rgb[1];
        dst[i + 2 * count] = rgb[2];
    }
}

void applyInterleaved(const std::vector<Stage> &stages, float *rgb, int begin, int end) {
    for (int i = begin; i < end; ++i) run(stages, rgb + 3 * i);
}

// IEEE 754 binary16 <-> binary32 conversion (bit manipulation; no FP16 hardware needed).
float halfToFloat(uint16_t h) {
    uint32_t sign = (static_cast<uint32_t>(h & 0x8000) << 16);
    uint32_t exp = (h >> 10) & 0x1F;
    uint32_t mant = h & 0x03FF;
    uint32_t f;
    if (exp == 0) {
        if (mant == 0) {
            f = sign;  // Zero.
        } else {
            // Subnormal: normalize.
            int e = 1;
            while ((mant & 0x0400) == 0) { mant <<= 1; --e; }
            mant &= 0x03FF;
            f = sign | (static_cast<uint32_t>(e + 112) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        f = sign | 0x7F800000 | (mant << 13);  // Inf/NaN.
    } else {
        f = sign | ((exp + 112) << 23) | (mant << 13);
    }
    float out;
    std::memcpy(&out, &f, sizeof(out));
    return out;
}

uint16_t floatToHalf(float value) {
    uint32_t f;
    std::memcpy(&f, &value, sizeof(f));
    uint32_t sign = (f >> 16) & 0x8000;
    int exp = static_cast<int>((f >> 23) & 0xFF) - 127 + 15;  // Re-bias to half exponent.
    uint32_t mant = f & 0x7FFFFF;
    uint16_t h;
    if (exp <= 0) {
        if (exp < -10) {
            h = static_cast<uint16_t>(sign);  // Underflow to zero.
        } else {
            // Subnormal: shift the implicit leading 1 down.
            mant |= 0x800000;
            int shift = 14 - exp;
            uint32_t m = mant >> shift;
            uint32_t remainder = mant & ((1u << shift) - 1);
            uint32_t halfway = 1u << (shift - 1);
            if (remainder > halfway || (remainder == halfway && (m & 1))) ++m;  // Round to nearest even.
            h = static_cast<uint16_t>(sign | m);
        }
    } else if (exp >= 31) {
        h = static_cast<uint16_t>(sign | 0x7C00);  // Overflow to inf.
    } else {
        uint32_t m = mant >> 13;
        uint32_t remainder = mant & 0x1FFF;
        if (remainder > 0x1000 || (remainder == 0x1000 && (m & 1))) ++m;  // Round to nearest even.
        if (m == 0x400) {  // Mantissa overflow carries into the exponent.
            m = 0;
            if (++exp >= 31) return static_cast<uint16_t>(sign | 0x7C00);
        }
        h = static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10) | m);
    }
    return h;
}

// Applies the stages to an interleaved float16 RGB cube (n^3 entries, 3 halves each).
void applyHalfInterleaved(const std::vector<Stage> &stages, uint16_t *data, int count) {
    if (stages.empty()) return;
    for (int i = 0; i < count; ++i) {
        float rgb[3] = {halfToFloat(data[3 * i]), halfToFloat(data[3 * i + 1]), halfToFloat(data[3 * i + 2])};
        run(stages, rgb);
        for (int c = 0; c < 3; ++c) rgb[c] = std::clamp(rgb[c], 0.0f, 1.0f);
        data[3 * i] = floatToHalf(rgb[0]);
        data[3 * i + 1] = floatToHalf(rgb[1]);
        data[3 * i + 2] = floatToHalf(rgb[2]);
    }
}
// ---- capture ----

using Resize = uintptr_t (*)(void *, float *, float *, float *, int, int);
using Load3D = uintptr_t (*)(void *, float *, void *, int);
Resize originalResize;
Load3D originalLoad3D;

float *field(void *object, size_t offset) {
    return *reinterpret_cast<float **>(static_cast<char *>(object) + offset);
}

// MTK: the GR port's processCore hook is gated off (no libBasicTonePhotoX9.so), so
// basicToneMasterFrame() is always false. The Java side sets this flag while the camera is in
// master mode (MasterLutSlots.nativeSetMasterActive), which scopes the slots to master captures.
// On QTI the flag is never consulted, so the per-frame gate is unchanged there.
std::atomic<bool> masterActiveMtk{false};

// MTK GR gate (PME110): same pattern as masterActiveMtk. The Java side sets this flag while
// the camera is in GR mode (MasterLutSlots.nativeSetGrActive, driven by the Lut3d.load hook,
// which sees "gr" as the mode name). On QTI this flag is never set, so grFrame() is always
// false there and GR behaviour is unchanged.
std::atomic<bool> grActiveMtk{false};

bool masterFrame() {
    if (basicToneMasterFrame()) return true;
    return !hasQtiBasicToneLib() && masterActiveMtk.load();
}

// MTK-only GR-frame gate. A frame cannot be both GR and master; callers check grFrame()
// first so GR wins when both flags are somehow set.
bool grFrame() {
    return !hasQtiBasicToneLib() && grActiveMtk.load();
}

// ---- GR adjustments (MTK) ----
//
// GR's LMT is the stock LMT; its look is in its own SC and CWCM tables and the slider values. GR reuses
// the master axes for sliders of its own (camera 7.006.304, BaseMode): SC is highlight contrast ×
// contrast and CWCM is tone × shadow contrast, each table index 3 * first + second for -100 / 0 / 100.
// Lut4 of both is the identity. Saturation and hue have no table: the camera sends them to the ISP
// through vendor tags MTK does not have, so they are applied to the colours here.
enum GrParam { kGrShadow, kGrTone, kGrHighlight, kGrContrast, kGrSaturation, kGrHue, kGrParamCount };
using GrParams = std::array<int, kGrParamCount>;

constexpr int kGrTableSize = 32;

std::mutex grMutex;
GrParams grParams{};

GrParams grValues() {
    std::lock_guard<std::mutex> lock(grMutex);
    return grParams;
}

bool grHasTone(const GrParams &params) {
    return params[kGrShadow] || params[kGrTone] || params[kGrHighlight] || params[kGrContrast];
}

// Saturation ±100 scales chroma by 1 ± 0.6 and hue ±100 turns it by ±15°, around the encoded P3 luma.
// The ranges are chosen by eye; the ISP's own are not documented.
void grColour(const GrParams &params, float rgb[3]) {
    if (params[kGrSaturation] == 0 && params[kGrHue] == 0) return;
    constexpr float kR = 0.2290f, kG = 0.6917f, kB = 0.0793f;
    float scale = 1.0f + 0.6f * std::clamp(params[kGrSaturation], -100, 100) / 100.0f;
    float angle = std::clamp(params[kGrHue], -100, 100) / 100.0f * 0.2618f;
    float y = kR * rgb[0] + kG * rgb[1] + kB * rgb[2];
    float cb = scale * (rgb[2] - y) / (2 * (1 - kB)), cr = scale * (rgb[0] - y) / (2 * (1 - kR));
    float turnedCb = cb * std::cos(angle) - cr * std::sin(angle);
    float turnedCr = cb * std::sin(angle) + cr * std::cos(angle);
    float r = y + 2 * (1 - kR) * turnedCr, b = y + 2 * (1 - kB) * turnedCb;
    float g = (y - kR * r - kB * b) / kG;
    rgb[0] = std::clamp(r, 0.0f, 1.0f);
    rgb[1] = std::clamp(g, 0.0f, 1.0f);
    rgb[2] = std::clamp(b, 0.0f, 1.0f);
}

// One 3x3 table set blended at (first, second), bilinear between nodes as BasicTone::fuseUtilLut.
bool grBlend(const char *name, int n, int first, int second, Cube &out) {
    float a = std::clamp(first, -100, 100) / 100.0f + 1.0f, b = std::clamp(second, -100, 100) / 100.0f + 1.0f;
    int a0 = std::min(static_cast<int>(a), 1), b0 = std::min(static_cast<int>(b), 1);
    out.n = n;
    out.v.assign(3 * static_cast<size_t>(n) * n * n, 0.0f);
    for (int i = 0; i < 4; ++i) {
        int ai = i >> 1, bi = i & 1;
        float weight = (ai ? a - a0 : 1 - (a - a0)) * (bi ? b - b0 : 1 - (b - b0));
        if (weight == 0.0f) continue;
        std::string path = std::string(kRicohLmt) + "/" + name + std::to_string(n) + "Lut"
                           + std::to_string(3 * (a0 + ai) + b0 + bi);
        Cube node;
        if (!readCube(path, n, node)) {
            __android_log_print(ANDROID_LOG_ERROR, kTag, "GR table unreadable: %s", path.c_str());
            return false;
        }
        for (size_t k = 0; k < out.v.size(); ++k) out.v[k] += weight * node.v[k];
    }
    return true;
}

// Colour(CWCM(SC(x))) for the current GR values, or null when a table is missing. n is 16 or 32.
std::shared_ptr<const Cube> grFused(int n) {
    static std::mutex cacheMutex;
    static std::shared_ptr<const Cube> cached;
    static GrParams cachedParams;
    GrParams params = grValues();
    std::lock_guard<std::mutex> lock(cacheMutex);
    if (cached && cached->n == n && cachedParams == params) return cached;
    Cube sc, cwcm;
    if (!grBlend("SC", n, params[kGrHighlight], params[kGrContrast], sc)
        || !grBlend("CWCM", n, params[kGrTone], params[kGrShadow], cwcm)) return nullptr;
    auto fused = std::make_shared<Cube>();
    fused->n = n;
    int plane = n * n * n;
    fused->v.resize(3 * static_cast<size_t>(plane));
    for (int i = 0; i < plane; ++i) {
        float in[3] = {static_cast<float>(i % n) / (n - 1), static_cast<float>(i / n % n) / (n - 1),
                       static_cast<float>(i / n / n) / (n - 1)};
        float mid[3], out[3];
        sc.lookup(in, mid);
        cwcm.lookup(mid, out);
        grColour(params, out);
        for (int c = 0; c < 3; ++c) fused->v[i + c * plane] = out[c];
    }
    cached = fused;
    cachedParams = params;
    return cached;
}

uintptr_t resize(void *object, float *src, float *lut, float *dst, int nSrc, int nLut) {
    // MTK GR: the stock merge, taken when any GR slider is set, with the GR tables in place of the master
    // ones. The ODT merge is left alone.
    if (grFrame() && src == field(object, kLmtTable) && lut == field(object, kScCwcmTable)) {
        if (auto gr = grFused(nLut)) {
            return originalResize(object, src, const_cast<float *>(gr->v.data()), dst, nSrc, nLut);
        }
    }
    auto active = slots();
    if (!masterFrame() || (active->pre.empty() && active->post.empty()) || src != field(object, kLmtTable)) {
        return originalResize(object, src, lut, dst, nSrc, nLut);
    }
    int count = nSrc * nSrc * nSrc;
    std::vector<float> input(3 * static_cast<size_t>(count));
    if (lut == field(object, kScCwcmTable)) {
        applyPlanar({&active->pre}, src, input.data(), count, 0, count);
        uintptr_t result = originalResize(object, input.data(), lut, dst, nSrc, nLut);
        applyPlanar({&active->post}, dst, dst, count, 0, count);
        return result;
    }
    if (lut == field(object, kOdtTable)) {
        applyPlanar({&active->pre, &active->post}, src, input.data(), count, 0, count);
        return originalResize(object, input.data(), lut, dst, nSrc, nLut);
    }
    return originalResize(object, src, lut, dst, nSrc, nLut);
}

uintptr_t load3D(void *object, float *src, void *dst, int n) {
    // MTK GR. A shot renders twice: once with the merged table (resize), once with the LMT and the
    // SC∘CWCM table as two textures, so each gets only its own part.
    if (grFrame() && src == field(object, kScCwcmTable)) {
        if (auto gr = grFused(n)) return originalLoad3D(object, const_cast<float *>(gr->v.data()), dst, n);
    }
    // With the four tone sliders at zero there is no SC∘CWCM table at all; saturation and hue, which the
    // stock does not know about, then go into the LMT. The LMT is 64³ and the GR tables are not, so
    // their size is their own.
    if (grFrame() && src == field(object, kLmtTable) && !grHasTone(grValues()) && grValues() != GrParams{}) {
        if (auto gr = grFused(kGrTableSize)) {
            int count = n * n * n;
            std::vector<float> input(3 * static_cast<size_t>(count));
            for (int i = 0; i < count; ++i) {
                float rgb[3] = {src[i], src[i + count], src[i + 2 * count]}, out[3];
                gr->lookup(rgb, out);
                for (int c = 0; c < 3; ++c) input[i + c * count] = out[c];
            }
            return originalLoad3D(object, input.data(), dst, n);
        }
    }
    auto active = slots();
    if (!masterFrame() || (active->pre.empty() && active->post.empty()) || src != field(object, kLmtTable)) {
        return originalLoad3D(object, src, dst, n);
    }
    int count = n * n * n;
    std::vector<float> input(3 * static_cast<size_t>(count));
    applyPlanar({&active->pre, &active->post}, src, input.data(), count, 0, count);
    return originalLoad3D(object, input.data(), dst, n);
}

// ---- preview ----

using Resize2Rgb = uintptr_t (*)(float *, float *, float *, int, int, int, int);
Resize2Rgb originalResize2Rgb;
std::atomic<bool> previewMaster{false};
std::atomic<bool> previewApplied{false};

uintptr_t resize2Rgb(float *src, float *lut, float *dst, int nSrc, int nLut, int begin, int end) {
    auto active = slots();
    if (!previewMaster.load() || (active->pre.empty() && active->post.empty())) {
        return originalResize2Rgb(src, lut, dst, nSrc, nLut, begin, end);
    }
    previewApplied.store(true);
    int count = nSrc * nSrc * nSrc;
    // Each call reads only its own [begin, end) of the three planes.
    std::unique_ptr<float[]> input(new float[3 * static_cast<size_t>(count)]);
    applyPlanar({&active->pre}, src, input.get(), count, begin, end);
    uintptr_t result = originalResize2Rgb(input.get(), lut, dst, nSrc, nLut, begin, end);
    applyInterleaved(active->post, dst, begin, end);
    return result;
}

// ---- preview on MTK (P2, GPU texture path) ----

// GLTexture3D::GLTexture3D(int w, int h, int d, int internalFormat, unsigned format,
// unsigned type, int filter, void *data). The 9th argument (data) is passed on the stack by the
// AArch64 ABI; declaring it as a regular parameter lets the compiler read it from the stack.
using GlTexture3DCtor =
    void (*)(void *, int, int, int, int, unsigned, unsigned, int, void *);
GlTexture3DCtor originalGlTexture3DCtor;

void glTexture3DCtor(void *thiz, int w, int h, int d, int internalFormat, unsigned format,
                     unsigned type, int filter, void *data) {
    auto active = slots();
    // Only the preview LUT cube in master mode: a cube texture (w == h == d), RGB16F / RGB /
    // HALF_FLOAT, with data. Anything else (non-cube, other formats, no data) passes through.
    if (!previewMaster.load() || (active->pre.empty() && active->post.empty()) || w != h || h != d
        || w <= 0 || w > 64 || internalFormat != 0x881B || format != 0x1907 || type != 0x140B
        || !data) {
        return originalGlTexture3DCtor(thiz, w, h, d, internalFormat, format, type, filter, data);
    }
    previewApplied.store(true);
    int count = w * w * w;
    // Copy the interleaved float16 RGB data, apply Pre then Post to the copy, and pass the copy
    // to the original. The constructor uploads synchronously (set -> glTexImage3D copies the
    // data to the GPU), so the copy can be freed as soon as the original returns. The stock
    // buffer is never modified, so leaving master mode needs no restore.
    std::vector<uint16_t> modified(3 * static_cast<size_t>(count));
    std::memcpy(modified.data(), data, modified.size() * sizeof(uint16_t));
    applyHalfInterleaved(active->pre, modified.data(), count);
    applyHalfInterleaved(active->post, modified.data(), count);
    __android_log_print(ANDROID_LOG_INFO, kTag,
                        "preview GLTexture3D %dx%dx%d master slots applied", w, h, d);
    originalGlTexture3DCtor(thiz, w, h, d, internalFormat, format, type, filter, modified.data());
}
}  // namespace

void onLibraryLoadedForLutSlots(HookFunction hook, const char *name, void *handle) {
    // Capture merge: QTI X9 backend or the MTK libBasicTonePhoto.so (same symbols, same table
    // offsets 0xd48/0xd50/0xd58, verified against the MTK stock lib).
    if ((std::strstr(name, "libBasicTonePhotoX9.so") || std::strstr(name, "libBasicTonePhoto.so")) && !originalResize) {
        hookExport(hook, handle, "_ZN9BasicTone18MergeLutTet_resizeEPfS0_S0_ii",
                   reinterpret_cast<void *>(resize), reinterpret_cast<void **>(&originalResize), kTag);
        hookExport(hook, handle, "_ZN13BasicTone_OGL9load3DLutIDhEEiPfPT_i",
                   reinterpret_cast<void *>(load3D), reinterpret_cast<void **>(&originalLoad3D), kTag);
    } else if (std::strstr(name, "libCombineLut.so") && !originalResize2Rgb) {
        hookExport(hook, handle, "_Z22MergeLutTet_resize2rgbPfS_S_iiii",
                   reinterpret_cast<void *>(resize2Rgb), reinterpret_cast<void **>(&originalResize2Rgb), kTag);
    } else if ((std::strstr(name, "libOPAlgoCamHDRTransformCamera.so")
                || std::strstr(name, "libOPAlgoCamHDRTransformQuick.so")
                || std::strstr(name, "libOPAlgoCamPortraitHDRTransform.so"))
               && !originalGlTexture3DCtor) {
        // MTK preview (P2): the LUT reaches the screen as a GLTexture3D. dlsym resolves the
        // constructor to the definition the dynamic linker chose (it is defined in several
        // libs); the !originalGlTexture3DCtor guard keeps the second HDRTransform lib from
        // re-hooking the same address.
        hookExport(hook, handle, "_ZN11GLTexture3DC1EiiiijjiPv",
                   reinterpret_cast<void *>(glTexture3DCtor),
                   reinterpret_cast<void **>(&originalGlTexture3DCtor), kTag);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_local_jiege_hook_masterlut_MasterLutSlots_nativeSetParams(JNIEnv *env, jclass, jintArray values) {
    int params[kParamCount] = {};
    jsize length = std::min<jsize>(env->GetArrayLength(values), kParamCount);
    env->GetIntArrayRegion(values, 0, length, params);
    auto built = build(params);
    std::lock_guard<std::mutex> lock(slotsMutex);
    current = built;
}

extern "C" JNIEXPORT void JNICALL
Java_local_jiege_hook_masterlut_MasterLutSlots_nativePreviewBegin(JNIEnv *, jclass, jboolean master) {
    previewApplied.store(false);
    previewMaster.store(master);
}

// MTK master-capture gate (see masterFrame): the Java side sets this while in master mode.
extern "C" JNIEXPORT void JNICALL
Java_local_jiege_hook_masterlut_MasterLutSlots_nativeSetMasterActive(JNIEnv *, jclass, jboolean master) {
    masterActiveMtk.store(master == JNI_TRUE);
}

// MTK GR-capture gate (see grFrame): the Java side sets this while in GR mode.
// Mirrors nativeSetMasterActive; the JNI name must match the Java declaration exactly:
// local.jiege.hook.masterlut.MasterLutSlots.nativeSetGrActive(boolean).
extern "C" JNIEXPORT void JNICALL
Java_local_jiege_hook_masterlut_MasterLutSlots_nativeSetGrActive(JNIEnv *, jclass, jboolean gr) {
    bool active = (gr == JNI_TRUE);
    if (grActiveMtk.load() != active) {
        __android_log_print(ANDROID_LOG_INFO, kTag, "GR active=%d", active ? 1 : 0);
    }
    grActiveMtk.store(active);
}

extern "C" JNIEXPORT void JNICALL
Java_local_jiege_hook_masterlut_MasterLutSlots_nativeSetGrParams(JNIEnv *env, jclass, jintArray values) {
    GrParams params{};
    env->GetIntArrayRegion(values, 0, std::min<jsize>(env->GetArrayLength(values), kGrParamCount), params.data());
    std::lock_guard<std::mutex> lock(grMutex);
    grParams = params;
}

// The returned preview table (interleaved RGB, size³ entries). When the stock skipped the merge (every
// stock adjustment at zero) it is the LMT itself, and the slots apply as Post(Pre()).
extern "C" JNIEXPORT void JNICALL
Java_local_jiege_hook_masterlut_MasterLutSlots_nativePreviewEnd(JNIEnv *env, jclass, jfloatArray table, jint size) {
    bool master = previewMaster.exchange(false);
    // GR: the stock merge has applied the GR tables (GrEffectTransport points it at them); add the colour.
    GrParams gr = grValues();
    jsize entries = size * size * size;
    if (grFrame() && table && (gr[kGrSaturation] != 0 || gr[kGrHue] != 0) && env->GetArrayLength(table) >= 3 * entries) {
        if (jfloat *rgb = env->GetFloatArrayElements(table, nullptr)) {
            for (jsize i = 0; i < entries; ++i) grColour(gr, rgb + 3 * i);
            env->ReleaseFloatArrayElements(table, rgb, 0);
        }
        return;
    }
    auto active = slots();
    if (!master || previewApplied.load() || !table || (active->pre.empty() && active->post.empty())) return;
    jsize count = size * size * size;
    if (env->GetArrayLength(table) < 3 * count) return;
    jfloat *rgb = env->GetFloatArrayElements(table, nullptr);
    if (!rgb) return;
    applyInterleaved(active->pre, rgb, 0, count);
    applyInterleaved(active->post, rgb, 0, count);
    env->ReleaseFloatArrayElements(table, rgb, 0);
}
