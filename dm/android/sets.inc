// Descriptor sets kept from frame to frame (2026-12-23, DM_PERF=8, perf.c). The recording thread wrote ~3,000 sets a frame in Tartarus' hall for ~1,700 draws: a draw's textures and buffers are mostly those the same
// object had in the frame before, but its uniform buffers lie at a new place in the game's ring each time, and the place was a part of the set. Here the places of the uniform buffers the game fills are given when
// the set is bound (dynamic offsets), and a set is written once for everything else in it.
// The layouts know about the offsets from the start, so they are used in every turn of a run that has 8 in it; where it is off, the place stays in the set and the offsets are 0
enum { DYN_MAX = 10 };
static uint32_t g_doff[4][DYN_MAX];   // by VKS_VS ...: the offsets that go with the set set_for returned last
static int dyn_max(void) {   // of a shader; three of them share a pipeline's limit
    static int n = -1; if (n < 0) { uint32_t l = g_props.limits.maxDescriptorSetUniformBuffersDynamic / 3; n = !(dm_perf_any() & DM_PERF_SETS) ? 0 : l < DYN_MAX ? (int)l : DYN_MAX; if (n) VLOG("descriptor sets are kept, up to %d uniform buffers of a shader placed when they are bound (DM_PERF)", n); } return n;
}
static void dyn_find(shader *s) {   // before its layout is made
    int mx = dyn_max(); for (int i = 1; i < s->e->nb; i++) if (s->b[i].binding <= s->b[i - 1].binding) return;   // the offsets go by the bindings' numbers
    for (int i = 0; i < s->e->nb && i < 32 && s->ndyn < mx; i++) if (s->b[i].kind != VKS_C1 && s->b[i].kind != VKS_SUPPORT && bind_type(s, i) == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) { s->dyn |= 1u << i; s->ndyn++; }
}
static void dyn_split(const shader *s, dinfo *d, uint32_t *off, int on) { int n = 0; for (uint32_t m = s->dyn; m; m &= m - 1) { VkDescriptorBufferInfo *b = &d[__builtin_ctz(m)].b; off[n++] = on ? (uint32_t)b->offset : 0; if (on) b->offset &= ~0xffffffffull; } }
// A set names views and buffers by handle, and a driver may give a new one an old one's handle. Until 2026-12-25 all sets went whenever an image or a memory block did, or the table was full: 1 to 4 times a second in
// play, and the frame after wrote its ~1,100 sets anew. Now those that name what goes are taken out (g_gone; what goes is destroyed a submission later at the earliest, and a look counts what had gone before its views
// were looked up), and a full table gives a set of the same shader that nothing used for KEPT_REST submissions its new content
// A look reads one line of memory (2026-12-25, second): the table holds the set and 128 bits made of all that is in it. Before, each look compared the content itself, 300 to 500 bytes that no cache had any more, twice a draw.
// Two contents with the same 128 bits: the sum of products below (NH) gives that at worst once in 2^64 pairs; DM_VK_LOOKCHECK=1 compares the content as well
typedef struct { uint64_t h[2], used; const shader *sh; VkDescriptorSet s; uint32_t next, nr; dinfo d[]; } kept; _Static_assert(sizeof(kept) == 2 * sizeof(dinfo), "kept");   // h[0] 0: free. used: the last submission it was bound in before it left the table. next: a ring of its shader's. nr: its number
enum { KEPT_T = 1 << 15, KEPT_MAX = KEPT_T / 2, KEPT_REST = 300 };
typedef struct { uint64_t h[2]; VkDescriptorSet s; uint32_t used, at : 18, then : 14; } kslot; _Static_assert(sizeof(kslot) == 32, "kslot");   // at 0: empty. used: the last submission it was bound in (its low bits). then: the line the look after this one read last time, fetched early
static struct {
    _Alignas(64) kslot t[KEPT_T]; uint64_t sig[KEPT_MAX][2]; uint32_t at[KEPT_MAX];   // sig, by number: a bit for each buffer and each view in it
    dinfo *a; kslot *last; uint32_t n, na, full, max, amax, rest, near; uint64_t h[2], gone, hit, made, drops, outs, again, epoch, why[8]; struct dpool *dp, *old;   // a: the sets one after another, each known by its place there
} *KS;
#define KEPT(i) ((kept *)(KS->a + (i)))
// 128 bits of n words: products of pairs, each with keys of its own, summed up (NH). Two contents that differ in one word never give the same
static inline __attribute__((always_inline)) void nh128(const void *d, uint32_t n, uint64_t seed, uint64_t h[2]) {
    const uint64_t M = 0xd1342543de82ef95ull; const uint8_t *p = d; uint64_t c = 0x9e3779b97f4a7c15ull * M, e, x, y = 0; uint32_t i = 0; __uint128_t s = (__uint128_t)(seed + 0x9e3779b97f4a7c15ull) * c;
    for (; i < n; i += 2, p += 16) { memcpy(&x, p, 8); if (i + 1 < n) memcpy(&y, p + 8, 8); else y = 0; c = c * M + 1; e = c * M + 1; s += (__uint128_t)(x + c) * (y + e); c = e; }
    h[0] = (uint64_t)s | 1; h[1] = (uint64_t)(s >> 64);
}
void vk_nh128(const void *d, uint32_t n, uint64_t seed, uint64_t *h) { nh128(d, n, seed, h); }   // for the self-test
static inline uint32_t kept_i(const uint64_t h[2]) {
    uint32_t i = (uint32_t)((h[0] ^ h[1]) * 0x9e3779b97f4a7c15ull >> 49);
#if !defined __ANDROID__ && !defined DM_PGO   // tools/pgo.sh: compiled as in the app
    if (KS->near) i = ((i & 31) - 16) & (KEPT_T - 1);   // the self-test with few sets: close together, around the table's end
#endif
    return i;
} _Static_assert(KEPT_T == 1 << 15, "kept_i");
static kslot *kept_slot(uint32_t at) { uint32_t i = kept_i(KEPT(at)->h); while (KS->t[i].at != at) i = (i + 1) & (KEPT_T - 1); return &KS->t[i]; }   // of one that is in the table
static inline uint64_t kept_bit(uint64_t handle) { return 1ull << (handle * 0x9e3779b97f4a7c15ull >> 58); }
static inline int kept_view(int kind) { return kind == VKS_TEX || kind == VKS_IMG; }
static void kept_make(void) {
    const char *e = getenv("DM_VK_KEPT"); uint32_t n = e ? (uint32_t)atoi(e) : 0; uint8_t *m = calloc(1, sizeof *KS + 64); if (!m) die("[vk] memory"); KS = (void *)(((uintptr_t)m + 63) & ~(uintptr_t)63); KS->last = KS->t;   // DM_VK_KEPT, for tests: so few that they are used again all the time
    if (n < 8 || n > KEPT_MAX * 3 / 4) n = KEPT_MAX * 3 / 4, e = NULL; KS->full = n; KS->max = n + n / 3; KS->rest = e ? 2 : KEPT_REST; KS->near = e && n <= 64; KS->amax = KS->max * 12 + 1024; _Static_assert(KEPT_MAX * 12 + 1024 < 1 << 18, "kslot.at"); KS->epoch = 1; KS->na = 1;   // place 0: none
    if (!(KS->a = calloc(KS->amax, sizeof *KS->a))) die("[vk] memory");
}
static void kept_drop(void) {   // all of them. A submission may still use them, so their pools wait for it
    if (KS->n) KS->drops++; KS->n = 0; KS->na = 1; KS->epoch++; KS->last = KS->t; memset(KS->t, 0, sizeof KS->t); uint64_t f = atomic_load(&g_fence) + 1, done = atomic_load(&g_done);   // f: the submission being recorded
    for (struct dpool *p; (p = KS->dp);) { KS->dp = p->next; p->fence = f; p->next = KS->old; KS->old = p; }
    for (struct dpool **p = &KS->old, *q; (q = *p);) { if (q->fence > done) { p = &q->next; continue; } *p = q->next; CK(vkResetDescriptorPool(g_dev, q->p, 0)); q->next = g_dpool_free; g_dpool_free = q; }
}
static uint64_t kept_used(const kslot *t) { uint64_t now = atomic_load_explicit(&g_fence, memory_order_relaxed) + 1; return now - (uint32_t)((uint32_t)now - t->used); }
static void kept_out(uint32_t at) {   // out of the table (as nvn_hm_del); the set stays with its shader
    kept *k = KEPT(at); kslot *t = kept_slot(at); uint32_t i = (uint32_t)(t - KS->t); k->used = kept_used(t);
    for (uint32_t j = i;;) {
        KS->t[i].at = 0; uint32_t h; do { j = (j + 1) & (KEPT_T - 1); if (!KS->t[j].at) goto done; h = kept_i(KS->t[j].h); } while (i <= j ? i < h && h <= j : i < h || h <= j);
        KS->t[i] = KS->t[j]; i = j; }
done: k->h[0] = 0; ((shader *)k->sh)->nfree++;
}
static __attribute__((noinline)) void kept_gone(uint64_t to) {   // the sets that name something that went before `to`
    uint64_t from = KS->gone, n = to - from; KS->gone = to; if (!KS->n) return; if (n > 256) { kept_drop(); return; }   // a new place, most likely: hardly any would stay
    uint64_t q[256], sig[2] = {0}; uint8_t view[256]; for (uint64_t i = 0; i < n; i++) { q[i] = atomic_load_explicit(&g_gone[(from + i) % NGONE].h, memory_order_relaxed); view[i] = atomic_load_explicit(&g_gone[(from + i) % NGONE].view, memory_order_relaxed) != 0; sig[view[i]] |= kept_bit(q[i]); }
    if (atomic_load_explicit(&g_ngone, memory_order_acquire) - from > NGONE - 16) { kept_drop(); return; }   // written over meanwhile
    for (uint32_t r = 0; r < KS->n; r++) {
        if (!(KS->sig[r][0] & sig[0]) && !(KS->sig[r][1] & sig[1])) continue;
        const kept *k = KEPT(KS->at[r]); if (!k->h[0]) continue; const shader *sh = k->sh; int out = 0;
        for (int i = 0; i < sh->e->nb && !out; i++) { int v = kept_view(sh->b[i].kind); uint64_t w = k->d[i].w[v]; if (sig[v] & kept_bit(w)) for (uint64_t j = 0; j < n && !out; j++) out = q[j] == w && view[j] == v; }
        if (out) { kept_out(KS->at[r]); KS->outs++; } }
}
static VkDescriptorSet kept_get(const shader *sh, const dinfo *d, uint64_t gone) {   // the set with this in it, or none. gone: g_ngone before anything in d was looked up
    if (!KS) kept_make(); if (KS->gone != gone) kept_gone(gone);
    uint32_t nb = sh->e->nb; uint64_t h[2]; nh128(d, 3 * nb, (uint64_t)(uintptr_t)sh, h); uint64_t h0 = KS->h[0] = h[0], h1 = KS->h[1] = h[1];
    for (uint32_t j = kept_i(KS->h); KS->t[j].at; j = (j + 1) & (KEPT_T - 1)) { kslot *t = &KS->t[j]; if (t->h[0] != h0 || t->h[1] != h1) continue;
        KS->hit++; t->used = (uint32_t)atomic_load_explicit(&g_fence, memory_order_relaxed) + 1; __builtin_prefetch(&KS->t[t->then << 1], 1); if (KS->last->then != j >> 1) KS->last->then = j >> 1; KS->last = t;
        if (g_look_check) { const kept *k = KEPT(t->at); g_look_n++; if ((k->sh != sh || memcmp(k->d, d, nb * sizeof *d) || k->s != t->s) && g_look_bad++ < 8) LOG("[RED] [vk] a kept descriptor set holds something else"); }
        return t->s; }
    return VK_NULL_HANDLE;
}
static void kept_why(const shader *sh, const dinfo *d) {   // what is new in it, for the log: against the nearest of a few of its shader's
    int best = 1 << 30, why = 6; uint32_t at = sh->kept; if (sh->kept_in == KS->epoch) for (int s = 0; s < 8 && at; s++, at = KEPT(at)->next) { const kept *k = KEPT(at); int n = 0, first = 6;
        for (int i = 0; i < sh->e->nb; i++) for (int j = 0; j < 3; j++) if (k->d[i].w[j] != d[i].w[j]) { if (!n++) { int kd = sh->b[i].kind; first = kept_view(kd) ? !j : kd == VKS_TBUF || kd == VKS_IBUF ? 2 : 3 + j; } break; }
        if (n < best) best = n, why = first; }
    KS->why[why]++;
}
static VkDescriptorSet kept_new(shader *sh, const dinfo *d) {   // after kept_get, for what it did not find
    uint32_t nb = sh->e->nb, at = 0; uint64_t now = atomic_load_explicit(&g_fence, memory_order_relaxed) + 1, done = atomic_load(&g_done); if (!(KS->made++ & 15)) kept_why(sh, d);
    if (sh->kept_in != KS->epoch) sh->kept_in = KS->epoch, sh->kept = sh->nfree = 0;
    int full = KS->n >= KS->full; if (sh->kept && (sh->nfree || full)) for (int i = 0; i < 8 && !at; i++) { const kept *k = KEPT(sh->kept); uint64_t used = k->h[0] ? kept_used(kept_slot(sh->kept)) : k->used; if (used <= done && (!k->h[0] || (full && used + KS->rest <= now))) at = sh->kept; sh->kept = k->next; }
    kept *k; if (at) { k = KEPT(at); KS->again++; if (k->h[0]) kept_out(at); sh->nfree--; }
    else {
        if (KS->n == KS->max || KS->na + 2 + nb > KS->amax) { kept_drop(); sh->kept_in = KS->epoch; sh->kept = sh->nfree = 0; }
        at = KS->na; KS->na += 2 + nb; k = KEPT(at); k->sh = sh; k->s = set_from(&KS->dp, sh->set); k->nr = KS->n++; KS->at[k->nr] = at; if (sh->kept) { kept *l = KEPT(sh->kept); k->next = l->next; l->next = at; } else sh->kept = k->next = at; }
    k->h[0] = KS->h[0]; k->h[1] = KS->h[1]; memcpy(k->d, d, nb * sizeof *d); uint64_t sig[2] = {0}; for (uint32_t i = 0; i < nb; i++) { int v = kept_view(sh->b[i].kind); sig[v] |= kept_bit(d[i].w[v]); } memcpy(KS->sig[k->nr], sig, sizeof sig);
    uint32_t j = kept_i(k->h); while (KS->t[j].at) j = (j + 1) & (KEPT_T - 1); KS->t[j] = (kslot){{k->h[0], k->h[1]}, k->s, (uint32_t)now, at, j >> 1}; KS->last->then = j >> 1; KS->last = &KS->t[j]; return k->s;
}
static void kept_tell(void) {   // every 300 presents
    static uint64_t a, b, c, o, r, w[8]; if (!KS) return; uint64_t v[8], sum = 0; for (int i = 0; i < 8; i++) sum += v[i] = KS->why[i] - w[i], w[i] = KS->why[i]; if (!sum) sum = 1; for (int i = 0; i < 8; i++) v[i] = v[i] * 100 / sum;
    VLOG("kept descriptor sets: %.0f found and %.0f written a frame, %u held, %.2f times a frame all dropped; %.1f a frame named something that went, %.1f given new content. New in them, of 100: a texture %u, a sampler %u, a buffer texture %u, a buffer's block %u, its place %u, its size %u, the first of its shader %u",
        (double)(KS->hit - a) / 300, (double)(KS->made - b) / 300, KS->n, (double)(KS->drops - c) / 300, (double)(KS->outs - o) / 300, (double)(KS->again - r) / 300, (unsigned)v[0], (unsigned)v[1], (unsigned)v[2], (unsigned)v[3], (unsigned)v[4], (unsigned)v[5], (unsigned)v[6]);
    a = KS->hit; b = KS->made; c = KS->drops; o = KS->outs; r = KS->again;
}
static uint32_t kept_n(void) { return KS ? KS->n : 0; }
void vk_kept(uint64_t *v) { v[0] = KS ? KS->hit : 0; v[1] = KS ? KS->made : 0; v[2] = KS ? KS->drops : 0; v[3] = KS ? KS->outs : 0; v[4] = KS ? KS->again : 0; }   // for the self-test
int vk_kept_ok(void) {   // for the self-test: the table holds each set that is in use, where a look finds it, and nothing else
    if (!KS) return 1; uint32_t in = 0, live = 0; for (uint32_t r = 0; r < KS->n; r++) { const kept *k = KEPT(KS->at[r]); if (!k->h[0]) continue; live++; uint32_t j = kept_i(k->h); while (KS->t[j].at && KS->t[j].at != KS->at[r]) j = (j + 1) & (KEPT_T - 1); if (!KS->t[j].at || KS->t[j].s != k->s || memcmp(KS->t[j].h, k->h, 16)) return 0; }
    for (uint32_t j = 0; j < KEPT_T; j++) in += KS->t[j].at != 0; return in == live;
}
// What a draw's sets are bound as. A set stays bound while the layouts of the sets below it and its own stay the same
static struct { VkCommandBuffer cb; VkDescriptorSetLayout lay[3]; VkDescriptorSet s[3]; uint32_t off[3][DYN_MAX]; } BS;
static void sets_bind(VkCommandBuffer cb, VkPipelineLayout lay, const shader *const sh[3], const VkDescriptorSet set[3]) {
    if (!(g_perf & DM_PERF_SETS)) { for (uint32_t i = 0; i < 3; i++) if (set[i]) vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, lay, i, 1, &set[i], sh[i]->ndyn, g_doff[i]); return; }
    if (BS.cb != cb) { memset(&BS, 0, sizeof BS); BS.cb = cb; }
    uint32_t off[3 * DYN_MAX], no = 0, first = 0, n = 0; int chain = 1; VkDescriptorSet run[3];
    for (uint32_t i = 0; i < 4; i++) {
        int need = 0; if (i < 3) { VkDescriptorSetLayout l = sh[i] ? sh[i]->set : g_no_lay; if (BS.lay[i] != l) { chain = 0; BS.lay[i] = l; }
            if (!chain) BS.s[i] = VK_NULL_HANDLE;
            need = set[i] && (BS.s[i] != set[i] || memcmp(BS.off[i], g_doff[i], sh[i]->ndyn * 4u)); }
        if (!need) { if (n) vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, lay, first, n, run, no, off); n = no = 0; continue; }
        if (!n) first = i; run[n++] = set[i]; BS.s[i] = set[i]; memcpy(BS.off[i], g_doff[i], sh[i]->ndyn * 4u); memcpy(off + no, g_doff[i], sh[i]->ndyn * 4u); no += sh[i]->ndyn; }
}
