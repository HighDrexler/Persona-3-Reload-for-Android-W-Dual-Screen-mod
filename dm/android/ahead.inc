// Pipelines made ahead and side by side. Up to 2026-12-22 the replay made a missing pipeline at the draw that needed it, one after another, 20 to 130 ms each on an Adreno 740: a new enemy, room or
// effect asks for several at once and stopped the game for 200 to 520 ms (the app's log of 2026-12-21). Now every command list is read once before it is replayed (pre_scan): the state that makes up a
// pipeline is followed, nothing is recorded, and what is missing goes to threads of its own; the replay goes on and waits only where it arrives before a pipeline is done. Every draw is still drawn, with its own
// pipeline: the picture is the same. The reading and the draw use the same draw_key; where they disagree (constants the list itself changes), the draw makes its pipeline as before.
// DM_VK_PIPE_THREADS=<n>: the threads (4); 0: at the draw, as before
struct pmake { struct pmake *next; pipe_t_ *o; int cs, ns; unsigned long long a, b; uint64_t took;
    VkVertexInputAttributeDescription va[32]; VkVertexInputBindingDescription vb[17]; VkPipelineColorBlendAttachmentState ba[8]; VkPipelineShaderStageCreateInfo st[3]; VkDynamicState dl[24]; VkFormat cf[8];
    VkPipelineVertexInputStateCreateInfo vi; VkPipelineInputAssemblyStateCreateInfo ia; VkPipelineViewportStateCreateInfo vp; VkPipelineRasterizationStateCreateInfo rs; VkPipelineMultisampleStateCreateInfo ms; VkPipelineDepthStencilStateCreateInfo dz;
    VkPipelineColorBlendStateCreateInfo bs; VkPipelineDynamicStateCreateInfo dy; VkPipelineRenderingCreateInfo rc; VkGraphicsPipelineCreateInfo gc; VkComputePipelineCreateInfo cc; };
enum { PQ_WAITS, PQ_RUNS, PQ_DONE };
static struct { pthread_mutex_t mu; pthread_cond_t work, done; pmake *first, *last; int n, busy, threads; uint64_t slow; int bad; } PQ = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, .threads = -1};
static struct { uint64_t scans, scan_ns, foreseen, used, waited, wait_ns, missed, left; } PA;   // the replay's alone


// DM_VK_SKIP_NEW=1: a draw whose pipeline is not ready is left out until it is, instead of holding the game (up to 542 ms in a fight on a Galaxy Z Fold 8, 2026-12-24). Only what the game draws anew in every
// frame: surfaces of the main pass and see-through effects in front of a depth, in the picture that stands on the screen (screen_now). Shadow maps, depth alone, full-screen steps and single pictures may be kept by the game: those still wait
enum { SCREEN_STEADY = 30 };
static struct { uint64_t seen; uint32_t run; } g_screen;   // the picture of the world: the present before which it was last drawn, and in how many frames in a row
static int screen_like(float w, float h) { h = h < 0 ? -h : h; float d = w * 9 - h * 16; return w >= 320 && d <= w * 0.18f && d >= w * -0.18f; }   // as wide for its height as the screen, 2 % more or less
static void screen_note(float w, float h, uint64_t present) { if ((g_screen.run && g_screen.seen == present) || !screen_like(w, h)) return; g_screen.run = g_screen.run && present - g_screen.seen <= 2 ? g_screen.run + 1 : 1; g_screen.seen = present; }
// May a draw into a picture of this size be missing for a moment? A game keeps some pictures it draws once: the sky a place is lit by, taken as the place is entered, a portrait. They are square, or come after a pause. A draw
// missing there would stay missing (2026-12-25; the rule above had been written down, but nothing had looked)
static int screen_now(float w, float h, uint64_t present) { return g_screen.run >= SCREEN_STEADY && present - g_screen.seen <= 2 && screen_like(w, h); }
static int skip_new(void) { static int v = -1; if (v < 0) { const char *e = getenv("DM_VK_SKIP_NEW"); v = e && atoi(e) > 0; if (v) VLOG("a draw whose pipeline is not ready yet is left out (DM_VK_SKIP_NEW)"); } return v; }
static unsigned pipe_slow(void) { static int v = -1; if (v < 0) { const char *e = getenv("DM_VK_PIPE_SLOW"); v = e ? atoi(e) : 0; } return (unsigned)v; }   // test: every pipeline takes this many ms more
static void pq_build(pmake *m) {   // on any thread; PQ.mu not held
    uint64_t t = now_ns(); VkPipeline p = VK_NULL_HANDLE; VkResult r = VK_SUCCESS; for (int i = 0; i < m->ns; i++) if (!m->st[i].module) r = VK_ERROR_INITIALIZATION_FAILED;
    for (int go = 0; !r && go < 2; go++) { r = m->cs ? vkCreateComputePipelines(g_dev, g_pcache, 1, &m->cc, NULL, &p) : vkCreateGraphicsPipelines(g_dev, g_pcache, 1, &m->gc, NULL, &p); if (go || (r != VK_ERROR_OUT_OF_DEVICE_MEMORY && r != VK_ERROR_OUT_OF_HOST_MEMORY)) break; r = VK_SUCCESS; mem_room(); }   // out of memory: once more after making room
    for (int i = 0; i < m->ns; i++) vkDestroyShaderModule(g_dev, m->st[i].module, NULL);
    if (r) { RED_FEW(32, "the pipeline of %016llx + %016llx is refused (%d)", m->a, m->b, (int)r); p = VK_NULL_HANDLE; }
    if (pipe_slow()) usleep(pipe_slow() * 1000);
    t = now_ns() - t; if (log_level() > 1) VLOG("pipeline %016llx + %016llx, %.1f ms", m->a, m->b, (double)t / 1e6);
    pthread_mutex_lock(&PQ.mu); m->o->p = p; if (t > PQ.slow) PQ.slow = t; PQ.bad += r != 0; m->o->m = NULL; atomic_store_explicit(&m->o->st, PQ_DONE, memory_order_release); atomic_fetch_add(&g_pipes_done, 1); pthread_cond_broadcast(&PQ.done); pthread_mutex_unlock(&PQ.mu); free(m);
}
static pmake *pq_take(const pipe_t_ *o) {   // PQ.mu held; o: that one's, if no thread has it yet, else the first
    pmake *b = NULL, *m = PQ.first; while (m && o && m->o != o) { b = m; m = m->next; } if (!m) return NULL;
    if (b) b->next = m->next; else PQ.first = m->next; if (PQ.last == m) PQ.last = b; PQ.n--; atomic_store_explicit(&m->o->st, PQ_RUNS, memory_order_relaxed); return m;
}
static void *pq_thread(void *a) {
    (void)a;
#ifdef __ANDROID__
    int prctl(int, ...); prctl(15, "pipelines");   // PR_SET_NAME
#endif
    for (;;) { pthread_mutex_lock(&PQ.mu); pmake *m; while (!(m = pq_take(NULL))) pthread_cond_wait(&PQ.work, &PQ.mu); PQ.busy++; pthread_mutex_unlock(&PQ.mu); pq_build(m); pthread_mutex_lock(&PQ.mu); PQ.busy--; pthread_cond_broadcast(&PQ.done); pthread_mutex_unlock(&PQ.mu); }
    return NULL;
}
static int pq_on(void) {
    if (PQ.threads >= 0) return PQ.threads;
    const char *e = getenv("DM_VK_PIPE_THREADS"); int n = e && *e ? atoi(e) : 4, k = 0; if (n < 0) n = 0; if (n > 8) n = 8;
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 8u << 20);   // a driver's compiler wants more than an app thread's 1 MB
    for (; k < n; k++) { pthread_t t; if (pthread_create(&t, &at, pq_thread, NULL)) break; pthread_detach(t); }
    PQ.threads = k; VLOG("pipelines: %s, %d threads (DM_VK_PIPE_THREADS)", k ? "made ahead of the replay" : "made at the draw", k); return k;
}
static void pq_put(pmake *m) { pthread_mutex_lock(&PQ.mu); m->next = NULL; if (PQ.last) PQ.last->next = m; else PQ.first = m; PQ.last = m; PQ.n++; pthread_cond_signal(&PQ.work); pthread_mutex_unlock(&PQ.mu); }
static void pipe_need(pipe_t_ *o) {   // done when it returns: made here if no thread has begun it
    if (atomic_load_explicit(&o->st, memory_order_acquire) == PQ_DONE) return;
    uint64_t t = now_ns(); pthread_mutex_lock(&PQ.mu); pmake *m = atomic_load(&o->st) == PQ_WAITS ? pq_take(o) : NULL; if (!m) while (atomic_load(&o->st) != PQ_DONE) pthread_cond_wait(&PQ.done, &PQ.mu); pthread_mutex_unlock(&PQ.mu);
    if (m) pq_build(m); t = now_ns() - t; PA.waited++; PA.wait_ns += t; ND.pipe_ns += t;
}
static void pq_drain(int most) {   // the lists at the start: helps until no more than this many wait; 0: until every one is done
    for (;;) { pthread_mutex_lock(&PQ.mu); pmake *m = PQ.n > most ? pq_take(NULL) : NULL; if (!m && !most) while (PQ.busy) pthread_cond_wait(&PQ.done, &PQ.mu); pthread_mutex_unlock(&PQ.mu); if (!m) return; pq_build(m); }
}
