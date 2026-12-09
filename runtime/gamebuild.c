// Builds the game code library on the player's machine (runtime/gamebuild.h).
#ifdef __ANDROID__
#define _GNU_SOURCE  // (cpu_set_t and sched_setaffinity: the thermal regulation's affinity)
#endif
#include "app_name.h"
#include "gamebuild.h"
#include "build_cache.h"

#include <pthread.h>
#include <stdint.h>
#ifdef __ANDROID__
#include <android/thermal.h>  // (thermal regulation: AThermal_* in libandroid, API 31+)
#include <sched.h>
#include <signal.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <signal.h>
#endif

#include "gamelib.h"
#include "paths.h"
#include "platform.h"
#include "rt.h"

// From the Makefile: the flags the game code is compiled and linked with (as `make` builds it in a source checkout)
#ifndef GAMELIB_CFLAGS
#define GAMELIB_CFLAGS "-O1 -fno-strict-aliasing -fvisibility=hidden"
#endif
#ifndef GAMELIB_SHARED
#define GAMELIB_SHARED "-shared"
#endif
#ifndef GAMELIB_BASE_ID
#define GAMELIB_BASE_ID "dev"
#endif

#ifdef _WIN32
#define SEP "\\"
#else
#define SEP "/"
#endif

// ------------------------------------------------------------------ child processes
// Every one running, so that quitting mid-build ends them too (atexit) instead of leaving compilers behind.
#define MAX_PROCS 80
static pthread_mutex_t g_plock = PTHREAD_MUTEX_INITIALIZER;
static PlatProc g_procs[MAX_PROCS];
static int g_nprocs;
static bool g_quitting;

static void end_all(void) {
    pthread_mutex_lock(&g_plock);
    g_quitting = true;
    for (int i = 0; i < g_nprocs; i++) plat_proc_kill(g_procs[i]);
    g_nprocs = 0;
    pthread_mutex_unlock(&g_plock);
}

static PlatProc spawn_proc(char **argv, const char *log, bool generator) {
    pthread_mutex_lock(&g_plock);
    PlatProc p = 0;
    if (!g_quitting) {
#ifdef _WIN32
        // The generator runs with Control Flow Guard off even when Windows forces it on for every program (#337)
        if (generator) {
            unsigned long error = 0;
            p = plat_spawn_no_cfg((const char *const *)argv, log, false, &error);
            static bool told;
            if (p && !told) {
                told = true;
                if (!error) LOG("[gamebuild] generator started with Control Flow Guard off\n");
                else LOG("[gamebuild] generator started normally: Control Flow Guard could not be turned off for it (error %lu)\n", error);
            }
        } else
#endif
        p = plat_spawn((const char *const *)argv, log, false);
    }
    (void)generator;
    if (p && g_nprocs < MAX_PROCS) g_procs[g_nprocs++] = p;
    pthread_mutex_unlock(&g_plock);
    return p;
}
static PlatProc spawn(char **argv, const char *log) { return spawn_proc(argv, log, false); }

// plat_proc_wait without blocking, then forgotten once it has ended
static int finished(PlatProc p) {
    pthread_mutex_lock(&g_plock);
    int r = plat_proc_wait(p, false);
    if (r >= 0)
        for (int i = 0; i < g_nprocs; i++)
            if (g_procs[i] == p) { g_procs[i] = g_procs[--g_nprocs]; break; }
    pthread_mutex_unlock(&g_plock);
    return r;
}

static void stop(PlatProc p) {  // ends one that is still running, then forgotten
    pthread_mutex_lock(&g_plock);
    bool ours = false;
    for (int i = 0; i < g_nprocs; i++)
        if (g_procs[i] == p) { g_procs[i] = g_procs[--g_nprocs]; ours = true; break; }
    pthread_mutex_unlock(&g_plock);
    if (ours) plat_proc_kill(p);
}

static void sleep_ms(int ms) { plat_sleep_until_ns(plat_now_ns() + (uint64_t)ms * 1000000ull); }

// ------------------------------------------------------------------ argument lists
typedef struct { char **v; int n, cap; } Args;
static void add(Args *a, const char *s) {
    if (a->n + 2 > a->cap) {
        a->cap = a->cap ? a->cap * 2 : 32;
        a->v = (char **)realloc(a->v, sizeof *a->v * a->cap);
    }
    a->v[a->n++] = strdup(s);
    a->v[a->n] = NULL;
}
static void add_split(Args *a, const char *flags) {  // (space-separated, no quoting)
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", flags);
    for (char *t = strtok(buf, " "); t; t = strtok(NULL, " ")) add(a, t);
}
static void args_free(Args *a) {
    for (int i = 0; i < a->n; i++) free(a->v[i]);
    free(a->v);
    memset(a, 0, sizeof *a);
}

// ------------------------------------------------------------------ the tools
typedef struct {
    char gen[1100], gen_script[1100];  // generator: lasgen, or (source checkout) the venv's python + tools/gen.py
    char cc[1100];                     // compiler: zig (as `zig cc`), or LARECOMP_CC / clang
    bool zig;
    char inc[1100], entry[1100], hle[1100];  // headers the game code includes, tools/gamelib_entry.c, HLE names
    char overrides[1100];  // (SMRPG) tools/game_overrides.c: overridden game functions (linked first)
#ifdef _WIN32
    char implib[1100];  // the .exe's import library (the runtime functions the game code calls)
    char zig_rt[1100];  // the release's zig: its runtime built ahead of time (zig/rt, tools/zig_slim.sh), "" = none
#endif
} Tools;

static bool file_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

#ifdef __ANDROID__
// Android: the app's own. The programs (libpymain.so, libzig.so) are in the native library dir (the only place Android
// runs programs from, so they ship as lib*.so: LARECOMP_NATIVE_LIB_DIR, the activity sets it), the rest in
// LARECOMP_GEN_DIR (<internal files>/gen: gen.zip unpacked, which gamebuild_run waits for). From LASRecompAndroid by
// mamcjr (MIT).
static bool find_tools(Tools *t) {
    memset(t, 0, sizeof *t);
    const char *lib = getenv("LARECOMP_NATIVE_LIB_DIR"), *gen = getenv("LARECOMP_GEN_DIR");
    if (!lib || !*lib || !gen || !*gen) return false;
    snprintf(t->gen, sizeof t->gen, "%s" SEP "libpymain.so", lib);
    snprintf(t->gen_script, sizeof t->gen_script, "%s" SEP "tools" SEP "gen.py", gen);
    snprintf(t->cc, sizeof t->cc, "%s" SEP "libzig.so", lib);
    t->zig = true;
    snprintf(t->inc, sizeof t->inc, "%s" SEP "gamelib-src", gen);
    snprintf(t->entry, sizeof t->entry, "%s" SEP "gamelib_entry.c", t->inc);
    snprintf(t->hle, sizeof t->hle, "%s" SEP "hle_symbols.txt", t->inc);
    snprintf(t->overrides, sizeof t->overrides, "%s" SEP "game_overrides.c", t->inc);
    return file_exists(t->gen) && file_exists(t->cc);  // (the rest: gen.zip's, there once it is unpacked)
}

#else
static bool find_tools(Tools *t) {
    memset(t, 0, sizeof *t);
    const char *e = getenv("LARECOMP_GEN");
    if (e && *e) snprintf(t->gen, sizeof t->gen, "%s", e);
    else if (!rt_resource("lasgen" SEP "lasgen" PLAT_EXE_SUFFIX, NULL, t->gen, sizeof t->gen) &&
             !(rt_resource(NULL, "tools/" PLAT_VENV_PYTHON, t->gen, sizeof t->gen) &&
               rt_resource(NULL, "tools/gen.py", t->gen_script, sizeof t->gen_script)))
        return false;
    e = getenv("LARECOMP_CC");
    if (e && *e) snprintf(t->cc, sizeof t->cc, "%s", e);
    else if (rt_resource("zig" SEP "zig" PLAT_EXE_SUFFIX, NULL, t->cc, sizeof t->cc)) t->zig = true;
#ifndef _WIN32
    else if (rt_dev_mode() && file_exists("/usr/bin/clang")) snprintf(t->cc, sizeof t->cc, "/usr/bin/clang");
#endif
    else return false;
    if (!rt_resource("gamelib-src" SEP "cpu.h", "runtime/cpu.h", t->inc, sizeof t->inc) ||
        !rt_resource("gamelib-src" SEP "gamelib_entry.c", "tools/gamelib_entry.c", t->entry, sizeof t->entry) ||
        !rt_resource("gamelib-src" SEP "hle_symbols.txt", "runtime/hle/hle_symbols.txt", t->hle, sizeof t->hle) ||
        !rt_resource("gamelib-src" SEP "game_overrides.c", "tools/game_overrides.c", t->overrides, sizeof t->overrides))
        return false;
    char *s = strrchr(t->inc, '/'), *b = strrchr(t->inc, '\\');
    if (b > s) s = b;
    if (s) *s = 0;
#ifdef _WIN32
    // (SMRPG) the import library of this port's executable (the name the game code loads it by)
    if (!rt_resource("smrpg-recomp.dll.a", "build/smrpg-recomp.dll.a", t->implib, sizeof t->implib)) return false;
    t->zig_rt[0] = 0;
    if (t->zig) {
        // (SMRPG) the slimmed-down zig, with its rt/ (tools/zig_slim.sh): the one that ships, next to the executable;
        // in a working copy, build/zig is the full one (no rt/) and the slimmed-down one is in build/zig-slim
        char rsp[1100];
        if (!rt_resource("zig" SEP "rt" SEP "link.rsp", NULL, rsp, sizeof rsp)) {
            if (!e && rt_resource(NULL, "build/zig-slim/rt/link.rsp", rsp, sizeof rsp))
                rt_resource(NULL, "build/zig-slim/zig" PLAT_EXE_SUFFIX, t->cc, sizeof t->cc);
            else rsp[0] = 0;
        }
        char *s = strrchr(rsp, '/'), *b = strrchr(rsp, '\\');
        if (b > s) s = b;
        if (s) *s = 0, snprintf(t->zig_rt, sizeof t->zig_rt, "%s", rsp);
        // without it the overrides cannot be linked (gamebuild_run): no tools, as gamebuild_available says
        if (!t->zig_rt[0]) return false;
    }
#endif
    return true;
}
#endif  // (!__ANDROID__)

bool gamebuild_available(void) {
    Tools t;
    return find_tools(&t);
}

// zig cc on Linux: an explicit target, so it uses its own glibc headers and stubs instead of looking for the system's
// (SteamOS and other systems without development packages have none: "failed to find libc installation", #181)
// Android (arm64): musl, for the linker's emulation and its 16 KB pages; with GAMELIB_SHARED's -nostdlib the libc the
// game code actually runs with stays bionic's (its symbols resolve through the loaded libmain.so). From
// LASRecompAndroid by mamcjr (MIT).
#if defined(__ANDROID__) && defined(__aarch64__)
#define ZIG_TARGET "aarch64-linux-musl"
#elif defined(__ANDROID__) && defined(__x86_64__)
#define ZIG_TARGET "x86_64-linux-musl"
#elif defined(__linux__) && defined(__x86_64__)
#define ZIG_TARGET "x86_64-linux-gnu"
#elif defined(__linux__) && defined(__aarch64__)
#define ZIG_TARGET "aarch64-linux-gnu"
#else
#define ZIG_TARGET ""
#endif

static void compiler(Args *a, const Tools *t) {
    add(a, t->cc);
    if (t->zig) add(a, "cc");
    if (t->zig && ZIG_TARGET[0]) add(a, "-target"), add(a, ZIG_TARGET);
}

// ------------------------------------------------------------------ generator progress (its log)
typedef struct {
    const char *name;
    char log[1100], out[1100];
    PlatProc p;
    int exit;                // -1 while running
    int files;               // chunk files written so far (complete)
    unsigned long long ci, n;  // functions written / all
} Gen;

static void read_gen_log(Gen *g) {
    FILE *f = fopen(g->log, "rb");
    if (!f) return;
    static char buf[1 << 16];
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    long from = size > (long)sizeof buf - 1 ? size - (long)sizeof buf + 1 : 0;
    fseek(f, from, SEEK_SET);
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    const char *last = NULL;
    for (const char *p = strstr(buf, ": progress "); p; p = strstr(p + 1, ": progress ")) last = p;
    unsigned long long ci, all;
    int files;
    if (last && sscanf(last, ": progress %llu/%llu files %d", &ci, &all, &files) == 3) {
        g->ci = ci, g->n = all;
        if (files > g->files) g->files = files;
    }
}

static void log_tail(const char *path, char *out, size_t n) {  // the last line of a log (an error message)
    out[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char buf[4096];
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, size > (long)sizeof buf - 1 ? size - (long)sizeof buf + 1 : 0, SEEK_SET);
    size_t k = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[k] = 0;
    while (k && (buf[k - 1] == '\n' || buf[k - 1] == '\r')) buf[--k] = 0;
    char *nl = strrchr(buf, '\n');
    snprintf(out, n, "%s", nl ? nl + 1 : buf);
}

// A helper that failed (plat_proc_wait's r != 0): its log's last line for our log, and how it ended when that says
// nothing or a signal ended it (the system killing it for memory writes nothing). A signal also gives the player why.
static bool g_killed, g_cfg_stopped;
static void helper_failed(const char *what, int r, const char *log, char *why, size_t why_size) {
    char last[300], how[120] = "";
    log_tail(log, last, sizeof last);
#ifndef _WIN32
    if (r > PLAT_PROC_SIGNALED) {
        int sig = r - PLAT_PROC_SIGNALED;
        if (sig == SIGKILL) {
            snprintf(how, sizeof how, "killed by signal %d (SIGKILL: likely out of memory)", sig);
            snprintf(why, why_size, "A build helper was killed by the system, likely out of memory.");
        } else {
            snprintf(how, sizeof how, "killed by signal %d (%s)", sig, strsignal(sig));
            snprintf(why, why_size, "A build helper crashed (signal %d).", sig);
        }
        g_killed = true;
    } else
#endif
#ifdef _WIN32
    if (r == PLAT_PROC_FAST_FAIL) {
        snprintf(how, sizeof how, "exit status 0xC0000409 (a security check stopped it)");
    } else
#endif
    if (!last[0]) {
        snprintf(how, sizeof how, "exit status %d", r);
    }
    LOG("[gamebuild] %s failed: %s%s%s\n", what, how, how[0] && last[0] ? ": " : "", last);
}

bool gamebuild_killed(void) { return g_killed; }
bool gamebuild_cfg_stopped(void) { return g_cfg_stopped; }

// ------------------------------------------------------------------ compiling
typedef struct {
    char src[1100], obj[1100], tmp[1100], log[1100], stem[64], source_hash[65];
    unsigned long long bytes;
    bool checked;  // marked (Android) and looked up in the build cache: a compile is needed
} Unit;

typedef struct {
    Unit *u;
    int n, cap;
} Units;

static void add_unit(Units *us, const char *src, const char *work, const char *stem) {
    if (us->n == us->cap) {
        us->cap = us->cap ? us->cap * 2 : 64;
        us->u = (Unit *)realloc(us->u, sizeof *us->u * us->cap);
    }
    Unit *u = &us->u[us->n++];
    snprintf(u->src, sizeof u->src, "%s", src);
    snprintf(u->obj, sizeof u->obj, "%s" SEP "%s.o", work, stem);
    snprintf(u->tmp, sizeof u->tmp, "%s" SEP "%s.o.tmp", work, stem);
    snprintf(u->stem, sizeof u->stem, "%s", stem);
    snprintf(u->log, sizeof u->log, "%s" SEP "%s.log", work, stem);
    struct stat st;
    u->bytes = stat(src, &st) == 0 ? (unsigned long long)st.st_size : 0;
    u->checked = false;
}

// The flags the game code was built with (GAMELIB_CFLAGS, part of its id). zig cc reads -march=<cpu> with its own CPU
// names (x86_64_v3) and takes "-<feature>" off the end, so x86-64-v3 would be CPU "x86": the same CPU as -mcpu there.
static void add_cflags(Args *a, const Tools *t) {
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", GAMELIB_CFLAGS);
    for (char *f = strtok(buf, " "); f; f = strtok(NULL, " ")) {
        if (t->zig && !strncmp(f, "-march=", 7)) {
            char cpu[128];
            snprintf(cpu, sizeof cpu, "-mcpu=%s", f + 7);
            for (char *c = cpu + 6; *c; c++) if (*c == '-') *c = '_';
            add(a, cpu);
        } else if (t->zig && f[0] == '-' && f[1] == 'O') {
            // (SMRPG) `zig cc` takes -O1..-O3 as its ReleaseFast mode and passes -O2 to clang, with the frame pointer
            // in every function: the requested level, again at the end of what clang receives (the last one wins), and
            // no frame pointer, like `make` with clang -O1. Measured: main_189.c (one huge function) took ~18 min with
            // zig's -O2 and the whole build 20; this way, 170 s.
            add(a, f);
            add(a, "-Xclang");
            add(a, f);
            add(a, "-fomit-frame-pointer");
        } else {
            add(a, f);
        }
    }
}

#ifdef __ANDROID__
// The helpers' environment: the generator's Python (its home, the stdlib, the bindings and tools), the native
// libraries the bindings load (LIB*_PATH, gen_deps.sh's bindings look there), zig's lib/ (it looks next to itself,
// which is the native library dir), scratch space in the build folder. From LASRecompAndroid by mamcjr (MIT).
static void android_env(const char *work) {
    const char *lib = getenv("LARECOMP_NATIVE_LIB_DIR"), *gen = getenv("LARECOMP_GEN_DIR");
    char v[2400];
    snprintf(v, sizeof v, "%s" SEP "python", gen);
    setenv("PYTHONHOME", v, 1);
    snprintf(v, sizeof v, "%s" SEP "python/lib/python3.14:%s" SEP "site:%s" SEP "tools", gen, gen, gen);
    setenv("PYTHONPATH", v, 1);
    setenv("PYTHONDONTWRITEBYTECODE", "1", 1);
    setenv("LD_LIBRARY_PATH", lib, 1);
    setenv("LIBCAPSTONE_PATH", lib, 1);
    setenv("LIBUNICORN_PATH", lib, 1);
    setenv("LIBLZ4_PATH", lib, 1);
    setenv("TMPDIR", work, 1);
    setenv("HOME", work, 1);
    snprintf(v, sizeof v, "%s" SEP "zig" SEP "lib", gen);
    setenv("ZIG_LIB_DIR", v, 1);
}
#endif

static char g_full_id[GAMELIB_FULL_ID_SIZE];  // this build's library id (gamelib_full_id): GAMELIB_ID-<build ID>

#ifdef __ANDROID__
// Thermal regulation (SMRPG Android). A full build is an hour of compilers at full speed, and on the AYN Thor the
// test's thermal watchdog (95 °C on the hottest CPU zone) closed the app every time: with four compilers, with two, and
// with a single one, because one compiler on the fastest core alone keeps that core's zones at 94-95 °C. So:
// - the helpers run off the fastest core cluster (build_affinity: the build thread's affinity, which posix_spawn's
//   children inherit; the cluster is the cores with the highest cpuinfo_max_freq, so it fits other phones too);
// - fewer compilers start as the CPU zones warm up, and none from 85 °C;
// - at 90 °C the running helpers are paused (SIGSTOP to their process groups) until the zones are back at 82 °C.
// The reading is the hottest /sys/class/thermal cpu-* zone, the one the watchdog reads; the zones jump by up to 25 °C
// between two readings a second apart, so the decision uses the higher of the last two. AThermal_getThermalHeadroom
// (API 31+, what the plan meant to use) stays at 0 on the Thor whatever the load: logged, and used only where it moves.
static float thermal_cpu(void) {  // (the hottest cpu-* zone, in °C)
    float best = 0;
    for (int z = 0; z <= 60; z++) {
        char path[96], type[64], temp[64];
        snprintf(path, sizeof path, "/sys/class/thermal/thermal_zone%d/type", z);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        bool have = fgets(type, sizeof type, f) != NULL;
        fclose(f);
        if (!have || strncmp(type, "cpu-", 4)) continue;
        snprintf(path, sizeof path, "/sys/class/thermal/thermal_zone%d/temp", z);
        if (!(f = fopen(path, "r"))) continue;
        have = fgets(temp, sizeof temp, f) != NULL;
        fclose(f);
        float t = have ? (float)atof(temp) / 1000.0f : 0;
        if (t > best) best = t;
    }
    return best;
}

static struct {
    AThermalManager *mgr;
    int64_t last_ms;
    float cpu, prev, headroom;
    int status, allowed_logged;
    bool paused;
    int pauses;
    int64_t paused_ms, paused_since;
} g_th = {.headroom = -1, .allowed_logged = -1};

static void thermal_update(void) {  // at most once a second (the headroom is NaN when asked more often)
    int64_t now = (int64_t)(plat_now_ns() / 1000000ull);
    if (g_th.last_ms && now - g_th.last_ms < 1000) return;
    g_th.last_ms = now;
    if (!g_th.mgr) g_th.mgr = AThermal_acquireManager();
    if (g_th.mgr) {
        float h = AThermal_getThermalHeadroom(g_th.mgr, 0);
        if (h == h) g_th.headroom = h;
        g_th.status = AThermal_getCurrentThermalStatus(g_th.mgr);
    }
    float fresh = thermal_cpu();
    g_th.cpu = fresh > g_th.prev ? fresh : g_th.prev;
    g_th.prev = fresh;
}

// how many helpers may be running for one more to start now
static int thermal_allowed(int jobs) {
    thermal_update();
    int allowed = g_th.paused || g_th.cpu >= 85.0f ? 0 : g_th.cpu >= 75.0f ? 1 : jobs;
    if (g_th.headroom >= 0.9f && allowed > 1) allowed = 1;
    if (g_th.headroom >= 1.0f || g_th.status >= ATHERMAL_STATUS_SEVERE) allowed = 0;
    if (allowed != g_th.allowed_logged) {
        g_th.allowed_logged = allowed;
        LOG("[gamebuild] thermal: cpu %.1f °C, headroom %.2f, status %d -> up to %d helper(s) at a time\n", g_th.cpu,
            g_th.headroom, g_th.status, allowed);
    }
    return allowed;
}

// pause the running helpers at 90 °C, resume them at 82 °C
static void thermal_pause(PlatProc *procs, int n) {
    thermal_update();
    int64_t now = (int64_t)(plat_now_ns() / 1000000ull);
    bool want = g_th.paused ? g_th.cpu > 82.0f : g_th.cpu >= 90.0f;
    if (want == g_th.paused || !n) return;
    for (int i = 0; i < n; i++) kill(-(pid_t)procs[i], want ? SIGSTOP : SIGCONT);
    g_th.paused = want;
    if (want) {
        g_th.pauses++;
        g_th.paused_since = now;
    } else {
        g_th.paused_ms += now - g_th.paused_since;
    }
    LOG("[gamebuild] thermal: cpu %.1f °C -> %s %d helper(s)\n", g_th.cpu, want ? "paused" : "resumed", n);
}

// the build thread's CPU affinity (inherited by the helpers it starts): off the fastest cluster while building
static void build_affinity(bool on) {
    static cpu_set_t before, slow;
    static int nslow = -1;
    if (nslow < 0) {
        long freq[CPU_SETSIZE] = {0}, top = 0;
        int ncpu = 0;
        CPU_ZERO(&slow);
        for (int c = 0; c < CPU_SETSIZE; c++) {
            char path[96];
            snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c);
            FILE *f = fopen(path, "r");
            if (!f) continue;
            if (fscanf(f, "%ld", &freq[c]) == 1 && freq[c] > 0) {
                ncpu++;
                if (freq[c] > top) top = freq[c];
            }
            fclose(f);
        }
        nslow = 0;
        for (int c = 0; c < CPU_SETSIZE; c++)
            if (freq[c] > 0 && freq[c] < top) {
                CPU_SET(c, &slow);
                nslow++;
            }
        LOG("[gamebuild] helpers on %d of %d cores (the fastest cluster, %.2f GHz, left out)\n", nslow ? nslow : ncpu,
            ncpu, (double)top / 1e6);
    }
    if (!nslow) return;  // (a single cluster, or nothing readable: no restriction; the thermal gate still works)
    if (on) {
        if (sched_getaffinity(0, sizeof before, &before)) CPU_ZERO(&before);
        sched_setaffinity(0, sizeof slow, &slow);
    } else if (CPU_COUNT(&before)) {
        sched_setaffinity(0, sizeof before, &before);
    }
}
#endif

#ifdef __ANDROID__
// Hot / cold (SMRPG Android; from LASRecompAndroid by mamcjr, MIT): compiling the generated C at -O1 is most of the time
// a phone needs to prepare the game, and most of the game's functions never run in a play session.
// gamelib-src/hot_functions.txt (tools/hot_list.py: the functions play sessions of the PC version enter, counted by
// runtime/fnprof.c) keeps those at -O1; the other big ones get optnone, the -O0 code generator: the huge ones compile
// about 10 times faster (main_224.c, one 2.5 MB function: 82 s -> 7.7 s on a PC), files of small ones 1.5 times.
// Functions under g_cold_min bytes of C stay at -O1 whatever the list says: they cost little to compile, and one the
// sessions missed (a menu or a minigame nobody played there) keeps its speed. LARECOMP_GAMEBUILD_HOT=0: all at -O1;
// LARECOMP_GAMEBUILD_COLD_MIN=<bytes> sets the size. It changes how fast the code builds, not what it does.
#define COLD_MIN_DEFAULT 1000
static uint64_t *g_hot;
static size_t g_nhot;
static unsigned long long g_cold_min, g_cold_fns, g_all_fns;

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

// "<hex address>" lines: the functions' name addresses (f_<address>, the same on the PC and here); '#' comments
static void load_hot(const char *path) {
    free(g_hot), g_hot = NULL, g_nhot = 0, g_cold_fns = g_all_fns = 0;
    FILE *f = path && *path ? fopen(path, "r") : NULL;
    if (!f) return;
    size_t cap = 0;
    char line[64];
    while (fgets(line, sizeof line, f)) {
        if (!strchr(line, '\n'))  // (a longer line - a comment: its rest isn't another address)
            for (int ch; (ch = fgetc(f)) != EOF && ch != '\n';) {}
        if (line[0] == '#') continue;
        char *end;
        uint64_t a = strtoull(line, &end, 16);
        if (end == line) continue;
        if (g_nhot == cap) g_hot = (uint64_t *)realloc(g_hot, sizeof *g_hot * (cap = cap ? cap * 2 : 16384));
        g_hot[g_nhot++] = a;
    }
    fclose(f);
    qsort(g_hot, g_nhot, sizeof *g_hot, cmp_u64);
}

// A generated file's cold functions ("void f_<address>(Cpu *c) {" at a line's start) get optnone, in place, before the
// build cache hashes the file. A file the generator didn't write again (its input and the generator are the same) has
// the marks of the last build: they follow the current list both ways, so a function that turned hot loses its mark.
static bool mark_cold(const char *src) {
    FILE *f = fopen(src, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *d = n > 0 ? (char *)malloc((size_t)n + 1) : NULL;
    bool ok = d && fread(d, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (!ok) { free(d); return false; }
    d[n] = 0;
    static const char attr[] = "__attribute__((optnone, noinline)) ";
    const size_t attr_len = sizeof attr - 1;
    // the definitions first: where each line starts and whether it has the mark, to know each one's size (up to the
    // next one)
    typedef struct { const char *line; bool marked; } Def;
    Def *defs = NULL;
    size_t ndefs = 0, cap = 0;
    for (const char *q = d; q < d + n;) {
        bool marked = !strncmp(q, attr, attr_len);
        const char *r = marked ? q + attr_len : q;
        if (!strncmp(r, "void f_", 7)) {
            char *end;
            strtoull(r + 7, &end, 16);
            if (!strncmp(end, "(Cpu *c) {", 10)) {  // (not a declaration: "...;")
                if (ndefs == cap) defs = (Def *)realloc(defs, sizeof *defs * (cap = cap ? cap * 2 : 256));
                defs[ndefs++] = (Def){q, marked};
            }
        }
        const char *nl = (const char *)memchr(q, '\n', (size_t)(d + n - q));
        if (!nl) break;
        q = nl + 1;
    }
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.cold", src);
    FILE *o = fopen(tmp, "wb");
    if (!o) { free(defs); free(d); return false; }
    const char *copied = d;
    bool changed = false;
    for (size_t i = 0; i < ndefs; i++) {
        const char *p = defs[i].line, *name = p + (defs[i].marked ? attr_len : 0);
        uint64_t a = strtoull(name + 7, NULL, 16);
        size_t size = (size_t)((i + 1 < ndefs ? defs[i + 1].line : d + n) - p);
        bool cold = g_nhot && size >= g_cold_min && !bsearch(&a, g_hot, g_nhot, sizeof *g_hot, cmp_u64);
        g_all_fns++;
        g_cold_fns += cold;
        if (cold == defs[i].marked) continue;
        changed = true;
        ok = ok && fwrite(copied, 1, (size_t)(p - copied), o) == (size_t)(p - copied);
        if (cold) ok = ok && fputs(attr, o) >= 0;
        copied = name;  // (unmarked: what follows starts at the name)
    }
    ok = ok && fwrite(copied, 1, (size_t)(d + n - copied), o) == (size_t)(d + n - copied);
    if (fclose(o) != 0) ok = false;
    free(defs);
    free(d);
    if (ok && changed) {
        if (rename(tmp, src) == 0) return true;
        ok = false;
    }
    remove(tmp);
    return ok;
}
#endif

static PlatProc start_compile(const Tools *t, const Unit *u) {
    Args a = {0};
    compiler(&a, t);
    add_cflags(&a, t);
    char inc[1200];
    snprintf(inc, sizeof inc, "-I%s", t->inc);
    add(&a, inc);
    char id[GAMELIB_FULL_ID_SIZE + 32];
    snprintf(id, sizeof id, "-DGAMELIB_ID=\"%s\"", g_full_id);
    add(&a, id);
    add(&a, "-c");
    add(&a, u->src);
    add(&a, "-o");
    add(&a, u->tmp);
    PlatProc p = spawn(a.v, u->log);
    args_free(&a);
    return p;
}

// ------------------------------------------------------------------ the build
bool gamebuild_run(const char *game_dir, const GameBuildOpts *o, char *why, size_t why_size) {
    uint64_t t0 = plat_now_ns();
    static bool registered;
    if (!registered) registered = true, atexit(end_all);
    g_killed = false, g_cfg_stopped = false;
    if (!gamelib_full_id(game_dir, g_full_id, sizeof g_full_id)) {
        snprintf(why, why_size, "the game files' exefs/main is missing or unreadable");
        return false;
    }
    Tools t;
    if (!find_tools(&t)) {
        snprintf(why, why_size, "the game code builder is missing from this copy of " APP_NAME "");
        return false;
    }
#ifdef _WIN32
    // (SMRPG) the overrides in game_overrides need linking with multiple definitions (the first one wins): `zig cc`
    // does not let that option through to the linker; the zig that ships (tools/zig_slim.sh) links with lld-link
    // directly
    if (t.zig && !t.zig_rt[0]) {
        snprintf(why, why_size, "the bundled compiler has no prebuilt runtime (zig/rt from tools/zig_slim.sh)");
        return false;
    }
#endif
    // The build itself: where it works, where its result goes. On Android the app's internal storage: the external
    // data folder (the player's game files, still there) is mounted without file locks (the build cache and zig both
    // flock) and without execute permission (dlopen of the finished lasgame.so needs it). The build cache's publish
    // installs the library next to the work folder, which is where android.c looks (LARECOMP_GAME_LIB).
    static char cache_base[1100];
    const char *cache_dir = game_dir;
#ifdef __ANDROID__
    {
        const char *res = getenv("SMRPG_RES_DIR"), *cut = res ? strrchr(res, '/') : NULL;
        if (!cut || cut == res) {
            snprintf(why, why_size, "the app's folders are not set up yet");
            return false;
        }
        snprintf(cache_base, sizeof cache_base, "%.*s/game", (int)(cut - res), res);
        mkdir(cache_base, 0755);
        cache_dir = cache_base;
    }
#endif
    char work[1100], tmp[1100];
    snprintf(work, sizeof work, "%s" SEP ".gamebuild", cache_dir);
    snprintf(tmp, sizeof tmp, "%s" SEP "%s.tmp", work, GAMELIB_NAME);
#ifdef __ANDROID__
    {   // the activity's unpack (F4; until then it is pushed with adb) of gen.zip, once per install or update: wait
        // for its .ready
        char ready[1200];
        snprintf(ready, sizeof ready, "%s" SEP ".ready", getenv("LARECOMP_GEN_DIR"));
        while (!file_exists(ready)) {
            if (o->cancelled && o->cancelled()) {
                snprintf(why, why_size, "Compilation cancelled. Completed files are kept for Resume.");
                return false;
            }
            if (o->progress) o->progress(0, "Preparing the game code builder...");
            sleep_ms(200);
        }
        android_env(work);
        const char *e = getenv("LARECOMP_GAMEBUILD_HOT"), *m = getenv("LARECOMP_GAMEBUILD_COLD_MIN");
        char hot[1200];
        snprintf(hot, sizeof hot, "%s" SEP "gamelib-src" SEP "hot_functions.txt", getenv("LARECOMP_GEN_DIR"));
        load_hot(e && !atoi(e) ? "" : hot);
        g_cold_min = m && *m ? strtoull(m, NULL, 10) : COLD_MIN_DEFAULT;
        if (g_nhot) LOG("[gamebuild] hot functions: %zu (the rest of those of %llu bytes or more compiled with optnone)\n",
                        g_nhot, g_cold_min);
        else LOG("[gamebuild] no hot functions list: all at -O1\n");
    }
#endif
    char input_paths[6][1100], spec[4096];
    snprintf(input_paths[0], sizeof input_paths[0], "%s" SEP "exefs" SEP "main", game_dir);
    snprintf(input_paths[1], sizeof input_paths[1], "%s" SEP "exefs" SEP "sdk", game_dir);
    const char *headers[] = {"cpu.h", "simd.h", "simd_fp.h", "gamelib.h"};
    for (int i = 0; i < 4; ++i) snprintf(input_paths[i+2], sizeof input_paths[i+2], "%s" SEP "%s", t.inc, headers[i]);
    // Generator changes should rebuild only chunks whose C changed, as in the existing incremental builder.
    // Compiler/header/flag changes invalidate every object; entry always rebuilds because it embeds the library id.
    const char *inputs[] = {input_paths[2], input_paths[3], input_paths[4], input_paths[5], t.cc};
    // The compiler's contents identify it, so relocating the app does not discard reusable objects.
    // (SMRPG: "zig-O": the optimization level forced on zig, add_cflags; the earlier objects were -O2)
    snprintf(spec, sizeof spec, "LASBUILD3 zig-O\n%s\n%s\n%s\nzig=%d pointer=%d%s%s\n", GAMELIB_BASE_ID,
             GAMELIB_CFLAGS, GAMELIB_SHARED, t.zig, (int)sizeof(void *),  // (+ the Linux zig target: objects from
             t.zig && ZIG_TARGET[0] ? " target=" : "", t.zig ? ZIG_TARGET : "");  // before it are rebuilt once)
    if (o->progress) o->progress(0, "Checking completed build files...");
    bool resuming = build_cache_resumable(cache_dir);  // (a cancelled or interrupted build; read before open marks this one)
    BuildCache *cache = build_cache_open(cache_dir, spec, inputs, 5, why, why_size);
    if (!cache) return false;
    // an update keeps the last good build's objects (open drops them when compiler, headers or flags changed)
    bool update = false;
    if (!resuming) {
        char rp[1200];
        struct stat st;
        snprintf(rp, sizeof rp, "%s" SEP "gamelib_entry.receipt", work);
        update = stat(rp, &st) == 0;
    }
    const char *gen_inputs[5] = {input_paths[0], input_paths[1], t.gen, t.hle};
    int ngen = 4;
    if (t.gen_script[0]) gen_inputs[ngen++] = t.gen_script;
    if (!build_cache_prepare_generation(cache, GAMELIB_ID, gen_inputs, ngen, why, why_size)) {
        build_cache_failed(cache);
        build_cache_close(cache);
        return false;
    }
    if (t.zig) {  // keep its caches with this installation; the explicit Clear action removes them too
        char zc[1200];
        snprintf(zc, sizeof zc, "%s" SEP "zig-cache", work);
#ifdef _WIN32
        _putenv_s("ZIG_GLOBAL_CACHE_DIR", zc);
        _putenv_s("ZIG_LOCAL_CACHE_DIR", zc);
#else
        setenv("ZIG_GLOBAL_CACHE_DIR", zc, 1);
        setenv("ZIG_LOCAL_CACHE_DIR", zc, 1);
#endif
    }
    LOG("[gamebuild] generator %s%s%s, compiler %s%s, %d jobs\n", t.gen, t.gen_script[0] ? " " : "", t.gen_script,
        t.cc, t.zig ? " cc" : "", o->jobs);

    // 0. (SMRPG) game_overrides.c with this copy's addresses (gen.py --write-overrides: the same text for 1.0.0), compiled
    // in its place. Every time, also when the generated code is reused: it changes without the generator
    char overrides[1200];
    snprintf(overrides, sizeof overrides, "%s" SEP "game_overrides.c", work);
    {
        char olog[1200];
        snprintf(olog, sizeof olog, "%s" SEP "overrides.log", work);
        Args a = {0};
        add(&a, t.gen);
        if (t.gen_script[0]) add(&a, t.gen_script);
        add(&a, "--write-overrides");
        add(&a, t.overrides);
        add(&a, input_paths[0]);
        add(&a, overrides);
        PlatProc p = spawn_proc(a.v, olog, true);
        args_free(&a);
        int r = -1;
        bool cancelled = false;
        while (p && (r = finished(p)) < 0) {
            if (o->cancelled && o->cancelled()) { stop(p); cancelled = true; break; }
            sleep_ms(20);
        }
        if (cancelled || r != 0) {
            if (cancelled) {
                snprintf(why, why_size, "Compilation cancelled. Completed files are kept for Resume.");
            } else {
                snprintf(why, why_size, "the game code couldn't be prepared");
                if (p) helper_failed("game_overrides", r, olog, why, why_size);
                else LOG("[gamebuild] game_overrides failed: the generator didn't start\n");
                build_cache_failed(cache);
            }
            build_cache_close(cache);
            LOG("[gamebuild] %s in %.0fs\n", cancelled ? "cancelled" : "failed", (double)(plat_now_ns() - t0) / 1e9);
            return false;
        }
    }

    // 1. the generator, both modules at once; their finished files are compiled while it goes on
    Gen gens[2] = {{.name = "main"}, {.name = "sdk"}};
    static char base[2][24], shift[24];  // (SMRPG: rt.h MAIN_BASE / SDK_BASE; Android arm64: moved, guest_addr.h)
    snprintf(base[0], sizeof base[0], "%#llx", (unsigned long long)MAIN_BASE);
    snprintf(base[1], sizeof base[1], "%#llx", (unsigned long long)SDK_BASE);
    snprintf(shift, sizeof shift, "%#llx", (unsigned long long)GUEST_SHIFT);
    bool ok = true;
#ifdef __ANDROID__
    // one generator at a time (the Thor: both at once go over 95 °C and the thermal watchdog closes the game; a
    // single one measured 90.4 °C in the generation-only tests)
    bool seq = true;
#else
    bool seq = false;
#endif
    bool started[2] = {false, false};
#ifdef __ANDROID__
    build_affinity(true);
#endif
    for (int i = 0; i < 2; i++) {
        Gen *g = &gens[i];
        g->exit = -1;
        snprintf(g->log, sizeof g->log, "%s" SEP "gen_%s.log", work, g->name);
        snprintf(g->out, sizeof g->out, "%s" SEP "%s", work, g->name);
        if (build_cache_generation(cache, g->name, &g->files)) {
            g->exit = 0;
            LOG("[gamebuild] reused generated %s: %d chunks\n", g->name, g->files);
            started[i] = true;
        }
    }
    // (the spawn of a generator that still has to run happens in the compile loop below: sequential on Android,
    // main first, and sdk only when main has finished)

    Units units = {0};
    int queued[2] = {0, 0};  // chunk files of each module put in units so far
    bool tables[2] = {false, false};
    int next = 0, jobs = o->jobs < 1 ? 1 : o->jobs > 64 ? 64 : o->jobs;
    struct { PlatProc p; int unit; } run[64];
    int nrun = 0;
    int reused = 0, compiled = 0;
    unsigned long long done_bytes = 0;
    double shown = 0;
    {
        add_unit(&units, t.entry, work, "gamelib_entry");
        // (SMRPG) the overrides, ahead of all the generated code in the link: with multiple definitions of a function,
        // the linker keeps the first one (like the Makefile: game_overrides.o first)
        add_unit(&units, overrides, work, "game_overrides");
    }
    while (ok) {
        if (o->cancelled && o->cancelled()) {
            snprintf(why, why_size, "Compilation cancelled. Completed files are kept for Resume."); ok = false; break;
        }
        // spawn generators (Android: main first, sdk when main has finished; the sequential order is by temperature,
        // the two at once push the Thor past the watchdog's 95 °C)
        for (int i = 0; i < 2; i++) {
            Gen *g = &gens[i];
            if (started[i] || (i == 1 && seq && gens[0].exit < 0)) continue;
#ifdef __ANDROID__
            // (thermal gate: a generator is a helper like a compiler; the loop retries when it cools down)
            if (nrun >= thermal_allowed(jobs)) break;
#endif
            started[i] = true;
            char nso[1100];
            snprintf(nso, sizeof nso, "%s" SEP "exefs" SEP "%s", game_dir, g->name);
            Args a = {0};
            add(&a, t.gen);
            if (t.gen_script[0]) add(&a, t.gen_script);
            add(&a, g->name);
            add(&a, nso);
            add(&a, base[i]);
            if (GUEST_SHIFT) { add(&a, "--name-shift"); add(&a, shift); }
            add(&a, g->out);
            if (i == 1) { add(&a, "--hle"); add(&a, t.hle); }
            g->p = spawn_proc(a.v, g->log, true);
            args_free(&a);
            if (!g->p) { snprintf(why, why_size, "the game code builder didn't start"); ok = false; }
        }
        if (!ok) break;

        // generator progress, newly finished files
        bool gens_done = true;
        double gen_frac = 0;
        unsigned long long written = 0;
        for (int i = 0; i < 2; i++) {
            Gen *g = &gens[i];
            if (g->exit < 0 && g->p) {
                read_gen_log(g);
                int r = finished(g->p);
                if (r >= 0) {
                    g->exit = r;
                    read_gen_log(g);
                    if (r != 0) {
                        char what[64];
                        snprintf(what, sizeof what, "generator (%s)", g->name);
                        snprintf(why, why_size, "the game code couldn't be prepared");
                        helper_failed(what, r, g->log, why, why_size);
#ifdef _WIN32
                        if (r == PLAT_PROC_FAST_FAIL) g_cfg_stopped = true;  // (#337)
#endif
                        ok = false;
                    } else if (!build_cache_save_generation(cache, g->name, g->files, why, why_size)) {
                        ok = false;
                    }
                }
            }
            if (g->exit != 0) gens_done = false;
            for (; queued[i] < g->files; queued[i]++) {
                char src[1100], stem[64];
                snprintf(stem, sizeof stem, "%s_%03d", g->name, queued[i]);
                snprintf(src, sizeof src, "%s" SEP "%s.c", g->out, stem);
                add_unit(&units, src, work, stem);
            }
            if (g->exit == 0 && !tables[i]) {
                char src[1100], stem[64];
                snprintf(stem, sizeof stem, "%s_table", g->name);
                snprintf(src, sizeof src, "%s" SEP "%s.c", g->out, stem);
                add_unit(&units, src, work, stem);
                tables[i] = true;
            }
            gen_frac += g->exit == 0 ? 0.5 : g->n ? 0.5 * (double)g->ci / (double)g->n : 0;
        }
        if (!ok) break;
        for (int k = 0; k < units.n; k++) written += units.u[k].bytes;

        // compiles
        while (nrun < jobs && next < units.n) {
            Unit *u = &units.u[next];
            if (!u->checked) {  // (once per unit: the thermal gate below can hold it back for a while, and this reads
                                // and hashes the whole file - every 50 ms, before)
#ifdef __ANDROID__
                if (!strncmp(u->src, work, strlen(work)) && !mark_cold(u->src))  // (also without a list: old marks go)
                    LOG("[gamebuild] couldn't mark the cold functions in %s\n", u->src);
#endif
                int cached = build_cache_object(cache, u->stem, u->src, u->source_hash);
                if (cached < 0) { snprintf(why, why_size, "A generated source file is missing or unreadable."); ok = false; break; }
                if (cached && next != 0) { done_bytes += u->bytes; ++reused; ++next; continue; }
                u->checked = true;
            }
#ifdef __ANDROID__
            // (thermal regulation: close to the limit no new compiler starts; the running ones go on, paused if the
            // zones still climb, and launching resumes when the device cools down)
            int gens_running = (gens[0].p && gens[0].exit < 0) + (gens[1].p && gens[1].exit < 0);
            if (nrun + gens_running >= thermal_allowed(jobs)) break;
#endif
            PlatProc p = start_compile(&t, &units.u[next]);
            if (!p) { snprintf(why, why_size, "the compiler didn't start"); ok = false; break; }
            run[nrun].p = p, run[nrun].unit = next++;
            nrun++;
        }
        for (int k = 0; k < nrun; k++) {
            int r = finished(run[k].p);
            if (r < 0) continue;
            Unit *u = &units.u[run[k].unit];
            if (r != 0) {
                char what[1200];
                snprintf(what, sizeof what, "compiling %s", u->src);
                snprintf(why, why_size, "the game code didn't compile");
                helper_failed(what, r, u->log, why, why_size);
                ok = false;
            } else if (!build_cache_save_object(cache, u->stem, u->src, u->source_hash, why, why_size)) {
                ok = false;
            } else {
                ++compiled;
            }
            done_bytes += u->bytes;
            run[k--] = run[--nrun];
        }
        if (!ok) break;
        if (gens_done && next == units.n && nrun == 0) break;
#ifdef __ANDROID__
        {
            PlatProc live[66];
            int nlive = 0;
            for (int k = 0; k < nrun; k++) live[nlive++] = run[k].p;
            for (int i = 0; i < 2; i++)
                if (gens[i].p && gens[i].exit < 0) live[nlive++] = gens[i].p;
            thermal_pause(live, nlive);
        }
#endif

        // progress: the generator's share (its functions written), the compiler's (bytes of C compiled, of an
        // estimate of all of it while the generator still writes)
        double est_total = gens_done ? (double)written : gen_frac > 0.02 ? (double)written / gen_frac : 0;
        double comp_frac = est_total > 0 ? (double)done_bytes / est_total : 0;
        if (comp_frac > 1) comp_frac = 1;
        if (gens_done && units.n) {
            // (SMRPG) bytes are misleading at the end: what comes last is huge functions, one per file, which take much
            // longer per byte (in SMRPG the bar sat at 88% for half the compilation): half bytes, half files
            comp_frac = 0.5 * comp_frac + 0.5 * (double)(reused + compiled) / (double)units.n;
        }
        // (an update that keeps the last build's pieces compiles little: generating the C is most of its time)
        double f = update ? 0.85 * gen_frac + 0.1 * comp_frac : 0.2 * gen_frac + 0.75 * comp_frac;
        double secs = (double)(plat_now_ns() - t0) / 1e9;
        if (gen_frac == 0) f = 0.05 * (secs / (secs + 20));  // (the generator's first pass: no count yet)
        if (f > shown) shown = f;
        if (o->progress) o->progress(shown, gen_frac < 1 && !gens_done ? "Reading the game code..." : resuming ? "Resuming compilation..." : "Recompiling...");
        sleep_ms(50);
    }
    for (int k = 0; k < nrun; k++) stop(run[k].p);  // (a failure: the rest is of no use - the failure shows at once)
    for (int i = 0; i < 2; i++)
        if (gens[i].p && gens[i].exit < 0) stop(gens[i].p);

    // 2. link
    if (ok) {
        if (o->progress) o->progress(shown > 0.95 ? shown : 0.95, "Finishing...");
        char rsp[1100], log[1100];
        snprintf(rsp, sizeof rsp, "%s" SEP "link.rsp", work);
        snprintf(log, sizeof log, "%s" SEP "link.log", work);
        FILE *f = fopen(rsp, "wb");
        if (f) {
            for (int k = 0; k < units.n; k++) {  // (forward slashes: the response file's backslashes are escapes)
                fputc('"', f);
                for (const char *c = units.u[k].obj; *c; c++) fputc(*c == '\\' ? '/' : *c, f);
                fputs("\"\n", f);
            }
            fclose(f);
        }
        Args a = {0};
        char at[1200];
        snprintf(at, sizeof at, "@%s", rsp);
#ifdef _WIN32
        if (t.zig_rt[0]) {  // the linker itself, with the runtime built ahead of time (its flags and libraries: link.rsp)
            char opt[1200];
            add(&a, t.cc);
            add(&a, "lld-link");
            snprintf(opt, sizeof opt, "@%s" SEP "link.rsp", t.zig_rt);
            add(&a, opt);
            snprintf(opt, sizeof opt, "-LIBPATH:%s", t.zig_rt);
            add(&a, opt);
            snprintf(opt, sizeof opt, "-OUT:%s", tmp);
            add(&a, opt);
            add(&a, "-FORCE:MULTIPLE");  // (SMRPG: game_overrides, the first definition)
            add(&a, at);
            add(&a, t.implib);
        } else
#endif
        {
#ifdef __ANDROID__
            if (t.zig) {
                // (zig cc's own option parser refuses --allow-multiple-definition, as -Wl or as -z muldefs: zig's LLD
                // itself, with what zig cc gives it for this same link - ZIG_VERBOSE_LINK=1 with GAMELIB_SHARED,
                // -shared -nostdlib and 16 KB pages - and that option)
                add(&a, t.cc);
                add(&a, "ld.lld");
                add_split(&a, "--error-limit=0 --build-id=none --eh-frame-hdr -z now -z max-page-size=16384 "
                              "-m aarch64linux -shared --no-undefined-version");
                add(&a, "--allow-multiple-definition");  // (SMRPG: game_overrides, the first definition)
            } else
#endif
            {
                compiler(&a, &t);
                add_split(&a, GAMELIB_SHARED);
                add(&a, "-Wl,--allow-multiple-definition");  // (SMRPG: game_overrides, the first definition)
            }
            add(&a, "-o");
            add(&a, tmp);
            add(&a, at);
#ifdef __ANDROID__
            {   // the runtime functions the game code calls: libmain.so as its DT_NEEDED (Android's linker resolves
                // them against the app's loaded copy)
                char lm[1200];
                snprintf(lm, sizeof lm, "%s" SEP "libmain.so", getenv("LARECOMP_NATIVE_LIB_DIR"));
                add(&a, lm);
            }
#endif
#ifdef _WIN32
            add(&a, t.implib);
#endif
        }
        PlatProc p = f ? spawn(a.v, log) : 0;
        args_free(&a);
        int r = p ? -1 : 255;
        while (p && (r = finished(p)) < 0) {
            if (o->cancelled && o->cancelled()) { stop(p); r = 130; break; }
            sleep_ms(50);
        }
        if (r == 130) {
            LOG("[gamebuild] linking cancelled\n");
            snprintf(why, why_size, "Compilation cancelled. Completed files are kept for Resume.");
            ok = false;
        } else if (!p) {
            LOG("[gamebuild] linking failed: the linker didn't start\n");
            snprintf(why, why_size, "the game code didn't link");
            ok = false;
        } else if (r != 0) {
            snprintf(why, why_size, "the game code didn't link");
            helper_failed("linking", r, log, why, why_size);
            ok = false;
        }
    }
    if (ok) ok = build_cache_publish(cache, GAMELIB_NAME, g_full_id, why, why_size);
#ifdef __ANDROID__
    if (ok) {  // the library is where this session's gamelib_load looks (android.c sets it again on the next starts)
        char lib[1200];
        snprintf(lib, sizeof lib, "%s" SEP "%s", cache_base, GAMELIB_NAME);
        setenv("LARECOMP_GAME_LIB", lib, 1);
        LOG("[gamebuild] %s installed\n", lib);
        // (zig's cache holds a second copy of every object, hundreds of MB of a phone's storage: the build cache keeps
        // its own for the next update)
        char zc[1200];
        snprintf(zc, sizeof zc, "%s" SEP "zig-cache", work);
        plat_remove_tree(zc);
    }
#endif
#ifdef __ANDROID__
    build_affinity(false);
    if (g_th.paused) g_th.paused_ms += (int64_t)(plat_now_ns() / 1000000ull) - g_th.paused_since, g_th.paused = false;
    LOG("[gamebuild] thermal: %d pause(s), %.0fs paused\n", g_th.pauses, (double)g_th.paused_ms / 1000.0);
    if (g_nhot) LOG("[gamebuild] %llu of %llu functions cold (optnone)\n", g_cold_fns, g_all_fns);
#endif
    bool cancelled = !ok && o->cancelled && o->cancelled();
    if (!ok && !cancelled) build_cache_failed(cache);
    free(units.u);
    build_cache_close(cache);
    LOG("[gamebuild] reused %d objects, compiled %d objects\n", reused, compiled);
    LOG("[gamebuild] %s in %.0fs\n", ok ? "done" : cancelled ? "cancelled" : "failed", (double)(plat_now_ns() - t0) / 1e9);
    if (ok && o->progress) o->progress(1, "Finishing...");
    return ok;
}
