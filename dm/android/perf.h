// perf.c: the switches of what is not measured yet (DM_PERF, DM_PERF_AB)
#pragma once
#include <stddef.h>
#include <stdint.h>
enum { DM_PERF_TOPCORE = 1, DM_PERF_HINTS = 2, DM_PERF_PIN = 4, DM_PERF_SETS = 8, DM_PERF_QRESET = 16, DM_PERF_OLDLOOK = 32, DM_PERF_LAZY = 64, DM_PERF_SPLIT = 128, DM_PERF_OLDHEAP = 256, DM_PERF_FLOOR = 512 };
float dm_pic_floor(void);   // the least of 1080p the 3D picture may shrink to now, percent; 0: whatever is set (floor.inc)
int dm_perf(void);       // those on now; they change between submissions (mtl_sub_begin takes them over)
int dm_perf_any(void);   // those that may come on in this run
void dm_perf_second(void);   // the thread that makes the driver's calls (split.inc), once
void dm_perf_self(uint64_t *run, uint64_t *wait);   // the calling thread: its time on a core, and waiting for one, ns
enum { DM_SIDE_READ, DM_SIDE_MAP, DM_SIDE_POOL, DM_SIDE_YIELD, DM_SIDE_N };   // what the game waits for in the host: files, memory mapped or given back, memory blocks made for the GPU, a woken thread of its core
void dm_side(int kind, uint64_t ns, uint64_t bytes);   // any thread
void dm_side_frame(uint64_t f);                         // the game's thread that presents, at every present
int dm_side_tell(uint64_t f, char *b, size_t n);        // any thread, some frames later; 0: not known
void dm_gpu_count(uint64_t *ns, uint64_t *frames);   // any thread: how long the GPU was busy so far, and over how many frames
void dm_perf_frame(uint64_t gpu_ns);   // the recording thread, at every present
