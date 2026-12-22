// RecordZy audio tap - app side (Option A).
//
// The game's audio runs through our custom libopenal.so build (see
// openal-tap/), which has the tap compiled in and exports a small C API:
//   recordzy_tap_set_active / recordzy_tap_read / recordzy_tap_samplerate /
//   recordzy_tap_channels.
//
// This library finds every loaded libopenal.so via /proc/self/maps (works
// across the JRE's linker namespace), resolves those exported symbols from
// each module's .dynsym, and calls them - no inline hooking, no ShadowHook.
//
// Several copies of libopenal.so can be mapped at the same time: the APK's
// own preloaded copy plus the copy a specific LWJGL component loads. Older
// Minecraft versions (e.g. 1.12.2) load a different component copy than
// modern versions, so we attach to ALL tap-enabled copies and use whichever
// one is actually producing mixer frames. If none has the tap, recording
// falls back to video-only.

#include <jni.h>
#include <android/log.h>
#include <elf.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <atomic>

#define LOG_TAG "RecordZyTap"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

namespace {

constexpr const char *OPENAL_SO = "libopenal.so";
constexpr int MAX_TAPS = 8;
constexpr int MAX_MODULES = 16;

using tap_read_t = int (*)(short *, int);
using tap_int_t = int (*)(void);
using tap_active_t = void (*)(int);

struct TapInst {
    uintptr_t base;
    char path[896];
    tap_read_t read;
    tap_int_t samplerate;
    tap_int_t channels;
    tap_int_t deviceCount;
    tap_int_t latencyMs;
    tap_active_t setActive;
};

TapInst g_taps[MAX_TAPS];
int g_tapCount = 0;
int g_active = -1; // index of the tap currently producing frames

bool g_resolved = false;
int g_lastError = 0; // 0 ok, 3 lib/symbol not found
char g_diag[2048] = {0};

std::atomic<long long> g_readCalls{0};
std::atomic<long long> g_totalRead{0};

struct ModuleInfo {
    uintptr_t base;
    char path[896];
};

bool is_openal_name(const char *path) {
    const char *bn = std::strrchr(path, '/');
    bn = bn ? bn + 1 : path;
    return std::strstr(bn, "openal") != nullptr || std::strstr(bn, "OpenAL") != nullptr;
}

// Collect every mapped openal library (load base + on-disk path) via
// /proc/self/maps; sees libraries in other linker namespaces (the game's
// OpenAL lives in the JRE's).
int find_modules(ModuleInfo *out, int cap) {
    FILE *f = std::fopen("/proc/self/maps", "r");
    if (!f) return 0;
    char line[1024];
    int count = 0;
    while (std::fgets(line, sizeof(line), f)) {
        uintptr_t start, end, off;
        char perms[8];
        char path[896];
        path[0] = '\0';
        int n = std::sscanf(line, "%lx-%lx %7s %lx %*x:%*x %*u %895[^\n]",
                            &start, &end, perms, &off, path);
        if (n < 5) continue;
        char *p = path;
        while (*p == ' ') p++;
        if (p[0] != '/') continue;
        if (off != 0) continue;
        if (!is_openal_name(p)) continue;
        char *del = std::strstr(p, " (deleted)");
        if (del) *del = '\0';
        bool dup = false;
        for (int i = 0; i < count; i++) {
            if (std::strcmp(out[i].path, p) == 0) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        if (count >= cap) break;
        out[count].base = start;
        std::strncpy(out[count].path, p, sizeof(out[count].path) - 1);
        out[count].path[sizeof(out[count].path) - 1] = '\0';
        count++;
    }
    std::fclose(f);
    return count;
}

uintptr_t elf_sym_value(const char *path, const char *name) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size < (off_t) sizeof(Elf64_Ehdr)) {
        close(fd);
        return 0;
    }
    void *map = mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return 0;

    uintptr_t result = 0;
    auto *b = static_cast<char *>(map);
    auto *eh = reinterpret_cast<Elf64_Ehdr *>(b);
    if (std::memcmp(eh->e_ident, ELFMAG, SELFMAG) == 0 &&
        eh->e_ident[EI_CLASS] == ELFCLASS64 && eh->e_shoff != 0) {
        auto *sh = reinterpret_cast<Elf64_Shdr *>(b + eh->e_shoff);
        for (int i = 0; i < eh->e_shnum && result == 0; i++) {
            if ((sh[i].sh_type == SHT_SYMTAB || sh[i].sh_type == SHT_DYNSYM) &&
                sh[i].sh_link < eh->e_shnum && sh[i].sh_entsize != 0) {
                auto *syms = reinterpret_cast<Elf64_Sym *>(b + sh[i].sh_offset);
                size_t count = sh[i].sh_size / sh[i].sh_entsize;
                const char *strs = b + sh[sh[i].sh_link].sh_offset;
                for (size_t s = 0; s < count; s++) {
                    if (syms[s].st_value != 0 &&
                        std::strcmp(strs + syms[s].st_name, name) == 0) {
                        result = static_cast<uintptr_t>(syms[s].st_value);
                        break;
                    }
                }
            }
        }
    }
    munmap(map, static_cast<size_t>(st.st_size));
    return result;
}

bool resolve() {
    if (g_resolved) return true;
    ModuleInfo mods[MAX_MODULES];
    int modCount = find_modules(mods, MAX_MODULES);
    if (modCount <= 0) {
        g_lastError = 3;
        std::snprintf(g_diag, sizeof(g_diag), "libopenal.so not mapped in process");
        LOGW("%s", g_diag);
        return false;
    }

    g_tapCount = 0;
    char tried[1024] = {0};
    size_t triedLen = 0;
    for (int m = 0; m < modCount && g_tapCount < MAX_TAPS; m++) {
        uintptr_t r = elf_sym_value(mods[m].path, "recordzy_tap_read");
        uintptr_t sr = elf_sym_value(mods[m].path, "recordzy_tap_samplerate");
        uintptr_t ch = elf_sym_value(mods[m].path, "recordzy_tap_channels");
        uintptr_t ac = elf_sym_value(mods[m].path, "recordzy_tap_set_active");
        if (r == 0 || sr == 0 || ch == 0 || ac == 0) {
            int n = std::snprintf(tried + triedLen, sizeof(tried) - triedLen,
                                  "%s[no tap]", mods[m].path);
            if (n > 0 && triedLen + n < sizeof(tried)) triedLen += n;
            continue;
        }
        TapInst &t = g_taps[g_tapCount];
        t.base = mods[m].base;
        std::strncpy(t.path, mods[m].path, sizeof(t.path) - 1);
        t.path[sizeof(t.path) - 1] = '\0';
        t.read = reinterpret_cast<tap_read_t>(t.base + r);
        t.samplerate = reinterpret_cast<tap_int_t>(t.base + sr);
        t.channels = reinterpret_cast<tap_int_t>(t.base + ch);
        t.setActive = reinterpret_cast<tap_active_t>(t.base + ac);
        uintptr_t dc = elf_sym_value(mods[m].path, "recordzy_tap_device_count");
        t.deviceCount = (dc != 0) ? reinterpret_cast<tap_int_t>(t.base + dc) : nullptr;
        uintptr_t lat = elf_sym_value(mods[m].path, "recordzy_tap_latency_ms");
        t.latencyMs = (lat != 0) ? reinterpret_cast<tap_int_t>(t.base + lat) : nullptr;
        g_tapCount++;
    }

    if (g_tapCount == 0) {
        g_lastError = 3;
        std::snprintf(g_diag, sizeof(g_diag),
                      "%s has no RecordZy tap - is this the custom OpenAL build? mapped=%s",
                      OPENAL_SO, tried[0] ? tried : "(none)");
        LOGW("%s", g_diag);
        return false;
    }

    g_resolved = true;
    g_lastError = 0;
    g_active = -1;
    if (g_tapCount == 1) {
        std::snprintf(g_diag, sizeof(g_diag), "tap API resolved in %s base=%p (instances=1)",
                      g_taps[0].path, reinterpret_cast<void *>(g_taps[0].base));
    } else {
        int off = std::snprintf(g_diag, sizeof(g_diag),
                                "tap API resolved in %s base=%p (instances=%d:", g_taps[0].path,
                                reinterpret_cast<void *>(g_taps[0].base), g_tapCount);
        for (int i = 1; i < g_tapCount && off < (int) sizeof(g_diag) - 4; i++) {
            int n = std::snprintf(g_diag + off, sizeof(g_diag) - off, " %s", g_taps[i].path);
            if (n > 0) off += n;
        }
        if (off < (int) sizeof(g_diag) - 2) {
            g_diag[off++] = ')';
            g_diag[off] = '\0';
        }
    }
    LOGI("%s", g_diag);
    return true;
}

// Pick the tap that is actually receiving mixer frames. A tap reports
// samplerate 0 until a device renders its first frame.
int pick_active() {
    if (g_active >= 0 && g_active < g_tapCount) {
        int r = g_taps[g_active].samplerate ? g_taps[g_active].samplerate() : 0;
        if (r > 0) return g_active;
    }
    for (int i = 0; i < g_tapCount; i++) {
        int r = g_taps[i].samplerate ? g_taps[i].samplerate() : 0;
        if (r > 0) {
            g_active = i;
            return g_active;
        }
    }
    return -1;
}

} // namespace

extern "C" {

// Own JNI_OnLoad so loading this lib never triggers another lib's loader hook.
JNIEXPORT jint JNI_OnLoad(JavaVM *, void *) {
    return JNI_VERSION_1_6;
}

JNIEXPORT jboolean JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeStart(JNIEnv *, jclass) {
    if (!resolve()) {
        return JNI_FALSE;
    }
    g_readCalls.store(0, std::memory_order_relaxed);
    g_totalRead.store(0, std::memory_order_relaxed);
    g_active = -1;
    for (int i = 0; i < g_tapCount; i++) {
        if (g_taps[i].setActive) g_taps[i].setActive(1);
    }
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeStop(JNIEnv *, jclass) {
    for (int i = 0; i < g_tapCount; i++) {
        if (g_taps[i].setActive) g_taps[i].setActive(0);
    }
}

JNIEXPORT jint JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeGetSampleRate(JNIEnv *, jclass) {
    int i = pick_active();
    if (i < 0 || !g_taps[i].samplerate) return 0;
    return g_taps[i].samplerate();
}

JNIEXPORT jint JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeGetChannels(JNIEnv *, jclass) {
    int i = pick_active();
    if (i < 0 || !g_taps[i].channels) return 0;
    return g_taps[i].channels();
}

JNIEXPORT jint JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeGetDeviceCount(JNIEnv *,
                                                                                   jclass) {
    int i = pick_active();
    if (i < 0) return (g_tapCount > 0 && g_taps[0].deviceCount) ? g_taps[0].deviceCount() : -1;
    return g_taps[i].deviceCount ? g_taps[i].deviceCount() : -1;
}

JNIEXPORT jint JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeGetLatencyMs(JNIEnv *, jclass) {
    int i = pick_active();
    if (i < 0) {
        int best = 0;
        for (int k = 0; k < g_tapCount; k++) {
            if (g_taps[k].latencyMs) {
                int v = g_taps[k].latencyMs();
                if (v > best) best = v;
            }
        }
        return best;
    }
    return g_taps[i].latencyMs ? g_taps[i].latencyMs() : 0;
}

JNIEXPORT jint JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeGetStatus(JNIEnv *, jclass) {
    return g_lastError;
}

// Liveness indicator: number of reads that returned audio.
JNIEXPORT jlong JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeGetHookCalls(JNIEnv *, jclass) {
    return static_cast<jlong>(g_readCalls.load(std::memory_order_relaxed));
}

JNIEXPORT jlong JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeGetCapturedSamples(JNIEnv *,
                                                                                       jclass) {
    return static_cast<jlong>(g_totalRead.load(std::memory_order_relaxed));
}

JNIEXPORT jstring JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeGetDiag(JNIEnv *env, jclass) {
    return env->NewStringUTF(g_diag);
}

JNIEXPORT jint JNICALL
Java_com_movtery_zalithlauncher_recorder_audio_OpenALAudioTap_nativeRead(JNIEnv *env, jclass,
                                                                         jshortArray out,
                                                                         jint maxSamples) {
    if (g_tapCount <= 0 || out == nullptr || maxSamples <= 0) {
        return 0;
    }
    jint cap = env->GetArrayLength(out);
    if (maxSamples > cap) maxSamples = cap;
    jshort *dst = env->GetShortArrayElements(out, nullptr);
    if (dst == nullptr) return 0;
    int n = 0;
    int i = pick_active();
    if (i >= 0) {
        if (g_taps[i].read) n = g_taps[i].read(dst, maxSamples);
    } else {
        // No samplerate seen yet: try each resolved tap for buffered data.
        for (int k = 0; k < g_tapCount; k++) {
            if (g_taps[k].read) {
                n = g_taps[k].read(dst, maxSamples);
                if (n > 0) break;
            }
        }
    }
    env->ReleaseShortArrayElements(out, dst, 0);
    if (n > 0) {
        g_readCalls.fetch_add(1, std::memory_order_relaxed);
        g_totalRead.fetch_add(n, std::memory_order_relaxed);
    }
    return n;
}

} // extern "C"
