// The Apple calls the portable host sources use, on bionic. Force-included into every host source (dm/android/build.py), so those sources stay as upstream has them.
// Only what the sources need is here; a call whose Apple meaning Linux cannot give returns failure, and its callers already handle that.
#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifdef __ASSEMBLER__
#else
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/ucontext.h>
#include <stdio.h>
#include <malloc.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/vfs.h>
#include <sys/resource.h>
#ifdef __cplusplus
extern "C" {
#endif

// ---- Page size: the host and the rewritten modules are laid out for Apple's 16 KB pages. The Thor's kernel has 4 KB pages, on which every 16 KB rule holds too, so the sources are
// told 16 KB, and an mmap the kernel places is moved to a 16 KB boundary (compat_mmap)
#define DM_PAGE 0x4000
static inline int compat_getpagesize(void) { return DM_PAGE; }
#define getpagesize compat_getpagesize
long compat_sysconf(int name);
#define sysconf compat_sysconf
void *compat_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
#define mmap compat_mmap
int compat_mincore(const void *addr, size_t len, char *vec);   // one byte per 16 KB page, as Darwin's
#define mincore compat_mincore
#define MINCORE_INCORE 1
#define MINCORE_MODIFIED 4
#define MINCORE_REFERENCED 2
#ifndef MAP_ANON
#define MAP_ANON MAP_ANONYMOUS
#endif
#define MAP_JIT 0
#define MAP_NOCACHE 0
#define MAP_RESILIENT_CODESIGN 0
#define VM_MAKE_TAG(t) (-1)
#define VM_MEMORY_APPLICATION_SPECIFIC_1 240
#define MADV_FREE_REUSABLE MADV_DONTNEED
#define MADV_FREE_REUSE MADV_NORMAL
#define MADV_ZERO_WIRED_PAGES MADV_NORMAL
#define vm_page_size ((vm_size_t)DM_PAGE)
#define PAGE_MAX_SHIFT 14

// ---- Mach types and memory calls
typedef int kern_return_t; typedef uintptr_t vm_address_t, vm_size_t, vm_offset_t, mach_vm_address_t, mach_vm_size_t; typedef uint64_t mach_vm_offset_t;
typedef int vm_prot_t; typedef int vm_inherit_t; typedef int boolean_t; typedef unsigned natural_t; typedef int integer_t; typedef unsigned mach_port_t, vm_map_t, task_t, thread_t, thread_act_t, host_t; typedef unsigned mach_msg_type_number_t;
typedef mach_port_t *thread_act_array_t; typedef void *vm_region_info_t, *task_info_t, *thread_info_t, *thread_state_t, *thread_policy_t; typedef int exception_type_t;
#define KERN_SUCCESS 0
#define KERN_INVALID_ADDRESS 1
#define KERN_PROTECTION_FAILURE 2
#define KERN_INVALID_ARGUMENT 4
#define KERN_FAILURE 5
#define TRUE 1
#define FALSE 0
#define VM_PROT_NONE 0
#define VM_PROT_READ 1
#define VM_PROT_WRITE 2
#define VM_PROT_EXECUTE 4
#define VM_PROT_ALL 7
#define VM_PROT_COPY 0x10
#define VM_FLAGS_ANYWHERE 1
#define VM_FLAGS_FIXED 0
#define VM_FLAGS_OVERWRITE 0x4000
#define VM_INHERIT_NONE 2
#define VM_INHERIT_SHARE 0
#define VM_INHERIT_COPY 1
#define MACH_PORT_NULL 0
static inline mach_port_t mach_task_self(void) { return 1; }
static inline mach_port_t mach_thread_self(void) { return (mach_port_t)gettid(); }
static inline kern_return_t mach_port_deallocate(mach_port_t t, mach_port_t p) { (void)t; (void)p; return 0; }
kern_return_t vm_read_overwrite(vm_map_t t, vm_address_t a, vm_size_t n, vm_address_t to, vm_size_t *got);
kern_return_t vm_write(vm_map_t t, vm_address_t a, vm_offset_t from, mach_msg_type_number_t n);
kern_return_t vm_allocate(vm_map_t t, vm_address_t *a, vm_size_t n, int flags);
static inline kern_return_t vm_deallocate(vm_map_t t, vm_address_t a, vm_size_t n) { (void)t; return munmap((void *)a, n) ? KERN_FAILURE : 0; }
#define mach_vm_deallocate vm_deallocate
// copy FALSE: a second mapping of the same pages. Linux gives one only of a shared mapping, which the guest's memory is (guest_files_map_range in hle_svc.c: memfd)
kern_return_t vm_remap(vm_map_t t, vm_address_t *to, vm_size_t n, vm_address_t mask, int flags, vm_map_t st, vm_address_t from, boolean_t copy, vm_prot_t *cur, vm_prot_t *max, vm_inherit_t inh);
#define mach_vm_remap vm_remap
static inline kern_return_t vm_protect(vm_map_t t, vm_address_t a, vm_size_t n, boolean_t mx, vm_prot_t p) { (void)t; (void)mx; return mprotect((void *)a, n, p & 7) ? KERN_FAILURE : 0; }
#define mach_vm_protect vm_protect
typedef struct { vm_prot_t protection, max_protection; vm_inherit_t inheritance; boolean_t shared, reserved; uint64_t offset; int behavior; unsigned short user_wired_count; } vm_region_basic_info_data_64_t;
typedef struct { vm_prot_t protection, max_protection; vm_inherit_t inheritance; uint64_t offset; unsigned user_tag, pages_resident, pages_shared_now_private, pages_swapped_out, pages_dirtied, ref_count; unsigned short shadow_depth; unsigned char external_pager, share_mode; boolean_t is_submap; int behavior; unsigned object_id; unsigned short user_wired_count; unsigned pages_reusable; unsigned long long object_id_full; } vm_region_submap_info_data_64_t;
typedef struct { vm_prot_t protection, max_protection; unsigned user_tag, pages_resident, pages_shared_now_private, pages_swapped_out, pages_dirtied, ref_count; unsigned short shadow_depth; unsigned char external_pager, share_mode; unsigned pages_reusable; } vm_region_extended_info_data_t;
typedef int *vm_region_recurse_info_t;
#define VM_REGION_BASIC_INFO_64 9
#define VM_REGION_BASIC_INFO_COUNT_64 ((mach_msg_type_number_t)(sizeof(vm_region_basic_info_data_64_t) / 4))
#define VM_REGION_SUBMAP_INFO_COUNT_64 ((mach_msg_type_number_t)(sizeof(vm_region_submap_info_data_64_t) / 4))
#define VM_REGION_EXTENDED_INFO 13
#define VM_REGION_EXTENDED_INFO_COUNT ((mach_msg_type_number_t)(sizeof(vm_region_extended_info_data_t) / 4))
#define SM_EMPTY 4
kern_return_t vm_region_64(vm_map_t t, vm_address_t *a, vm_size_t *n, int flavor, vm_region_info_t info, mach_msg_type_number_t *cnt, mach_port_t *obj);
#define mach_vm_region vm_region_64
kern_return_t vm_region_recurse_64(vm_map_t t, vm_address_t *a, vm_size_t *n, natural_t *depth, vm_region_recurse_info_t info, mach_msg_type_number_t *cnt);
#define mach_vm_region_recurse vm_region_recurse_64

// ---- Time. One mach tick is one nanosecond here
typedef struct { uint32_t numer, denom; } mach_timebase_info_data_t; typedef mach_timebase_info_data_t *mach_timebase_info_t;
static inline kern_return_t mach_timebase_info(mach_timebase_info_t i) { i->numer = i->denom = 1; return 0; }
#define CLOCK_UPTIME_RAW CLOCK_MONOTONIC
#define CLOCK_UPTIME_RAW_APPROX CLOCK_MONOTONIC_COARSE
static inline uint64_t clock_gettime_nsec_np(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
uint64_t mach_absolute_time(void);
static inline uint64_t mach_continuous_time(void) { return clock_gettime_nsec_np(CLOCK_BOOTTIME); }
kern_return_t mach_wait_until(uint64_t deadline);
#define NSEC_PER_SEC 1000000000ull
#define NSEC_PER_MSEC 1000000ull
#define NSEC_PER_USEC 1000ull
#define USEC_PER_SEC 1000000ull

// ---- Threads
int compat_setname(const char *n);
#define pthread_setname_np(n) compat_setname(n)
int compat_getname(pthread_t t, char *b, size_t n);
#define pthread_getname_np compat_getname
int pthread_cond_timedwait_relative_np(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *rel);
static inline mach_port_t pthread_mach_thread_np(pthread_t t) { return (mach_port_t)pthread_gettid_np(t); }
static inline int compat_threadid(pthread_t t, uint64_t *id) { *id = (uint64_t)(t ? pthread_gettid_np(t) : gettid()); return 0; }
#define pthread_threadid_np(t, id) compat_threadid((pthread_t)(t), id)
void *pthread_get_stackaddr_np(pthread_t t);   // the stack's top, as Darwin's
size_t pthread_get_stacksize_np(pthread_t t);
static inline void pthread_jit_write_protect_np(int on) { (void)on; }
static inline int pthread_main_np(void) { return gettid() == getpid(); }
typedef unsigned qos_class_t; typedef struct pthread_override_s *pthread_override_t;
#define QOS_CLASS_USER_INTERACTIVE 0x21
#define QOS_CLASS_USER_INITIATED 0x19
#define QOS_CLASS_DEFAULT 0x15
#define QOS_CLASS_UTILITY 0x11
#define QOS_CLASS_BACKGROUND 0x09
#define QOS_CLASS_UNSPECIFIED 0
int pthread_set_qos_class_self_np(qos_class_t q, int rel);   // a nice value (frame rate work comes later)
int pthread_attr_set_qos_class_np(pthread_attr_t *a, qos_class_t q, int rel);
int pthread_get_qos_class_np(pthread_t t, qos_class_t *q, int *rel);
static inline qos_class_t qos_class_self(void) { qos_class_t q; pthread_get_qos_class_np(pthread_self(), &q, 0); return q; }
static inline pthread_override_t pthread_override_qos_class_start_np(pthread_t t, qos_class_t q, int r) { (void)t; (void)q; (void)r; return 0; }
static inline int pthread_override_qos_class_end_np(pthread_override_t o) { (void)o; return 0; }
typedef struct { integer_t seconds, microseconds; } time_value_t;
typedef struct { time_value_t user_time, system_time; integer_t cpu_usage, policy, run_state, flags, suspend_count, sleep_time; } thread_basic_info_data_t; typedef thread_basic_info_data_t *thread_basic_info_t;
typedef struct { uint64_t thread_id, thread_handle, dispatch_qaddr; } thread_identifier_info_data_t;
typedef struct { uint64_t pth_user_time, pth_system_time; int pth_cpu_usage, pth_policy, pth_run_state, pth_flags, pth_sleep_time, pth_curpri, pth_priority, pth_maxpriority; char pth_name[64]; } thread_extended_info_data_t;
#define THREAD_BASIC_INFO 3
#define THREAD_BASIC_INFO_COUNT ((mach_msg_type_number_t)(sizeof(thread_basic_info_data_t) / 4))
#define THREAD_IDENTIFIER_INFO 4
#define THREAD_IDENTIFIER_INFO_COUNT ((mach_msg_type_number_t)(sizeof(thread_identifier_info_data_t) / 4))
#define THREAD_EXTENDED_INFO 5
#define THREAD_EXTENDED_INFO_COUNT ((mach_msg_type_number_t)(sizeof(thread_extended_info_data_t) / 4))
#define MACH_VM_MAX_ADDRESS 0x7ffffff000ull
#define TH_STATE_RUNNING 1
#define TH_STATE_WAITING 3
#define TH_FLAGS_IDLE 2
#define TH_USAGE_SCALE 1000
kern_return_t thread_info(thread_act_t t, unsigned flavor, thread_info_t out, mach_msg_type_number_t *n);
kern_return_t task_threads(task_t t, thread_act_array_t *list, mach_msg_type_number_t *n);
typedef struct { uint64_t __x[29], __fp, __lr, __sp, __pc; uint32_t __cpsr, __pad; } arm_thread_state64_t;
#define ARM_THREAD_STATE64 6
#define ARM_THREAD_STATE64_COUNT ((mach_msg_type_number_t)(sizeof(arm_thread_state64_t) / 4))
#define arm_thread_state64_get_pc(s) ((s).__pc)
#define arm_thread_state64_get_lr(s) ((s).__lr)
#define arm_thread_state64_get_sp(s) ((s).__sp)
#define arm_thread_state64_get_fp(s) ((s).__fp)
typedef arm_thread_state64_t __darwin_arm_thread_state64; struct __darwin_arm_thread_state64 { uint64_t __x[29], __fp, __lr, __sp, __pc; uint32_t __cpsr, __pad; };
#define __darwin_arm_thread_state64_get_pc(s) ((s).__pc)
#define __darwin_arm_thread_state64_get_lr(s) ((s).__lr)
#define __darwin_arm_thread_state64_get_sp(s) ((s).__sp)
#define __darwin_arm_thread_state64_get_fp(s) ((s).__fp)
// A signal's saved registers under Darwin's names, laid over the kernel's own frame (uapi sigcontext): the registers are in the same order, and the FP record always comes first in the reserved area,
// then the fault's syndrome when there is one. An array of one, so that "uc->uc_mcontext->" reaches into the frame
struct compat_neon { uint32_t magic, size, __fpsr, __fpcr; __uint128_t __v[32]; };
#define _STRUCT_ARM_THREAD_STATE64 struct __darwin_arm_thread_state64
#define _STRUCT_ARM_NEON_STATE64 struct compat_neon
struct compat_mcontext { uint64_t fault; struct __darwin_arm_thread_state64 __ss; uint64_t _; struct compat_neon __ns; struct { uint32_t magic, size; uint64_t __esr; } __es; } __attribute__((aligned(16)));
typedef struct compat_ucontext { unsigned long uc_flags; struct compat_ucontext *uc_link; stack_t uc_stack; sigset64_t uc_sigmask; uint8_t _[128 - sizeof(sigset64_t)]; struct compat_mcontext uc_mcontext[1]; } compat_ucontext_t;
_Static_assert(offsetof(struct compat_ucontext, uc_mcontext) == 176 && offsetof(struct compat_mcontext, __ns) == 288, "the kernel's signal frame");
#define ucontext_t compat_ucontext_t
// Another thread's registers: its signal handler records them while it stays stopped until thread_resume
kern_return_t thread_suspend(thread_act_t t); kern_return_t thread_resume(thread_act_t t);
kern_return_t thread_get_state(thread_act_t t, int flavor, thread_state_t st, mach_msg_type_number_t *n);
typedef struct { uint32_t period, computation, constraint; boolean_t preemptible; } thread_time_constraint_policy_data_t; typedef struct { integer_t importance; } thread_precedence_policy_data_t; typedef struct { natural_t no_data; } thread_standard_policy_data_t; typedef struct { boolean_t timeshare; } thread_extended_policy_data_t;
#define THREAD_STANDARD_POLICY 1
#define THREAD_STANDARD_POLICY_COUNT 0
#define THREAD_EXTENDED_POLICY 1
#define THREAD_EXTENDED_POLICY_COUNT 1
#define THREAD_TIME_CONSTRAINT_POLICY 2
#define THREAD_TIME_CONSTRAINT_POLICY_COUNT 4
#define THREAD_PRECEDENCE_POLICY 3
#define THREAD_PRECEDENCE_POLICY_COUNT 1
static inline kern_return_t thread_policy_set(thread_act_t t, unsigned f, thread_policy_t p, mach_msg_type_number_t n) { (void)t; (void)f; (void)p; (void)n; return KERN_FAILURE; }
typedef struct { uint64_t virtual_size; integer_t region_count, page_size; uint64_t resident_size, resident_size_peak, device, device_peak, internal, internal_peak, external, external_peak, reusable, reusable_peak, purgeable_volatile_pmap, purgeable_volatile_resident, purgeable_volatile_virtual, compressed, compressed_peak, compressed_lifetime, phys_footprint; int64_t ledger_phys_footprint_peak; uint64_t limit_bytes_remaining; } task_vm_info_data_t;
typedef struct { struct { uint64_t total_user, total_system, task_interrupt_wakeups, task_platform_idle_wakeups; } cpu_energy; struct { uint64_t task_gpu_utilisation; } gpu_energy; uint64_t task_energy, task_ptime, task_pset_switches; } task_power_info_v2_data_t;   // task_info has none: -1
#define TASK_POWER_INFO_V2 26
#define TASK_POWER_INFO_V2_COUNT 9
#define TASK_VM_INFO 22
#define TASK_VM_INFO_COUNT ((mach_msg_type_number_t)(sizeof(task_vm_info_data_t) / 4))
kern_return_t task_info(task_t t, unsigned flavor, task_info_t out, mach_msg_type_number_t *n);
size_t os_proc_available_memory(void);
struct rusage_info_v4 { uint64_t ri_user_time, ri_system_time, ri_phys_footprint, ri_lifetime_max_phys_footprint, ri_diskio_bytesread, ri_diskio_byteswritten, ri_pageins, ri_instructions, ri_cycles, ri_billed_energy, ri_logical_writes; };
struct rusage_info_v6 { uint64_t ri_user_time, ri_system_time, ri_phys_footprint, ri_lifetime_max_phys_footprint, ri_diskio_bytesread, ri_diskio_byteswritten, ri_pageins, ri_instructions, ri_cycles, ri_billed_energy, ri_logical_writes, ri_energy_nj, ri_penergy_nj; };
typedef void *rusage_info_t;
#define RUSAGE_INFO_V4 4
#define RUSAGE_INFO_V6 6
int proc_pid_rusage(int pid, int flavor, rusage_info_t *out);

// ---- Locks and waits on an address
typedef struct { _Atomic uint32_t v; } os_unfair_lock; typedef os_unfair_lock *os_unfair_lock_t;
#define OS_UNFAIR_LOCK_INIT ((os_unfair_lock){0})
void os_unfair_lock_lock(os_unfair_lock_t l); void os_unfair_lock_unlock(os_unfair_lock_t l); bool os_unfair_lock_trylock(os_unfair_lock_t l);
#define OS_SYNC_WAIT_ON_ADDRESS_NONE 0
#define OS_SYNC_WAKE_BY_ADDRESS_NONE 0
#define OS_CLOCK_MACH_ABSOLUTE_TIME 32
int os_sync_wait_on_address(void *a, uint64_t v, size_t n, uint32_t flags);   // 4-byte values only
int os_sync_wait_on_address_with_timeout(void *a, uint64_t v, size_t n, uint32_t flags, uint32_t clock, uint64_t ns);
int os_sync_wait_on_address_with_deadline(void *a, uint64_t v, size_t n, uint32_t flags, uint32_t clock, uint64_t deadline);
int os_sync_wake_by_address_any(void *a, size_t n, uint32_t flags); int os_sync_wake_by_address_all(void *a, size_t n, uint32_t flags);

// ---- Caches, heap, strings, files
static inline void sys_icache_invalidate(const void *a, size_t n) { __builtin___clear_cache((char *)a, (char *)a + n); }
static inline void sys_dcache_flush(const void *a, size_t n) { __builtin___clear_cache((char *)a, (char *)a + n); }
static inline size_t malloc_size(const void *p) { return malloc_usable_size(p); }
static inline size_t malloc_good_size(size_t n) { return n; }
typedef struct malloc_zone_s malloc_zone_t;   // one heap: a zone is the process's own
static inline malloc_zone_t *malloc_create_zone(size_t s, unsigned f) { (void)s; (void)f; return (malloc_zone_t *)1; }
static inline malloc_zone_t *malloc_default_zone(void) { return (malloc_zone_t *)1; }
static inline void malloc_set_zone_name(malloc_zone_t *z, const char *n) { (void)z; (void)n; }
static inline void *malloc_zone_malloc(malloc_zone_t *z, size_t n) { (void)z; return malloc(n); }
static inline void *malloc_zone_realloc(malloc_zone_t *z, void *p, size_t n) { (void)z; return realloc(p, n); }
static inline void *malloc_zone_memalign(malloc_zone_t *z, size_t a, size_t n) { (void)z; return memalign(a, n); }
static inline void malloc_zone_free(malloc_zone_t *z, void *p) { (void)z; free(p); }
typedef struct { unsigned blocks_in_use; size_t size_in_use, max_size_in_use, size_allocated; } malloc_statistics_t;
void malloc_zone_statistics(malloc_zone_t *z, malloc_statistics_t *s);
void memset_pattern4(void *b, const void *p, size_t n); void memset_pattern16(void *b, const void *p, size_t n);
#define st_mtimespec st_mtim
#define st_atimespec st_atim
#define st_ctimespec st_ctim
#define st_birthtimespec st_ctim
#define st_flags st_rdev   // no file flags: only ever compared with flags ext4 and f2fs do not have
#define CLONE_NOFOLLOW 1
int clonefile(const char *from, const char *to, int flags);   // a copy here: Linux has no clone of a folder
int clonefileat(int a, const char *from, int b, const char *to, int flags); int fclonefileat(int fd, int b, const char *to, int flags);
typedef struct { unsigned fp_flags, reserved; off_t fp_offset, fp_length; } fpunchhole_t;
#define F_PUNCHHOLE 0x7001
#define F_FULLFSYNC 0x7002
#define F_BARRIERFSYNC 0x7003
#define F_NOCACHE 0x7004
#define F_RDAHEAD 0x7005
#define F_RDADVISE 0x7006
#define F_GETPATH 0x7007
#define F_SETPROTECTIONCLASS 0x7008
#define F_GETPROTECTIONCLASS 0x7009
#define F_PREALLOCATE 0x700a
struct radvisory { off_t ra_offset; int ra_count; };
int compat_fcntl(int fd, int cmd, ...);
#define fcntl compat_fcntl
#define O_SHLOCK 0
#define O_EXLOCK 0
#define RENAME_SWAP 2
#define RENAME_EXCL 4
int renamex_np(const char *a, const char *b, unsigned flags); int renameatx_np(int fa, const char *a, int fb, const char *b, unsigned flags);
char ***compat_environ(void), ***compat_argv(void); int *compat_argc(void);
#define _NSGetEnviron compat_environ
#define _NSGetArgv compat_argv
#define _NSGetArgc compat_argc
int _NSGetExecutablePath(char *b, uint32_t *n);
int sysctlbyname(const char *name, void *out, size_t *n, void *in, size_t inn);
static inline int getdtablesize(void) { struct rlimit r; return getrlimit(RLIMIT_NOFILE, &r) ? 1024 : (int)r.rlim_cur; }
int mergesort(void *b, size_t n, size_t z, int (*c)(const void *, const void *));
int sysctl(int *mib, unsigned n, void *out, size_t *z, void *in, size_t inn);   // the process's start time only
#define CTL_KERN 1
#define KERN_PROC 14
#define KERN_PROC_PID 1
struct kinfo_proc { struct { struct timeval p_starttime; } kp_proc; };
#define __unused __attribute__((unused))
#define __dead2 __attribute__((noreturn))
#ifndef EDEVERR
#define EDEVERR EIO
#endif
#ifndef EBADARCH
#define EBADARCH ENOEXEC
#endif
#ifndef ENOATTR
#define ENOATTR ENODATA
#endif
#ifndef EFTYPE
#define EFTYPE EINVAL
#endif
#ifndef ENOTSUP
#define ENOTSUP EOPNOTSUPP
#endif

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif
#define _CS_DARWIN_USER_TEMP_DIR 65537
size_t confstr(int name, char *b, size_t n);   // TMPDIR
#define MNT_LOCAL 0x1000
struct compat_statfs { uint64_t f_bsize, f_blocks, f_bfree, f_bavail; uint32_t f_flags; char f_fstypename[16]; };
int compat_fstatfs(int fd, struct compat_statfs *o); int compat_statfs(const char *p, struct compat_statfs *o);
#define statfs compat_statfs
#define fstatfs compat_fstatfs

// ---- Mach-O sections: the registration tables. ELF names a section's ends when its name is a C identifier, so the build turns "__DATA,swhle" into swhle (build.py)
struct mach_header_64 { uint32_t magic; };
extern const struct mach_header_64 compat_image;
#define __dso_handle compat_image
uint8_t *getsectiondata(const struct mach_header_64 *mh, const char *seg, const char *sect, unsigned long *n);

#ifdef __cplusplus
}
#endif
#include "dispatch_compat.h"
#include "cf_compat.h"
#endif
