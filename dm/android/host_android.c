// The Android side of the host: the front end (headless so far) and the few system services the Mac and iOS versions keep in Objective-C.
#include "dm.h"
#include "front.h"
#include <android/log.h>
#include <sys/prctl.h>

// A function that is not ported yet was called (build.py, standins): said once for each
void dm_standin(const char *name) { LOG("[port] %s: no Android version yet, returns 0", name); }

// The allocator's pointers carry a tag in the top byte, which the game's own memory calls reject and which Unreal uses for itself. An app turns it off in its manifest as well
// (allowNativeHeapPointerTagging), before the first allocation
__attribute__((constructor(101))) static void untagged_heap(void) { if (!mallopt(M_BIONIC_SET_HEAP_TAGGING_LEVEL, M_HEAP_TAGGING_LEVEL_NONE)) LOG("[RED] the heap's pointer tags stay on"); }

static void *guest_thread(void *fn) { void crash_thread_init(void); crash_thread_init(); prctl(PR_SET_NAME, "guest-main"); ((void (*)(void))fn)(); return NULL; }
// The game's main thread gets a stack of its own size rather than the process's first one, which an app does not own
void vk_selftest(void);   // vk_test.c
void vk_pipes_make(const char *path);   // nvn_vk_draw.inc
void front_run(void (*guest)(void)) {
    if (getenv("DM_VK_TEST")) { vk_selftest(); _exit(0); }
    const char *warm = getenv("DM_VK_WARM"); if (warm && *warm) {
        char m[1200] = ""; const char *c = getenv("DM_VK_CACHE"); if (c && *c) { snprintf(m, sizeof m, "%s.start", c); int f = open(m, O_CREAT | O_WRONLY | O_CLOEXEC, 0644); if (f >= 0) close(f); }   // there when the game ended in here: Starts.java
        vk_pipes_make(warm); vk_pipes_make(NULL); if (*m) unlink(m); }   // the recorded pipelines, from vk_pipes.py
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 16 << 20); pthread_t t;
    if (pthread_create(&t, &a, guest_thread, (void *)guest)) die("cannot start the game's main thread");
    pthread_join(t, NULL);
}
int front_screen_max_fps(void) { return 60; }
int front_screen_capable_fps(void) { return 60; }
