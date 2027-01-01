// Textures' bytes put in order by threads of their own (2026-12-23). The game's textures lie in the console's tile order; the first draw with one had the recording thread copy all of it into linear rows
// before it went on: 30 to 90 MB in one frame when a room or an enemy appears, 50 to 120 ms in a play log. The copy to the image is only recorded at that point, the bytes have to be there when the
// submission goes to the GPU. So the rows are handed out in pieces, the recording goes on, and whoever submits waits for what is left and helps with it (tj_wait). The bytes are the same.
// Read tile by tile (512 bytes that lie together) instead of row by row. DM_VK_TEX_THREADS=<n>: the threads (3); 0: at the draw and row by row, as before
// DM_VK_TEX_SLOW=<microseconds> (test): a thread waits that long before each piece, and only 8 pieces may wait, so that a submission that does not wait for them and a full queue are seen to
typedef struct { uint32_t row_bytes, rows, slices, bpb; uint64_t base, block, gobs_x, slice_blocks; unsigned th, td; int sw2; } tj_geo;
static int tj_geom(const nvn_texdesc *d, unsigned level, unsigned layer, tj_geo *g) {   // 0 = nvn_deswizzle reads it
    if (nvn_deswizzle_geom(d, level, layer, &g->row_bytes, &g->rows, &g->slices, &g->base, &g->th, &g->td, &g->bpb)) return -1;
    uint32_t lb = nvn_tex_level_gobs(d, level) * 64; if (lb < g->row_bytes) lb = g->row_bytes;
    g->block = 512ull << g->th << g->td; g->gobs_x = ((uint64_t)lb + 63) >> 6; g->slice_blocks = ((uint64_t)g->rows + (8u << g->th) - 1) >> (3 + g->th); g->sw2 = nvn_gob_order(d) != 0; return 0;
}
static inline __attribute__((always_inline)) void tj_gob(const uint8_t *s, uint8_t *o, size_t pitch, uint32_t nr, uint32_t nb, int sw2) {   // nr rows of nb bytes of one tile
    static const uint16_t X[2][4] = {{0, 32, 256, 288}, {0, 64, 256, 320}}, Y[2][8] = {{0, 16, 64, 80, 128, 144, 192, 208}, {0, 16, 32, 48, 128, 144, 160, 176}};
    for (uint32_t y = 0; y < nr; y++) { const uint8_t *r = s + Y[sw2][y]; uint8_t *q = o + y * pitch; uint32_t x = 0; for (; x + 16 <= nb; x += 16) memcpy(q + x, r + X[sw2][x >> 4], 16); if (x < nb) memcpy(q + x, r + X[sw2][x >> 4], nb - x); }
}
static void tj_rows(const tj_geo *g, const uint8_t *mem, uint8_t *lin, size_t pitch, uint32_t z, uint32_t g0, uint32_t g1) {   // rows 8 * g0 to 8 * g1 of one slice; mem: the texture's storage, lin: the slice's first row
    const uint8_t *sl = mem + g->base + (uint64_t)(z >> g->td) * g->gobs_x * g->slice_blocks * g->block + ((uint64_t)(z & ((1u << g->td) - 1)) << g->th) * 512; uint32_t full = g->row_bytes >> 6, rest = g->row_bytes & 63;
    for (uint32_t y = g0; y < g1; y++) {
        const uint8_t *s = sl + (uint64_t)(y >> g->th) * g->gobs_x * g->block + (uint64_t)(y & ((1u << g->th) - 1)) * 512; uint8_t *o = lin + (size_t)y * 8 * pitch; uint32_t nr = g->rows - y * 8 < 8 ? g->rows - y * 8 : 8;
        for (uint32_t x = 0; x < full; x++, s += g->block, o += 64) {
            for (int k = 0; k < 512; k += 64) __builtin_prefetch(s + 2 * g->block + k);
            if (nr == 8 && g->sw2) tj_gob(s, o, pitch, 8, 64, 1); else if (nr == 8) tj_gob(s, o, pitch, 8, 64, 0); else tj_gob(s, o, pitch, nr, 64, g->sw2);
        }
        if (rest) tj_gob(s, o, pitch, nr, rest, g->sw2);
    }
}

typedef struct { tj_geo g; const uint8_t *mem; uint8_t *lin; size_t pitch; uint32_t z, g0, g1; _Atomic int *left; int f; uint32_t w, h; } tj_piece;   // f: a BC format to convert on the way (bcconv.h), w x h: the level
enum { NTJ = 2048, TJ_PIECE = 256 << 10, TJ_HERE = 16 << 10 };   // a piece's bytes; so few are done at once
static struct { pthread_mutex_t mu; pthread_cond_t work, done; tj_piece q[NTJ]; uint32_t head, tail; int idle, threads, spare, slow; uint32_t room; _Atomic uint64_t busy; } TJ = {.mu = PTHREAD_MUTEX_INITIALIZER, .work = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER, .threads = -1};
static void spare_make(void);
static void tj_do(const tj_piece *p) {
    const tj_geo *g = &p->g; if (!p->f) { tj_rows(g, p->mem, p->lin, p->pitch, p->z, p->g0, p->g1); return; }
    uint32_t y0 = p->g0 * 8, y1 = p->g1 * 8 < g->rows ? p->g1 * 8 : g->rows; uint8_t *t = malloc((size_t)(p->g1 - p->g0) * 8 * g->row_bytes); if (!t) die("[vk] memory");
    tj_rows(g, p->mem, (uint8_t *)((uintptr_t)t - (size_t)y0 * g->row_bytes), g->row_bytes, p->z, p->g0, p->g1); bcx_rows(p->f, t, g->row_bytes, p->w, p->h, y0, y1, p->lin); free(t);
}
static void tj_run(const tj_piece *p) { if (TJ.slow) { struct timespec w = {0, TJ.slow * 1000}; nanosleep(&w, NULL); } uint64_t t = now_ns(); tj_do(p); atomic_fetch_add_explicit(&TJ.busy, now_ns() - t, memory_order_relaxed); }
static void tj_ended(_Atomic int *left) { if (atomic_fetch_sub_explicit(left, 1, memory_order_acq_rel) == 1) { pthread_mutex_lock(&TJ.mu); pthread_cond_broadcast(&TJ.done); pthread_mutex_unlock(&TJ.mu); } }
static void *tj_thread(void *a) {
    (void)a;
#ifdef __ANDROID__
    int prctl(int, ...); prctl(15, "textures");   // PR_SET_NAME
#endif
    pthread_mutex_lock(&TJ.mu);
    for (;;) {
        if (TJ.head != TJ.tail) { tj_piece p = TJ.q[TJ.head++ % NTJ]; pthread_mutex_unlock(&TJ.mu); tj_run(&p); tj_ended(p.left); pthread_mutex_lock(&TJ.mu); continue; }
        if (TJ.spare) { TJ.spare = 0; pthread_mutex_unlock(&TJ.mu); spare_make(); pthread_mutex_lock(&TJ.mu); continue; }
        TJ.idle++; pthread_cond_wait(&TJ.work, &TJ.mu); TJ.idle--;
    }
    return NULL;
}
static int tj_on(void) {   // the recording thread
    if (TJ.threads >= 0) return TJ.threads;
    const char *e = getenv("DM_VK_TEX_SLOW"); TJ.slow = e ? atoi(e) : 0; TJ.room = TJ.slow ? 8 : NTJ; e = getenv("DM_VK_TEX_THREADS"); int n = e && *e ? atoi(e) : g_bcx ? 5 : 3, k = 0; if (n < 0) n = 0; if (n > 6) n = 6;
    for (; k < n; k++) { pthread_t t; if (pthread_create(&t, NULL, tj_thread, NULL)) break; pthread_detach(t); }
    VLOG("textures: %s, %d threads (DM_VK_TEX_THREADS)", k ? "put in order beside the recording" : "put in order at the draw", k); return TJ.threads = k;
}
// A level of a texture: small ones here and now, the rest in pieces. lin: every slice of it, one after another
static void tj_level(const tj_geo *g, const uint8_t *mem, uint8_t *lin, size_t pitch, _Atomic int *left, int f, uint32_t w, uint32_t h) {
    uint32_t ng = (g->rows + 7) >> 3; size_t slice = f ? (size_t)bcx_size(f, w, h) : (size_t)g->rows * pitch; uint32_t step = (uint32_t)(TJ_PIECE / (8 * pitch)); if (!step) step = 1;
    if (slice * g->slices <= TJ_HERE) { for (uint32_t z = 0; z < g->slices; z++) tj_do(&(tj_piece){*g, mem, lin + z * slice, pitch, z, 0, ng, NULL, f, w, h}); return; }
    int put = 0; pthread_mutex_lock(&TJ.mu);
    for (uint32_t z = 0; z < g->slices; z++) for (uint32_t y = 0; y < ng; y += step) {
        tj_piece p = {*g, mem, lin + z * slice, pitch, z, y, y + step < ng ? y + step : ng, left, f, w, h};
        if (TJ.tail - TJ.head >= TJ.room) { pthread_mutex_unlock(&TJ.mu); tj_run(&p); pthread_mutex_lock(&TJ.mu); continue; }
        atomic_fetch_add_explicit(left, 1, memory_order_relaxed); TJ.q[TJ.tail++ % NTJ] = p; put++;
    }
    if (put && TJ.idle) { if (put > 1) pthread_cond_broadcast(&TJ.work); else pthread_cond_signal(&TJ.work); }
    pthread_mutex_unlock(&TJ.mu);
}
static void tj_wait(_Atomic int *left) {   // before the submission goes to the GPU, on whichever thread hands it over
    if (!atomic_load_explicit(left, memory_order_acquire)) return;
    pthread_mutex_lock(&TJ.mu);
    while (atomic_load_explicit(left, memory_order_acquire)) {
        if (TJ.head != TJ.tail) { tj_piece p = TJ.q[TJ.head++ % NTJ]; pthread_mutex_unlock(&TJ.mu); tj_run(&p); tj_ended(p.left); pthread_mutex_lock(&TJ.mu); continue; }
        pthread_cond_wait(&TJ.done, &TJ.mu);
    }
    pthread_mutex_unlock(&TJ.mu);
}
static void tj_spare(void) { if (!tj_on()) return; pthread_mutex_lock(&TJ.mu); TJ.spare = 1; if (TJ.idle) pthread_cond_signal(&TJ.work); pthread_mutex_unlock(&TJ.mu); }   // spare_make on one of the threads
// For the self-test: a level and layer as the threads read it (how: 1), or on this thread alone (0); -1: refused
int vk_test_tiles(const nvn_texdesc *d, unsigned level, unsigned layer, const uint8_t *mem, uint8_t *lin, size_t pitch, int how) {
    tj_geo g; if (tj_geom(d, level, layer, &g)) return -1; if (how && tj_on()) { static _Atomic int left; tj_level(&g, mem, lin, pitch, &left, 0, 0, 0); tj_wait(&left); return 0; }
    for (uint32_t z = 0; z < g.slices; z++) tj_rows(&g, mem, lin + (size_t)z * g.rows * pitch, pitch, z, 0, (g.rows + 7) >> 3); return 0;
}
