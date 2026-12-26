// Unreal's small blocks from a cache of the thread that asks (hle_uemalloc.c, Android; 2026-12-23). Every FMemory::Malloc and Free of the game went to Android's allocator, each with a look at the block's header and an
// addition to one counter that all threads share; that allocator (scudo) by default has two caches for the whole process, each behind a lock, and Unreal allocates on ten threads at once.
// Blocks up to UC_MAX come in 48 sizes: steps of 16 bytes up to 256, then 8 a doubling (at most 12 % over). Each is still a block of the system's allocator, so the two ways can be mixed. A thread keeps a queue for every size:
// what it frees goes in at the end, what it asks for comes off the front, but the newest `keep` blocks stay in it untouched, as the ring in hle_uemalloc.c kept them: games read a block they have just freed. What a thread has too
// much of goes to a store all threads take from (blocks made by the game thread and freed by the render thread), and only what is too much there goes back to the system.
// The file that includes this says where blocks come from: UC_GET(n), UC_PUT(p). DM_PERF 256: as before 2026-12-23
enum { UC_MAX = 4096, UC_N = 48, UC_STORE = 1024 };
static inline unsigned uc_class(size_t n) { if (n <= 256) return n <= 16 ? 0 : (unsigned)((n + 15) >> 4) - 1; unsigned b = 63u - (unsigned)__builtin_clzll(n - 1); return 16 + (b - 8) * 8 + (unsigned)((n - 1) >> (b - 3)) - 8; }   // n <= UC_MAX
static inline size_t uc_size(unsigned c) { if (c < 16) return (size_t)(c + 1) * 16; unsigned g = (c - 16) >> 3; return ((size_t)256 << g) + (size_t)((c & 7) + 1) * ((size_t)32 << g); }
typedef struct { uint32_t size, off, mask, keep, cap, move, store; } uc_kind; static uc_kind UC[UC_N]; enum { UC_SLOTS = 5120 };
// got: how many at the front came from the store: they were left alone long enough by the thread that freed them, and may go out at once
typedef struct uc_thr { struct uc_thr *next, *prev; struct { uint32_t head, n, got; } q[UC_N]; int64_t used; _Atomic uint64_t asked, missed; void *s[UC_SLOTS]; } uc_thr;
static struct { pthread_mutex_t mu; _Atomic uint32_t n; void *p[UC_STORE]; } g_uc_store[UC_N];
static pthread_mutex_t g_uc_mu = PTHREAD_MUTEX_INITIALIZER; static uc_thr *g_uc_all; static uint64_t g_uc_asked, g_uc_missed;   // the threads; the counts of those that ended
static pthread_key_t g_uc_key; static int g_uc_ready;
static void used_add(int64_t d);   // the counter all share
static inline void uc_count(_Atomic uint64_t *n) { atomic_store_explicit(n, atomic_load_explicit(n, memory_order_relaxed) + 1, memory_order_relaxed); }   // written by its thread alone
static void uc_drain(void *a) {
    uc_thr *t = a; if (!t) return; for (unsigned c = 0; c < UC_N; c++) for (; t->q[c].n; t->q[c].n--) UC_PUT(t->s[UC[c].off + (t->q[c].head++ & UC[c].mask)]);
    used_add(t->used); pthread_mutex_lock(&g_uc_mu); if (t->prev) t->prev->next = t->next; else g_uc_all = t->next; if (t->next) t->next->prev = t->prev; g_uc_asked += atomic_load(&t->asked); g_uc_missed += atomic_load(&t->missed); pthread_mutex_unlock(&g_uc_mu); free(t);
}
static void uc_init(void) {   // before any thread of the game
    uint32_t off = 0; for (unsigned c = 0; c < UC_N; c++) { uc_kind *k = &UC[c]; uint32_t more = c < 2 ? 256 : c < 4 ? 128 : c < 16 ? 64 : c < 32 ? 32 : 16, r = 1; k->size = (uint32_t)uc_size(c); k->keep = c < 1 ? 512 : c < 2 ? 256 : c < 4 ? 128 : c < 8 ? 64 : c < 16 ? 32 : 16;
        k->cap = k->keep + more; k->move = more / 2; while (r < k->cap) r *= 2; k->off = off; k->mask = r - 1; off += r; k->store = (256u << 10) / k->size; if (k->store > UC_STORE) k->store = UC_STORE; pthread_mutex_init(&g_uc_store[c].mu, NULL); }
    g_uc_ready = off <= UC_SLOTS && !pthread_key_create(&g_uc_key, uc_drain);
}
static __attribute__((noinline)) uc_thr *uc_new(void) {
    if (!g_uc_ready) return NULL; uc_thr *t = calloc(1, sizeof *t); if (!t) return NULL; if (pthread_setspecific(g_uc_key, t)) { free(t); return NULL; }
    pthread_mutex_lock(&g_uc_mu); t->next = g_uc_all; if (g_uc_all) g_uc_all->prev = t; g_uc_all = t; pthread_mutex_unlock(&g_uc_mu); return t;
}
static inline uc_thr *uc_self(void) { uc_thr *t = g_uc_ready ? pthread_getspecific(g_uc_key) : NULL; return t ? t : uc_new(); }
static inline void uc_used(uc_thr *t, int64_t d) { t->used += d; if (t->used > (256 << 10) || t->used < -(256 << 10)) { used_add(t->used); t->used = 0; } }
static __attribute__((noinline)) int uc_fill(uc_thr *t, unsigned c) {   // from the store, to the front of the queue
    if (!atomic_load_explicit(&g_uc_store[c].n, memory_order_relaxed)) return 0;
    pthread_mutex_lock(&g_uc_store[c].mu); uint32_t n = atomic_load(&g_uc_store[c].n), k = n < UC[c].move ? n : UC[c].move; for (uint32_t i = 0; i < k; i++) t->s[UC[c].off + (--t->q[c].head & UC[c].mask)] = g_uc_store[c].p[--n]; atomic_store(&g_uc_store[c].n, n); pthread_mutex_unlock(&g_uc_store[c].mu);
    t->q[c].n += k; t->q[c].got = k; return k > 0;
}
static __attribute__((noinline)) void uc_spill(uc_thr *t, unsigned c) {   // the oldest of a full queue
    const uc_kind *k = &UC[c]; uint32_t left = k->move; pthread_mutex_lock(&g_uc_store[c].mu); uint32_t n = atomic_load(&g_uc_store[c].n); for (; left && n < k->store; left--) g_uc_store[c].p[n++] = t->s[k->off + (t->q[c].head++ & k->mask)]; atomic_store(&g_uc_store[c].n, n); pthread_mutex_unlock(&g_uc_store[c].mu);
    for (; left; left--) UC_PUT(t->s[k->off + (t->q[c].head++ & k->mask)]); t->q[c].n -= k->move;   // got may stay: cap - move = keep + move, so what is left is more than keep for as long as got is not used up
}
static inline void *uc_alloc(size_t n) {   // n <= UC_MAX. NULL: no memory, or no cache
    uc_thr *t = uc_self(); if (!t) return NULL; unsigned c = uc_class(n); const uc_kind *k = &UC[c]; void *p; uc_count(&t->asked);
    if (t->q[c].n > k->keep || t->q[c].got || uc_fill(t, c)) { p = t->s[k->off + (t->q[c].head++ & k->mask)]; t->q[c].n--; if (t->q[c].got) t->q[c].got--; uc_used(t, k->size); return p; }
    uc_count(&t->missed); if ((p = UC_GET(k->size))) uc_used(t, k->size); return p;
}
static inline int uc_free(void *p, size_t size) {   // size: what the block holds, 16 .. UC_MAX. 0: no cache
    uc_thr *t = uc_self(); if (!t) return 0; unsigned c = uc_class(size); if (UC[c].size > size) c--;   // a block of the other way: it serves the size below
    const uc_kind *k = &UC[c]; if (t->q[c].n == k->cap) uc_spill(t, c); t->s[k->off + ((t->q[c].head + t->q[c].n++) & k->mask)] = p; uc_used(t, -(int64_t)k->size); return 1;
}
static void uc_trim(void) {   // the thread's own, and the store
    uc_thr *t = g_uc_ready ? pthread_getspecific(g_uc_key) : NULL; if (t) { pthread_setspecific(g_uc_key, NULL); uc_drain(t); }
    for (unsigned c = 0; c < UC_N && g_uc_ready; c++) { pthread_mutex_lock(&g_uc_store[c].mu); uint32_t n = atomic_load(&g_uc_store[c].n); while (n) UC_PUT(g_uc_store[c].p[--n]); atomic_store(&g_uc_store[c].n, 0); pthread_mutex_unlock(&g_uc_store[c].mu); }
}
void dm_ue_heap_counts(uint64_t *asked, uint64_t *missed) {   // small blocks asked for since the start, and those the system's allocator had to give
    pthread_mutex_lock(&g_uc_mu); uint64_t a = g_uc_asked, m = g_uc_missed; for (uc_thr *t = g_uc_all; t; t = t->next) { a += atomic_load_explicit(&t->asked, memory_order_relaxed); m += atomic_load_explicit(&t->missed, memory_order_relaxed); } pthread_mutex_unlock(&g_uc_mu); *asked = a; *missed = m;
}
