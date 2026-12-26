// Where the recording threads are in a long frame (DM_PERF_WHERE=1; off: it has not run on a device yet, pc/where_test.c is for a Linux or the device's shell). On 2026-12-25 the Fold's log had 97 long frames with 3.8 s of a core that none of the counters name, 60 to 430 ms in one: a new place's first frames.
// Each of the two threads has a timer on its own time on a core (1 ms asked for; the system gives its tick, 1 to 4 ms), whose signal notes the place in the code. A frame over 30 ms with much of that in it gets a line: library + place,
// how often; for the system's calls also who called. libp3r.so's places: the NDK's llvm-symbolizer --obj=build/libp3r.so <place>. Nothing runs while a thread waits.
#include <signal.h>
#include <ucontext.h>
#ifdef __aarch64__
#define WHERE_PC(c) (c)->uc_mcontext->__ss.__pc   // compat/apple_compat.h's names for the kernel's frame, as in crash.c
#define WHERE_LR(c) (c)->uc_mcontext->__ss.__lr
#else   // pc/where_test.c
#define WHERE_PC(c) (uint64_t)(c)->uc_mcontext.gregs[REG_RIP]
#define WHERE_LR(c) *(uint64_t *)(c)->uc_mcontext.gregs[REG_RSP]
#endif
enum { NWHERE = 1024 }; typedef struct { _Atomic uint32_t n; uint32_t seen; uint64_t at[NWHERE][2]; int on; } where_t; static where_t g_wh[2];
static void where_sig(int sig, siginfo_t *i, void *u) { (void)sig; where_t *w = i->si_value.sival_ptr; if (w != &g_wh[0] && w != &g_wh[1]) return; const ucontext_t *c = u; uint32_t n = atomic_load_explicit(&w->n, memory_order_relaxed); w->at[n % NWHERE][0] = WHERE_PC(c); w->at[n % NWHERE][1] = WHERE_LR(c); atomic_store_explicit(&w->n, n + 1, memory_order_release); }
static void where_start(int k) {   // the thread itself
    const char *e = getenv("DM_PERF_WHERE"); if (!e || *e != '1' || g_wh[k].on) return; g_wh[k].on = 1; struct sigaction was, a = {.sa_sigaction = where_sig, .sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK};
    if (sigaction(SIGPROF, NULL, &was) || (was.sa_handler != SIG_DFL && was.sa_sigaction != where_sig) || sigaction(SIGPROF, &a, NULL)) { LOG("where: the signal is taken"); return; }
    sigset_t s; sigemptyset(&s); sigaddset(&s, SIGPROF); pthread_sigmask(SIG_UNBLOCK, &s, NULL); struct sigevent ev = {.sigev_notify = SIGEV_THREAD_ID, .sigev_signo = SIGPROF}; ev.sigev_value.sival_ptr = &g_wh[k]; ev.sigev_notify_thread_id = gettid();
    timer_t t; struct itimerspec it = {{0, 1000000}, {0, 1000000}}; if (timer_create(CLOCK_THREAD_CPUTIME_ID, &ev, &t) || timer_settime(t, 0, &it, NULL)) LOG("where: no timer (%d)", errno); else if (!k) LOG("where: long frames say where they are (DM_PERF_WHERE)");
}
static size_t where_tell(where_t *w, char *b, size_t n) {   // what came since the last frame, the most frequent first
    uint32_t end = atomic_load_explicit(&w->n, memory_order_acquire), k = end - w->seen; if (k > NWHERE) k = NWHERE; struct { const char *lib, *fn, *lib2; uint64_t at, at2; int c; } g[48]; int ng = 0; size_t o = 0;
    for (uint32_t i = end - k; i != end; i++) {
        Dl_info d = {0}, r = {0}; uint64_t pc = w->at[i % NWHERE][0], lr = w->at[i % NWHERE][1]; const char *lib = "?", *lib2 = NULL; uint64_t at = pc, at2 = 0;
        if (dladdr((void *)pc, &d) && d.dli_fname) { const char *q = strrchr(d.dli_fname, '/'); lib = q ? q + 1 : d.dli_fname; at = pc - (uint64_t)d.dli_fbase; } int sys = !strncmp(lib, "libc.so", 7); const char *fn = sys ? d.dli_sname : NULL; at &= ~0x3full;
        if (sys && dladdr((void *)lr, &r) && r.dli_fname) { const char *q = strrchr(r.dli_fname, '/'); lib2 = q ? q + 1 : r.dli_fname; at2 = (lr - (uint64_t)r.dli_fbase) & ~0x3full; }
        int j = 0; while (j < ng && !(g[j].lib == lib && g[j].lib2 == lib2 && g[j].at2 == at2 && (fn && g[j].fn == fn ? 1 : g[j].at == at))) j++;
        if (j == ng) { if (ng == 48) continue; ng++; g[j].lib = lib; g[j].fn = fn; g[j].lib2 = lib2; g[j].at = at; g[j].at2 = at2; g[j].c = 0; } g[j].c++;
    }
    for (int m = 0; m < 10 && o < n; m++) { int j = 0; for (int i = 1; i < ng; i++) if (g[i].c > g[j].c) j = i; if (!ng || !g[j].c) break; o += (size_t)snprintf(b + o, n - o, "%s%s%s", m ? ", " : "", g[j].lib, g[j].fn ? " " : ""); if (o < n) o += g[j].fn ? (size_t)snprintf(b + o, n - o, "%s", g[j].fn) : (size_t)snprintf(b + o, n - o, "+%#llx", (unsigned long long)g[j].at);
        if (g[j].lib2 && o < n) o += (size_t)snprintf(b + o, n - o, " from %s+%#llx", g[j].lib2, (unsigned long long)g[j].at2); if (o < n) o += (size_t)snprintf(b + o, n - o, " x%d", g[j].c); g[j].c = 0; }
    return o < n ? o : n - 1;
}
static void where_frame(uint64_t f, double ms) {   // the recording thread, at every present
    static int told; uint32_t k[2]; for (int i = 0; i < 2; i++) k[i] = atomic_load_explicit(&g_wh[i].n, memory_order_acquire) - g_wh[i].seen;
    if (ms > 30 && ms < 5000 && f > 300 && told < 120 && (k[0] >= 5 || k[1] >= 5)) { static char a[1200], b[1200]; a[0] = b[0] = 0; where_tell(&g_wh[0], a, sizeof a); where_tell(&g_wh[1], b, sizeof b); told++; LOG("where: frame %llu, %.1f ms: recording, %u looks: %s; the driver's thread, %u looks: %s", (unsigned long long)f, ms, k[0], a, k[1], b); }
    for (int i = 0; i < 2; i++) g_wh[i].seen += k[i];
}
