// The switches of what is not measured yet, taken in turns in one run, and what every busy thread costs a frame (2026-12-23).
// The recording thread ("NVN queue replay") needs 15 to 20 ms of CPU a frame in Tartarus' hall: at 60 fps it is as much of a limit as the GPU. DM_PERF=<sum> (default 0):
//    1  the fastest core is kept for the recording thread: every other thread loses it (needs three other fast cores)
//    2  Android's performance hints (API 33): the system is told how long the recording thread worked and how long it may
//    4  with 1: the recording thread on that core only
//    8  descriptor sets kept from frame to frame, the uniform buffers' places given when they are bound (nvn_vk_draw.inc)
//   16  queries reset by the CPU, not by a command (nvn_vk.c)
//   32  for comparison: memory blocks, textures and samplers looked up under a lock each time, as before 2026-12-23 (nvn_vk.c blk_seen)
//   64  a command list is read ahead for its pipelines only once a draw misses one (nvn_vk_draw.inc pre_late)
//  128  the driver's calls and submissions on a thread of their own, "vk-record" (split.inc). It has the fast cores, with 1 all of them but the fastest
//  256  for comparison: every block of Unreal's heap from the system's allocator, as before 2026-12-23 (uecache.inc)
// DM_PERF_AB=<sum>,<sum>,... takes them in turns of DM_PERF_AB_S (10) seconds, over and over; the first second of a turn is not counted. A "[perf]" line ends every turn: frame times, the GPU,
// the cores' clocks, and for the busy threads the time on a core and the time spent waiting for one, in ms a frame. Without turns: every DM_PERF_LOG (30) seconds, 0 = never
#include "perf.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
void dm_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define LOG(...) dm_log("[dm] [perf] " __VA_ARGS__)

static int g_turn[16], g_nturn, g_all; static _Atomic int g_bits, g_ready; static pthread_once_t g_once = PTHREAD_ONCE_INIT; static double g_turn_s = 10, g_log_s = 30;
static void perf_env(void) {
    const char *e = getenv("DM_PERF"); int b = e ? atoi(e) : 0; atomic_store(&g_bits, b); g_all = b;
    for (e = getenv("DM_PERF_AB"); e && *e && g_nturn < 16;) { char *q; long v = strtol(e, &q, 10); if (q == e) break; g_turn[g_nturn++] = (int)v; g_all |= (int)v; e = *q == ',' ? q + 1 : q; }
    if (g_nturn) atomic_store(&g_bits, g_turn[0]);
    if ((e = getenv("DM_PERF_AB_S")) && atof(e) >= 2) g_turn_s = atof(e);
    if ((e = getenv("DM_PERF_LOG"))) g_log_s = atof(e);
    atomic_store(&g_ready, 1);
}
int dm_perf_any(void) { pthread_once(&g_once, perf_env); return g_all; }
int dm_perf(void) { if (!atomic_load_explicit(&g_ready, memory_order_acquire)) pthread_once(&g_once, perf_env); return atomic_load_explicit(&g_bits, memory_order_relaxed); }

#include "floor.inc"
static _Atomic int g_floor; float dm_pic_floor(void) { return dm_perf() & DM_PERF_FLOOR ? (float)atomic_load_explicit(&g_floor, memory_order_relaxed) : 0; }

// ================= The game's side of a frame =================
// For the "[longframe]" lines: many long frames had nothing in them but "submit+present" and the rest. What the game asked of the host in that frame, and what its busiest threads did: on a core + waiting for one
enum { NWATCH = 5 }; static struct { _Atomic uint64_t n, ns, bytes; } g_side[DM_SIDE_N];
static struct { int tid; char name[16]; } g_watch[NWATCH]; static _Atomic uint32_t g_watch_ver; static pthread_mutex_t g_watch_mu = PTHREAD_MUTEX_INITIALIZER;   // chosen by the perf thread
typedef struct { _Atomic uint64_t f; struct { uint32_t n; float ms, mb; } s[DM_SIDE_N]; uint32_t asked, missed; struct { char name[16]; float run, wait; } t[NWATCH]; } side_rec; static side_rec g_sir[64];
void dm_side(int k, uint64_t ns, uint64_t bytes) { atomic_fetch_add_explicit(&g_side[k].n, 1, memory_order_relaxed); atomic_fetch_add_explicit(&g_side[k].ns, ns, memory_order_relaxed); atomic_fetch_add_explicit(&g_side[k].bytes, bytes, memory_order_relaxed); }
#ifdef __ANDROID__
void dm_ue_heap_counts(uint64_t *asked, uint64_t *missed);   // host/hle_uemalloc.c
static int watch_open(int tid); static int watch_read(int fd, uint64_t *run, uint64_t *wait); static void watch_close(int fd);
#else
static void dm_ue_heap_counts(uint64_t *a, uint64_t *m) { *a = *m = 0; } static int watch_open(int tid) { (void)tid; return -1; } static int watch_read(int fd, uint64_t *r, uint64_t *w) { (void)fd; (void)r; (void)w; return 0; } static void watch_close(int fd) { (void)fd; }
#endif
void dm_side_frame(uint64_t f) {
    static uint64_t s0[DM_SIDE_N][3], a0, m0; static uint32_t ver; static struct { int tid, fd; uint64_t run, wait; char name[16]; } w[NWATCH]; side_rec *r = &g_sir[f % 64]; atomic_store(&r->f, 0);
    for (int k = 0; k < DM_SIDE_N; k++) { uint64_t v[3] = {atomic_load_explicit(&g_side[k].n, memory_order_relaxed), atomic_load_explicit(&g_side[k].ns, memory_order_relaxed), atomic_load_explicit(&g_side[k].bytes, memory_order_relaxed)}; r->s[k].n = (uint32_t)(v[0] - s0[k][0]); r->s[k].ms = (float)(v[1] - s0[k][1]) / 1e6f; r->s[k].mb = (float)(v[2] - s0[k][2]) / 1048576.0f; memcpy(s0[k], v, sizeof v); }
    uint64_t a, m; dm_ue_heap_counts(&a, &m); r->asked = (uint32_t)(a - a0); r->missed = (uint32_t)(m - m0); a0 = a; m0 = m;
    uint32_t now = atomic_load_explicit(&g_watch_ver, memory_order_acquire); if (now != ver) { ver = now; pthread_mutex_lock(&g_watch_mu); for (int i = 0; i < NWATCH; i++) if (g_watch[i].tid != w[i].tid) { if (w[i].tid && w[i].fd >= 0) watch_close(w[i].fd); w[i].tid = g_watch[i].tid; memcpy(w[i].name, g_watch[i].name, 16); w[i].fd = w[i].tid ? watch_open(w[i].tid) : -1; w[i].run = 0; } pthread_mutex_unlock(&g_watch_mu); }
    for (int i = 0; i < NWATCH; i++) { r->t[i].name[0] = 0; uint64_t run, wait; if (!w[i].tid || w[i].fd < 0 || !watch_read(w[i].fd, &run, &wait)) continue; if (w[i].run) { memcpy(r->t[i].name, w[i].name, 16); r->t[i].run = (float)(run - w[i].run) / 1e6f; r->t[i].wait = (float)(wait - w[i].wait) / 1e6f; } w[i].run = run; w[i].wait = wait; }
    atomic_store_explicit(&r->f, f + 1, memory_order_release);
}
int dm_side_tell(uint64_t f, char *b, size_t n) {
    const side_rec *p = &g_sir[f % 64]; *b = 0; if (atomic_load_explicit(&p->f, memory_order_acquire) != f + 1) return 0; side_rec r; memcpy(&r, p, sizeof r); if (atomic_load(&p->f) != f + 1) return 0;
    size_t o = 0;
#define PUT_(...) do { if (o < n) o += (size_t)snprintf(b + o, n - o, __VA_ARGS__); } while (0)
    PUT_("the game: %u reads %.1f MB %.1f ms, memory mapped %u times %.1f ms, %u blocks for the GPU %.1f MB %.1f ms, gave way %u times %.1f ms, %u small allocations (%u from the system)", r.s[DM_SIDE_READ].n, (double)r.s[DM_SIDE_READ].mb, (double)r.s[DM_SIDE_READ].ms, r.s[DM_SIDE_MAP].n, (double)r.s[DM_SIDE_MAP].ms,
        r.s[DM_SIDE_POOL].n, (double)r.s[DM_SIDE_POOL].mb, (double)r.s[DM_SIDE_POOL].ms, r.s[DM_SIDE_YIELD].n, (double)r.s[DM_SIDE_YIELD].ms, r.asked, r.missed);
    for (int i = 0, k = 0; i < NWATCH; i++) if (r.t[i].name[0]) PUT_("%s%.15s %.1f + %.1f", k++ ? ", " : "; its threads: ", r.t[i].name, (double)r.t[i].run, (double)r.t[i].wait);
#undef PUT_
    return 1;
}

// The recorded frames: their number and lengths. Written by the recording thread
enum { NLEN = 2048 }; static _Atomic uint64_t g_frames; static uint32_t g_len[NLEN];   // microseconds
#ifndef __ANDROID__
void dm_perf_second(void) {}
void dm_perf_self(uint64_t *run, uint64_t *wait) { struct timespec t = {0}; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); *run = (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; *wait = 0; }
void dm_perf_frame(uint64_t gpu_ns) {   // the PC's self-test: a turn is DM_PERF_AB_S frames
    (void)gpu_ns; uint64_t n = atomic_fetch_add(&g_frames, 1); (void)g_len; dm_perf(); if (g_nturn) atomic_store(&g_bits, g_turn[n / (uint64_t)g_turn_s % (uint64_t)g_nturn]);
}
#else
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/resource.h>
static uint64_t ns_of(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static size_t file_read(const char *p, char *b, size_t n) { int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) { *b = 0; return 0; } ssize_t k = read(f, b, n - 1); close(f); if (k < 0) k = 0; b[k] = 0; return (size_t)k; }
static long file_num(const char *p) { char b[64]; return file_read(p, b, sizeof b) ? strtol(b, NULL, 10) : 0; }

// ================= Cores =================
enum { NCPU = 32, NTHR = 512 };
static cpu_set_t g_set_all, g_set_fast, g_set_rest, g_set_top, g_set_next; static int g_ncpu, g_top = -1, g_can; static long g_cap[NCPU];
static void cores_find(void) {   // fast: at least half as able as the fastest
    long top = 0; for (int c = 0; c < NCPU; c++) { char p[96]; snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpu_capacity", c); long v = file_num(p); if (!v) { snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c); v = file_num(p); } if (!v) break; g_cap[c] = v; g_ncpu = c + 1; if (v >= top) { top = v; g_top = c; } }
    int fast = 0; CPU_ZERO(&g_set_all); CPU_ZERO(&g_set_fast); CPU_ZERO(&g_set_rest); CPU_ZERO(&g_set_top); CPU_ZERO(&g_set_next); if (g_top < 0) return;
    CPU_SET(g_top, &g_set_top); for (int c = 0; c < g_ncpu; c++) { CPU_SET(c, &g_set_all); if (c != g_top) CPU_SET(c, &g_set_rest); if (g_cap[c] * 2 >= top) { CPU_SET(c, &g_set_fast); fast++; if (c != g_top) CPU_SET(c, &g_set_next); } }
    g_can = fast >= 4 && g_ncpu < NCPU; char b[200]; int k = 0; for (int c = 0; c < g_ncpu && k < 180; c++) k += snprintf(b + k, sizeof b - (size_t)k, " %ld", g_cap[c]);
    LOG("%d cores, capacity%s: cpu%d is the fastest%s", g_ncpu, b, g_top, g_can ? "" : ", too few fast ones to keep it for one thread");
}
#include <errno.h>
#include "where.inc"
static _Atomic int g_rec_tid, g_rec2_tid; void dm_perf_second(void) { atomic_store(&g_rec2_tid, (int)gettid()); where_start(1); } typedef struct { int tid, was, state; uint64_t run, wait, seen; char name[24]; } thr; static thr g_thr[NTHR]; static int g_nthr;   // was: the sets it has: 0 untouched, 1 all, 2 all but the fastest, 3 the fast ones, 4 the fastest, 5 the fast ones but the fastest
static thr *thr_of(int tid) { for (int i = 0; i < g_nthr; i++) if (g_thr[i].tid == tid) return &g_thr[i]; if (g_nthr == NTHR) return NULL; thr *t = &g_thr[g_nthr++]; memset(t, 0, sizeof *t); t->tid = tid; return t; }
static int threads_list(void) {   // the threads there are; those that ended leave the list
    DIR *d = opendir("/proc/self/task"); if (!d) return 0; for (int i = 0; i < g_nthr; i++) g_thr[i].state = 0;
    for (struct dirent *e; (e = readdir(d));) { int tid = atoi(e->d_name); thr *t = tid > 0 ? thr_of(tid) : NULL; if (t) t->state = 1; }
    closedir(d); int k = 0; for (int i = 0; i < g_nthr; i++) if (g_thr[i].state) g_thr[k++] = g_thr[i]; g_nthr = k; return k;
}
void dm_perf_self(uint64_t *run, uint64_t *wait) {
    static __thread int fd = -1; if (fd < 0) fd = open("/proc/thread-self/schedstat", O_RDONLY | O_CLOEXEC); char b[96]; unsigned long long r = 0, w = 0; ssize_t k = fd < 0 ? 0 : pread(fd, b, sizeof b - 1, 0); if (k > 0) { b[k] = 0; sscanf(b, "%llu %llu", &r, &w); } *run = r; *wait = w;
}
static void thr_time(thr *t, uint64_t *run, uint64_t *wait, int *cpu) {
    char p[64], b[1024]; unsigned long long r = 0, w = 0; snprintf(p, sizeof p, "/proc/self/task/%d/schedstat", t->tid); if (file_read(p, b, sizeof b)) sscanf(b, "%llu %llu", &r, &w); *run = r; *wait = w;
    if (cpu) { *cpu = -1; snprintf(p, sizeof p, "/proc/self/task/%d/stat", t->tid); if (file_read(p, b, sizeof b)) { char *c = strrchr(b, ')'); for (int i = 0; c && i < 37; i++) c = strchr(c + 1, ' '); if (c) *cpu = atoi(c + 1); } }
}
static void thr_name(thr *t) { char p[64]; snprintf(p, sizeof p, "/proc/self/task/%d/comm", t->tid); size_t k = file_read(p, t->name, sizeof t->name); if (k && t->name[k - 1] == '\n') t->name[k - 1] = 0; }
static int watch_open(int tid) { char p[64]; snprintf(p, sizeof p, "/proc/self/task/%d/schedstat", tid); return open(p, O_RDONLY | O_CLOEXEC); }
static int watch_read(int fd, uint64_t *run, uint64_t *wait) { char b[96]; unsigned long long r = 0, w = 0; ssize_t k = pread(fd, b, sizeof b - 1, 0); if (k <= 0) return 0; b[k] = 0; if (sscanf(b, "%llu %llu", &r, &w) != 2) return 0; *run = r; *wait = w; return 1; }   // a thread that ended: ESRCH
static void watch_close(int fd) { close(fd); }
static void watch_pick(void) {   // the busiest threads since the last look, without the recording ones: a [longframe] line has those already
    threads_list(); struct { uint64_t d; int i; } best[NWATCH]; int nb = 0;
    for (int i = 0; i < g_nthr; i++) { uint64_t r, w; thr_time(&g_thr[i], &r, &w, NULL); uint64_t d = g_thr[i].seen && r > g_thr[i].seen ? r - g_thr[i].seen : 0; g_thr[i].seen = r; if (!d || g_thr[i].tid == atomic_load(&g_rec_tid) || g_thr[i].tid == atomic_load(&g_rec2_tid)) continue;
        int j = nb; if (nb < NWATCH) nb++; else if (best[NWATCH - 1].d >= d) continue; else j = NWATCH - 1; while (j > 0 && best[j - 1].d < d) { best[j] = best[j - 1]; j--; } best[j].d = d; best[j].i = i; }
    if (!nb) return; pthread_mutex_lock(&g_watch_mu);
    int keep[NWATCH] = {0}, in[NWATCH] = {0}; for (int i = 0; i < NWATCH; i++) for (int j = 0; j < nb; j++) if (g_watch[i].tid && g_watch[i].tid == g_thr[best[j].i].tid) keep[i] = in[j] = 1;   // one that stays keeps its place, and its count goes on
    for (int j = 0; j < nb; j++) if (!in[j]) { int i = 0; while (keep[i]) i++; thr *t = &g_thr[best[j].i]; thr_name(t); keep[i] = 1; g_watch[i].tid = t->tid; snprintf(g_watch[i].name, sizeof g_watch[i].name, "%.15s", t->name); }
    pthread_mutex_unlock(&g_watch_mu); atomic_fetch_add(&g_watch_ver, 1);
}
static void place(int bits) {
    static int ever; int on = (bits & DM_PERF_TOPCORE) && g_can, rec = atomic_load(&g_rec_tid), sec = bits & DM_PERF_SPLIT ? atomic_load(&g_rec2_tid) : 0; if (!on && !ever && !sec) return;
    ever |= on; for (int i = 0; i < g_nthr; i++) { thr *t = &g_thr[i]; int want = t->tid == sec && g_can ? on ? 5 : 3 : !on ? 1 : t->tid != rec ? 2 : bits & DM_PERF_PIN ? 4 : 3; if (t->was == want || (want == 1 && !t->was)) continue;
        const cpu_set_t *s = want == 1 ? &g_set_all : want == 2 ? &g_set_rest : want == 3 ? &g_set_fast : want == 5 ? &g_set_next : &g_set_top; if (!sched_setaffinity(t->tid, sizeof *s, s)) t->was = want; else { static int said; if (said++ < 2) LOG("thread %d keeps its cores: the system refused", t->tid); t->was = want; } }
}

// ================= Performance hints =================
typedef struct APerformanceHintManager hint_mgr; typedef struct APerformanceHintSession hint_ses;
static hint_ses *_Atomic g_ses; static int (*g_report)(hint_ses *, int64_t); static void (*g_close)(hint_ses *); static pthread_mutex_t g_ses_mu = PTHREAD_MUTEX_INITIALIZER;
static const int64_t WORK_NS = 12500000;   // of 16.7: what is left covers what the frame waits for
static void hints(int bits) {
    static int state; static hint_mgr *m; static hint_ses *(*make)(hint_mgr *, const int32_t *, size_t, int64_t); if (state < 0) return;
    if (!(bits & DM_PERF_HINTS)) { hint_ses *s = atomic_exchange(&g_ses, NULL); if (s) { pthread_mutex_lock(&g_ses_mu); g_close(s); pthread_mutex_unlock(&g_ses_mu); } return; }
    if (atomic_load(&g_ses) || !atomic_load(&g_rec_tid)) return;
    if (!state) { state = 1; void *so = dlopen("libandroid.so", RTLD_NOW); hint_mgr *(*get)(void) = so ? (hint_mgr *(*)(void))dlsym(so, "APerformanceHint_getManager") : NULL;
        make = so ? (hint_ses *(*)(hint_mgr *, const int32_t *, size_t, int64_t))dlsym(so, "APerformanceHint_createSession") : NULL; g_report = so ? (int (*)(hint_ses *, int64_t))dlsym(so, "APerformanceHint_reportActualWorkDuration") : NULL; g_close = so ? (void (*)(hint_ses *))dlsym(so, "APerformanceHint_closeSession") : NULL;
        m = get ? get() : NULL; if (!m || !make || !g_report || !g_close) { state = -1; LOG("performance hints: this Android has none"); return; } }
    int32_t id[8]; size_t n = 0; id[n++] = atomic_load(&g_rec_tid); if (atomic_load(&g_rec2_tid)) id[n++] = atomic_load(&g_rec2_tid); for (int i = 0; i < g_nthr && n < 8; i++) { if (g_thr[i].tid == id[0] || (n > 1 && g_thr[i].tid == id[1])) continue; if (!*g_thr[i].name) thr_name(&g_thr[i]); if (strstr(g_thr[i].name, "GameTh") || strstr(g_thr[i].name, "RenderTh") || strstr(g_thr[i].name, "RHITh")) id[n++] = g_thr[i].tid; }
    hint_ses *s = make(m, id, n, WORK_NS); if (!s) { state = -1; LOG("performance hints: this device takes none"); return; }
    static int said; if (!said++) LOG("performance hints for %zu threads", n); atomic_store(&g_ses, s);
}

// ================= The numbers =================
static _Atomic uint64_t g_gpu_ns; static double g_mhz[NCPU]; static double g_gmhz; static int g_nclk; static long g_gtop, g_glim;
void dm_perf_frame(uint64_t gpu_ns) {   // the recording thread, at every present; gpu_ns: how long the GPU was busy, counted up
    static uint64_t last, cpu; uint64_t t = ns_of(CLOCK_MONOTONIC), n = atomic_load(&g_frames); dm_perf(); if (!atomic_load(&g_rec_tid)) { atomic_store(&g_rec_tid, (int)gettid()); where_start(0); }
    if (last) { uint64_t us = (t - last) / 1000; g_len[n % NLEN] = us > 10000000 ? 10000000 : (uint32_t)us; atomic_store(&g_frames, n + 1); where_frame(n, (double)us / 1000); } last = t; atomic_store(&g_gpu_ns, gpu_ns);
    if (atomic_load_explicit(&g_ses, memory_order_relaxed)) { uint64_t c = ns_of(CLOCK_THREAD_CPUTIME_ID); if (cpu && c - cpu < 1000000000ull) { pthread_mutex_lock(&g_ses_mu); hint_ses *s = atomic_load(&g_ses); if (s) g_report(s, (int64_t)(c - cpu)); pthread_mutex_unlock(&g_ses_mu); } cpu = c; } else cpu = 0;
    static int up; if (!up) { up = 1; void *dm_perf_thread(void *); pthread_t th; if (!pthread_create(&th, NULL, dm_perf_thread, NULL)) pthread_detach(th); }
}
void dm_gpu_count(uint64_t *ns, uint64_t *frames) { *frames = atomic_load(&g_frames); *ns = atomic_load(&g_gpu_ns); }
static double g_gnow; static int g_heat;   // the last look at the GPU's clock; the system's thermal status, 0 none to 6
static void heat(void) {
    static void *m; static int (*now)(void *), state; if (!state) { state = 1; void *so = dlopen("libandroid.so", RTLD_NOW); void *(*get)(void) = so ? (void *(*)(void))dlsym(so, "AThermal_acquireManager") : NULL; now = so ? (int (*)(void *))dlsym(so, "AThermal_getCurrentThermalStatus") : NULL; m = get ? get() : NULL; }
    if (m && now) g_heat = now(m);
}
static void clocks(void) {
    char p[96]; for (int c = 0; c < g_ncpu; c++) { snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", c); g_mhz[c] += (double)file_num(p) / 1000; }
    // Whichever of these the device lets an app read: in Hz, or in MHz (a Galaxy Z Fold 8 shows only the last two)
    static const char *const at[] = {"/sys/class/kgsl/kgsl-3d0/gpuclk", "/sys/class/kgsl/kgsl-3d0/devfreq/cur_freq", "/sys/kernel/gpu/gpu_clock", "/sys/class/kgsl/kgsl-3d0/clock_mhz"}; static int use = -1;
    if (use < 0) { use = 4; for (int i = 0; i < 4 && use == 4; i++) if (file_num(at[i]) > 0) use = i; if (use < 4) LOG("the GPU's clock: %s", at[use]); }
    if (use < 4) { double v = (double)file_num(at[use]); g_gmhz += g_gnow = v > 1e5 ? v / 1e6 : v; } g_gtop = file_num("/sys/kernel/gpu/gpu_max_clock"); if (!g_gtop) g_gtop = file_num("/sys/class/kgsl/kgsl-3d0/max_gpuclk") / 1000000; g_glim = file_num("/sys/class/kgsl/kgsl-3d0/thermal_pwrlevel"); g_nclk++;
}
static int up32(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x > y ? 1 : x < y ? -1 : 0; }
typedef struct { uint64_t t, frames, gpu, asked, missed, cpu; } mark;
static void begin(mark *m) { threads_list(); for (int i = 0; i < g_nthr; i++) thr_time(&g_thr[i], &g_thr[i].run, &g_thr[i].wait, NULL); m->t = ns_of(CLOCK_MONOTONIC); m->frames = atomic_load(&g_frames); m->gpu = atomic_load(&g_gpu_ns); m->cpu = ns_of(CLOCK_PROCESS_CPUTIME_ID); dm_ue_heap_counts(&m->asked, &m->missed); memset(g_mhz, 0, sizeof g_mhz); g_gmhz = 0; g_nclk = 0; }
static void tell(const mark *m, int bits) {
    uint64_t t = ns_of(CLOCK_MONOTONIC), n = atomic_load(&g_frames) - m->frames; if (!n || t <= m->t) return;
    static uint32_t l[NLEN]; uint32_t k = n < NLEN ? (uint32_t)n : NLEN; uint64_t end = m->frames + n; for (uint32_t i = 0; i < k; i++) l[i] = g_len[(end - 1 - i) % NLEN]; qsort(l, k, 4, up32);
    char b[900]; b[0] = 0; size_t o = 0; double s = (double)(t - m->t) / 1e9, f = (double)n; struct { double run, wait; int i, cpu; } best[8]; int nb = 0; memset(best, 0, sizeof best);
    for (int i = 0; i < g_nthr; i++) { uint64_t r, w; int c; thr_time(&g_thr[i], &r, &w, &c); if (r < g_thr[i].run || !g_thr[i].run) continue; double dr = (double)(r - g_thr[i].run) / 1e6 / f, dw = w > g_thr[i].wait ? (double)(w - g_thr[i].wait) / 1e6 / f : 0; int j = nb < 8 ? nb++ : 7; if (j == 7 && nb == 8 && best[7].run >= dr) continue;
        while (j > 0 && best[j - 1].run < dr) { best[j] = best[j - 1]; j--; } best[j].run = dr; best[j].wait = dw; best[j].i = i; best[j].cpu = c; }
    for (int i = 0; i < nb && o < sizeof b - 80; i++) { thr *q = &g_thr[best[i].i]; thr_name(q); o += (size_t)snprintf(b + o, sizeof b - o, "%s%s %.1f + %.1f on cpu%d", i ? ", " : "", *q->name ? q->name : "?", best[i].run, best[i].wait, best[i].cpu); }
    char c[300]; size_t z = 0; c[0] = 0; for (int i = 0; i < g_ncpu && g_nclk && z < sizeof c - 12; i++) z += (size_t)snprintf(c + z, sizeof c - z, " %.0f", g_mhz[i] / g_nclk);
    uint64_t asked, missed; dm_ue_heap_counts(&asked, &missed);
    LOG("switches %d, %.1f s: %.1f fps, frames %.1f ms in the middle, 90 of 100 under %.1f, 99 under %.1f; GPU busy %.1f ms a frame; %.0f small allocations a frame, %.0f of them from the system; MHz%s, GPU %.0f (at most %ld, held back %ld steps); all threads %.1f ms a frame; ms a frame on a core + waiting for one: %s", bits, s, f / s, l[k / 2] / 1e3, l[k * 9 / 10] / 1e3, l[(uint64_t)k * 99 / 100] / 1e3, (double)(atomic_load(&g_gpu_ns) - m->gpu) / 1e6 / f, (double)(asked - m->asked) / f, (double)(missed - m->missed) / f, c, g_nclk ? g_gmhz / g_nclk : 0, g_gtop, g_glim, (double)(ns_of(CLOCK_PROCESS_CPUTIME_ID) - m->cpu) / 1e6 / f, b);
}
static long kb_of(const char *b, const char *key) { const char *p = strstr(b, key); return p ? strtol(p + strlen(key), NULL, 10) : 0; }
static void mem_tell(void) {   // once a minute: what the process holds and what the system has left, so that a log of hours shows whether something only grows
    char b[4096], m[4096], t[300]; void vk_tables(char *, size_t); if (!file_read("/proc/self/status", b, sizeof b)) return; file_read("/proc/meminfo", m, sizeof m); vk_tables(t, sizeof t); int fds = -3; DIR *d = opendir("/proc/self/fd"); if (d) { while (readdir(d)) fds++; closedir(d); }
    LOG("memory: %ld MB of its own, %ld MB of files, %ld MB swapped out; the system has %ld MB left; %ld threads, %d open files; %s", (kb_of(b, "RssAnon:") + kb_of(b, "RssShmem:")) >> 10, kb_of(b, "RssFile:") >> 10, kb_of(b, "VmSwap:") >> 10, kb_of(m, "MemAvailable:") >> 10, kb_of(b, "Threads:"), fds, t);
}
void *dm_perf_thread(void *a) {
    (void)a; pthread_setname_np("perf"); setpriority(PRIO_PROCESS, (id_t)gettid(), 10); cores_find(); int k = 0, bits = dm_perf(); mark m; double left = g_nturn ? g_turn_s : g_log_s; int fresh = 1;
    if (g_nturn || bits) LOG("switches %d, %d turns of %.0f s", bits, g_nturn, g_turn_s); threads_list(); place(bits); hints(bits);
    for (;; ) {
        struct timespec w = {0, 500000000}; nanosleep(&w, NULL); left -= 0.5; static int tick; if (++tick % 10 == 2) watch_pick(); if (tick % 120 == 20) mem_tell(); if (g_nturn || (bits & (DM_PERF_TOPCORE | DM_PERF_HINTS | DM_PERF_SPLIT))) { threads_list(); place(bits); hints(bits); }   // threads that came since
        if (!g_nturn && g_log_s <= 0) { if (!bits) return NULL; continue; }
        if (fresh) { if (left <= (g_nturn ? g_turn_s : g_log_s) - 1) { begin(&m); fresh = 0; } } else if (g_nturn || (dm_perf_any() & DM_PERF_FLOOR) || (int)(left * 2) % 10 == 0) clocks();
        if (bits & DM_PERF_FLOOR) {   // by the clock as it is under this floor: only in its own turns
            static floor_st fl; static float was; if (tick % 10 == 3) heat(); int dm_unseen(void); float v = dm_unseen() && was ? was : floor_next(&fl, g_gnow, (double)g_gtop, g_heat >= 2 || g_glim >= 6); atomic_store(&g_floor, (int)v);   // a GPU without the place to draw says nothing about it
            static int said; if (v != was && said < 200) { said++; LOG("the 3D picture may shrink to %.0f %% of 1080p (GPU at %.0f of %ld MHz, thermal status %d, held back %ld steps)", (double)v, g_gnow, g_gtop, g_heat, g_glim); } was = v; }
        if (left > 0) continue;
        if (!fresh) tell(&m, bits);
        left = g_nturn ? g_turn_s : g_log_s; fresh = 1; if (g_nturn) { k = (k + 1) % g_nturn; bits = g_turn[k]; atomic_store(&g_bits, bits); place(bits); hints(bits); }
    }
}
#endif
