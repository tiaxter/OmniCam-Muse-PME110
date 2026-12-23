#include <cstdint>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <android/log.h>

#include "native_hooks.h"

// POP port, native half: the POP retro settings and Meishe LUTs are staged by service.sh under
// the camera's private files. Reads of the ODM paths are redirected there when a staged copy
// exists, so no ODM directory has to be replaced for POP. Meishe LUT reads are also served from
// the master filters the user imported (files/jiege/lut, see MasterFilterSync).
// The same hooks serve the natural photo mode's tuning json (natural_mode.cpp).
static int (*originalOpenat)(int, const char *, int, ...);
static int (*originalFaccessat)(int, const char *, int, int);
static int (*originalFstatat)(int, const char *, void *, int);
static FILE *(*originalFopen)(const char *, const char *);
// Bionic's fortified open() does not go through openat(); the tuning json is read this way.
static int (*originalOpen2)(const char *, int);
// Plain open(): the decision-tree json (libAlgoInterface) is read with it.
static int (*originalOpen)(const char *, int, ...);

static constexpr char kOdmRetro[] = "/odm/etc/camera/basictone/setting_Retro";
static constexpr char kAppRetro[] = "/data/user/0/com.oplus.camera/files/pop_port/setting_Retro";
static constexpr char kOdmPalette[] = "/odm/etc/camera/basictone/palette";
static constexpr char kAppPalette[] = "/data/user/0/com.oplus.camera/files/pop_port/palette";
static constexpr char kOdmLut[] = "/odm/etc/camera/meishe_lut/";
static constexpr char kAppLut[] = "/data/user/0/com.oplus.camera/files/pop_port/meishe_lut/";
// POP UI resources: the Polaroid frame background (retro_ui_bg.webp) is loaded from
// APS_CFG_PATH + "apk_resources/img/" (i.e. /odm/etc/camera/apk_resources/img/).
// Stock PME110 has no such file (no retro mode); service.sh stages the QTI stock copy.
static constexpr char kOdmApkRes[] = "/odm/etc/camera/apk_resources/";
static constexpr char kProductApkRes[] = "/product/etc/camera/apk_resources/";
static constexpr char kAppApkRes[] = "/data/user/0/com.oplus.camera/files/pop_port/apk_resources/";
// Master filters the user imported in the settings app (MasterFilterSync copies them here).
static constexpr char kImportedLut[] = "/data/user/0/com.oplus.camera/files/jiege/lut/";

static thread_local int bypass;

static bool destExists(const char *path) {
    if (!path || bypass) {
        return false;
    }
    bypass = 1;
    int ok = access(path, F_OK);
    bypass = 0;
    return ok == 0;
}

static const char *remap(const char *path, char *buf, size_t n) {
    if (bypass || !path) {
        return path;
    }
    // Master colour live directories (master_color.cpp): bake a preview table on first read, then
    // serve LMTLut1..9 as LMTLut0 (unless the directory has its own) and every other name from the stock
    // ODM lmt directory.
    masterColorPreparePath(path);
    if (const char *mapped = masterColorRemapPath(path, buf, n)) {
        return mapped;
    }
    if (const char *mapped = naturalRemapPath(path, buf, n)) {
        return mapped;
    }
    if (const char *mapped = face200mRemapPath(path, buf, n)) {
        return mapped;
    }
    if (const char *mapped = unlock25mpRemapPath(path, buf, n)) {
        return mapped;
    }
    if (std::strncmp(path, kOdmRetro, sizeof(kOdmRetro) - 1) == 0) {
        std::snprintf(buf, n, "%s%s", kAppRetro, path + sizeof(kOdmRetro) - 1);
        if (destExists(buf)) {
            return buf;
        }
        return path;
    }
    // POP palette: doBasicToneRegisterV1 takes the palette dir together with setting_Retro,
    // and MTK has no /odm/etc/camera/basictone/palette. The staged copy is the QTI stock
    // palette (SC16 LUTs, HDR/SDR), see service.sh. Only redirect when the target exists.
    if (std::strncmp(path, kOdmPalette, sizeof(kOdmPalette) - 1) == 0) {
        std::snprintf(buf, n, "%s%s", kAppPalette, path + sizeof(kOdmPalette) - 1);
        if (destExists(buf)) {
            return buf;
        }
        return path;
    }
    if (std::strncmp(path, kOdmLut, sizeof(kOdmLut) - 1) == 0) {
        std::snprintf(buf, n, "%s%s", kAppLut, path + sizeof(kOdmLut) - 1);
        if (destExists(buf)) {
            return buf;
        }
        std::snprintf(buf, n, "%s%s", kImportedLut, path + sizeof(kOdmLut) - 1);
        if (destExists(buf)) {
            return buf;
        }
    }
    // POP UI resources (retro_ui_bg.webp): redirect both /odm and /product roots,
    // whichever getCameraPartitionRoot() returns on this device.
    if (std::strncmp(path, kOdmApkRes, sizeof(kOdmApkRes) - 1) == 0) {
        std::snprintf(buf, n, "%s%s", kAppApkRes, path + sizeof(kOdmApkRes) - 1);
        if (destExists(buf)) {
            return buf;
        }
        return path;
    }
    if (std::strncmp(path, kProductApkRes, sizeof(kProductApkRes) - 1) == 0) {
        std::snprintf(buf, n, "%s%s", kAppApkRes, path + sizeof(kProductApkRes) - 1);
        if (destExists(buf)) {
            return buf;
        }
        return path;
    }
    return path;
}

static int hookedOpenat(int dirfd, const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        __builtin_va_list args;
        __builtin_va_start(args, flags);
        mode = __builtin_va_arg(args, int);
        __builtin_va_end(args);
    }
    char buf[512];
    const char *mapped = remap(path, buf, sizeof(buf));
    if (flags & O_CREAT) {
        return originalOpenat(dirfd, mapped, flags, mode);
    }
    return originalOpenat(dirfd, mapped, flags);
}

static int hookedOpen(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & (O_CREAT | O_TMPFILE)) {
        __builtin_va_list args;
        __builtin_va_start(args, flags);
        mode = __builtin_va_arg(args, int);
        __builtin_va_end(args);
    }
    char buf[512];
    const char *mapped = remap(path, buf, sizeof(buf));
    if (flags & (O_CREAT | O_TMPFILE)) {
        return originalOpen(mapped, flags, mode);
    }
    return originalOpen(mapped, flags);
}

static int hookedFaccessat(int dirfd, const char *path, int mode, int flags) {
    char buf[512];
    return originalFaccessat(dirfd, remap(path, buf, sizeof(buf)), mode, flags);
}

static int hookedFstatat(int dirfd, const char *path, void *st, int flags) {
    char buf[512];
    return originalFstatat(dirfd, remap(path, buf, sizeof(buf)), st, flags);
}

static FILE *hookedFopen(const char *path, const char *mode) {
    char buf[512];
    return originalFopen(remap(path, buf, sizeof(buf)), mode);
}

static int hookedOpen2(const char *path, int flags) {
    char buf[512];
    return originalOpen2(remap(path, buf, sizeof(buf)), flags);
}

static void hookSymbol(HookFunction hook, void *handle, const char *symbol, void *replacement, void **original) {
    hookExport(hook, handle, symbol, replacement, original, "PopPort");
}

void installPopPathRemap(HookFunction hook) {
    // Do NOT dlopen() here: native_init runs inside the linker's dlopen() while it holds
    // its lock (see natural_mode.cpp), so a nested dlopen("libc.so") deadlocks on the
    // linker mutex - the camera main thread blocks in MutexLockWithTimeout inside
    // native_init and the camera shows a black screen (PME110, camstack 2026-11-10).
    // dlsym(RTLD_DEFAULT) finds the libc symbols in the already-loaded global scope
    // without touching the loader, so no dlopen call is needed at all.
    // RTLD_DEFAULT is 0 on 64-bit Android: do not test it as if it were a failed dlopen().
    void *libc = RTLD_DEFAULT;
    hookSymbol(hook, libc, "openat", reinterpret_cast<void *>(hookedOpenat), reinterpret_cast<void **>(&originalOpenat));
    // Bionic access() delegates to faccessat(). Hooking both also relocates
    // access()'s PLT tail branch, which is not a valid indirect BTI landing.
    hookSymbol(hook, libc, "faccessat", reinterpret_cast<void *>(hookedFaccessat), reinterpret_cast<void **>(&originalFaccessat));
    hookSymbol(hook, libc, "fstatat", reinterpret_cast<void *>(hookedFstatat), reinterpret_cast<void **>(&originalFstatat));
    hookSymbol(hook, libc, "fopen", reinterpret_cast<void *>(hookedFopen), reinterpret_cast<void **>(&originalFopen));
    hookSymbol(hook, libc, "__open_2", reinterpret_cast<void *>(hookedOpen2), reinterpret_cast<void **>(&originalOpen2));
    hookSymbol(hook, libc, "open", reinterpret_cast<void *>(hookedOpen), reinterpret_cast<void **>(&originalOpen));
    bool ready = originalOpenat && originalFaccessat && originalFstatat && originalFopen && originalOpen2 && originalOpen;
    __android_log_print(ready ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR, "PopPort", "native path remap %s",
                        ready ? "ready" : "incomplete");
}
