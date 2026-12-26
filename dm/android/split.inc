// DM_PERF 128 (2026-12-23): the driver's part of the recording on a thread of its own ("vk-record"). The recording thread needs 15 to 20 ms of one core for Tartarus' hall and is as much of a limit at 60 fps as the
// GPU; a good part of that is the driver's: some ten thousand vkCmd calls a frame and the submissions. Here a call is written into a ring as its executor and its arguments (what they point at copied along) and the
// second thread makes it, in the same order; the submission goes the same way, so the recording thread waits for the other one only before a present, before a command buffer comes out of a pool the other thread
// records into, and when the ring is full. What gives an answer (creating, allocating, writing descriptor sets) stays where it was: the ring hands over with release and acquire, so a set is written before it is bound.
// Without the switch in this run the driver's own functions are called and nothing here is in the way; in a turn without it (DM_PERF_AB) q_* pass the call on
#define SPLIT_FUNCS(F) \
    F(vkBeginCommandBuffer) F(vkEndCommandBuffer) F(vkCmdPipelineBarrier2) F(vkCmdCopyBuffer) F(vkCmdFillBuffer) F(vkCmdUpdateBuffer) F(vkCmdCopyBufferToImage) F(vkCmdCopyImageToBuffer) F(vkCmdCopyImage) F(vkCmdBlitImage) \
    F(vkCmdResolveImage) F(vkCmdBeginRendering) F(vkCmdEndRendering) F(vkCmdClearAttachments) F(vkCmdClearColorImage) F(vkCmdClearDepthStencilImage) F(vkCmdPushConstants) F(vkCmdBindPipeline) F(vkCmdBindDescriptorSets) \
    F(vkCmdBindVertexBuffers2) F(vkCmdBindIndexBuffer) F(vkCmdDraw) F(vkCmdDrawIndexed) F(vkCmdDrawIndirect) F(vkCmdDrawIndexedIndirect) F(vkCmdDrawIndirectCount) F(vkCmdDrawIndexedIndirectCount) F(vkCmdDispatch) \
    F(vkCmdDispatchIndirect) F(vkCmdSetViewportWithCount) F(vkCmdSetScissorWithCount) F(vkCmdSetCullMode) F(vkCmdSetFrontFace) F(vkCmdSetPrimitiveTopology) F(vkCmdSetPrimitiveRestartEnable) \
    F(vkCmdSetRasterizerDiscardEnable) F(vkCmdSetDepthTestEnable) F(vkCmdSetDepthWriteEnable) F(vkCmdSetDepthCompareOp) F(vkCmdSetStencilTestEnable) F(vkCmdSetStencilOp) F(vkCmdSetStencilCompareMask) \
    F(vkCmdSetStencilWriteMask) F(vkCmdSetStencilReference) F(vkCmdSetDepthBiasEnable) F(vkCmdSetDepthBias) F(vkCmdSetBlendConstants) F(vkCmdExecuteCommands) \
    F(vkCmdResetQueryPool) F(vkCmdWriteTimestamp2) F(vkCmdBeginQuery) F(vkCmdEndQuery)
#define F(n) static PFN_##n r_##n;
SPLIT_FUNCS(F)
#undef F
#define DIRECT(n) (r_##n ? r_##n : n)   // for a command buffer of its own, on any thread
typedef void (*sp_fn)(const void *); typedef struct { sp_fn x; uint64_t n; } sp_head;   // n: bytes to the next one; x NULL: nothing here, the ring's end
enum { SP_BATCH = 32 << 10 };
static struct {
    uint8_t *b; uint64_t size, w, next, lim, told; int on, th, slow;   // the recording thread's: where it writes, the end of what it writes now, how far it may without looking, what the other one was told of
    uint64_t calls, waits, wait_ns, wakes;
    _Alignas(64) _Atomic uint64_t pub; _Atomic int asleep; _Alignas(64) _Atomic uint64_t done; _Atomic int want; _Atomic uint64_t subs, busy;   // subs: the newest submission the driver has
    pthread_mutex_t mu; pthread_cond_t go, back;
} SP = {.mu = PTHREAD_MUTEX_INITIALIZER, .go = PTHREAD_COND_INITIALIZER, .back = PTHREAD_COND_INITIALIZER};
static void sp_publish(void) {
    if (SP.told == SP.w) return; SP.told = SP.w; atomic_store(&SP.pub, SP.w);
    if (atomic_load(&SP.asleep)) { SP.wakes++; pthread_mutex_lock(&SP.mu); pthread_cond_signal(&SP.go); pthread_mutex_unlock(&SP.mu); }
}
static void sp_until(uint64_t at) {   // until the second thread is past it
    sp_publish(); if (atomic_load(&SP.done) >= at) return; uint64_t t = now_ns(); SP.waits++;
    for (int i = 0; i < 2000; i++) if (atomic_load_explicit(&SP.done, memory_order_acquire) >= at) goto out;
    pthread_mutex_lock(&SP.mu); atomic_store(&SP.want, 1); while (atomic_load(&SP.done) < at) pthread_cond_wait(&SP.back, &SP.mu); atomic_store(&SP.want, 0); pthread_mutex_unlock(&SP.mu);
out: SP.wait_ns += now_ns() - t;
}
static void sp_drain(void) { if (SP.th) sp_until(SP.w); }
static __attribute__((noinline)) void sp_room(uint64_t n) {   // n bytes in one piece at SP.w
    if (n > SP.size / 4) die("[vk] a command of %llu bytes", (unsigned long long)n);
    uint64_t left = SP.size - (SP.w & (SP.size - 1));
    if (n > left) { if (SP.w + left > atomic_load(&SP.done) + SP.size) sp_until(SP.w + left - SP.size); *(sp_head *)(SP.b + (SP.w & (SP.size - 1))) = (sp_head){NULL, left}; SP.w += left; left = SP.size; }
    if (SP.w + n > atomic_load(&SP.done) + SP.size) sp_until(SP.w + n - SP.size);
    uint64_t a = SP.w + left, b = atomic_load(&SP.done) + SP.size; SP.lim = a < b ? a : b;
}
static inline void *sp_take(sp_fn x, size_t bytes) { uint64_t n = (sizeof(sp_head) + bytes + 15) & ~15ull; if (SP.w + n > SP.lim) sp_room(n); sp_head *h = (sp_head *)(SP.b + (SP.w & (SP.size - 1))); h->x = x; h->n = n; SP.next = SP.w + n; return h + 1; }
static inline void sp_end(void) { SP.w = SP.next; SP.calls++; if (SP.w - SP.told >= SP_BATCH) sp_publish(); }
static inline void sp_rest(void) {
#if defined __aarch64__
    __asm__ volatile("isb");
#elif defined __x86_64__
    __builtin_ia32_pause();
#endif
}
static void *sp_thread(void *a) {
    (void)a; pthread_setname_np("vk-record"); void dm_perf_second(void); dm_perf_second(); uint64_t r = 0;
    for (;;) {
        uint64_t e = atomic_load_explicit(&SP.pub, memory_order_acquire);
        for (int i = 0; e == r && i < 400; i++) { sp_rest(); e = atomic_load_explicit(&SP.pub, memory_order_acquire); }   // some microseconds: the next batch is often on its way
        if (e == r) { pthread_mutex_lock(&SP.mu); atomic_store(&SP.asleep, 1); while (atomic_load(&SP.pub) == r) pthread_cond_wait(&SP.go, &SP.mu); atomic_store(&SP.asleep, 0); pthread_mutex_unlock(&SP.mu); continue; }
        uint64_t t = now_ns(), told = r; if (SP.slow) { struct timespec w = {0, SP.slow * 1000l}; nanosleep(&w, NULL); }
        while (r != e) { const sp_head *h = (const sp_head *)(SP.b + (r & (SP.size - 1))); if (h->x) h->x(h + 1); r += h->n; if (r - told >= SP_BATCH && r != e) { told = r; atomic_store(&SP.done, r); if (atomic_load(&SP.want)) { pthread_mutex_lock(&SP.mu); pthread_cond_signal(&SP.back); pthread_mutex_unlock(&SP.mu); } } }
        atomic_fetch_add_explicit(&SP.busy, now_ns() - t, memory_order_relaxed); atomic_store(&SP.done, r); if (atomic_load(&SP.want)) { pthread_mutex_lock(&SP.mu); pthread_cond_signal(&SP.back); pthread_mutex_unlock(&SP.mu); }
    }
    return NULL;
}

// ================= One function each: q_ writes it down (or passes it on), x_ makes the call =================
#define SP0(n) static void x_##n(const void *p) { r_##n(*(const VkCommandBuffer *)p); } static VKAPI_ATTR void VKAPI_CALL q_##n(VkCommandBuffer cb) { if (!SP.on) { r_##n(cb); return; } *(VkCommandBuffer *)sp_take(x_##n, sizeof cb) = cb; sp_end(); }
#define SP_(n, FIELDS, PARAMS, ARGS, FROM) typedef struct { VkCommandBuffer cb; FIELDS } s_##n; static void x_##n(const void *p) { const s_##n *s = p; r_##n FROM; } \
    static VKAPI_ATTR void VKAPI_CALL q_##n PARAMS { if (!SP.on) { r_##n ARGS; return; } *(s_##n *)sp_take(x_##n, sizeof(s_##n)) = (s_##n){SP_LIST ARGS}; sp_end(); }
#define SP_LIST(...) __VA_ARGS__
#define SP1(n, A) SP_(n, A a;, (VkCommandBuffer cb, A a), (cb, a), (s->cb, s->a))
#define SP2(n, A, B) SP_(n, A a; B b;, (VkCommandBuffer cb, A a, B b), (cb, a, b), (s->cb, s->a, s->b))
#define SP3(n, A, B, D) SP_(n, A a; B b; D d;, (VkCommandBuffer cb, A a, B b, D d), (cb, a, b, d), (s->cb, s->a, s->b, s->d))
#define SP4(n, A, B, D, E) SP_(n, A a; B b; D d; E e;, (VkCommandBuffer cb, A a, B b, D d, E e), (cb, a, b, d, e), (s->cb, s->a, s->b, s->d, s->e))
#define SP5(n, A, B, D, E, G) SP_(n, A a; B b; D d; E e; G g;, (VkCommandBuffer cb, A a, B b, D d, E e, G g), (cb, a, b, d, e, g), (s->cb, s->a, s->b, s->d, s->e, s->g))
#define SP6(n, A, B, D, E, G, H) SP_(n, A a; B b; D d; E e; G g; H h;, (VkCommandBuffer cb, A a, B b, D d, E e, G g, H h), (cb, a, b, d, e, g, h), (s->cb, s->a, s->b, s->d, s->e, s->g, s->h))
SP0(vkCmdEndRendering)
SP1(vkCmdSetCullMode, VkCullModeFlags) SP1(vkCmdSetFrontFace, VkFrontFace) SP1(vkCmdSetPrimitiveTopology, VkPrimitiveTopology) SP1(vkCmdSetPrimitiveRestartEnable, VkBool32) SP1(vkCmdSetRasterizerDiscardEnable, VkBool32)
SP1(vkCmdSetDepthTestEnable, VkBool32) SP1(vkCmdSetDepthWriteEnable, VkBool32) SP1(vkCmdSetDepthCompareOp, VkCompareOp) SP1(vkCmdSetStencilTestEnable, VkBool32) SP1(vkCmdSetDepthBiasEnable, VkBool32)
SP2(vkCmdBindPipeline, VkPipelineBindPoint, VkPipeline) SP2(vkCmdDispatchIndirect, VkBuffer, VkDeviceSize) SP2(vkCmdSetStencilCompareMask, VkStencilFaceFlags, uint32_t) SP2(vkCmdSetStencilWriteMask, VkStencilFaceFlags, uint32_t)
SP2(vkCmdSetStencilReference, VkStencilFaceFlags, uint32_t) SP2(vkCmdEndQuery, VkQueryPool, uint32_t)
SP3(vkCmdBindIndexBuffer, VkBuffer, VkDeviceSize, VkIndexType) SP3(vkCmdDispatch, uint32_t, uint32_t, uint32_t) SP3(vkCmdSetDepthBias, float, float, float) SP3(vkCmdResetQueryPool, VkQueryPool, uint32_t, uint32_t)
SP3(vkCmdWriteTimestamp2, VkPipelineStageFlags2, VkQueryPool, uint32_t) SP3(vkCmdBeginQuery, VkQueryPool, uint32_t, VkQueryControlFlags)
SP4(vkCmdDraw, uint32_t, uint32_t, uint32_t, uint32_t) SP4(vkCmdDrawIndirect, VkBuffer, VkDeviceSize, uint32_t, uint32_t) SP4(vkCmdDrawIndexedIndirect, VkBuffer, VkDeviceSize, uint32_t, uint32_t) SP4(vkCmdFillBuffer, VkBuffer, VkDeviceSize, VkDeviceSize, uint32_t)
SP5(vkCmdDrawIndexed, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) SP5(vkCmdSetStencilOp, VkStencilFaceFlags, VkStencilOp, VkStencilOp, VkStencilOp, VkCompareOp)
SP6(vkCmdDrawIndirectCount, VkBuffer, VkDeviceSize, VkBuffer, VkDeviceSize, uint32_t, uint32_t) SP6(vkCmdDrawIndexedIndirectCount, VkBuffer, VkDeviceSize, VkBuffer, VkDeviceSize, uint32_t, uint32_t)
// Those that point at something: s_ first, then the arrays, each at a multiple of 8
#define UP8(n) (((size_t)(n) + 7) & ~(size_t)7)
static inline uint8_t *sp_copy(uint8_t *to, const void *from, size_t n) { if (n) memcpy(to, from, n); return to + UP8(n); }
#define SPA(n) static void x_##n(const void *p_); static VKAPI_ATTR void VKAPI_CALL q_##n
SPA(vkCmdSetBlendConstants)(VkCommandBuffer cb, const float c[4]) { if (!SP.on) { r_vkCmdSetBlendConstants(cb, c); return; } uint8_t *p = sp_take(x_vkCmdSetBlendConstants, 24); memcpy(p, &cb, 8); memcpy(p + 8, c, 16); sp_end(); }
static void x_vkCmdSetBlendConstants(const void *p) { r_vkCmdSetBlendConstants(*(const VkCommandBuffer *)p, (const float *)p + 2); }
typedef struct { VkCommandBuffer cb; VkPipelineLayout l; VkShaderStageFlags st; uint32_t off, n; } s_push;
SPA(vkCmdPushConstants)(VkCommandBuffer cb, VkPipelineLayout l, VkShaderStageFlags st, uint32_t off, uint32_t n, const void *v) { if (!SP.on) { r_vkCmdPushConstants(cb, l, st, off, n, v); return; } s_push *s = sp_take(x_vkCmdPushConstants, sizeof *s + n); *s = (s_push){cb, l, st, off, n}; memcpy(s + 1, v, n); sp_end(); }
static void x_vkCmdPushConstants(const void *p) { const s_push *s = p; r_vkCmdPushConstants(s->cb, s->l, s->st, s->off, s->n, s + 1); }
typedef struct { VkCommandBuffer cb; VkPipelineLayout l; VkPipelineBindPoint bp; uint32_t first, n, nd; } s_sets;
SPA(vkCmdBindDescriptorSets)(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipelineLayout l, uint32_t first, uint32_t n, const VkDescriptorSet *set, uint32_t nd, const uint32_t *dyn) {
    if (!SP.on) { r_vkCmdBindDescriptorSets(cb, bp, l, first, n, set, nd, dyn); return; } s_sets *s = sp_take(x_vkCmdBindDescriptorSets, UP8(sizeof *s) + 8 * n + 4 * nd); *s = (s_sets){cb, l, bp, first, n, nd}; sp_copy(sp_copy((uint8_t *)s + UP8(sizeof *s), set, 8 * n), dyn, 4 * nd); sp_end(); }
static void x_vkCmdBindDescriptorSets(const void *p) { const s_sets *s = p; const uint8_t *a = (const uint8_t *)p + UP8(sizeof *s); r_vkCmdBindDescriptorSets(s->cb, s->bp, s->l, s->first, s->n, (const VkDescriptorSet *)a, s->nd, s->nd ? (const uint32_t *)(a + 8 * s->n) : NULL); }
typedef struct { VkCommandBuffer cb; uint32_t first, n, sz, st; } s_vb;
SPA(vkCmdBindVertexBuffers2)(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkBuffer *b, const VkDeviceSize *o, const VkDeviceSize *sz, const VkDeviceSize *st) {
    if (!SP.on) { r_vkCmdBindVertexBuffers2(cb, first, n, b, o, sz, st); return; } s_vb *s = sp_take(x_vkCmdBindVertexBuffers2, sizeof *s + 32 * n); *s = (s_vb){cb, first, n, sz != NULL, st != NULL}; uint8_t *a = sp_copy(sp_copy((uint8_t *)(s + 1), b, 8 * n), o, 8 * n); if (sz) a = sp_copy(a, sz, 8 * n); if (st) sp_copy(a, st, 8 * n); sp_end(); }
static void x_vkCmdBindVertexBuffers2(const void *p) { const s_vb *s = p; const VkDeviceSize *a = (const VkDeviceSize *)(s + 1); uint32_t n = s->n; r_vkCmdBindVertexBuffers2(s->cb, s->first, n, (const VkBuffer *)a, a + n, s->sz ? a + 2 * n : NULL, s->st ? a + (s->sz ? 3 : 2) * n : NULL); }
typedef struct { VkCommandBuffer cb; uint64_t n; } s_n;
SPA(vkCmdSetViewportWithCount)(VkCommandBuffer cb, uint32_t n, const VkViewport *v) { if (!SP.on) { r_vkCmdSetViewportWithCount(cb, n, v); return; } s_n *s = sp_take(x_vkCmdSetViewportWithCount, sizeof *s + n * sizeof *v); *s = (s_n){cb, n}; memcpy(s + 1, v, n * sizeof *v); sp_end(); }
static void x_vkCmdSetViewportWithCount(const void *p) { const s_n *s = p; r_vkCmdSetViewportWithCount(s->cb, (uint32_t)s->n, (const VkViewport *)(s + 1)); }
SPA(vkCmdSetScissorWithCount)(VkCommandBuffer cb, uint32_t n, const VkRect2D *v) { if (!SP.on) { r_vkCmdSetScissorWithCount(cb, n, v); return; } s_n *s = sp_take(x_vkCmdSetScissorWithCount, sizeof *s + n * sizeof *v); *s = (s_n){cb, n}; memcpy(s + 1, v, n * sizeof *v); sp_end(); }
static void x_vkCmdSetScissorWithCount(const void *p) { const s_n *s = p; r_vkCmdSetScissorWithCount(s->cb, (uint32_t)s->n, (const VkRect2D *)(s + 1)); }
SPA(vkCmdExecuteCommands)(VkCommandBuffer cb, uint32_t n, const VkCommandBuffer *v) { if (!SP.on) { r_vkCmdExecuteCommands(cb, n, v); return; } s_n *s = sp_take(x_vkCmdExecuteCommands, sizeof *s + n * sizeof *v); *s = (s_n){cb, n}; memcpy(s + 1, v, n * sizeof *v); sp_end(); }
static void x_vkCmdExecuteCommands(const void *p) { const s_n *s = p; r_vkCmdExecuteCommands(s->cb, (uint32_t)s->n, (const VkCommandBuffer *)(s + 1)); }
typedef struct { VkCommandBuffer cb; uint32_t na, nr; } s_ca;
SPA(vkCmdClearAttachments)(VkCommandBuffer cb, uint32_t na, const VkClearAttachment *a, uint32_t nr, const VkClearRect *r) { if (!SP.on) { r_vkCmdClearAttachments(cb, na, a, nr, r); return; } s_ca *s = sp_take(x_vkCmdClearAttachments, sizeof *s + UP8(na * sizeof *a) + nr * sizeof *r); *s = (s_ca){cb, na, nr}; sp_copy(sp_copy((uint8_t *)(s + 1), a, na * sizeof *a), r, nr * sizeof *r); sp_end(); }
static void x_vkCmdClearAttachments(const void *p) { const s_ca *s = p; const uint8_t *a = (const uint8_t *)(s + 1); r_vkCmdClearAttachments(s->cb, s->na, (const VkClearAttachment *)a, s->nr, (const VkClearRect *)(a + UP8(s->na * sizeof(VkClearAttachment)))); }
typedef struct { VkCommandBuffer cb; uint64_t a, b; VkImageLayout la, lb; uint32_t n, f; } s_cp;   // copies: from, to, their layouts
#define SP_COPY(n_, PARAMS, ARGS, T, PACK, CALL) SPA(n_) PARAMS { if (!SP.on) { r_##n_ ARGS; return; } s_cp *s = sp_take(x_##n_, sizeof *s + n * sizeof(T)); *s = (s_cp)PACK; memcpy(s + 1, r, n * sizeof(T)); sp_end(); } \
    static void x_##n_(const void *p_) { const s_cp *s = p_; const T *r = (const T *)(s + 1); r_##n_ CALL; }
#define H_(T, v) ((T)(uintptr_t)(v))
#define U_(v) ((uint64_t)(uintptr_t)(v))
#define L_(...) {__VA_ARGS__}
SP_COPY(vkCmdCopyBuffer, (VkCommandBuffer cb, VkBuffer a, VkBuffer b, uint32_t n, const VkBufferCopy *r), (cb, a, b, n, r), VkBufferCopy, L_(cb, U_(a), U_(b), 0, 0, n, 0), (s->cb, H_(VkBuffer, s->a), H_(VkBuffer, s->b), s->n, r))
SP_COPY(vkCmdCopyBufferToImage, (VkCommandBuffer cb, VkBuffer a, VkImage b, VkImageLayout lb, uint32_t n, const VkBufferImageCopy *r), (cb, a, b, lb, n, r), VkBufferImageCopy, L_(cb, U_(a), U_(b), 0, lb, n, 0), (s->cb, H_(VkBuffer, s->a), H_(VkImage, s->b), s->lb, s->n, r))
SP_COPY(vkCmdCopyImageToBuffer, (VkCommandBuffer cb, VkImage a, VkImageLayout la, VkBuffer b, uint32_t n, const VkBufferImageCopy *r), (cb, a, la, b, n, r), VkBufferImageCopy, L_(cb, U_(a), U_(b), la, 0, n, 0), (s->cb, H_(VkImage, s->a), s->la, H_(VkBuffer, s->b), s->n, r))
SP_COPY(vkCmdCopyImage, (VkCommandBuffer cb, VkImage a, VkImageLayout la, VkImage b, VkImageLayout lb, uint32_t n, const VkImageCopy *r), (cb, a, la, b, lb, n, r), VkImageCopy, L_(cb, U_(a), U_(b), la, lb, n, 0), (s->cb, H_(VkImage, s->a), s->la, H_(VkImage, s->b), s->lb, s->n, r))
SP_COPY(vkCmdResolveImage, (VkCommandBuffer cb, VkImage a, VkImageLayout la, VkImage b, VkImageLayout lb, uint32_t n, const VkImageResolve *r), (cb, a, la, b, lb, n, r), VkImageResolve, L_(cb, U_(a), U_(b), la, lb, n, 0), (s->cb, H_(VkImage, s->a), s->la, H_(VkImage, s->b), s->lb, s->n, r))
SP_COPY(vkCmdBlitImage, (VkCommandBuffer cb, VkImage a, VkImageLayout la, VkImage b, VkImageLayout lb, uint32_t n, const VkImageBlit *r, VkFilter f), (cb, a, la, b, lb, n, r, f), VkImageBlit, L_(cb, U_(a), U_(b), la, lb, n, f), (s->cb, H_(VkImage, s->a), s->la, H_(VkImage, s->b), s->lb, s->n, r, (VkFilter)s->f))
typedef struct { VkCommandBuffer cb; VkImage i; VkClearValue v; VkImageLayout l; uint32_t n; } s_ci;
SPA(vkCmdClearColorImage)(VkCommandBuffer cb, VkImage i, VkImageLayout l, const VkClearColorValue *v, uint32_t n, const VkImageSubresourceRange *r) { if (!SP.on) { r_vkCmdClearColorImage(cb, i, l, v, n, r); return; } s_ci *s = sp_take(x_vkCmdClearColorImage, sizeof *s + n * sizeof *r); *s = (s_ci){cb, i, {.color = *v}, l, n}; memcpy(s + 1, r, n * sizeof *r); sp_end(); }
static void x_vkCmdClearColorImage(const void *p) { const s_ci *s = p; r_vkCmdClearColorImage(s->cb, s->i, s->l, &s->v.color, s->n, (const VkImageSubresourceRange *)(s + 1)); }
SPA(vkCmdClearDepthStencilImage)(VkCommandBuffer cb, VkImage i, VkImageLayout l, const VkClearDepthStencilValue *v, uint32_t n, const VkImageSubresourceRange *r) { if (!SP.on) { r_vkCmdClearDepthStencilImage(cb, i, l, v, n, r); return; } s_ci *s = sp_take(x_vkCmdClearDepthStencilImage, sizeof *s + n * sizeof *r); *s = (s_ci){cb, i, {.depthStencil = *v}, l, n}; memcpy(s + 1, r, n * sizeof *r); sp_end(); }
static void x_vkCmdClearDepthStencilImage(const void *p) { const s_ci *s = p; r_vkCmdClearDepthStencilImage(s->cb, s->i, s->l, &s->v.depthStencil, s->n, (const VkImageSubresourceRange *)(s + 1)); }
typedef struct { VkCommandBuffer cb; VkBuffer b; VkDeviceSize off, n; } s_ub;
SPA(vkCmdUpdateBuffer)(VkCommandBuffer cb, VkBuffer b, VkDeviceSize off, VkDeviceSize n, const void *v) { if (!SP.on) { r_vkCmdUpdateBuffer(cb, b, off, n, v); return; } s_ub *s = sp_take(x_vkCmdUpdateBuffer, sizeof *s + n); *s = (s_ub){cb, b, off, n}; memcpy(s + 1, v, n); sp_end(); }
static void x_vkCmdUpdateBuffer(const void *p) { const s_ub *s = p; r_vkCmdUpdateBuffer(s->cb, s->b, s->off, s->n, s + 1); }
typedef struct { VkCommandBuffer cb; VkDependencyInfo d; } s_dep;
SPA(vkCmdPipelineBarrier2)(VkCommandBuffer cb, const VkDependencyInfo *d) {
    if (!SP.on) { r_vkCmdPipelineBarrier2(cb, d); return; } if (d->pNext) die("[vk] split: a barrier with more to it");
    size_t m = d->memoryBarrierCount * sizeof(VkMemoryBarrier2), b = d->bufferMemoryBarrierCount * sizeof(VkBufferMemoryBarrier2), i = d->imageMemoryBarrierCount * sizeof(VkImageMemoryBarrier2);
    s_dep *s = sp_take(x_vkCmdPipelineBarrier2, sizeof *s + m + b + i); *s = (s_dep){cb, *d}; sp_copy(sp_copy(sp_copy((uint8_t *)(s + 1), d->pMemoryBarriers, m), d->pBufferMemoryBarriers, b), d->pImageMemoryBarriers, i); sp_end(); }
static void x_vkCmdPipelineBarrier2(const void *p) { s_dep s = *(const s_dep *)p; const uint8_t *a = (const uint8_t *)((const s_dep *)p + 1);   // each a multiple of 8 long
    s.d.pMemoryBarriers = (const VkMemoryBarrier2 *)a; a += s.d.memoryBarrierCount * sizeof(VkMemoryBarrier2); s.d.pBufferMemoryBarriers = (const VkBufferMemoryBarrier2 *)a; a += s.d.bufferMemoryBarrierCount * sizeof(VkBufferMemoryBarrier2); s.d.pImageMemoryBarriers = (const VkImageMemoryBarrier2 *)a; r_vkCmdPipelineBarrier2(s.cb, &s.d); }
typedef struct { VkCommandBuffer cb; VkRenderingInfo r; VkRenderingAttachmentInfo a[10]; } s_rend;
SPA(vkCmdBeginRendering)(VkCommandBuffer cb, const VkRenderingInfo *r) {
    if (!SP.on) { r_vkCmdBeginRendering(cb, r); return; } if (r->pNext || r->colorAttachmentCount > 8) die("[vk] split: a pass with more to it"); s_rend *s = sp_take(x_vkCmdBeginRendering, sizeof *s); s->cb = cb; s->r = *r;
    for (uint32_t k = 0; k < r->colorAttachmentCount; k++) { s->a[k] = r->pColorAttachments[k]; if (s->a[k].pNext) die("[vk] split: a target with more to it"); } if (r->pDepthAttachment) s->a[8] = *r->pDepthAttachment; if (r->pStencilAttachment) s->a[9] = *r->pStencilAttachment; sp_end(); }
static void x_vkCmdBeginRendering(const void *p) { const s_rend *s = p; VkRenderingInfo r = s->r; r.pColorAttachments = s->a; if (r.pDepthAttachment) r.pDepthAttachment = &s->a[8]; if (r.pStencilAttachment) r.pStencilAttachment = &s->a[9]; r_vkCmdBeginRendering(s->cb, &r); }
typedef struct { VkCommandBuffer cb; VkCommandBufferBeginInfo b; VkCommandBufferInheritanceInfo i; VkCommandBufferInheritanceRenderingInfo r; VkFormat f[8]; } s_begin;
static void x_vkBeginCommandBuffer(const void *p) { const s_begin *s = p; VkCommandBufferBeginInfo b = s->b; VkCommandBufferInheritanceInfo i = s->i; VkCommandBufferInheritanceRenderingInfo r = s->r; if (b.pInheritanceInfo) { b.pInheritanceInfo = &i; i.pNext = &r; r.pColorAttachmentFormats = s->f; } CK(r_vkBeginCommandBuffer(s->cb, &b)); }
static VKAPI_ATTR VkResult VKAPI_CALL q_vkBeginCommandBuffer(VkCommandBuffer cb, const VkCommandBufferBeginInfo *b) {
    if (!SP.on) return r_vkBeginCommandBuffer(cb, b); s_begin *s = sp_take(x_vkBeginCommandBuffer, sizeof *s); s->cb = cb; s->b = *b; if (b->pNext) die("[vk] split: a command buffer with more to it");
    if (b->pInheritanceInfo) { s->i = *b->pInheritanceInfo; const VkCommandBufferInheritanceRenderingInfo *r = s->i.pNext; if (!r || r->sType != VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO || r->pNext || r->colorAttachmentCount > 8) die("[vk] split: a second command buffer of another kind"); s->r = *r; memcpy(s->f, r->pColorAttachmentFormats, r->colorAttachmentCount * sizeof(VkFormat)); }
    sp_end(); return VK_SUCCESS; }
static void x_vkEndCommandBuffer(const void *p) { CK(r_vkEndCommandBuffer(*(const VkCommandBuffer *)p)); }
static VKAPI_ATTR VkResult VKAPI_CALL q_vkEndCommandBuffer(VkCommandBuffer cb) { if (!SP.on) return r_vkEndCommandBuffer(cb); *(VkCommandBuffer *)sp_take(x_vkEndCommandBuffer, sizeof cb) = cb; sp_end(); return VK_SUCCESS; }

// The submission: signals the timeline's value f (and signal, after wait, for the window)
typedef struct { VkCommandBuffer cb, up; VkSemaphore wait, signal; uint64_t f, *t_sub; _Atomic int *left; } s_submit;   // left: pieces of textures that are not in order yet (texjob.inc)
static void tj_wait(_Atomic int *left);
static void sub_submit(const void *p) {
    const s_submit *s = p; const VkPipelineStageFlags2 all = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; VkCommandBufferSubmitInfo cs[2] = {{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = s->up ? s->up : s->cb}, {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = s->cb}};   // up: what goes before it (up_cb)
    VkSemaphoreSubmitInfo sg[2] = {{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = g_tl, .value = s->f, .stageMask = all}, {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = s->signal, .stageMask = all}}, wt = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = s->wait, .stageMask = all};
    VkSubmitInfo2 si = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .waitSemaphoreInfoCount = s->wait ? 1 : 0, .pWaitSemaphoreInfos = &wt, .commandBufferInfoCount = s->up ? 2 : 1, .pCommandBufferInfos = cs, .signalSemaphoreInfoCount = s->signal ? 2 : 1, .pSignalSemaphoreInfos = sg};
    tj_wait(s->left); *s->t_sub = now_ns(); pthread_mutex_lock(&g_qmu); CK(vkQueueSubmit2(g_q, 1, &si, VK_NULL_HANDLE)); pthread_mutex_unlock(&g_qmu); atomic_store(&SP.subs, s->f);
}
static void sp_submit(const s_submit *s) { if (!SP.on) { sub_submit(s); return; } *(s_submit *)sp_take(sub_submit, sizeof *s) = *s; sp_end(); sp_publish(); }
static void sp_submitted(uint64_t f) { while (atomic_load(&SP.subs) < f) { struct timespec t = {0, 50000}; nanosleep(&t, NULL); } }   // any thread, before it submits something of its own that has to come after f
static void sp_init(void) {   // the device's functions are known
    if (!(dm_perf_any() & DM_PERF_SPLIT)) return;
    const char *e = getenv("DM_VK_SPLIT_RING"); int m = e ? atoi(e) : 0; SP.size = m >= 18 && m <= 24 ? 1ull << m : 8 << 20;   // DM_VK_SPLIT_RING=19: a ring of 512 KB, for the self-test: it wraps and fills up. DM_VK_SPLIT_SLOW=<microseconds>: the second thread waits that long before each batch, so that what must wait for it is seen to
    if ((e = getenv("DM_VK_SPLIT_SLOW"))) SP.slow = atoi(e);
    SP.b = mmap(NULL, SP.size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); if (SP.b == MAP_FAILED) { SP.b = NULL; return; } pthread_t th; if (pthread_create(&th, NULL, sp_thread, NULL)) return; pthread_detach(th); SP.th = 1;
#define F(n) r_##n = n; n = q_##n;
    SPLIT_FUNCS(F)
#undef F
    VLOG("the driver's calls have a thread of their own (DM_PERF %d)", DM_PERF_SPLIT);
}
static void sp_begin(int on) { on = on && SP.th; if (SP.on && !on) sp_drain(); SP.on = on; }   // between submissions
void vk_split_tell(uint64_t frames) {   // and the benchmark's
    static uint64_t c, w, n, k, b; if (!SP.th) return; uint64_t y = atomic_load(&SP.busy);
    if (SP.calls != c) VLOG("second thread: %.0f calls a frame, %.2f ms of them; a ring of %llu KB, woken %.1f times, waited for %.1f times, %.2f ms a frame", (double)(SP.calls - c) / (double)frames, (double)(y - b) / 1e6 / (double)frames, (unsigned long long)SP.size >> 10, (double)(SP.wakes - k) / (double)frames, (double)(SP.waits - n) / (double)frames, (double)(SP.wait_ns - w) / 1e6 / (double)frames);
    c = SP.calls; w = SP.wait_ns; n = SP.waits; k = SP.wakes; b = y;
}
