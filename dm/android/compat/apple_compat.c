
// What apple_compat.h, dispatch_compat.h and cf_compat.h declare, on bionic.
#include "apple_compat.h"
#include <sys/xattr.h>
#include "CommonCrypto/CommonDigest.h"
#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <ucontext.h>
#include <linux/futex.h>
#include <linux/falloc.h>
#include <sys/syscall.h>
#include <sys/system_properties.h>
#include <sys/prctl.h>
#include <sched.h>
#include <dirent.h>
#undef mmap
#undef sysconf
#undef mincore
#undef fcntl
#undef getpagesize
#undef getxattr
#undef setxattr
#undef removexattr
#undef statfs
#undef fstatfs
#undef ucontext_t

long compat_sysconf(int n) { return n == _SC_PAGESIZE || n == _SC_PAGE_SIZE ? DM_PAGE : sysconf(n); }
void *compat_mmap(void *a, size_t len, int prot, int fl, int fd, off_t off) {
    if (fl & MAP_ANONYMOUS) fd = -1;
    if (a || (fl & MAP_FIXED) || len < DM_PAGE) return mmap(a, len, prot, fl, fd, off);
    // the kernel places this one: take a page more than asked and keep the aligned part
    size_t n = (len + 4095) & ~(size_t)4095; uint8_t *r = mmap(0, n + DM_PAGE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); if (r == MAP_FAILED) return r;
    uint8_t *p = (uint8_t *)(((uintptr_t)r + DM_PAGE - 1) & ~(uintptr_t)(DM_PAGE - 1)); int e;
    if (mmap(p, len, prot, (fl & ~MAP_FIXED_NOREPLACE) | MAP_FIXED | ((fl & MAP_ANONYMOUS) ? MAP_NORESERVE : 0), fd, off) == MAP_FAILED) { e = errno; munmap(r, n + DM_PAGE); errno = e; return MAP_FAILED; }
    if (p > r) munmap(r, (size_t)(p - r));
    if (r + DM_PAGE > p) munmap(p + n, (size_t)(r + DM_PAGE - p));
    return p;
}
int compat_mincore(const void *addr, size_t len, char *vec) {
    unsigned char v[1024]; uintptr_t a = (uintptr_t)addr & ~(uintptr_t)(DM_PAGE - 1); size_t pages = (len + DM_PAGE - 1) / DM_PAGE;
    for (size_t i = 0; i < pages; i += 256) { size_t k = pages - i < 256 ? pages - i : 256; if (mincore((void *)(a + i * DM_PAGE), k * DM_PAGE, v)) return -1;
        for (size_t j = 0; j < k; j++) vec[i + j] = (v[j * 4] | v[j * 4 + 1] | v[j * 4 + 2] | v[j * 4 + 3]) & 1 ? MINCORE_INCORE | MINCORE_MODIFIED : 0; }
    return 0;
}

// ---- memory
kern_return_t vm_read_overwrite(vm_map_t t, vm_address_t a, vm_size_t n, vm_address_t to, vm_size_t *got) {
    (void)t; struct iovec l = { (void *)to, n }, r = { (void *)a, n }; ssize_t k = process_vm_readv(getpid(), &l, 1, &r, 1, 0);
    if (got) *got = k < 0 ? 0 : (vm_size_t)k;
    return k == (ssize_t)n ? KERN_SUCCESS : KERN_INVALID_ADDRESS;
}
kern_return_t vm_write(vm_map_t t, vm_address_t a, vm_offset_t from, mach_msg_type_number_t n) { (void)t; struct iovec l = { (void *)from, n }, r = { (void *)a, n }; return process_vm_writev(getpid(), &l, 1, &r, 1, 0) == (ssize_t)n ? 0 : KERN_INVALID_ADDRESS; }
kern_return_t vm_allocate(vm_map_t t, vm_address_t *a, vm_size_t n, int fl) { (void)t; void *p = compat_mmap(fl & VM_FLAGS_ANYWHERE ? 0 : (void *)*a, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | (fl & VM_FLAGS_ANYWHERE ? 0 : MAP_FIXED), -1, 0); if (p == MAP_FAILED) return KERN_FAILURE; *a = (vm_address_t)p; return 0; }
typedef struct { uintptr_t lo, hi; int prot, shared; uint64_t off; } vma_t;
// The mapping that holds a, or the next one above it
static int vma_at(uintptr_t a, vma_t *o) {
    FILE *f = fopen("/proc/self/maps", "re"); if (!f) return 0; char l[512]; int ok = 0;
    while (fgets(l, sizeof l, f)) { unsigned long lo, hi, off; char p[8]; if (sscanf(l, "%lx-%lx %7s %lx", &lo, &hi, p, &off) != 4 || hi <= a) continue;
        *o = (vma_t){ lo, hi, (p[0] == 'r' ? 1 : 0) | (p[1] == 'w' ? 2 : 0) | (p[2] == 'x' ? 4 : 0), p[3] == 's', off }; ok = 1; break; }
    fclose(f); return ok;
}
kern_return_t vm_remap(vm_map_t t, vm_address_t *to, vm_size_t n, vm_address_t mask, int fl, vm_map_t st, vm_address_t from, boolean_t copy, vm_prot_t *cur, vm_prot_t *max, vm_inherit_t inh) {
    (void)t; (void)mask; (void)st; (void)inh; vma_t v; n = (n + 4095) & ~(vm_size_t)4095; if (!n) return KERN_INVALID_ARGUMENT;
    uint8_t *dst = fl & VM_FLAGS_ANYWHERE ? compat_mmap(0, n, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0) : (uint8_t *)*to; if (dst == MAP_FAILED) return KERN_FAILURE;
    int prot = 7;
    for (uintptr_t a = from; a < from + n;) {   // piece by piece: mremap takes one mapping at a time
        if (!vma_at(a, &v) || v.lo > a) return KERN_INVALID_ADDRESS;
        size_t k = (v.hi < from + n ? v.hi : from + n) - a; uint8_t *d = dst + (a - from); prot &= v.prot;
        if (copy) { if (mmap(d, k, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) return KERN_FAILURE; memcpy(d, (void *)a, k); if (mprotect(d, k, v.prot)) return KERN_FAILURE; }
        else if (!v.shared) return KERN_PROTECTION_FAILURE;   // private pages have no second mapping on Linux
        else if (mremap((void *)a, 0, k, MREMAP_MAYMOVE | MREMAP_FIXED, d) == MAP_FAILED) return KERN_FAILURE;
        a += k;
    }
    *to = (vm_address_t)dst; if (cur) *cur = prot; if (max) *max = 7; return 0;
}
kern_return_t vm_region_64(vm_map_t t, vm_address_t *a, vm_size_t *n, int fl, vm_region_info_t info, mach_msg_type_number_t *cnt, mach_port_t *obj) {
    (void)t; (void)cnt; vma_t v; if (!vma_at(*a, &v)) return KERN_INVALID_ADDRESS; *a = v.lo; *n = v.hi - v.lo; if (obj) *obj = 0;
    if (fl == VM_REGION_BASIC_INFO_64) { vm_region_basic_info_data_64_t *b = info; memset(b, 0, sizeof *b); b->protection = v.prot; b->max_protection = 7; b->shared = v.shared; b->offset = v.off; }
    else { vm_region_extended_info_data_t *b = info; memset(b, 0, sizeof *b); b->protection = v.prot; }
    return 0;
}
kern_return_t vm_region_recurse_64(vm_map_t t, vm_address_t *a, vm_size_t *n, natural_t *depth, vm_region_recurse_info_t info, mach_msg_type_number_t *cnt) {
    (void)t; (void)cnt; (void)depth; vma_t v; if (!vma_at(*a, &v)) return KERN_INVALID_ADDRESS; *a = v.lo; *n = v.hi - v.lo;
    vm_region_submap_info_data_64_t *b = (void *)info; memset(b, 0, sizeof *b); b->protection = v.prot; b->max_protection = 7; b->offset = v.off; return 0;
}

// ---- time
uint64_t mach_absolute_time(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC); }
kern_return_t mach_wait_until(uint64_t d) { struct timespec t = { (time_t)(d / 1000000000ull), (long)(d % 1000000000ull) }; while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, 0) == EINTR) {} return 0; }

// ---- threads
int compat_setname(const char *n) { char b[16]; strlcpy(b, n ? n : "", sizeof b); return prctl(PR_SET_NAME, b) ? errno : 0; }
int compat_getname(pthread_t t, char *b, size_t n) { char p[64]; snprintf(p, sizeof p, "/proc/self/task/%d/comm", pthread_gettid_np(t)); int fd = open(p, O_RDONLY | O_CLOEXEC); ssize_t k = fd < 0 ? -1 : read(fd, b, n - 1); if (fd >= 0) close(fd); if (k < 0) k = 0; if (k && b[k - 1] == '\n') k--; b[k] = 0; return 0; }
int pthread_cond_timedwait_relative_np(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *r) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); t.tv_sec += r->tv_sec; t.tv_nsec += r->tv_nsec; if (t.tv_nsec >= 1000000000) { t.tv_nsec -= 1000000000; t.tv_sec++; }
    return pthread_cond_clockwait(c, m, CLOCK_MONOTONIC, &t);
}
static void stack_of(pthread_t t, void **lo, size_t *n) { pthread_attr_t a; *lo = 0; *n = 0; if (pthread_getattr_np(t, &a)) return; pthread_attr_getstack(&a, lo, n); pthread_attr_destroy(&a); }
void *pthread_get_stackaddr_np(pthread_t t) { void *l; size_t n; stack_of(t, &l, &n); return (uint8_t *)l + n; }
size_t pthread_get_stacksize_np(pthread_t t) { void *l; size_t n; stack_of(t, &l, &n); return n; }
static int nice_of(qos_class_t q) { return q >= QOS_CLASS_USER_INTERACTIVE ? -4 : q >= QOS_CLASS_USER_INITIATED ? -2 : q == QOS_CLASS_UTILITY ? 5 : q == QOS_CLASS_BACKGROUND ? 10 : 0; }
static __thread qos_class_t t_qos;
int pthread_set_qos_class_self_np(qos_class_t q, int rel) { (void)rel; t_qos = q; setpriority(PRIO_PROCESS, (id_t)gettid(), nice_of(q)); return 0; }
int pthread_attr_set_qos_class_np(pthread_attr_t *a, qos_class_t q, int rel) { (void)a; (void)q; (void)rel; return 0; }
int pthread_get_qos_class_np(pthread_t t, qos_class_t *q, int *rel) { *q = pthread_equal(t, pthread_self()) ? t_qos : QOS_CLASS_UNSPECIFIED; if (rel) *rel = 0; return 0; }
kern_return_t thread_info(thread_act_t t, unsigned fl, thread_info_t out, mach_msg_type_number_t *n) {
    (void)n; if (fl == THREAD_IDENTIFIER_INFO) { thread_identifier_info_data_t *i = out; memset(i, 0, sizeof *i); i->thread_id = t; return 0; }
    char p[64], b[1024]; snprintf(p, sizeof p, "/proc/self/task/%u/stat", t); int fd = open(p, O_RDONLY | O_CLOEXEC); ssize_t k = fd < 0 ? -1 : read(fd, b, sizeof b - 1); if (fd >= 0) close(fd); if (k <= 0) return KERN_FAILURE; b[k] = 0;
    char *c = strrchr(b, ')'), st = 0; unsigned long u = 0, s = 0; if (!c || sscanf(c + 1, " %c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &st, &u, &s) != 3) return KERN_FAILURE;
    long hz = sysconf(_SC_CLK_TCK); int run = st == 'R' ? TH_STATE_RUNNING : TH_STATE_WAITING;
    if (fl == THREAD_BASIC_INFO) { thread_basic_info_data_t *i = out; memset(i, 0, sizeof *i); i->user_time = (time_value_t){ (int)(u / hz), (int)(u % hz * 1000000 / hz) }; i->system_time = (time_value_t){ (int)(s / hz), (int)(s % hz * 1000000 / hz) }; i->run_state = run; return 0; }
    if (fl == THREAD_EXTENDED_INFO) { thread_extended_info_data_t *i = out; memset(i, 0, sizeof *i); i->pth_user_time = u * 1000000000ull / hz; i->pth_system_time = s * 1000000000ull / hz; i->pth_run_state = run; return 0; }
    return KERN_FAILURE;
}
kern_return_t task_threads(task_t t, thread_act_array_t *list, mach_msg_type_number_t *n) {
    (void)t; DIR *d = opendir("/proc/self/task"); if (!d) return KERN_FAILURE; unsigned c = 0, cap = 256; mach_port_t *l = compat_mmap(0, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); (void)cap;   // the caller frees it with vm_deallocate
    for (struct dirent *e; (e = readdir(d));) if (*e->d_name != '.' && c < (1 << 18)) l[c++] = (mach_port_t)atoi(e->d_name);
    closedir(d); *list = l; *n = c; return 0;
}
// thread_suspend: the target's signal handler copies its registers out and waits there. One thread at a time, which is how the dumps and probes use it
#define SIG_SUSPEND (SIGRTMIN + 6)
static pthread_mutex_t g_susp_mu = PTHREAD_MUTEX_INITIALIZER; static struct { _Atomic uint32_t tid, stopped, go; arm_thread_state64_t st; } g_susp;
static long futex(void *a, int op, uint32_t v, const struct timespec *t) { return syscall(SYS_futex, a, op | FUTEX_PRIVATE_FLAG, v, t, 0, FUTEX_BITSET_MATCH_ANY); }
static void on_suspend(int s, siginfo_t *i, void *uc) {
    (void)s; (void)i; int e = errno; const struct sigcontext *m = &((struct ucontext *)uc)->uc_mcontext; if (g_susp.tid != (uint32_t)gettid()) return;
    memcpy(g_susp.st.__x, m->regs, sizeof g_susp.st.__x); g_susp.st.__fp = m->regs[29]; g_susp.st.__lr = m->regs[30]; g_susp.st.__sp = m->sp; g_susp.st.__pc = m->pc; g_susp.st.__cpsr = (uint32_t)m->pstate;
    g_susp.stopped = 1; futex((void *)&g_susp.stopped, FUTEX_WAKE, 1, 0); while (!g_susp.go) futex((void *)&g_susp.go, FUTEX_WAIT, 0, 0);
    g_susp.tid = 0; futex((void *)&g_susp.tid, FUTEX_WAKE, 1, 0); errno = e;
}
kern_return_t thread_suspend(thread_act_t t) {
    static _Atomic int set; if (!atomic_exchange(&set, 1)) { struct sigaction a = { .sa_sigaction = on_suspend, .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART }; sigaction(SIG_SUSPEND, &a, 0); }
    if (t == (thread_act_t)gettid()) return KERN_FAILURE;
    pthread_mutex_lock(&g_susp_mu); g_susp.stopped = g_susp.go = 0; g_susp.tid = t; if (syscall(SYS_tgkill, getpid(), t, SIG_SUSPEND)) { g_susp.tid = 0; pthread_mutex_unlock(&g_susp_mu); return KERN_FAILURE; }
    struct timespec w = { 0, 20000000 }; for (int i = 0; i < 50 && !g_susp.stopped; i++) futex((void *)&g_susp.stopped, FUTEX_WAIT, 0, &w);
    if (g_susp.stopped) return 0;
    g_susp.go = 1; g_susp.tid = 0; pthread_mutex_unlock(&g_susp_mu); return KERN_FAILURE;
}
kern_return_t thread_resume(thread_act_t t) { if (g_susp.tid != t) return KERN_FAILURE; g_susp.go = 1; futex((void *)&g_susp.go, FUTEX_WAKE, 1, 0); while (g_susp.tid) futex((void *)&g_susp.tid, FUTEX_WAIT, t, 0); pthread_mutex_unlock(&g_susp_mu); return 0; }
kern_return_t thread_get_state(thread_act_t t, int fl, thread_state_t st, mach_msg_type_number_t *n) { (void)n; if (fl != ARM_THREAD_STATE64 || g_susp.tid != t || !g_susp.stopped) return KERN_FAILURE; memcpy(st, &g_susp.st, sizeof g_susp.st); return 0; }
static uint64_t proc_kb(const char *file, const char *key) { FILE *f = fopen(file, "re"); char l[256]; uint64_t v = 0; size_t n = strlen(key); if (!f) return 0; while (fgets(l, sizeof l, f)) if (!strncmp(l, key, n)) { v = strtoull(l + n, 0, 10); break; } fclose(f); return v * 1024; }
kern_return_t task_info(task_t t, unsigned fl, task_info_t out, mach_msg_type_number_t *n) {
    (void)t; (void)n; if (fl != TASK_VM_INFO) return KERN_FAILURE; task_vm_info_data_t *v = out; memset(v, 0, sizeof *v); const char *s = "/proc/self/status";
    v->virtual_size = proc_kb(s, "VmSize:"); v->resident_size = proc_kb(s, "VmRSS:"); v->internal = proc_kb(s, "RssAnon:") + proc_kb(s, "RssShmem:"); v->external = proc_kb(s, "RssFile:"); v->compressed = proc_kb(s, "VmSwap:"); v->phys_footprint = v->internal + v->compressed; v->page_size = DM_PAGE; v->limit_bytes_remaining = proc_kb("/proc/meminfo", "MemAvailable:"); return 0;
}
size_t os_proc_available_memory(void) { return proc_kb("/proc/meminfo", "MemAvailable:"); }
int proc_pid_rusage(int pid, int fl, rusage_info_t *out) { (void)pid; memset(out, 0, fl == RUSAGE_INFO_V6 ? sizeof(struct rusage_info_v6) : sizeof(struct rusage_info_v4)); struct rusage_info_v4 *r = (void *)out; struct rusage u; getrusage(RUSAGE_SELF, &u); r->ri_user_time = u.ru_utime.tv_sec * 1000000000ull + u.ru_utime.tv_usec * 1000ull; r->ri_system_time = u.ru_stime.tv_sec * 1000000000ull + u.ru_stime.tv_usec * 1000ull; r->ri_phys_footprint = proc_kb("/proc/self/status", "VmRSS:"); r->ri_lifetime_max_phys_footprint = proc_kb("/proc/self/status", "VmHWM:"); return 0; }

// ---- locks
void os_unfair_lock_lock(os_unfair_lock_t l) { uint32_t z = 0; if (atomic_compare_exchange_strong_explicit(&l->v, &z, 1, memory_order_acquire, memory_order_relaxed)) return; while (atomic_exchange_explicit(&l->v, 2, memory_order_acquire)) futex((void *)&l->v, FUTEX_WAIT, 2, 0); }
bool os_unfair_lock_trylock(os_unfair_lock_t l) { uint32_t z = 0; return atomic_compare_exchange_strong_explicit(&l->v, &z, 1, memory_order_acquire, memory_order_relaxed); }
void os_unfair_lock_unlock(os_unfair_lock_t l) { if (atomic_exchange_explicit(&l->v, 0, memory_order_release) == 2) futex((void *)&l->v, FUTEX_WAKE, 1, 0); }
int os_sync_wait_on_address_with_timeout(void *a, uint64_t v, size_t n, uint32_t f, uint32_t c, uint64_t ns) { (void)f; (void)c; if (n != 4) { errno = EINVAL; return -1; } struct timespec t = { (time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull) }; return syscall(SYS_futex, a, FUTEX_WAIT_PRIVATE, (uint32_t)v, &t, 0, 0) ? (errno == EAGAIN ? 0 : -1) : 0; }
int os_sync_wait_on_address_with_deadline(void *a, uint64_t v, size_t n, uint32_t f, uint32_t c, uint64_t d) { uint64_t now = mach_absolute_time(); if (d <= now) { errno = ETIMEDOUT; return -1; } return os_sync_wait_on_address_with_timeout(a, v, n, f, c, d - now); }
int os_sync_wait_on_address(void *a, uint64_t v, size_t n, uint32_t f) { (void)f; if (n != 4) { errno = EINVAL; return -1; } return syscall(SYS_futex, a, FUTEX_WAIT_PRIVATE, (uint32_t)v, 0, 0, 0) && errno != EAGAIN ? -1 : 0; }
int os_sync_wake_by_address_any(void *a, size_t n, uint32_t f) { (void)n; (void)f; return syscall(SYS_futex, a, FUTEX_WAKE_PRIVATE, 1, 0, 0, 0) > 0 ? 0 : -1; }
int os_sync_wake_by_address_all(void *a, size_t n, uint32_t f) { (void)n; (void)f; return syscall(SYS_futex, a, FUTEX_WAKE_PRIVATE, 0x7fffffff, 0, 0, 0) > 0 ? 0 : -1; }

// ---- heap, files, process
void malloc_zone_statistics(malloc_zone_t *z, malloc_statistics_t *s) { (void)z; struct mallinfo m = mallinfo(); memset(s, 0, sizeof *s); s->size_in_use = m.uordblks; s->size_allocated = m.arena + m.hblkhd; }
void memset_pattern4(void *b, const void *p, size_t n) { for (size_t i = 0; i < n; i += 4) memcpy((uint8_t *)b + i, p, n - i < 4 ? n - i : 4); }
void memset_pattern16(void *b, const void *p, size_t n) { for (size_t i = 0; i < n; i += 16) memcpy((uint8_t *)b + i, p, n - i < 16 ? n - i : 16); }
// clonefile: a copy of a file or of a whole tree, made in full or not at all, the target absent before. The host clones save folders with it, a few MB. Flushed to storage, because a save's commit
// swaps the copy in right after
static int copy_attrs(const char *a, const char *b) {
    char names[2048], v[2048]; ssize_t n = llistxattr(a, names, sizeof names); if (n < 0) return errno == ENOTSUP ? 0 : -1;
    for (char *k = names; k < names + n; k += strlen(k) + 1) { if (strncmp(k, "user.", 5)) continue; ssize_t z = lgetxattr(a, k, v, sizeof v); if (z < 0 || lsetxattr(b, k, v, (size_t)z, 0)) return -1; }
    return 0;
}
static int copy_node(const char *a, const char *b) {
    struct stat st; if (lstat(a, &st)) return -1; int r = 0, fd = -1; char x[PATH_MAX], y[PATH_MAX];
    if (S_ISLNK(st.st_mode)) { ssize_t n = readlink(a, x, sizeof x - 1); if (n < 0) return -1; x[n] = 0; return symlink(x, b); }
    if (S_ISDIR(st.st_mode)) {
        if (mkdir(b, 0700)) return -1;
        DIR *d = opendir(a); if (!d) return -1;
        for (;;) {
            errno = 0; struct dirent *e = readdir(d); if (!e) { if (errno) r = -1; break; }
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            if ((size_t)snprintf(x, sizeof x, "%s/%s", a, e->d_name) >= sizeof x || (size_t)snprintf(y, sizeof y, "%s/%s", b, e->d_name) >= sizeof y) { errno = ENAMETOOLONG; r = -1; break; }
            if ((r = copy_node(x, y))) break;
        }
        int e = errno; closedir(d); errno = e; if (r || (fd = open(b, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) < 0) return -1;
    } else if (S_ISREG(st.st_mode)) {
        int in = open(a, O_RDONLY | O_CLOEXEC); if (in < 0) return -1;
        if ((fd = open(b, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)) < 0) { int e = errno; close(in); errno = e; return -1; }
        char buf[16384];
        for (ssize_t n; !r && (n = read(in, buf, sizeof buf)) != 0;) { if (n < 0) { if (errno == EINTR) continue; r = -1; break; } for (ssize_t w = 0, k; w < n; w += k) if ((k = write(fd, buf + w, (size_t)(n - w))) < 0) { if (errno == EINTR) { k = 0; continue; } r = -1; break; } }
        int e = errno; close(in); errno = e;
    } else { errno = ENOTSUP; return -1; }
    struct timespec t[2] = { st.st_atim, st.st_mtim };
    if (!r && (copy_attrs(a, b) || fchmod(fd, st.st_mode & 07777) || futimens(fd, t) || fsync(fd))) r = -1;
    int e = errno; if (close(fd) && !r) { e = errno; r = -1; } errno = e; return r;
}
static void drop_node(const char *p) { struct stat st; if (lstat(p, &st)) return; if (!S_ISDIR(st.st_mode)) { unlink(p); return; } DIR *d = opendir(p); char x[PATH_MAX]; if (d) { for (struct dirent *e; (e = readdir(d));) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && (size_t)snprintf(x, sizeof x, "%s/%s", p, e->d_name) < sizeof x) drop_node(x); closedir(d); } rmdir(p); }
int clonefile(const char *a, const char *b, int f) {
    (void)f; struct stat st; if (!lstat(b, &st)) { errno = EEXIST; return -1; } if (errno != ENOENT) return -1;
    if (!copy_node(a, b)) return 0;
    int e = errno; drop_node(b); errno = e; return -1;
}
int clonefileat(int x, const char *a, int y, const char *b, int f) { if ((x != AT_FDCWD && *a != '/') || (y != AT_FDCWD && *b != '/')) { errno = ENOTSUP; return -1; } return clonefile(a, b, f); }
int fclonefileat(int x, int y, const char *b, int f) { (void)x; (void)y; (void)b; (void)f; errno = ENOTSUP; return -1; }
int compat_fcntl(int fd, int cmd, ...) {
    va_list ap; va_start(ap, cmd); void *p = va_arg(ap, void *); va_end(ap);
    switch (cmd) {
    case F_PUNCHHOLE: { fpunchhole_t *h = p; return fallocate(fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, h->fp_offset, h->fp_length); }
    case F_FULLFSYNC: case F_BARRIERFSYNC: return fsync(fd);
    case F_NOCACHE: return 0;
    case F_RDAHEAD: return posix_fadvise(fd, 0, 0, p ? POSIX_FADV_NORMAL : POSIX_FADV_RANDOM) ? -1 : 0;
    case F_RDADVISE: { struct radvisory *r = p; return posix_fadvise(fd, r->ra_offset, r->ra_count, POSIX_FADV_WILLNEED) ? -1 : 0; }
    case F_GETPATH: { char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd); ssize_t n = readlink(l, p, 1023); if (n < 0) return -1; ((char *)p)[n] = 0; return 0; }
    case F_SETPROTECTIONCLASS: case F_GETPROTECTIONCLASS: case F_PREALLOCATE: errno = ENOTSUP; return -1;
    }
    return fcntl(fd, cmd, p);
}
int renameatx_np(int fa, const char *a, int fb, const char *b, unsigned f) { return (int)syscall(SYS_renameat2, fa, a, fb, b, (f & RENAME_SWAP ? 2u : 0) | (f & RENAME_EXCL ? 1u : 0)); }
int renamex_np(const char *a, const char *b, unsigned f) { return renameatx_np(AT_FDCWD, a, AT_FDCWD, b, f); }
extern char **environ; char ***compat_environ(void) { return &environ; }
static char *g_args[65]; static int g_nargs;
static void args_load(void) { static char b[4096]; if (g_nargs) return; int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC); ssize_t n = fd < 0 ? 0 : read(fd, b, sizeof b - 1); if (fd >= 0) close(fd); for (ssize_t i = 0; i < n && g_nargs < 64; i += (ssize_t)strlen(b + i) + 1) g_args[g_nargs++] = b + i; }
char ***compat_argv(void) { static char **p = g_args; args_load(); return &p; }
int *compat_argc(void) { args_load(); return &g_nargs; }
int _NSGetExecutablePath(char *b, uint32_t *n) { ssize_t k = readlink("/proc/self/exe", b, *n - 1); if (k < 0) return -1; b[k] = 0; return 0; }
int sysctlbyname(const char *name, void *out, size_t *n, void *in, size_t inn) {
    (void)in; (void)inn; uint64_t v;
    if (!strcmp(name, "hw.memsize")) v = (uint64_t)sysconf(_SC_PHYS_PAGES) * 4096;
    else if (!strcmp(name, "hw.ncpu") || !strcmp(name, "hw.logicalcpu") || !strcmp(name, "hw.physicalcpu")) v = (uint64_t)sysconf(_SC_NPROCESSORS_CONF);
    else if (!strcmp(name, "hw.model") || !strcmp(name, "hw.machine") || !strcmp(name, "machdep.cpu.brand_string")) { char m[PROP_VALUE_MAX] = ""; __system_property_get("ro.product.model", m); size_t k = strlen(m) + 1; if (out) { if (*n < k) return -1; memcpy(out, m, k); } *n = k; return 0; }
    else { errno = ENOENT; return -1; }
    if (out) { if (*n == 4) { uint32_t w = (uint32_t)v; memcpy(out, &w, 4); } else { memcpy(out, &v, 8); *n = 8; } } return 0;
}
CFStringRef CFStringCreateWithCString(CFAllocatorRef a, const char *s, CFStringEncoding e) { (void)a; (void)e; return strdup(s); }
CFTimeZoneRef CFTimeZoneCopySystem(void) { static char z[PROP_VALUE_MAX]; return __system_property_get("persist.sys.timezone", z) > 0 ? z : 0; }

// ---- registration sections (build.py turns "__DATA,swhle" into swhle)
const struct mach_header_64 compat_image = { 0 };
#define SECT(s) extern const uint8_t __start_##s[] __attribute__((weak, visibility("hidden"))), __stop_##s[] __attribute__((weak, visibility("hidden")));
SECT(swhle) SECT(swforce) SECT(swsf) SECT(swnvn)
uint8_t *getsectiondata(const struct mach_header_64 *mh, const char *seg, const char *sect, unsigned long *n) {
    (void)mh; (void)seg;
#define S(s) if (!strcmp(sect, #s)) { *n = (unsigned long)(__stop_##s - __start_##s); return *n ? (uint8_t *)__start_##s : 0; }
    S(swhle) S(swforce) S(swsf) S(swnvn)
    *n = 0; return 0;
}

// ---- dispatch
struct job { struct job *next; dispatch_function_t f; void *ctx; };
struct compat_dispatch { int kind; _Atomic int ref; pthread_mutex_t mu; pthread_cond_t cv; struct job *head, **tail; int serial, idle, threads; intptr_t sem; const void *type; uintptr_t handle; dispatch_queue_t q; void *ctx; dispatch_function_t f; uint64_t start, interval; int cancelled; int armed; };
struct compat_source_type { int signal; }; const struct compat_source_type compat_source_timer = { 0 }, compat_source_signal = { 1 };
enum { Q = 1, SEM, SRC };
static struct compat_dispatch *dnew(int kind) { struct compat_dispatch *o = calloc(1, sizeof *o); o->kind = kind; o->ref = 1; pthread_mutex_init(&o->mu, 0); pthread_cond_init(&o->cv, 0); o->tail = &o->head; return o; }
static void spawn(void *(*fn)(void *), void *a) { pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED); pthread_attr_setstacksize(&at, 1 << 20); pthread_t t; if (pthread_create(&t, &at, fn, a)) abort(); pthread_attr_destroy(&at); }
static void *q_thread(void *a) {
    struct compat_dispatch *q = a; prctl(PR_SET_NAME, q->serial ? "dispatch-serial" : "dispatch"); pthread_mutex_lock(&q->mu);
    for (;;) {
        while (!q->head) { q->idle++; struct timespec w = { 5, 0 }; int r = pthread_cond_timedwait_relative_np(&q->cv, &q->mu, &w); q->idle--; if (r == ETIMEDOUT && !q->head) { q->threads--; pthread_mutex_unlock(&q->mu); return 0; } }
        struct job *j = q->head; if (!(q->head = j->next)) q->tail = &q->head; pthread_mutex_unlock(&q->mu); j->f(j->ctx); free(j); pthread_mutex_lock(&q->mu);
    }
}
dispatch_queue_t dispatch_queue_create(const char *l, dispatch_queue_attr_t at) { (void)l; (void)at; dispatch_queue_t q = dnew(Q); q->serial = 1; return q; }
dispatch_queue_t dispatch_get_global_queue(long id, unsigned long f) { (void)id; (void)f; static dispatch_queue_t q; static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; pthread_mutex_lock(&m); if (!q) q = dnew(Q); pthread_mutex_unlock(&m); return q; }
dispatch_queue_t dispatch_get_main_queue(void) { static dispatch_queue_t q; static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; pthread_mutex_lock(&m); if (!q) q = dispatch_queue_create("main", 0); pthread_mutex_unlock(&m); return q; }
void dispatch_async_f(dispatch_queue_t q, void *ctx, dispatch_function_t f) { struct job *j = malloc(sizeof *j); *j = (struct job){ 0, f, ctx }; pthread_mutex_lock(&q->mu); *q->tail = j; q->tail = &j->next; int make = q->serial ? !q->threads : !q->idle && q->threads < 64; if (make) q->threads++; pthread_cond_signal(&q->cv); pthread_mutex_unlock(&q->mu); if (make) spawn(q_thread, q); }
struct sync { dispatch_function_t f; void *ctx; dispatch_semaphore_t s; }; static void sync_run(void *a) { struct sync *s = a; s->f(s->ctx); dispatch_semaphore_signal(s->s); }
void dispatch_sync_f(dispatch_queue_t q, void *ctx, dispatch_function_t f) { struct sync s = { f, ctx, dispatch_semaphore_create(0) }; dispatch_async_f(q, &s, sync_run); dispatch_semaphore_wait(s.s, DISPATCH_TIME_FOREVER); dispatch_release(s.s); }
struct later { uint64_t at; dispatch_queue_t q; void *ctx; dispatch_function_t f; }; static void *later_thread(void *a) { struct later l = *(struct later *)a; free(a); mach_wait_until(l.at); dispatch_async_f(l.q, l.ctx, l.f); return 0; }
void dispatch_after_f(dispatch_time_t at, dispatch_queue_t q, void *ctx, dispatch_function_t f) { if (at == DISPATCH_TIME_FOREVER) return; struct later *l = malloc(sizeof *l); *l = (struct later){ at, q, ctx, f }; spawn(later_thread, l); }
dispatch_time_t dispatch_time(dispatch_time_t b, int64_t ns) { if (b == DISPATCH_TIME_FOREVER) return b; return (b ? b : mach_absolute_time()) + (uint64_t)ns; }
void dispatch_retain(void *o) { ((struct compat_dispatch *)o)->ref++; }
void dispatch_release(void *o) { struct compat_dispatch *d = o; if (d && --d->ref == 0 && d->kind == SEM) { pthread_mutex_destroy(&d->mu); pthread_cond_destroy(&d->cv); free(d); } }   // queues and sources live on: their threads may still hold them
dispatch_semaphore_t dispatch_semaphore_create(intptr_t v) { dispatch_semaphore_t s = dnew(SEM); s->sem = v; return s; }
intptr_t dispatch_semaphore_signal(dispatch_semaphore_t s) { pthread_mutex_lock(&s->mu); s->sem++; int w = s->idle; if (w) pthread_cond_signal(&s->cv); pthread_mutex_unlock(&s->mu); return w; }
intptr_t dispatch_semaphore_wait(dispatch_semaphore_t s, dispatch_time_t until) {
    pthread_mutex_lock(&s->mu); int r = 0; s->idle++; struct timespec t = { (time_t)(until / 1000000000ull), (long)(until % 1000000000ull) };
    while (!s->sem && !r) { if (until == DISPATCH_TIME_FOREVER) pthread_cond_wait(&s->cv, &s->mu); else r = until == DISPATCH_TIME_NOW ? ETIMEDOUT : pthread_cond_clockwait(&s->cv, &s->mu, CLOCK_MONOTONIC, &t); }
    s->idle--; if (s->sem) { s->sem--; r = 0; } pthread_mutex_unlock(&s->mu); return r;
}
void dispatch_once_f(dispatch_once_t *p, void *ctx, dispatch_function_t f) { _Atomic long *a = (_Atomic long *)p; long z = 0; if (atomic_load(a) == 2) return; if (atomic_compare_exchange_strong(a, &z, 1)) { f(ctx); atomic_store(a, 2); return; } while (atomic_load(a) != 2) sched_yield(); }
struct apply { _Atomic size_t next; size_t n; void *ctx; void (*f)(void *, size_t); dispatch_semaphore_t s; }; static void apply_run(void *x) { struct apply *a = x; for (size_t i; (i = a->next++) < a->n;) a->f(a->ctx, i); dispatch_semaphore_signal(a->s); }
void dispatch_apply_f(size_t n, dispatch_queue_t q, void *ctx, void (*f)(void *, size_t)) { struct apply a = { 0, n, ctx, f, dispatch_semaphore_create(0) }; size_t k = (size_t)sysconf(_SC_NPROCESSORS_ONLN); if (k > n) k = n; if (!q) q = dispatch_get_global_queue(0, 0); for (size_t i = 1; i < k; i++) dispatch_async_f(q, &a, apply_run); apply_run(&a); for (size_t i = 0; i < (k ? k : 1); i++) dispatch_semaphore_wait(a.s, DISPATCH_TIME_FOREVER); dispatch_release(a.s); }
dispatch_source_t dispatch_source_create(dispatch_source_type_t t, uintptr_t h, uintptr_t m, dispatch_queue_t q) { (void)m; dispatch_source_t s = dnew(SRC); s->type = t; s->handle = h; s->q = q ? q : dispatch_get_global_queue(0, 0); s->start = DISPATCH_TIME_FOREVER; return s; }
void dispatch_source_set_timer(dispatch_source_t s, dispatch_time_t st, uint64_t iv, uint64_t lw) { (void)lw; pthread_mutex_lock(&s->mu); s->start = st ? st : mach_absolute_time(); s->interval = iv; pthread_cond_broadcast(&s->cv); pthread_mutex_unlock(&s->mu); }
void dispatch_source_set_event_handler_f(dispatch_source_t s, dispatch_function_t f) { s->f = f; } void dispatch_set_context(void *o, void *c) { ((struct compat_dispatch *)o)->ctx = c; }
void dispatch_source_cancel(dispatch_source_t s) { pthread_mutex_lock(&s->mu); s->cancelled = 1; pthread_cond_broadcast(&s->cv); pthread_mutex_unlock(&s->mu); }
static void *timer_thread(void *a) {
    dispatch_source_t s = a; prctl(PR_SET_NAME, "dispatch-timer"); pthread_mutex_lock(&s->mu);
    while (!s->cancelled) {
        if (s->start == DISPATCH_TIME_FOREVER) { pthread_cond_wait(&s->cv, &s->mu); continue; }
        struct timespec t = { (time_t)(s->start / 1000000000ull), (long)(s->start % 1000000000ull) }; if (mach_absolute_time() < s->start) { pthread_cond_clockwait(&s->cv, &s->mu, CLOCK_MONOTONIC, &t); continue; }
        uint64_t now = mach_absolute_time(); if (s->interval && s->interval != DISPATCH_TIME_FOREVER) { s->start += s->interval; if (s->start < now) s->start = now + s->interval; } else s->start = DISPATCH_TIME_FOREVER;
        pthread_mutex_unlock(&s->mu); if (s->f) dispatch_sync_f(s->q, s->ctx, s->f); pthread_mutex_lock(&s->mu);
    }
    pthread_mutex_unlock(&s->mu); return 0;
}
static dispatch_source_t g_sig_src[65]; static int g_sig_pipe[2]; static void on_sig(int n) { char c = (char)n; int e = errno; (void)!write(g_sig_pipe[1], &c, 1); errno = e; }
static void *sig_thread(void *a) { (void)a; char c; while (read(g_sig_pipe[0], &c, 1) == 1) { dispatch_source_t s = g_sig_src[(int)c]; if (s && s->f && !s->cancelled) dispatch_async_f(s->q, s->ctx, s->f); } return 0; }
void dispatch_resume(void *o) {
    dispatch_source_t s = o; if (s->kind != SRC || s->armed) return; s->armed = 1; if (s->type == &compat_source_timer) { spawn(timer_thread, s); return; }
    static _Atomic int once; if (!atomic_exchange(&once, 1)) { if (pipe2(g_sig_pipe, O_CLOEXEC)) return; spawn(sig_thread, 0); } g_sig_src[s->handle] = s; struct sigaction sa = { .sa_handler = on_sig, .sa_flags = SA_ONSTACK | SA_RESTART }; sigaction((int)s->handle, &sa, 0);
}

// ---- the blocks runtime, for blocks that capture plain values (the host's do): copy to the heap, call, free
struct blk { void *isa; int flags, reserved; void (*invoke)(void *, ...); struct { unsigned long reserved, size; void (*copy)(void *, const void *); void (*dispose)(const void *); } *desc; };
void *_NSConcreteStackBlock[32], *_NSConcreteGlobalBlock[32], *_NSConcreteMallocBlock[32];
void *_Block_copy(const void *a) { const struct blk *b = a; if (!b || (b->flags & (1 << 28))) return (void *)a; if (b->flags & (1 << 24)) { atomic_fetch_add((_Atomic int *)&b->reserved, 1); return (void *)a; } struct blk *n = malloc(b->desc->size); memcpy(n, b, b->desc->size); n->isa = _NSConcreteMallocBlock; n->flags |= 1 << 24; n->reserved = 1; if (b->flags & (1 << 25)) b->desc->copy(n, b); return n; }
void _Block_release(const void *a) { struct blk *b = (void *)a; if (!b || !(b->flags & (1 << 24))) return; if (atomic_fetch_sub((_Atomic int *)&b->reserved, 1) == 1) { if (b->flags & (1 << 25)) b->desc->dispose(b); free(b); } }
struct byref { void *isa; struct byref *forwarding; int flags; unsigned size; };
void _Block_object_assign(void *d, const void *o, const int fl) { if ((fl & 15) == 7) *(void **)d = _Block_copy(o); else if (fl & 8) { struct byref *s = ((struct byref *)o)->forwarding; if (!(s->flags & (1 << 24))) { struct byref *n = malloc(s->size); memcpy(n, s, s->size); n->flags |= 1 << 24; n->forwarding = n; s->forwarding = n; s = n; } *(void **)d = s; } else *(const void **)d = o; }   // a moved __block variable is never freed: the callers are few and one-time
void _Block_object_dispose(const void *o, const int fl) { if ((fl & 15) == 7) _Block_release(o); }
#if __BLOCKS__
static void blk_once(void *a) { dispatch_block_t b = (dispatch_block_t)a; b(); } static void blk_run(void *a) { blk_once(a); _Block_release(a); } static void blk_each(void *a, size_t i) { ((void (^)(size_t))a)(i); }
void dispatch_async(dispatch_queue_t q, dispatch_block_t b) { dispatch_async_f(q, _Block_copy(b), blk_run); } void dispatch_sync(dispatch_queue_t q, dispatch_block_t b) { dispatch_sync_f(q, (void *)b, blk_once); } void dispatch_after(dispatch_time_t t, dispatch_queue_t q, dispatch_block_t b) { dispatch_after_f(t, q, _Block_copy(b), blk_run); }
void dispatch_once(dispatch_once_t *p, dispatch_block_t b) { dispatch_once_f(p, (void *)b, blk_once); } void dispatch_apply(size_t n, dispatch_queue_t q, void (^b)(size_t)) { dispatch_apply_f(n, q, (void *)b, blk_each); }
void dispatch_source_set_event_handler(dispatch_source_t s, dispatch_block_t b) { s->ctx = _Block_copy(b); s->f = blk_once; }
#endif

// ---- SHA-256
static const uint32_t K[64] = { 0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
static void sha_block(uint32_t *h, const uint8_t *p) {
    uint32_t w[64], s[8]; memcpy(s, h, 32); for (int i = 0; i < 16; i++) { uint32_t x; memcpy(&x, p + 4 * i, 4); w[i] = __builtin_bswap32(x); }
#define R(x, n) ((x) >> (n) | (x) << (32 - (n)))
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ w[i - 2] >> 10);
    for (int i = 0; i < 64; i++) { uint32_t a = s[7] + (R(s[4], 6) ^ R(s[4], 11) ^ R(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i], b = (R(s[0], 2) ^ R(s[0], 13) ^ R(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2])); memmove(s + 1, s, 28); s[4] += a; s[0] = a + b; }
    for (int i = 0; i < 8; i++) h[i] += s[i];
}
int CC_SHA256_Init(CC_SHA256_CTX *c) { static const uint32_t i[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 }; memcpy(c->h, i, 32); c->n = 0; return 1; }
int CC_SHA256_Update(CC_SHA256_CTX *c, const void *d, CC_LONG n) { const uint8_t *p = d; while (n) { size_t o = c->n & 63, k = 64 - o < n ? 64 - o : n; memcpy(c->b + o, p, k); c->n += k; p += k; n -= (CC_LONG)k; if (!(c->n & 63)) sha_block(c->h, c->b); } return 1; }
int CC_SHA256_Final(unsigned char *o, CC_SHA256_CTX *c) { uint64_t b = __builtin_bswap64(c->n * 8); uint8_t z = 0x80; CC_SHA256_Update(c, &z, 1); z = 0; while ((c->n & 63) != 56) CC_SHA256_Update(c, &z, 1); CC_SHA256_Update(c, &b, 8); for (int i = 0; i < 8; i++) { uint32_t x = __builtin_bswap32(c->h[i]); memcpy(o + 4 * i, &x, 4); } return 1; }
unsigned char *CC_SHA256(const void *d, CC_LONG n, unsigned char *o) { CC_SHA256_CTX c; CC_SHA256_Init(&c); CC_SHA256_Update(&c, d, n); CC_SHA256_Final(o, &c); return o; }

// ---- a pointer map, a stable sort, guest names on files, the process's start time
struct compat_cf { size_t cap, used; const void **kv; };   // open addressing; a removed key leaves its slot with the value DEL
static const char DEL_; 
#define DEL ((const void *)&DEL_)
static size_t cf_slot(const struct compat_cf *d, const void *k) { size_t h = (size_t)(((uintptr_t)k >> 4 ^ (uintptr_t)k) * 0x9e3779b97f4a7c15ull >> 20) & (d->cap - 1); while (d->kv[2 * h + 1] && d->kv[2 * h] != k) h = (h + 1) & (d->cap - 1); return h; }
CFMutableDictionaryRef CFDictionaryCreateMutable(CFAllocatorRef a, CFIndex n, const void *k, const void *v) { (void)a; (void)n; (void)k; (void)v; struct compat_cf *d = calloc(1, sizeof *d); d->cap = 64; d->kv = calloc(d->cap, 16); return d; }
const void *CFDictionaryGetValue(const void *x, const void *k) { const struct compat_cf *d = x; const void *v = d->kv[2 * cf_slot(d, k) + 1]; return v == DEL ? 0 : v; }
void CFDictionaryRemoveValue(CFMutableDictionaryRef d, const void *k) { size_t h = cf_slot(d, k); if (d->kv[2 * h + 1]) d->kv[2 * h + 1] = DEL; }
void CFDictionarySetValue(CFMutableDictionaryRef d, const void *k, const void *v) {
    if (d->used * 2 >= d->cap) { struct compat_cf o = *d; size_t live = 0; for (size_t i = 0; i < o.cap; i++) live += o.kv[2 * i + 1] && o.kv[2 * i + 1] != DEL; while (d->cap < live * 4) d->cap *= 2; d->kv = calloc(d->cap, 16); d->used = 0; for (size_t i = 0; i < o.cap; i++) if (o.kv[2 * i + 1] && o.kv[2 * i + 1] != DEL) { size_t h = cf_slot(d, o.kv[2 * i]); d->kv[2 * h] = o.kv[2 * i]; d->kv[2 * h + 1] = o.kv[2 * i + 1]; d->used++; } free(o.kv); }
    size_t h = cf_slot(d, k); if (!d->kv[2 * h + 1]) d->used++; d->kv[2 * h] = k; d->kv[2 * h + 1] = v;
}
int mergesort(void *b, size_t n, size_t z, int (*c)(const void *, const void *)) {
    if (n < 2) return 0; uint8_t *t = malloc(n * z), *x = b; if (!t) return -1;
    for (size_t w = 1; w < n; w *= 2) { for (size_t i = 0; i < n; i += 2 * w) { size_t l = i, m = i + w < n ? i + w : n, r = m, e = i + 2 * w < n ? i + 2 * w : n; for (size_t o = i; o < e; o++) { int left = l < m && (r >= e || c(x + l * z, x + r * z) <= 0); memcpy(t + o * z, x + (left ? l++ : r++) * z, z); } } memcpy(x, t, n * z); }
    free(t); return 0;
}
static const char *xname(const char *n, char *b, size_t z) { snprintf(b, z, "user.%s", n); return b; }
ssize_t compat_getxattr(const char *p, const char *n, void *v, size_t z, uint32_t pos, int o) { (void)pos; char b[256]; return o & XATTR_NOFOLLOW ? lgetxattr(p, xname(n, b, sizeof b), v, z) : getxattr(p, xname(n, b, sizeof b), v, z); }
int compat_setxattr(const char *p, const char *n, const void *v, size_t z, uint32_t pos, int o) { (void)pos; char b[256]; return o & XATTR_NOFOLLOW ? lsetxattr(p, xname(n, b, sizeof b), v, z, 0) : setxattr(p, xname(n, b, sizeof b), v, z, 0); }
int compat_removexattr(const char *p, const char *n, int o) { char b[256]; return o & XATTR_NOFOLLOW ? lremovexattr(p, xname(n, b, sizeof b)) : removexattr(p, xname(n, b, sizeof b)); }
int sysctl(int *mib, unsigned n, void *out, size_t *z, void *in, size_t inn) {
    (void)in; (void)inn; if (n != 4 || mib[1] != KERN_PROC) { errno = ENOENT; return -1; }
    char b[1024]; int fd = open("/proc/self/stat", O_RDONLY | O_CLOEXEC); ssize_t k = fd < 0 ? -1 : read(fd, b, sizeof b - 1); if (fd >= 0) close(fd); if (k <= 0) return -1; b[k] = 0;
    char *c = strrchr(b, ')'); unsigned long long st = 0; if (c) c++; for (int f = 3; c && f < 22; f++) c = strchr(c + 1, ' '); if (!c || sscanf(c, "%llu", &st) != 1) return -1;   // field 22: ticks after boot
    struct timespec bt, rt; clock_gettime(CLOCK_BOOTTIME, &bt); clock_gettime(CLOCK_REALTIME, &rt); int64_t t = (rt.tv_sec - bt.tv_sec) * 1000000ll + (rt.tv_nsec - bt.tv_nsec) / 1000 + (int64_t)(st * 1000000ull / (unsigned long long)sysconf(_SC_CLK_TCK));
    struct kinfo_proc *kp = out; kp->kp_proc.p_starttime = (struct timeval){ t / 1000000, t % 1000000 }; *z = sizeof *kp; return 0;
}
size_t confstr(int name, char *b, size_t n) { (void)name; const char *t = getenv("TMPDIR"); return (size_t)snprintf(b, n, "%s", t && *t ? t : "/data/local/tmp") + 1; }
static int fs_out(int r, const struct statfs *s, struct compat_statfs *o) { if (r) return r; *o = (struct compat_statfs){ s->f_bsize, s->f_blocks, s->f_bfree, s->f_bavail, MNT_LOCAL, "" }; snprintf(o->f_fstypename, 16, "%#lx", (unsigned long)s->f_type); return 0; }
int compat_fstatfs(int fd, struct compat_statfs *o) { struct statfs s; return fs_out(fstatfs(fd, &s), &s, o); }
int compat_statfs(const char *p, struct compat_statfs *o) { struct statfs s; return fs_out(statfs(p, &s), &s, o); }
