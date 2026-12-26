// The driver's segments c0 and c2 (DMSH_DRV_SIZE bytes each), which the host fills from the bound state. Two draws' differ in the number of the first instance at most, so a content is written once and stays (2026-12-25).
// Until then each submission wrote its own into memory of that submission, and the sets kept for a shader that reads one (sets.inc) were others for each such piece of memory
enum { DS_N = 2048, DS_OWN = 256, DS_T = 2 * DS_N };   // contents; places for one dispatch each; the table, by what is in them
static struct {
    VkBuffer b; uint8_t *p; uint32_t n, max, own; uint64_t full, busy[DS_OWN], wrote, went;   // full: the submission in which the places ran out: from it on nothing here is used until the GPU is past it, then all is free. busy: the submission a place is used in
    struct { uint64_t h[2]; uint32_t at; } t[DS_T]; struct { uint32_t gen, ms, at; int32_t inst; } m[6][1024], m2[6];   // at: 1 + the place. m, m2: what the state gave before: c0 by the first instance, c2
} DS;
static void ds_make(void) { const char *e = getenv("DM_VK_DRV"); int n = e ? atoi(e) : 0; DS.max = n > 0 && n < DS_N ? (uint32_t)n : DS_N; /* for tests: so few places that they run out all the time */ host_buffer((uint64_t)(DS_N + DS_OWN) * DMSH_DRV_SIZE, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, &DS.b, &DS.p); }
static int ds_open(void) {
    if (!DS.b) ds_make(); if (!DS.full) return 1; if (atomic_load(&g_done) < DS.full) return 0;
    DS.full = 0; DS.n = 0; memset(DS.t, 0, sizeof DS.t); memset(DS.m, 0, sizeof DS.m); memset(DS.m2, 0, sizeof DS.m2); return 1;
}
static uint32_t ds_find(const uint8_t *d) {   // 1 + the place of this content, or 0: there is none now
    if (!ds_open()) return 0; uint64_t h[2]; nh128(d, DMSH_DRV_SIZE / 8, 1, h); uint32_t i = (uint32_t)(h[0] ^ h[1]) & (DS_T - 1); for (; DS.t[i].at; i = (i + 1) & (DS_T - 1)) if (DS.t[i].h[0] == h[0] && DS.t[i].h[1] == h[1]) return DS.t[i].at;
    if (DS.n == DS.max) { DS.full = atomic_load(&g_fence) + 1; DS.went++; return 0; }
    memcpy(DS.p + (size_t)DS.n * DMSH_DRV_SIZE, d, DMSH_DRV_SIZE); DS.t[i].h[0] = h[0]; DS.t[i].h[1] = h[1]; DS.wrote++; return DS.t[i].at = ++DS.n;
}
static uint32_t ds_own(const uint8_t *d) {   // a dispatch's: the GPU may write the counts of an indirect one into it
    if (!DS.b) ds_make(); uint32_t i = DS.own % DS_OWN; if (DS.busy[i] > atomic_load(&g_done)) return 0;
    DS.busy[i] = atomic_load(&g_fence) + 1; DS.own++; memcpy(DS.p + (size_t)(DS_N + i) * DMSH_DRV_SIZE, d, DMSH_DRV_SIZE); return DS_N + i + 1;
}
void vk_drv_told(uint64_t *v) { v[0] = DS.wrote; v[1] = DS.went; v[2] = DS.n; }   // for the self-test
// Compute's c0 holds each uniform slot's address and size. A shader that reads a slot through memory (ptrs, by slot: VKS_UBO_PTR) takes the address's low bits off against the library's alignment of 64, so it gets the
// address itself: a bindless handle (the address / 16) left up to 48 bytes there. The others decode the handle
static void drv_get(int st, int c2, uint32_t ptrs, VkDescriptorBufferInfo *o) {
    static const uint16_t base[6] = {DMSH_C0_SSBO_VS, DMSH_C0_SSBO_PS, DMSH_C0_SSBO_GS, 0, DMSH_C0_SSBO_DS, DMSH_C0_SSBO_CS}; int own = st == 5 && !c2; uint32_t gen = c2 ? g_drv_gen : g_ssbo_gen, ms = c2 ? 0 : g_rpf.samples; int32_t inst = c2 ? 0 : g_binst;
    typeof(DS.m[0][0]) *m = c2 ? &DS.m2[st] : &DS.m[st][inst & 1023]; int same = !own && ds_open() && m->at && m->gen == gen && m->inst == inst && m->ms == ms;
    if (same && !g_look_check && !g_look_old) { *o = (VkDescriptorBufferInfo){DS.b, (uint64_t)(m->at - 1) * DMSH_DRV_SIZE, DMSH_DRV_SIZE}; return; }
    uint8_t d[DMSH_DRV_SIZE] __attribute__((aligned(8))); memset(d, 0, sizeof d);
    if (c2) for (uint32_t k = DMSH_C2_TEX; k < DMSH_C2_SAMP + DMSH_C2_SEP_SLOTS * DMSH_C2_ROW; k += DMSH_C2_ROW) { uint32_t w = c2_word(st, k); memcpy(d + k, &w, 4); }
    else {
        if (base[st]) for (int r = 0; r < 16; r++) { uint32_t n = (uint32_t)S.ssbo[st][r].size; memcpy(d + base[st] + 16 * r, &S.ssbo[st][r].addr, 8); memcpy(d + base[st] + 16 * r + 8, &n, 4); }
        if (st == 5) {
            memcpy(d + DMSH_C0_DISPATCH, g_dim, 12); memcpy(d + DMSH_C0_DISPATCH_NVN2, g_dim, 12);
            for (int r = 0; r < DMSH_C0_CS_UBO_SLOTS; r++) { const p_bind_buf *u = &S.ubo[5][r]; uint64_t h = !u->addr || ptrs >> r & 1 ? u->addr : ucb_handle(u->addr, u->size); uint32_t n = (uint32_t)u->size; memcpy(d + DMSH_C0_CS_UBO + 16 * r, &h, 8); memcpy(d + DMSH_C0_CS_UBO + 16 * r + 8, &n, 4); }
        } else {
            const float mp = 2047; uint32_t n = g_rpf.samples ? g_rpf.samples : 1, info[4] = {n - 1, (uint32_t)__builtin_ctz(n), 0, 0};
            memcpy(d + DMSH_C0_POINT_SIZE, &mp, 4); memcpy(d + DMSH_C0_BASE_INSTANCE, &g_binst, 4); if (st == 1) { memset(d + DMSH_C0_SAMPLE_TABLE, 0x88, DMSH_C0_SAMPLE_BYTES); memcpy(d + DMSH_C0_SAMPLE_INFO, info, 16); } }
    }
    if (same && g_look_check) { g_look_n++; if (memcmp(DS.p + (size_t)(m->at - 1) * DMSH_DRV_SIZE, d, sizeof d) && g_look_bad++ < 8) LOG("[RED] [vk] driver segment %d of stage %d is remembered wrong", c2 ? 2 : 0, st); }
    uint32_t at = own ? ds_own(d) : ds_find(d); if (at) { if (!own) *m = (typeof(*m)){gen, ms, at, inst}; *o = (VkDescriptorBufferInfo){DS.b, (uint64_t)(at - 1) * DMSH_DRV_SIZE, sizeof d}; }
    else { VkBuffer b; uint64_t off; memcpy(stage_take(sizeof d, &b, &off), d, sizeof d); *o = (VkDescriptorBufferInfo){b, off, sizeof d}; }   // no place: this submission's own memory
    if (own) { g_c0_buf = o->buffer; g_c0_at = o->offset; }
}
