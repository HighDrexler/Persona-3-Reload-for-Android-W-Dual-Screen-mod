// Draws and dispatches: shaders from the library vk_shaders.py packs, registered textures and samplers, descriptor sets, pipelines, the bound state. Part of nvn_vk.c.
// All of it runs on the replay (under hle_nvn.c's g_sub_mu), except the mtl_reg_* functions, which the game's threads call (g_reg_mu).
int nvn_dpool_base(const void *pool, int tex);

// ================= Shaders =================
enum { HAS_KNOWN = 1, HAS_WRITES = 2, HAS_LEAD = 4, HAS_BASE = 8 };   // shader.has: what its bindings are among others (has_of)
typedef struct shader { uint64_t key; const vks_ent *e; const vks_bind *b; uint32_t *code; VkDescriptorSetLayout set; VkPipeline cs; VkPipelineLayout cs_lay; uint32_t c1_at, io[2]; int bad, io_known; uint8_t clip, clip_reg, ins, ins_reg, hide, hand; uint16_t fixn; uint32_t fix, clip_off, ins_off, ins_cmp[4]; void *cj; VkDescriptorUpdateTemplate tm; uint32_t dyn; uint8_t ndyn, has; uint32_t kept, nfree; uint64_t kept_in; uint32_t whole; uint16_t nwhole, wsaid; } shader;   // io: the locations it reads from the stage before, and those it gives the next one; kept ...: sets.inc
static uint32_t g_lib_v;   // 1: compute shaders add the start of a buffer they write too (vk_shaders.py images)
static const uint8_t *g_lib; static const vks_ent *g_ent; static uint32_t g_nent; static shader *g_sh;
// What never changes: zeros, the translator's own constants, the shaders' constant segments. And a buffer shaders write and no one reads
static VkBuffer g_const, g_sink; static uint8_t *g_const_p; static uint32_t g_const_at;
enum { CONST_SIZE = 16 << 20, ZERO_SIZE = 65536, SUPPORT_AT = ZERO_SIZE, SUPPORT_SIZE = 1408 };
static VkPipelineCache g_pcache; static VkDescriptorSetLayout g_pool_lay, g_no_lay; static VkDescriptorSet g_pool_set; static uint32_t g_pool_n;
static struct { uint64_t pipes, pipe_ns, shaders, sets, reuse, miss; } ND;

static void host_buffer(uint64_t size, VkBufferUsageFlags use, VkBuffer *b, uint8_t **p) {   // for good, mapped
    VkDeviceMemory m; VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = use}; CK(vkCreateBuffer(g_dev, &bc, NULL, b));
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(g_dev, *b, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT)};
    CK(mem_get(&ma, &m)); CK(vkBindBufferMemory(g_dev, *b, m, 0)); CK(vkMapMemory(g_dev, m, 0, VK_WHOLE_SIZE, 0, (void **)p));
}
static void const_make(void) {
    if (g_const) return;
    uint8_t *sp; host_buffer(CONST_SIZE, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT, &g_const, &g_const_p);
    host_buffer(ZERO_SIZE, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, &g_sink, &sp);
    memset(g_const_p, 0, SUPPORT_AT + SUPPORT_SIZE); for (int i = 0; i < 73; i++) { float one = 1; memcpy(g_const_p + SUPPORT_AT + 192 + 16 * i, &one, 4); }   // render_scale
    g_const_at = SUPPORT_AT + SUPPORT_SIZE;
    VkDescriptorSetLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; CK(vkCreateDescriptorSetLayout(g_dev, &lc, NULL, &g_no_lay));
}
static void lib_open(void) {
    static int done; if (done) return;
    done = 1; const_make(); const char *f = getenv("DM_VK_SHADERS"); if (!f || !*f) f = "shaders.vks";
    int fd = open(f, O_RDONLY | O_CLOEXEC); struct stat st; vks_head h;
    if (fd < 0 || fstat(fd, &st) || (size_t)st.st_size < sizeof h) { RED_FEW(1, "no shader library at %s: nothing is drawn", f); if (fd >= 0) close(fd); return; }
    void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd); if (m == MAP_FAILED) die("[vk] %s cannot be mapped", f);
    memcpy(&h, m, sizeof h); int whole = h.magic == VKS_MAGIC && sizeof h + (uint64_t)h.n * sizeof(vks_ent) <= (uint64_t)st.st_size; const vks_ent *en = (const vks_ent *)((const uint8_t *)m + sizeof h);
    for (uint32_t i = 0; whole && i < h.n; i++) whole = (uint64_t)en[i].code + en[i].code_z <= (uint64_t)st.st_size && en[i].refl <= (uint64_t)st.st_size;   // cut short on its way from a PC: reading past its end would end the game later, without a word
    if (!whole) {
#ifdef __ANDROID__
        unlink(f);   // the app then offers to make it again (Setup.java)
#endif
        die("[vk] %s is not a whole shader library", f); }
    if (h.sb_align % g_props.limits.minStorageBufferOffsetAlignment) die("[vk] the shader library binds storage buffers at multiples of %u bytes, this GPU needs %u", h.sb_align, (unsigned)g_props.limits.minStorageBufferOffsetAlignment);
    g_lib = m; g_ent = (const vks_ent *)(g_lib + sizeof h); if (!(g_sh = calloc(h.n, sizeof *g_sh))) die("[vk] memory");
    if (!(g_lib_v = h.pad)) RED_FEW(1, "%s is from before 2026-12-21: buffers written at an uneven start go to nowhere, and a particle count read from one hangs the GPU", f);
    g_nent = h.n; VkPipelineCacheCreateInfo pc = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO}; const char *cf = getenv("DM_VK_CACHE"); void *d = NULL;
    if (cf && (fd = open(cf, O_RDONLY | O_CLOEXEC)) >= 0) { if (!fstat(fd, &st) && st.st_size > 0 && (d = malloc((size_t)st.st_size)) && read(fd, d, (size_t)st.st_size) == st.st_size) { pc.pInitialData = d; pc.initialDataSize = (size_t)st.st_size; } close(fd); }
    if (vkCreatePipelineCache(g_dev, &pc, NULL, &g_pcache)) { pc.pInitialData = NULL; pc.initialDataSize = 0; CK(vkCreatePipelineCache(g_dev, &pc, NULL, &g_pcache)); }
    free(d); VLOG("%u shaders in %s, pipeline cache %zu KB", g_nent, f, pc.initialDataSize >> 10);
}
// The driver's compiled pipelines, kept for the next start: saved on a thread of its own, since copying and writing some 40 MB took the frame that did it 50 to 70 ms (a play log of 2026-12-21: a stall at every
// 300th frame after new pipelines). DM_VK_CACHE_SYNC=1: in the frame, as before
static _Atomic int g_pc_busy; static _Atomic uint64_t g_pipes_done;   // ahead.inc
static void *pcache_write(void *a) {
    (void)a; const char *cf = getenv("DM_VK_CACHE"); uint64_t t0 = now_ns(); size_t n = 0; int ok = 0; char t[512]; void *d = NULL;
#ifdef __ANDROID__
    int setpriority(int which, unsigned who, int prio); if (!getenv("DM_VK_CACHE_SYNC")) setpriority(0, 0, 10);   // this thread alone
#endif
    if (!vkGetPipelineCacheData(g_dev, g_pcache, &n, NULL) && n && (d = malloc(n += 1 << 20))) {   // room for pipelines made in between
        snprintf(t, sizeof t, "%s.part", cf); FILE *o = !vkGetPipelineCacheData(g_dev, g_pcache, &n, d) && n ? fopen(t, "wb") : NULL;
        if (o) { ok = fwrite(d, 1, n, o) == n; if (fclose(o)) ok = 0; if (ok) ok = !rename(t, cf); }
    }
    free(d); VLOG("pipeline cache %s: %zu KB in %.0f ms", ok ? "saved" : "not saved", n >> 10, (double)(now_ns() - t0) / 1e6); atomic_store(&g_pc_busy, 0); return NULL;
}
static void pcache_save(void) {   // at a present, after new pipelines
    static uint64_t saved; uint64_t done; if (!getenv("DM_VK_CACHE") || !g_pcache || (done = atomic_load(&g_pipes_done)) == saved || atomic_exchange(&g_pc_busy, 1)) return;
    saved = done; pthread_t th; if (getenv("DM_VK_CACHE_SYNC") || pthread_create(&th, NULL, pcache_write, NULL)) pcache_write(NULL); else pthread_detach(th);
}
static VkDescriptorType dtype(int kind) {
    switch (kind) {
        case VKS_UBO: case VKS_C0: case VKS_C1: case VKS_C2: case VKS_PUSH: case VKS_SUPPORT: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        case VKS_TEX: return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; case VKS_TBUF: return VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
        case VKS_IMG: return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; case VKS_IBUF: return VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER; }
    return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
}
static uint32_t *vec_patch(shader *sh, const uint32_t *w, size_t *nw_, unsigned *hits, int find, int raw); static int vec_mode(void), fix_mode(void), writes(const shader *sh);
static void dyn_find(shader *s); static int dyn_max(void);   // sets.inc
static unsigned g_fixed, g_handed; unsigned vk_fixed(void) { return g_fixed; }   // graphics shaders with a short table as constants (vec.inc)
#include "handles.inc"
#include "upscale_spv.h"
// Unreal's last step, which enlarges the 3D picture to the screen (35 to 70 % of it each way): ours in its place (upscale.frag, the same inputs), which keeps edges sharp where the game's blurs them.
// DM_VK_UPSCALE=0: the game's; else the strength in hundredths (140)
enum { UPSCALE_STD = 140 }; static unsigned g_upscale; unsigned vk_upscale(void) { return g_upscale; }   // the strength in use, 0 = the game's own or not met yet
static void upscale_load(shader *s) {
    static vks_ent own; const char *q = getenv("DM_VK_UPSCALE"); int k = q && *q ? atoi(q) : UPSCALE_STD; const vks_ent *e = s->e; if (s->key != 0x5199e5f62b777c76ull || k <= 0) return;
    if (e->stage != VKS_PS || e->nb != 2 || s->b[0].kind != VKS_UBO || s->b[0].binding != 0 || s->b[1].kind != VKS_TEX || s->b[1].binding != 1) { RED_FEW(1, "the enlarging shader has other inputs than expected: the game's own stays"); return; }
    uint32_t *c = malloc(sizeof UPSCALE_SPV); float f = (float)(k > 400 ? 400 : k) / 100; if (!c) die("[vk] memory"); memcpy(c, UPSCALE_SPV, sizeof UPSCALE_SPV);
    for (size_t i = 5; i < sizeof UPSCALE_SPV / 4 && c[i] >> 16; i += c[i] >> 16) if (c[i] == (4u << 16 | 50)) memcpy(&c[i + 3], &f, 4);   // OpSpecConstant: the only one
    own = *e; own.code_n = sizeof UPSCALE_SPV; s->e = &own; free(s->code); s->code = c; g_upscale = (unsigned)(f * 100 + 0.5f); VLOG("the 3D picture is enlarged along its edges, strength %.2f (DM_VK_UPSCALE=0: the game's filter)", f);
}
// The shader of a key, ready for a pipeline; NULL = not in the library
#include "whole.inc"
static unsigned g_wn[3]; unsigned vk_wholes(int i) { return g_wn[i]; }   // shaders changed, reads, writes
static shader *shader_get(uint64_t key) {
    lib_open(); uint32_t lo = 0, hi = g_nent; while (lo < hi) { uint32_t m = (lo + hi) / 2; if (g_ent[m].key < key) lo = m + 1; else hi = m; }
    if (lo >= g_nent || g_ent[lo].key != key) return NULL;
    shader *s = &g_sh[lo]; if (s->e) return s->bad ? NULL : s;
    const vks_ent *e = s->e = &g_ent[lo]; s->key = key; s->b = (const vks_bind *)(g_lib + e->refl); uLongf n = e->code_n; if (!(s->code = malloc(n))) die("[vk] memory");
    if (uncompress((Bytef *)s->code, &n, g_lib + e->code, e->code_z) != Z_OK || n != e->code_n) { RED_FEW(4, "shader %016llx is damaged in the library", (unsigned long long)key); s->bad = 1; return NULL; }
    upscale_load(s); e = s->e; n = e->code_n;
    if (whole_on()) { unsigned *t = g_wn, h[2]; size_t w = n / 4; uint32_t *p = whole_patch(s->code, &w, &s->whole, h); if (p) { vks_ent *own = malloc(sizeof *own); if (!own) die("[vk] memory"); *own = *e; own->code_n = (uint32_t)w * 4; e = s->e = own; n = own->code_n; free(s->code); s->code = p; s->nwhole = (uint16_t)(h[0] + h[1]);
        t[0]++; t[1] += h[0]; t[2] += h[1]; if (t[0] == 1 || !(t[0] % 100)) VLOG("textures of whole numbers: %u reads and %u writes in %u shaders", t[1], t[2], t[0]); } }
    // The translator numbers a geometry shader's data as set 0, the vertex shader's; layout_of has it as set 2. NVIDIA read the vertex shader's constants, the Adreno driver refuses the pipeline (-13): Unreal's
    // shadows of point lights (69 of the 71 geometry shaders, a triangle for each side of a cube) were never drawn. DM_VK_GSSET=0: as written
    static int gset = -1; if (gset < 0) { const char *q = getenv("DM_VK_GSSET"); gset = !(q && *q == '0'); }
    if (e->stage == VKS_GS && gset) for (size_t i = 5; i < n / 4 && s->code[i] >> 16 && (s->code[i] & 0xffff) != 54; i += s->code[i] >> 16) if (s->code[i] == (4u << 16 | 71) && s->code[i + 2] == 34) s->code[i + 3] = 2;
    if (e->c1) { uint32_t at = (g_const_at + 255) & ~255u; if (at + e->c1 > CONST_SIZE) die("[vk] no room for the shaders' constants"); memcpy(g_const_p + at, (const uint8_t *)s->b + e->nb * sizeof(vks_bind), e->c1); s->c1_at = at; g_const_at = at + e->c1; }
    if (e->stage == VKS_CS && handles_on()) { static unsigned t[3]; unsigned h; size_t w = e->code_n / 4; uint32_t *p = handles_patch(s, &w, &h); if (p) { s->hand = 1; t[0]++; g_handed++; t[1] += h; } else if (handles_at(s) >= 0) t[2]++; free(p); if (p && !(t[0] % 25)) VLOG("texture handles: %u loads in %u compute shaders are constants, %u shaders as written", t[1], t[0], t[2]); }
    if ((e->stage == VKS_VS || e->stage == VKS_PS) && fix_mode() && !writes(s)) { static unsigned t; unsigned h[3]; size_t w = e->code_n / 4; vec_patch(s, s->code, &w, h, 1, 0); g_fixed += s->fix != 0; if (s->fix && !(++t % 50)) VLOG("short tables: %u shaders read one as constants, this one %u vectors", t, s->fixn); }
    VkDescriptorSetLayoutBinding lb[128]; if (e->nb > 128) die("[vk] a shader with %u bindings", e->nb); dyn_find(s);
    VkShaderStageFlags st = e->stage == VKS_CS ? VK_SHADER_STAGE_COMPUTE_BIT : e->stage == VKS_PS ? VK_SHADER_STAGE_FRAGMENT_BIT : e->stage == VKS_GS ? VK_SHADER_STAGE_GEOMETRY_BIT : VK_SHADER_STAGE_VERTEX_BIT;
    for (int i = 0; i < e->nb; i++) lb[i] = (VkDescriptorSetLayoutBinding){s->b[i].binding, bind_type(s, i), 1, st, NULL};
    VkDescriptorSetLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = e->nb, .pBindings = lb}; CK(vkCreateDescriptorSetLayout(g_dev, &lc, NULL, &s->set)); ND.shaders++;
    // set_for writes a shader's set from its array of dinfo in one call, where the driver knows the layout beforehand; DM_VK_SETTM=0: a list of writes, as before 2026-12-22
    static int tm = -1; if (tm < 0) { const char *q = getenv("DM_VK_SETTM"); tm = !(q && *q == '0'); } if (!tm || !e->nb) return s;
    VkDescriptorUpdateTemplateEntry te[128]; for (int i = 0; i < e->nb; i++) te[i] = (VkDescriptorUpdateTemplateEntry){s->b[i].binding, 0, 1, bind_type(s, i), (size_t)i * 24, 24};
    VkDescriptorUpdateTemplateCreateInfo tc = {VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO, .descriptorUpdateEntryCount = e->nb, .pDescriptorUpdateEntries = te, .templateType = VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET, .descriptorSetLayout = s->set}; CK(vkCreateDescriptorUpdateTemplate(g_dev, &tc, NULL, &s->tm)); return s;
}
// A shader declares its vertex attributes and colour outputs as floats; those whose format holds integers must be integers in Vulkan. The variables of storage class cls at the locations in u and s
// become unsigned and signed vectors, and what the code loads from or stores to them is bit-cast, as the original's registers hold plain bits. -> the patched words (malloc), *nw their number
enum { VI_VAR = 4, VI_CHAIN = 8 };
static uint32_t *ints_patch(const uint32_t *w, size_t *nw_, uint32_t cls, uint32_t u, uint32_t s) {
    size_t nw = *nw_, at = 5; uint32_t ids = w[3], id = ids, ut[3] = {0}, vt[3] = {0}, pv[3] = {0}, pe[3] = {0}; int ready = 0;   // by kind, 1 unsigned and 2 signed: the scalar, the vector, pointers to the vector and to a component
    uint8_t *k = calloc(ids, 1); int32_t *loc = malloc(ids * sizeof *loc); uint32_t *o = malloc((nw * 2 + 64) * 4); if (!k || !loc || !o) die("[vk] memory");
    for (uint32_t i = 0; i < ids; i++) loc[i] = -1;
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff; if (!(w[i] >> 16)) die("[vk] shader code");
        if (op == 71 && w[i + 2] == 30) loc[w[i + 1]] = (int32_t)w[i + 3];
        else if (op == 21 && w[i + 2] == 32) ut[w[i + 3] ? 2 : 1] = w[i + 1];
        else if (op == 23 && w[i + 3] == 4) { if (ut[1] && w[i + 2] == ut[1]) vt[1] = w[i + 1]; else if (ut[2] && w[i + 2] == ut[2]) vt[2] = w[i + 1]; }
        else if (op == 59 && w[i + 3] == cls && loc[w[i + 2]] >= 0 && loc[w[i + 2]] < 32) { uint32_t b = 1u << loc[w[i + 2]]; if ((u | s) & b) k[w[i + 2]] = (u & b ? 1 : 2) | VI_VAR; }
    }
#define EMIT(n, op, ...) do { uint32_t e_[] = {(uint32_t)(n) << 16 | (op), __VA_ARGS__}; _Static_assert(sizeof e_ == 4 * (n), "length"); memcpy(o + at, e_, sizeof e_); at += (n); } while (0)
    memcpy(o, w, 20);
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, n = w[i] >> 16;
        if (op == 59 && k[w[i + 2]]) continue;   // the changed variables come last, after every type there is
        if (op == 54 && !ready) {
            ready = 1;
            for (uint32_t c = 1; c < 3; c++) { if (!ut[c]) { ut[c] = id++; EMIT(4, 21, ut[c], 32, c - 1); } if (!vt[c]) { vt[c] = id++; EMIT(4, 23, vt[c], ut[c], 4); } pv[c] = id++; EMIT(4, 32, pv[c], cls, vt[c]); pe[c] = id++; EMIT(4, 32, pe[c], cls, ut[c]); }
            for (uint32_t v = 0; v < ids; v++) if (k[v]) EMIT(4, 59, pv[k[v] & 3], v, cls);
        }
        if (ready && op == 65 && w[i + 3] < ids && (k[w[i + 3]] & VI_VAR)) { int c = k[w[i + 3]] & 3; k[w[i + 2]] = (uint8_t)(c | VI_CHAIN); memcpy(o + at, w + i, n * 4); o[at + 1] = pe[c]; at += n; continue; }
        if (ready && op == 61 && w[i + 3] < ids && k[w[i + 3]]) { int c = k[w[i + 3]] & 3; uint32_t t = id++; EMIT(4, 61, k[w[i + 3]] & VI_VAR ? vt[c] : ut[c], t, w[i + 3]); EMIT(4, 124, w[i + 1], w[i + 2], t); continue; }
        if (ready && op == 62 && w[i + 1] < ids && k[w[i + 1]]) { int c = k[w[i + 1]] & 3; uint32_t t = id++; EMIT(4, 124, k[w[i + 1]] & VI_VAR ? vt[c] : ut[c], t, w[i + 2]); EMIT(3, 62, w[i + 1], t); continue; }
        memcpy(o + at, w + i, n * 4); at += n;
    }
#undef EMIT
    o[3] = id; *nw_ = at; free(k); free(loc); return o;
}
static void io_find(shader *s) {
    if (s->io_known) return;
    const uint32_t *w = s->code; size_t nw = s->e->code_n / 4; int32_t *loc = malloc(w[3] * sizeof *loc); if (!loc) die("[vk] memory");
    memset(loc, 0xff, w[3] * sizeof *loc); s->io_known = 1;
    for (size_t i = 5; i < nw && (w[i] & 0xffff) != 54; i += w[i] >> 16) {
        if ((w[i] & 0xffff) == 71 && w[i + 2] == 30) loc[w[i + 1]] = (int32_t)w[i + 3];
        else if ((w[i] & 0xffff) == 59 && (w[i + 3] == 1 || w[i + 3] == 3) && loc[w[i + 2]] >= 0 && loc[w[i + 2]] < 32) s->io[w[i + 3] == 3] |= 1u << loc[w[i + 2]]; }
    free(loc);
}
// A pixel shader that reads what the vertex shader before it never writes gets 0 from the console and anything at all from Vulkan: the vertex shader gets an output of zeros for each such location
static uint32_t *outs_patch(const uint32_t *w, size_t *nw_, uint32_t miss) {
    size_t nw = *nw_, at = 5; uint32_t id = w[3], fl = 0, v4 = 0, n = (uint32_t)__builtin_popcount(miss), first = id, types = 0, *o = malloc((nw + 32 + 16 * n) * 4); if (!o) die("[vk] memory");
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; if (op == 22 && w[i + 2] == 32) fl = w[i + 1]; else if (op == 23 && fl && w[i + 2] == fl && w[i + 3] == 4) v4 = w[i + 1]; }
    if (!v4) { RED_FEW(2, "a vertex shader without a float vector: no outputs added"); free(o); return NULL; }
    memcpy(o, w, 20); id += n;
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op >= 19 && op <= 33 && !types) { types = 1; uint32_t v = first; for (uint32_t m = miss; m; m &= m - 1) { uint32_t d[4] = {4u << 16 | 71, v++, 30, (uint32_t)__builtin_ctz(m)}; memcpy(o + at, d, 16); at += 4; } }
        if (op == 54 && types == 1) { types = 2; uint32_t ptr = id++, zero = id++, d[7] = {4u << 16 | 32, ptr, 3, v4, 3u << 16 | 46, v4, zero}; memcpy(o + at, d, 28); at += 7; for (uint32_t v = first; v < first + n; v++) { uint32_t e[5] = {5u << 16 | 59, ptr, v, 3, zero}; memcpy(o + at, e, 20); at += 5; } }
        memcpy(o + at, w + i, len * 4); if (op == 15) { o[at] = (len + n) << 16 | 15; for (uint32_t k = 0; k < n; k++) o[at + len + k] = first + k; at += n; } at += len;
    }
    o[3] = id; *nw_ = at; return o;
}
// The console's subgroups have 32 lanes and the game's shaders count on it (they shuffle over lanes 0-31 and read the ballot's first word); an Adreno's have 64 or 128. Each 32 lanes of the GPU's subgroup
// become one of the console's: the lane number is taken modulo 32, a ballot is the word of the lane's own 32, a shuffle stays inside them, "any" asks that word. -> the patched words, or NULL with nothing to do
static uint32_t *lanes_patch(const uint32_t *w, size_t *nw_) {
    size_t nw = *nw_, at = 5; uint32_t id = w[3], u32 = 0, v4 = 0, bl = 0, inp = 0, var = 0, lt = 0, ptr = 0, ballot = 0, any = 0, shuf = 0, ps = 0, t_ = 0, clus = 0, one = !(g_sg_ops & VK_SUBGROUP_FEATURE_CLUSTERED_BIT);   // one: no reductions over clusters of lanes here
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff; if (!(w[i] >> 16)) die("[vk] shader code");
        if (op == 15) ps = w[i + 1] == 4; else if (op == 71 && w[i + 2] == 11 && w[i + 3] == 41) var = w[i + 1]; else if (op == 71 && w[i + 2] == 11 && w[i + 3] == 4420) lt = w[i + 1];
        else if (op == 20) bl = w[i + 1]; else if (op == 21 && w[i + 2] == 32 && !w[i + 3]) u32 = w[i + 1]; else if (op == 23 && u32 && w[i + 2] == u32 && w[i + 3] == 4) v4 = w[i + 1]; else if (op == 32 && w[i + 2] == 1 && w[i + 3] == u32) ptr = w[i + 1];
        else if (op == 339) ballot = 1; else if (op == 335) any = 1; else if (op == 345) shuf = 1; else if (op >= 349 && op <= 361 && w[i + 4] == 3) clus = 1;   // vk_shaders.py waves: 32 lanes already
        else if (op >= 333 && op <= 366) RED_FEW(8, "a subgroup operation (%u) that is not narrowed to 32 lanes", op);
    }
    if (!(var || lt || ballot || any || shuf || (clus && one)) || !u32) return NULL;
    uint32_t *o = malloc((nw * 4 + 256 + (clus ? 65536 : 0)) * 4); if (!o) die("[vk] memory");
    inp = var ? var : id++; uint32_t *lc = calloc(w[3], 4), c31 = id++, c5 = id++, c0 = id++, c1 = id++, hi = id++, c2 = id++, c3 = id++, cf = id++; int types = 0, caps = 0; if (!lc) die("[vk] memory");   // lc: pointers into the mask of lower lanes, by component + 1
#define EMIT(n, op, ...) do { uint32_t e_[] = {(uint32_t)(n) << 16 | (op), __VA_ARGS__}; _Static_assert(sizeof e_ == 4 * (n), "length"); memcpy(o + at, e_, sizeof e_); at += (n); } while (0)
    memcpy(o, w, 20);
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, n = w[i] >> 16; const uint32_t *a = w + i;
        if (op == 17 && !caps) { caps = 1; int has = 0; for (size_t j = i; (w[j] & 0xffff) == 17; j += 2) has |= w[j + 1] == 64; if (any && !has) EMIT(2, 17, 64); }
        if (op == 15 && !var) { memcpy(o + at, a, n * 4); o[at] = (n + 1) << 16 | 15; o[at + n] = inp; at += n + 1; continue; }
        if (op >= 19 && op <= 33 && !types) { types = 1; if (!var) { EMIT(4, 71, inp, 11, 41); if (ps) EMIT(3, 71, inp, 14); } }
        if (op == 54 && types == 1) {
            types = 2; if (!bl) { bl = id++; EMIT(2, 20, bl); } if (!v4) { v4 = id++; EMIT(4, 23, v4, u32, 4); }
            if (!var) { if (!ptr) { ptr = id++; EMIT(4, 32, ptr, 1, u32); } EMIT(4, 59, ptr, inp, 1); }
            EMIT(4, 43, u32, c31, 31); EMIT(4, 43, u32, c5, 5); EMIT(4, 43, u32, c0, 0); EMIT(4, 43, u32, c1, 1); EMIT(4, 43, u32, hi, ~31u); EMIT(4, 43, u32, c2, 2); EMIT(4, 43, u32, c3, 3); EMIT(4, 43, u32, cf, ~0u); }
        if (op == 65 && lt && a[3] == lt) { uint32_t v = 0; for (size_t j = 5; j < nw; j += w[j] >> 16) if ((w[j] & 0xffff) == 43 && w[j + 2] == a[4]) v = w[j + 3]; lc[a[2]] = v + 1; memcpy(o + at, a, n * 4); at += n; continue; }
        if (op == 61 && a[3] == inp) { t_ = id++; EMIT(4, 61, a[1], t_, inp); EMIT(5, 199, a[1], a[2], t_, c31); continue; }
        if (op == 61 && lt && (a[3] == lt || (a[3] < w[3] && lc[a[3]]))) {   // the lower lanes' mask: one word
            uint32_t l = id++, m = id++, s = id++, x = id++; if (a[3] != lt && lc[a[3]] > 1) { EMIT(4, 124, a[1], a[2], c0); continue; }
            EMIT(4, 61, u32, l, inp); EMIT(5, 199, u32, m, l, c31); EMIT(5, 196, u32, s, c1, m);
            if (a[3] == lt) { EMIT(5, 130, u32, x, s, c1); EMIT(7, 80, v4, a[2], x, c0, c0, c0); } else EMIT(5, 130, u32, a[2], s, c1);
            continue; }
        if (op == 17 && a[1] == 67 && one) { EMIT(2, 17, 63); continue; }
        if (op >= 349 && op <= 361 && a[4] == 3 && one) {   // each 32 lanes after the other, the rest giving what changes nothing (vk_shaders.py makes unsigned minimum, maximum, or and sum)
            uint32_t l = id++, k = id++, r = 0, c[4] = {c0, c1, c2, c3}; EMIT(4, 61, u32, l, inp); EMIT(5, 194, u32, k, l, c5);
            for (int h = 0; h < 4; h++) { uint32_t q = id++, v = id++, g = id++, s = h == 3 ? a[2] : id++; EMIT(5, 170, bl, q, k, c[h]); EMIT(6, 169, u32, v, q, a[5], op == 354 ? cf : c0); EMIT(6, op, a[1], g, a[3], 0, v); EMIT(6, 169, u32, s, q, g, r ? r : c0); r = s; }
            continue; }
        if (op == 339 || op == 335) {
            uint32_t b = id++, l = id++, k = id++, x = id++; EMIT(5, 339, v4, b, a[3], a[4]); EMIT(4, 61, u32, l, inp); EMIT(5, 194, u32, k, l, c5); EMIT(5, 77, u32, x, b, k);
            if (op == 339) EMIT(7, 80, v4, a[2], x, c0, c0, c0); else EMIT(5, 171, bl, a[2], x, c0);
            continue; }
        if (op == 345) { uint32_t l = id++, h = id++, m = id++, t = id++; EMIT(4, 61, u32, l, inp); EMIT(5, 199, u32, h, l, hi); EMIT(5, 199, u32, m, a[5], c31); EMIT(5, 197, u32, t, h, m); EMIT(6, 345, a[1], a[2], a[3], a[4], t); continue; }
        memcpy(o + at, a, n * 4); at += n;
    }
#undef EMIT
    o[3] = id; *nw_ = at; free(lc); return o;
}
// Vulkan wants the built-in outputs of one stage and the built-in inputs of the next to be the same block (VUID-RuntimeSpirv-OpVariable-08746). The translated geometry shaders take the position alone, while every vertex shader
// writes a point size beside it: before such a one the vertex shader loses the rest. Unmatched, a desktop driver still gets it right, and Adreno's reads every input after the block from the wrong place: a volume's slices
// all landed in its first one. The geometry shader takes a point size:
static int takes_size(const shader *g) {
    const uint32_t *w = g->code; size_t nw = g->e->code_n / 4; uint32_t T[4] = {0}, A[4] = {0}; int n = 0, r = 0;
    for (size_t i = 5; i < nw && (w[i] & 0xffff) != 54 && w[i] >> 16; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff;
        if (op == 72 && w[i + 2] == 1 && w[i + 3] == 11 && w[i + 4] == 1 && n < 4) T[n++] = w[i + 1];
        for (int k = 0; k < n; k++) { if (op == 28 && w[i + 2] == T[k]) A[k] = w[i + 1]; else if (op == 32 && w[i + 2] == 1 && A[k] && w[i + 3] == A[k]) r = 1; } }
    return r;
}
static uint32_t *pos_patch(const uint32_t *w, size_t *nw_) {
    size_t nw = *nw_, at = 5; uint32_t ids = w[3], T = 0, P = 0, V = 0, *val = calloc(ids, 4), *o = malloc(nw * 4); uint8_t *dead = calloc(ids, 1); if (!val || !o || !dead) die("[vk] memory");
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; if (!(w[i] >> 16)) die("[vk] shader code");
        if (op == 72 && w[i + 2] == 1 && w[i + 3] == 11 && w[i + 4] == 1) T = w[i + 1]; else if (op == 32 && T && w[i + 2] == 3 && w[i + 3] == T) P = w[i + 1]; else if (op == 59 && P && w[i + 1] == P) V = w[i + 2]; else if (op == 43) val[w[i + 2]] = w[i + 3]; }
    int bad = !V; memcpy(o, w, 20);
    for (size_t i = 5; i < nw && !bad; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, n = w[i] >> 16;
        if ((op == 72 || op == 6) && w[i + 1] == T && w[i + 2]) continue;
        if (op == 30 && w[i + 1] == T) { uint32_t t[3] = {3u << 16 | 30, T, w[i + 2]}; memcpy(o + at, t, 12); at += 3; continue; }
        if (op == 65 && w[i + 3] == V && val[w[i + 4]]) { dead[w[i + 2]] = 1; continue; }
        if (op == 62 && dead[w[i + 1]]) continue;
        if ((op == 61 && (dead[w[i + 3]] || w[i + 3] == V)) || (op == 62 && w[i + 1] == V)) bad = 1;   // read back, or written as a whole: left as it is
        memcpy(o + at, w + i, n * 4); at += n;
    }
    free(val); free(dead); if (bad) { if (V) RED_FEW(4, "a vertex shader's built-in outputs stay as they are"); free(o); return NULL; }
    *nw_ = at; return o;
}
// The translator's vertex shaders write a clip distance (Unreal's global clip plane, every object of the scene) without declaring it, which leaves the result to the driver, and they declare 64-bit
// floats, which none uses and an Adreno lacks: the one declaration becomes the other. DM_VK_NOCLIP=1: as they were. -> the patched words, or NULL with nothing to do
static uint32_t *clip_patch(const uint32_t *w, size_t n) {
    static int off = -1; if (off < 0) off = getenv("DM_VK_NOCLIP") != NULL; if (off) return NULL;
    size_t f64 = 0; int clip = 0;
    for (size_t i = 5; i < n && (w[i] & 0xffff) != 54; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff; if (!(w[i] >> 16)) return NULL;
        if (op == 17 && w[i + 1] == 32) return NULL;
        if (op == 17 && w[i + 1] == 10) f64 = i; if (op == 22 && w[i + 2] == 64) return NULL;
        if ((op == 72 && w[i + 3] == 11 && w[i + 4] == 3) || (op == 71 && w[i + 2] == 11 && w[i + 3] == 3)) clip = 1;
    }
    if (!f64 || !clip) return NULL;
    uint32_t *o = malloc(n * 4); if (!o) die("[vk] memory"); memcpy(o, w, n * 4); o[f64 + 1] = 32; return o;
}
#include "lean.inc"
#include "umul.inc"
#include "binst.inc"
// A discard on the console's GPU leaves the pixel running as a helper, so its neighbours in the 2x2 quad still get derivatives and pick the right texture level. The translator writes OpKill, which
// may end the invocation: the stock Adreno driver does, and an alpha-tested surface (leaves, lamp arms) then samples its mask at a wrong level in the pixels next to a discarded one, falls below the cut
// and vanishes in dots, differently each frame with the temporal jitter (Turnip keeps them). Each OpKill alone in the "then" block of a selection becomes OpDemoteToHelperInvocation and a branch to
// that selection's merge (the translator writes no OpPhi; one in such a merge leaves the shader alone). DM_VK_DEMOTE=0: off
static uint32_t *demote_patch(const uint32_t *w, size_t *nw_) {
    size_t nw = *nw_; uint32_t ids = w[3], nk = 0, lastcap = 0, cur = 0, mrg = 0; for (size_t i = 5; i < nw; i += w[i] >> 16) { if (!(w[i] >> 16) || i + (w[i] >> 16) > nw) return NULL; if ((w[i] & 0xffff) == 252) nk++; } if (!nk) return NULL;
    uint32_t *to = calloc(ids, 4), *nt = calloc(ids, 4); uint8_t *phi = calloc(ids, 1); if (!to || !nt || !phi) die("[vk] memory");   // to[label]: the merge of the one selection whose "then" it is; nt: how often a label is a target
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff;
        if (op == 248) { cur = w[i + 1]; mrg = 0; } else if (op == 247) mrg = w[i + 1]; else if (op == 246) mrg = 0;
        else if (op == 250) { for (int k = 2; k <= 3; k++) if (w[i + k] < ids && nt[w[i + k]] < 255) nt[w[i + k]]++; if (mrg && w[i + 2] < ids) to[w[i + 2]] = mrg; }
        else if (op == 249 && w[i + 1] < ids && nt[w[i + 1]] < 255) nt[w[i + 1]]++;
        else if (op == 245 && cur < ids) phi[cur] = 1;
        if (op == 17) lastcap = (uint32_t)(i + 2);
    }
    uint32_t *o = malloc((nw + 2 * nk + 16) * 4); if (!o) die("[vk] memory"); size_t n = 0, done = 0; cur = 0; static const char ext[] = "SPV_EXT_demote_to_helper_invocation"; uint32_t el = (uint32_t)(sizeof ext + 3) / 4;
    memcpy(o, w, 5 * 4); n = 5;
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, l = w[i] >> 16; if (op == 248) cur = w[i + 1];
        if (op == 252 && cur < ids && nt[cur] == 1 && to[cur] && to[cur] < ids && !phi[to[cur]] && (w[i - 2] & 0xffff) == 248) { o[n++] = 1u << 16 | 5380; o[n++] = 2u << 16 | 249; o[n++] = to[cur]; done++; continue; }
        memcpy(o + n, w + i, l * 4); n += l;
        if (i + l == lastcap) { o[n++] = 2u << 16 | 17; o[n++] = 5379; o[n++] = (1 + el) << 16 | 10; memset(o + n, 0, el * 4); memcpy(o + n, ext, sizeof ext); n += el; }
    }
    free(to); free(nt); free(phi); if (!done || !lastcap) { free(o); return NULL; } *nw_ = n; return o;
}
static uint32_t *ins_patch(const shader *s, size_t *nw_, int in);
static VkShaderModule module_make(shader *s, uint32_t cls, uint32_t u, uint32_t sg, uint32_t miss, int pos, int in) {   // pos: only the position of the built-in outputs (clip.inc, or a geometry shader follows); in: inputs to leave out (ins.inc), and 4: storage buffers as written (vec.inc)
    size_t n = s->e->code_n / 4; uint32_t *p = in & 3 ? ins_patch(s, &n, in & 3) : NULL, *q; if (s->hand) { unsigned h; p = handles_patch(s, &n, &h); }   // handles.inc; a compute shader has none of the next three
    q = u | sg ? ints_patch(p ? p : s->code, &n, cls, u, sg) : NULL; if (q) { free(p); p = q; } q = miss ? outs_patch(p ? p : s->code, &n, miss) : NULL; if (q) { free(p); p = q; }
    if (pos && (q = pos_patch(p ? p : s->code, &n))) { free(p); p = q; }
    if (g_sg_min > 32) { uint32_t *t = lanes_patch(p ? p : s->code, &n); if (t) { free(p); p = t; const char *d = getenv("DM_VK_SPV"); if (d && strtoull(d, NULL, 16) == s->key) { FILE *f = fopen("patched.spv", "wb"); if (f) { fwrite(p, 4, n, f); fclose(f); } } } }   // DM_VK_SPV=<key>: that shader as the driver gets it, for spirv-val
    static const char *rd; static int ri; if (!ri) { ri = 1; rd = getenv("DM_VK_REPL"); } if (rd && *rd) { char fn[400]; snprintf(fn, sizeof fn, "%s/%016llx.spv", rd, (unsigned long long)s->key); FILE *f = fopen(fn, "rb"); if (f) { free(p); p = malloc(1 << 20); n = fread(p, 4, 1 << 18, f); fclose(f); VLOG("shader %s: %u words", fn, (unsigned)n); } }   // DM_VK_REPL=<folder>: <key>.spv there is used in that shader's place
    if (g_feat.shaderClipDistance && (q = clip_patch(p ? p : s->code, n))) { free(p); p = q; }
    static int dem = -1; if (dem < 0) { const char *e = getenv("DM_VK_DEMOTE"); dem = g_demote_dev && !(e && *e == '0'); VLOG("discards %s", dem ? "demote to helpers (DM_VK_DEMOTE=0: kill)" : g_demote_dev ? "kill (DM_VK_DEMOTE=0)" : "kill: the driver cannot demote"); }
    if (dem && (q = demote_patch(p ? p : s->code, &n))) { free(p); p = q; }
    static int um = -1; if (um < 0) { const char *e = getenv("DM_VK_UMUL"); um = e && *e == '1'; VLOG("wide multiplies %s", um ? "from 16-bit halves (DM_VK_UMUL=1)" : "as written (DM_VK_UMUL=1: from 16-bit halves)"); }
    if (um && (q = umul_patch(p ? p : s->code, &n))) { free(p); p = q; }
    static int lean = -1; if (lean < 0) { const char *e = getenv("DM_VK_LEAN"); lean = e ? atoi(e) & 31 : 31; } uint32_t sup = lean & 24 ? sup_find(s) : 0;   // DM_VK_LEAN=<sum of lean.inc's numbers>: what to take out; 0 nothing
    if (lean & 16) { static unsigned t[3], ns; unsigned h[2] = {0}; if ((q = fetch_patch(p ? p : s->code, &n, sup, h))) { free(p); p = q; } ns++; t[0] += h[0]; t[1] += h[1]; t[2] += h[0] != 0; if (!(ns % 500)) VLOG("texel fetches: %u calls taken out of %u of %u shaders, %u indices put together", t[0], t[2], ns, t[1]); }   // before the next, which changes the test it knows the function by
    if (lean && (q = lean_patch(p ? p : s->code, &n, (unsigned)lean, sup, NULL))) { free(p); p = q; }
    if ((!(in & 4) || s->fix) && (s->e->stage == VKS_VS || s->e->stage == VKS_PS) && vec_mode() && !writes(s)) { static unsigned t[4]; unsigned h[3]; if ((q = vec_patch(s, p ? p : s->code, &n, h, 0, in >> 2 & 1))) { free(p); p = q; } for (int k = 0; k < 3; k++) t[k] += h[k]; if (h[0] && !(++t[3] % 100)) VLOG("storage buffers: %u loads made %u vectors in %u shaders, %u left as written", t[0], t[1], t[3], t[2]); }
    if (s->e->stage == VKS_VS && binst_on() && (q = binst_patch(p ? p : s->code, &n))) { free(p); p = q; if (g_binst_vs == 1 || !(g_binst_vs % 500)) VLOG("base instance from the driver constants: %u vertex shaders", g_binst_vs); }
    { const char *d = getenv("DM_VK_SPVOUT"); if (d && strtoull(d, NULL, 16) == s->key) { char fn[64]; static int nth; snprintf(fn, sizeof fn, "final_%016llx_%d.spv", (unsigned long long)s->key, nth++); FILE *f = fopen(fn, "wb"); if (f) { fwrite(p ? p : s->code, 4, n, f); fclose(f); } } }   // DM_VK_SPVOUT=<key>: what the driver gets, in the working folder
    { static const char *d; static int di; if (!di) { di = 1; d = getenv("DM_VK_SPVDIR"); } if (d && *d) { char fn[400]; snprintf(fn, sizeof fn, "%s/%016llx_%s_%d%d.spv", d, (unsigned long long)s->key, s->e->stage == VKS_VS ? "vs" : s->e->stage == VKS_PS ? "ps" : s->e->stage == VKS_CS ? "cs" : "gs", pos, in); FILE *f = fopen(fn, "wb"); if (f) { fwrite(p ? p : s->code, 4, n, f); fclose(f); } } }   // DM_VK_SPVDIR=<folder>: every module as the driver gets it
    VkShaderModuleCreateInfo mc = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n * 4, .pCode = p ? p : s->code}; VkShaderModule m; VkResult r = vkCreateShaderModule(g_dev, &mc, NULL, &m); if (r) { RED_FEW(8, "shader %016llx is refused (%d)", (unsigned long long)s->key, (int)r); m = VK_NULL_HANDLE; } free(p); return m;   // none: pq_build leaves the pipeline out
}

// ================= Registered textures and samplers =================
enum { VSTORE = 9, NVIEW = 18, SWZ_SAME = 2 | 3 << 3 | 4 << 6 | 5 << 9 };   // an ID's views: by the shader's kind of texture (VKS_2D ...), sampled, then as a storage image
typedef struct { tex_t t; view_t v; uint8_t ok, has_v, tried[NVIEW]; _Atomic uint32_t gen; uint32_t at, at_img; img *i; VkImageView vw[NVIEW]; } treg;
typedef struct { samp_par p; VkSampler s; uint8_t ok; } sreg; static _Atomic uint32_t g_samp_gen = 1;
static treg **g_treg; static int g_ntreg; static sreg *g_sreg; static int g_nsreg, g_tpool; static _Atomic uint32_t g_reg_gen; static pthread_mutex_t g_reg_mu = PTHREAD_MUTEX_INITIALIZER;
void mtl_set_tex_pool_n(int n) { g_tpool = n; }
void mtl_set_samp_pool_n(int n) { (void)n; }
void mtl_reg_tex(int id, const tex_t *t, const view_t *v) {
    if (id < 0 || id >= 1 << 20) return;
    if (t && v && v->set_format && v->format != t->d.format) img_want(t, WANT_FORMATS, v->format);
    pthread_mutex_lock(&g_reg_mu);
    if (id >= g_ntreg) {
        int n = (id + 1024) & ~1023; if (!t) { pthread_mutex_unlock(&g_reg_mu); return; }
        if (!(g_treg = realloc(g_treg, (size_t)n * sizeof *g_treg))) die("[vk] memory");
        memset(g_treg + g_ntreg, 0, (size_t)(n - g_ntreg) * sizeof *g_treg); g_ntreg = n; }
    treg *r = g_treg[id];
    if (r || t) {
        if (!r && !(r = g_treg[id] = calloc(1, sizeof *r))) die("[vk] memory");
        if (!t) { if (r->ok) { r->ok = 0; atomic_fetch_add_explicit(&r->gen, 1, memory_order_release); atomic_fetch_add(&g_reg_gen, 1); } }
        else if (!r->ok || r->has_v != (v != NULL) || memcmp(&r->t, t, sizeof *t) || (v && memcmp(&r->v, v, sizeof *v))) { r->ok = 1; r->t = *t; r->has_v = v != NULL; if (v) r->v = *v; atomic_fetch_add_explicit(&r->gen, 1, memory_order_release); atomic_fetch_add(&g_reg_gen, 1); }
    }
    pthread_mutex_unlock(&g_reg_mu);
}
void mtl_reg_image(int id, const tex_t *t, const view_t *v) { if (t && !(t->d.flags & NVN_TEXTURE_FLAGS_IMAGE)) img_want(t, WANT_STORAGE, 0); mtl_reg_tex(id, t, v); }
void mtl_reg_tex_gone(int id) { mtl_reg_tex(id, NULL, NULL); }
// The textures of the game's surfaces (the only samplers Unreal makes with anisotropic filtering) are read half a level finer than the size they are drawn at asks for. The antialiasing puts eight
// frames together, a part of a pixel apart, before the picture is enlarged: that takes the finer level's detail in without its flicker (simulated against 1080p at 35, 50 and 70 %: 0.6 to 2.1 dB
// nearer; half a level more brings little and crawls more). DM_VK_LODBIAS=<hundredths of a level>, -50; 0: as the game asks. DM_VK_ANISO=<n>: at least that many samples along the slope, where it asks for more than one
static int sharp_samp(const samp_par *p) { return p->aniso > 1 && p->minf >= 2 && !p->cmp_mode && !p->reduction; }
static float samp_bias(void) { static float b = 1; if (b > 0) { const char *e = getenv("DM_VK_LODBIAS"); int k = e && *e ? atoi(e) : -50; b = k > 0 ? 0 : k < -200 ? -2 : (float)k / 100; } return b; }
static float samp_aniso(void) { static float a = -1; if (a < 0) { const char *e = getenv("DM_VK_ANISO"); a = e ? (float)atoi(e) : 0; } return a; }
static unsigned g_samp_n[2]; void vk_samplers(unsigned *all, unsigned *sharp) { *all = g_samp_n[0]; *sharp = g_samp_n[1]; }
static VkSampler samp_make(const samp_par *q) {
    samp_par own = *q; const samp_par *p = &own; g_samp_n[0]++;
    if (sharp_samp(q)) { own.lod_bias += samp_bias(); if (own.aniso < samp_aniso()) own.aniso = samp_aniso(); if (!(g_samp_n[1]++ % 16)) VLOG("sampler %u of %u for surfaces: level %+.2f, up to %.0f samples (the game: %+.2f, %.0f; DM_VK_LODBIAS, DM_VK_ANISO)", g_samp_n[1], g_samp_n[0], own.lod_bias, own.aniso, q->lod_bias, q->aniso); }
    static const VkSamplerAddressMode W[8] = {VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    float lo = p->lod_min > 0 ? p->lod_min : 0, hi = p->lod_max > lo ? p->lod_max : lo, mb = g_props.limits.maxSamplerLodBias, an = p->aniso < 1 ? 1 : p->aniso > g_props.limits.maxSamplerAnisotropy ? g_props.limits.maxSamplerAnisotropy : p->aniso;
    int minmax = (p->reduction == 1 || p->reduction == 2) && g_f12.samplerFilterMinmax, nomip = p->minf <= 1;
    VkSamplerReductionModeCreateInfo rm = {VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO, .reductionMode = p->reduction == 1 ? VK_SAMPLER_REDUCTION_MODE_MIN : VK_SAMPLER_REDUCTION_MODE_MAX};
    VkSamplerCreateInfo sc = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, minmax ? &rm : NULL, .magFilter = p->magf ? VK_FILTER_LINEAR : VK_FILTER_NEAREST, .minFilter = p->minf & 1 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .mipmapMode = p->minf >= 4 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST, .addressModeU = W[p->ws & 7], .addressModeV = W[p->wt & 7], .addressModeW = W[p->wr & 7],
        .mipLodBias = p->lod_bias < -mb ? -mb : p->lod_bias > mb ? mb : p->lod_bias, .anisotropyEnable = g_feat.samplerAnisotropy && an > 1 && !minmax, .maxAnisotropy = an,
        .compareEnable = p->cmp_mode != 0 && !minmax, .compareOp = p->cmp_func >= 1 && p->cmp_func <= 8 ? (VkCompareOp)(p->cmp_func - 1) : VK_COMPARE_OP_ALWAYS,
        .minLod = nomip ? 0 : lo, .maxLod = nomip ? 0.25f : hi,   // up to 0.25 the base level alone is read, and the minification filter still applies
        .borderColor = p->border[3] < 0.5f ? VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK : p->border[0] + p->border[1] + p->border[2] < 1.5f ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE};
    VkSampler s; CK(vkCreateSampler(g_dev, &sc, NULL, &s)); return s;
}
void mtl_reg_samp(int id, const samp_par *p) {
    if (id < 0 || id >= 1 << 16) return;
    pthread_mutex_lock(&g_reg_mu);
    if (id >= g_nsreg) { int n = (id + 256) & ~255; if (!(g_sreg = realloc(g_sreg, (size_t)n * sizeof *g_sreg))) die("[vk] memory"); memset(g_sreg + g_nsreg, 0, (size_t)(n - g_nsreg) * sizeof *g_sreg); g_nsreg = n; }
    sreg *r = &g_sreg[id]; if (!p) { if (r->ok) { r->ok = 0; atomic_fetch_add(&g_samp_gen, 1); } } else if (!r->ok || memcmp(&r->p, p, sizeof *p)) { r->p = *p; r->ok = 1; r->s = VK_NULL_HANDLE; atomic_fetch_add(&g_samp_gen, 1); }
    pthread_mutex_unlock(&g_reg_mu);
}
static VkSampler samp_look(int id) {   // one sampler per set of parameters, kept: there are few. ID 0 is the default one
    static nvn_hmap made = {.klen = sizeof(samp_par)}; samp_par p = {.minf = 1, .magf = 1, .lod_max = 15, .aniso = 1}; pthread_mutex_lock(&g_reg_mu);
    sreg *r = id > 0 && id < g_nsreg && g_sreg[id].ok ? &g_sreg[id] : NULL; VkSampler s = r ? r->s : VK_NULL_HANDLE; if (r) p = r->p;
    if (!s) { if (!(s = (VkSampler)nvn_hm_get(&made, &p))) { s = samp_make(&p); nvn_hm_put(&made, &p, (void *)s); } if (r) r->s = s; }
    pthread_mutex_unlock(&g_reg_mu); return s;
}
static void look_begin(void) { static int c = -1; if (c < 0) { const char *e = getenv("DM_VK_LOOKCHECK"); c = e && *e == '1'; if (c) VLOG("lookups are checked (DM_VK_LOOKCHECK)"); } g_look_check = c; g_look_old = (g_perf & DM_PERF_OLDLOOK) != 0; }
static inline VkSampler samp_of(int id) {   // see blk_seen
    static struct { int id; uint32_t gen; VkSampler s; } q[256]; typeof(q[0]) *m = &q[id & 255]; uint32_t g = atomic_load_explicit(&g_samp_gen, memory_order_acquire);
    if (m->gen == g && m->id == id && !g_look_old) { if (g_look_check && samp_look(id) != m->s && g_samp_gen == g && g_look_bad++ < 8) LOG("[RED] [vk] sampler ID %d is remembered wrong", id); return m->s; }
    VkSampler s = samp_look(id); m->id = id; m->gen = g; m->s = s; return s;
}
static const VkImageViewType VT[9] = {VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_IMAGE_VIEW_TYPE_3D, VK_IMAGE_VIEW_TYPE_CUBE, VK_IMAGE_VIEW_TYPE_CUBE_ARRAY, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY};
static int fmt_whole(VkFormat f) { return f == VK_FORMAT_S8_UINT || (f >= 13 && f <= 63 && (f - 13) % 7 < 2) || f == VK_FORMAT_A2R10G10B10_UINT_PACK32 || f == VK_FORMAT_A2B10G10R10_UINT_PACK32 || (f >= 74 && f <= 96 && (f - 74) % 7 < 2) || (f >= 98 && f <= 108 && (f - 98) % 3 < 2); }
static VkImageView dummy_view(int dim, int store) {   // reads 0
    static VkImageView v[NVIEW]; static VkImage im[3]; int k = dim + (store ? VSTORE : 0), w = dim == VKS_3D ? 1 : dim == VKS_2DMS ? 2 : 0; if (v[k]) return v[k];
    if (!im[w]) {
        VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = w == 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {4, 4, 1}, .mipLevels = 1, .arrayLayers = w ? 1 : 6,
            .samples = w == 2 ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (w == 2 ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_STORAGE_BIT), .flags = w ? 0 : VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT};
        CK(vkCreateImage(g_dev, &ic, NULL, &im[w])); imem_take(im[w]); img_first(im[w], VK_IMAGE_ASPECT_COLOR_BIT);
        VkClearColorValue z = {{0}}; VkImageSubresourceRange r = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, VK_REMAINING_ARRAY_LAYERS}; vkCmdClearColorImage(xfer(), im[w], VK_IMAGE_LAYOUT_GENERAL, &z, 1, &r);
    }
    uint32_t nl = dim == VKS_CUBE || dim == VKS_CUBEA ? 6 : 1; VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = im[w], .viewType = VT[dim], .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, nl}};
    CK(vkCreateImageView(g_dev, &vc, NULL, &v[k])); return v[k];
}
static uint16_t swz_join(uint16_t a, const uint8_t b[4]) { int r = 0; for (int k = 0; k < 4; k++) { int c = b[k]; r |= (c >= 2 && c <= 5 ? a >> 3 * (c - 2) & 7 : c & 1) << 3 * k; } return (uint16_t)r; }   // b picks among the channels a gives: 0 zero, 1 one, 2-5 r g b a
static treg *treg_at(int id) { return id >= 0 && id < g_ntreg ? g_treg[id] : NULL; }
static VkSampler whole_samp(void) { static VkSampler s; if (!s) { VkSamplerCreateInfo c = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .maxLod = VK_LOD_CLAMP_NONE}; CK(vkCreateSampler(g_dev, &c, NULL, &s)); } return s; }   // a fetch asks no sampler, and one that filters may not stand beside whole numbers
static VkImageView dummy_whole(int dim) {   // as dummy_view, for a shader that reads whole numbers (whole.inc)
    static VkImageView v[NVIEW]; static VkImage im[2]; int w = dim == VKS_3D; if (dim == VKS_2DMS) return dummy_view(dim, 0); if (v[dim]) return v[dim];
    if (!im[w]) {
        VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = w ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UINT, .extent = {4, 4, 1}, .mipLevels = 1, .arrayLayers = w ? 1 : 6, .samples = VK_SAMPLE_COUNT_1_BIT, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, .flags = w ? 0 : VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT};
        CK(vkCreateImage(g_dev, &ic, NULL, &im[w])); imem_take(im[w]); img_first(im[w], VK_IMAGE_ASPECT_COLOR_BIT);
        VkClearColorValue z = {.uint32 = {0}}; VkImageSubresourceRange r = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, VK_REMAINING_ARRAY_LAYERS}; vkCmdClearColorImage(xfer(), im[w], VK_IMAGE_LAYOUT_GENERAL, &z, 1, &r);
    }
    uint32_t nl = dim == VKS_CUBE || dim == VKS_CUBEA ? 6 : 1; VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = im[w], .viewType = VT[dim], .format = VK_FORMAT_R8G8B8A8_UINT, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, nl}};
    CK(vkCreateImageView(g_dev, &vc, NULL, &v[dim])); return v[dim];
}
// The view of texture ID `id` for a shader that reads it as kind dim, its content in place
static img *g_step_img[4]; static uint32_t g_step_lv[4]; static int g_step_nimg;   // what the dispatch may write, for DM_VK_STEPS
static int g_reads_any;   // as g_reads_vs, of the shader whose descriptors are made
typedef struct { int key; uint32_t gen, img; treg *r; img *i; VkImageView x; } view_memo; enum { NVMEMO = 2048 }; static view_memo g_vmemo[NVMEMO]; static uint32_t g_nwide;   // key: ID * 32 + kind + 1; g_nwide: wide_buf's
static VkImageView view_look(int id, int dim, int store);
static inline VkImageView reg_view(int id, int dim, int store) {   // see blk_seen. The notes on what a draw reads are made either way
    if (id < 0 || store) return view_look(id, dim, store);
    int key = id * 32 + dim + 1; view_memo *m = &g_vmemo[(uint32_t)(id * 5 + dim) & (NVMEMO - 1)];
    if (m->key != key || g_look_old || m->img != atomic_load_explicit(&g_img_gen, memory_order_acquire) || m->gen != atomic_load_explicit(&m->r->gen, memory_order_acquire) || atomic_load_explicit(&m->i->stale, memory_order_acquire)) return view_look(id, dim, 0);
    if (g_look_check) { view_memo o = *m; VkImageView x = view_look(id, dim, 0); if (x != o.x && o.gen == o.r->gen && o.img == g_img_gen && g_look_bad++ < 8) LOG("[RED] [vk] the view of texture ID %d is remembered wrong", id); return x; }
    img *i = m->i; gather_note(i); if (i->rt_pass == g_pass_id) g_reads_rt = 1; if (i->rt_pass > g_vis) g_reads_any |= i->rt_pass == g_pass_id ? 2 : 1; return m->x;
}
static VkImageView view_look(int id, int dim, int store) {
    if (id < 0) return dummy_view(dim, store);
    int k = dim + (store ? VSTORE : 0); uint32_t now = atomic_load(&g_img_gen); pthread_mutex_lock(&g_reg_mu); treg *r = treg_at(id);
    if (!r || !r->ok) { pthread_mutex_unlock(&g_reg_mu); RED_FEW(8, "texture ID %d is not registered: it reads 0", id); return dummy_view(dim, store); }
    if (r->at != r->gen || r->at_img != now) { r->at = r->gen; r->at_img = now; r->i = NULL; memset(r->vw, 0, sizeof r->vw); memset(r->tried, 0, sizeof r->tried); }
    if (r->i && r->tried[k] && !atomic_load(&r->i->stale)) { VkImageView x = r->vw[k]; gather_note(r->i); if (r->i->rt_pass == g_pass_id) g_reads_rt = 1; if (r->i->rt_pass > g_vis) g_reads_any |= r->i->rt_pass == g_pass_id ? 2 : 1; if (store) r->i->gpu = 1, r->i->clr = 0; if (store && g_steps.on && g_step_nimg < 4) { g_step_lv[g_step_nimg] = r->has_v ? sub_of(&r->v, 1).level : 0; g_step_img[g_step_nimg++] = r->i; }
        view_memo n = {id * 32 + dim + 1, r->gen, now, r, r->i, x}; pthread_mutex_unlock(&g_reg_mu); if (!x) x = dummy_view(dim, store); if (!store) { n.x = x; g_vmemo[(uint32_t)(id * 5 + dim) & (NVMEMO - 1)] = n; } return x; }
    uint32_t gen = r->gen; tex_t t = r->t; view_t v = r->v; int hv = r->has_v; pthread_mutex_unlock(&g_reg_mu);
    img *i = img_of(&t, 0); VkImageView x = VK_NULL_HANDLE;
    if (i) {
        if (i->rt_pass == g_pass_id) g_reads_rt = 1; if (i->rt_pass > g_vis) g_reads_any |= i->rt_pass == g_pass_id ? 2 : 1; gather_note(i);
        sublevel s = sub_of(&v, hv); if (s.level >= i->levels) s.level = i->levels - 1;
        uint32_t nl = i->levels - s.level, all = i->is3d ? 1 : i->layers, la; if (i->is3d) s.layer = 0; else if (s.layer >= all) s.layer = all - 1;
        la = all - s.layer; if (hv && v.set_levels && v.nlevels && v.nlevels < nl) nl = v.nlevels;
        if (hv && v.set_layers && v.nlayers && v.nlayers < la) la = v.nlayers;
        int cube = dim == VKS_CUBE || dim == VKS_CUBEA, ms = i->ms != VK_SAMPLE_COUNT_1_BIT, fits = (dim == VKS_3D) == i->is3d && (dim == VKS_2DMS) == ms && (!cube || (i->cube && la >= 6));
        if (cube) la = dim == VKS_CUBE ? 6 : la / 6 * 6; else if (dim != VKS_2DA && dim != VKS_1DA) la = 1;
        vfmt f = fmt_vk(hv && v.set_format ? v.format : t.d.format); if (!f.f) f = (vfmt){i->f, 0};
        if (store && (f.f == VK_FORMAT_R8G8B8A8_SRGB || f.f == VK_FORMAT_B8G8R8A8_SRGB)) f.f = fmt_srgb_twin(f.f);
        uint16_t z = t.set_swz ? t.swz : SWZ_SAME; if (hv && v.set_swizzle) z = swz_join(z, v.swz);
        if (f.swz) { static const uint8_t fz[4][4] = {{2, 3, 4, 5}, {4, 3, 2, 5}, {2, 3, 4, 1}, {4, 3, 2, 1}}; uint8_t zz[4]; for (int c = 0; c < 4; c++) zz[c] = z >> 3 * c & 7; z = swz_join(swz_join(SWZ_SAME, fz[f.swz & 3]), zz); }
        int sten = t.stencil || (hv && v.set_dsmode && v.dsmode == 1), ds = i->asp == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
        view_key q; memset(&q, 0, sizeof q); q.f = i->asp == VK_IMAGE_ASPECT_COLOR_BIT ? f.f : i->f; q.type = (uint8_t)VT[dim]; q.level = (uint8_t)s.level; q.nlevels = (uint8_t)(store ? 1 : nl); q.layer = (uint16_t)s.layer; q.nlayers = (uint16_t)la;
        if (ds && sten) { uint16_t y = 0; for (int c = 0; c < 4; c++) { int k_ = z >> 3 * c & 7; y |= (uint16_t)((k_ > 2 ? 2 : k_) << 3 * c); } z = y; }   // the console gives the stencil on every channel (Unreal's light channels take the second), Vulkan on the first
        q.swz = store ? SWZ_SAME : z; q.asp = (uint8_t)(ds ? sten ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT : i->asp);
        if (!fits) RED_FEW(16, "texture ID %d (target %d, %ux%u format %#x, %u layers, %d samples) is read as kind %d: it reads 0", id, t.d.target, i->w, i->h_, t.d.format, i->layers, (int)i->ms, dim);
        else if (!(i->usage & (store ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_SAMPLED_BIT))) RED_FEW(16, "texture ID %d (%ux%u format %#x flags %#x) cannot be %s", id, i->w, i->h_, t.d.format, t.d.flags, store ? "written as an image" : "sampled");
        else x = img_view_of(i, q);
        if (store) i->gpu = 1, i->clr = 0; if (store && g_steps.on && g_step_nimg < 4) { g_step_lv[g_step_nimg] = s.level; g_step_img[g_step_nimg++] = i; }
    }
    pthread_mutex_lock(&g_reg_mu); r = treg_at(id); if (r->at == gen && r->gen == gen && r->at_img == now) { r->i = i; r->vw[k] = x; r->tried[k] = 1; }
    pthread_mutex_unlock(&g_reg_mu); return x ? x : dummy_view(dim, store);
}
// The console's buffer textures start at multiples of 16 bytes, an Adreno's at multiples of 64. A small one in between (the game's exposure is one) is read and written in an aligned copy: copied there
// before the draw or dispatch, and back after a dispatch that may write it
enum { ASIDE_N = 2048, ASIDE_SIZE = 1024 };
static VkBuffer g_aside; static struct { VkBuffer b; uint64_t off, n; int slot, store; } g_asides[64]; static int g_nasides;
static VkBufferView aside_view(uint64_t addr, VkBuffer b, uint64_t off, uint64_t n, uint32_t f, int store) {
    static uint64_t at[ASIDE_N], last[ASIDE_N]; static int used; static struct { uint64_t n; VkBufferView v; uint32_t f; } vw[ASIDE_N][4]; static uint8_t turn[ASIDE_N]; int s = 0, i = 0;   // vw: a place's views, the one made longest ago goes for a fifth
    if (n > ASIDE_SIZE) return VK_NULL_HANDLE;
    if (!g_aside) { uint8_t *p; host_buffer(ASIDE_N * ASIDE_SIZE, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, &g_aside, &p); }
    while (s < used && at[s] != addr) s++;
    if (s == ASIDE_N) { s = 0; for (int i = 1; i < ASIDE_N; i++) if (last[i] < last[s]) s = i; if (last[s] > atomic_load(&g_done)) return VK_NULL_HANDLE; at[s] = addr; } else if (s == used) at[used++] = addr;
    last[s] = atomic_load(&g_fence) + 1;   // the submission being recorded
    while (i < 4 && !(vw[s][i].v && vw[s][i].f == f && vw[s][i].n == n)) i++; VkBufferView v = i < 4 ? vw[s][i].v : VK_NULL_HANDLE;
    if (!v) { VkBufferViewCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = g_aside, .format = (VkFormat)f, .offset = (uint64_t)s * ASIDE_SIZE, .range = n}; CK(vkCreateBufferView(g_dev, &bc, NULL, &v)); i = turn[s]++ & 3; if (vw[s][i].v) bury((dead){.bv = vw[s][i].v}); vw[s][i].n = n; vw[s][i].f = f; vw[s][i].v = v; }
    for (int i = 0; i < g_nasides; i++) if (g_asides[i].slot == s) { if (g_asides[i].n < n) g_asides[i].n = n; g_asides[i].store |= store; return v; }
    if (g_nasides == 64) { RED_FEW(4, "more than 64 buffer textures set aside for one draw"); return v; }
    g_asides[g_nasides++] = (typeof(g_asides[0])){b, off, n, s, store}; return v;
}
static void asides_in(void) { for (int i = 0; i < g_nasides; i++) { VkBufferCopy r = {g_asides[i].off, (uint64_t)g_asides[i].slot * ASIDE_SIZE, g_asides[i].n}; VkCommandBuffer cb = i ? C->cb : xfer(); vkCmdCopyBuffer(cb, g_asides[i].b, g_aside, 1, &r); } }
static void asides_out(void) { int any = 0; for (int i = 0; i < g_nasides; i++) if (g_asides[i].store) { VkBufferCopy r = {(uint64_t)g_asides[i].slot * ASIDE_SIZE, g_asides[i].off, g_asides[i].n}; VkCommandBuffer cb = any++ ? C->cb : xfer(); vkCmdCopyBuffer(cb, g_aside, g_asides[i].b, 1, &r); } g_nasides = 0; }
// A buffer texture of 8 or 16-bit integers the GPU writes (Unreal's light grid keeps the numbers of its lamps so). The shaders read and write a number as a float's bits, and an Adreno hands a view of integers to
// such a shader as half floats made whole: every lamp's number arrived wrong. It gets memory of its own, 32 bits a number, for its writers and readers alike; the game's own memory stays as it was, so what
// the CPU or a copy would read there is not kept up (nothing seen that does). DM_VK_INT32=0: as before
// The readers know the same memory under another ID, one without the flag of a written texture (make = 0): theirs only once a writer has it
// Its size follows the picture's, which dynamic resolution moves all the time, and its place in the game's memory changes too: 99 of them, 266 MB, in 148 s of play (2026-12-22), and none ever went. A large one that
// nothing asked for in WIDE_OLD presents is taken for the next that fits. One that was read long after it was last written is no such thing and stays. Small ones rest longer first; they stayed for good until
// 2026-12-25, and 115 came in four minutes of play: the table would have been full after half an hour, and every list after that read wrong. A full table takes the one that rested longest. DM_VK_WIDE_KEEP=1: all stay
typedef struct { uint64_t k[2], cap, used, wrote; VkBuffer b; int stays; } wide_ent; enum { NWIDE = 1024, WIDE_LARGE = 256 << 10, WIDE_OLD = 120, WIDE_REST = 1200 }; static wide_ent g_wide[NWIDE]; static int g_nw; static uint64_t g_wide_bytes, g_wide_again;
static int wide_n(void) { return g_nw; } static uint64_t wide_bytes(void) { return g_wide_bytes; } static uint64_t wide_again(void) { return g_wide_again; }
static uint64_t g_wide_no; int vk_wide_count(void) { return g_nw; } int vk_wide_no(void) { return (int)g_wide_no; } int vk_look_bad(uint64_t *n) { *n = g_look_n; return (int)g_look_bad; }   // for the self-test
static inline void wide_use(wide_ent *e, int store) { uint64_t n = N.presents; e->used = n; if (store) e->wrote = n; else if (n > e->wrote + 8) e->stays = 1; }
static wide_ent *wide_buf(uint64_t mem, uint64_t n, int id, int f, int make, int store) {
    static nvn_hmap made = {.klen = 16}; uint64_t k[2] = {mem, n}; wide_ent *e = nvn_hm_get(&made, k); if (e || !make) { if (e) wide_use(e, store); return e; }
    static int keep = -1; if (keep < 0) keep = getenv("DM_VK_WIDE_KEEP") != NULL;
    uint64_t need = n * 4; int large = need >= WIDE_LARGE;
    if (!keep) for (int i = 0; i < g_nw; i++) { wide_ent *o = &g_wide[i]; if (o->cap < need || o->cap > 4 * need || (o->cap >= WIDE_LARGE) != large || o->stays || o->used + (large ? WIDE_OLD : WIDE_REST) > N.presents || (e && o->cap >= e->cap)) continue; e = o; }
    if (!e && g_nw == NWIDE) for (int i = 0; i < g_nw; i++) { wide_ent *o = &g_wide[i]; if (o->cap >= need && o->used + WIDE_OLD <= N.presents && (!e || o->stays < e->stays || (o->stays == e->stays && o->used < e->used))) e = o; }
    if (e) { nvn_hm_del(&made, e->k); g_wide_again++; }
    else {
        if (g_nw == NWIDE) { g_wide_no++; RED_FEW(4, "more than %d buffer textures of small integers", NWIDE); return NULL; }
        e = &g_wide[g_nw++]; e->cap = large ? (need + 0xfffff) & ~0xfffffull : need; VkDeviceMemory m; VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = e->cap, .usage = VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT}; CK(vkCreateBuffer(g_dev, &bc, NULL, &e->b));
        VkMemoryRequirements mr; vkGetBufferMemoryRequirements(g_dev, e->b, &mr); VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, mem_type(mr.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        HI(HI_MEM, CK(mem_get(&ma, &m))); g_hi_mem++; CK(vkBindBufferMemory(g_dev, e->b, m, 0)); g_wide_bytes += e->cap;
        if (g_nw <= 40) VLOG("buffer texture %d: %llu integers of format %#x, kept in 32 bits (DM_VK_INT32)", id, (unsigned long long)n, f);
    }
    e->k[0] = mem; e->k[1] = n; e->stays = 0; e->wrote = N.presents; wide_use(e, 1); nvn_hm_put(&made, k, e); g_nwide++; return e;
}
static uint64_t g_bv_sh;   // whose buffer textures are being looked up, for the messages
static int wide_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_INT32"); on = e ? atoi(e) : 1; } return on; }
// lead: the shader adds the elements between the view's start and the buffer's (vk_shaders.py buffers), so any start will do; it declares floats, and gets a 32-bit integer's bits as such
typedef struct { int key; uint32_t gen, wide, lead; uint64_t ver; treg *r; VkBufferView b; wide_ent *w; } bufv_memo; static bufv_memo g_tmemo[256]; static uint64_t g_bufv_known; static wide_ent *g_bufv_wide;   // key: 2 * ID + 1 + (lead asked for)
static VkBufferView bufv_look(int id, int store, uint32_t *lead);
static inline VkBufferView reg_bufview(int id, int store, uint32_t *lead) {   // see blk_seen
    if (id < 0 || store) return bufv_look(id, store, lead);
    int key = 2 * id + 1 + (lead != NULL); bufv_memo *m = &g_tmemo[(uint32_t)key & 255]; uint64_t ver = atomic_load_explicit(&g_blk_ver, memory_order_acquire);
    if (m->key == key && m->ver == ver && !g_look_old && m->wide == g_nwide && m->gen == atomic_load_explicit(&m->r->gen, memory_order_acquire)) {
        if (g_look_check) { uint32_t l = 0; VkBufferView b = bufv_look(id, 0, lead ? &l : NULL); if ((b != m->b || l != m->lead) && m->ver == g_blk_ver && m->gen == m->r->gen && g_look_bad++ < 8) LOG("[RED] [vk] the view of buffer texture ID %d is remembered wrong", id); }
        if (m->w) wide_use(m->w, 0); if (lead) *lead = m->lead; return m->b; }
    pthread_mutex_lock(&g_reg_mu); treg *r = treg_at(id); uint32_t gen = r ? r->gen : 0; pthread_mutex_unlock(&g_reg_mu);
    uint64_t known = g_bufv_known; VkBufferView b = bufv_look(id, 0, lead); if (r && g_bufv_known != known) *m = (bufv_memo){key, gen, g_nwide, lead ? *lead : 0, ver, r, b, g_bufv_wide};   // one made before: nothing was copied aside for this draw
    return b;
}
// The views of memory blocks that are gone go too. Until 2026-12-25 none ever did, and whenever any block went all were made again
typedef struct { VkBuffer b; uint64_t off, n, f, blk, st; } bufv_key; static nvn_hmap g_bufv = {.klen = sizeof(bufv_key)};   // blk: the block's id, 0 in memory of the translator's own
typedef struct { VkBufferView v; uint64_t at; } bufv_ent;   // at: the frame it was last looked up in
static void bufv_sweep(void) {
    static uint64_t at; pthread_mutex_lock(&g_pmu); uint64_t drops = g_blk_drops; if (drops < at + 32) { pthread_mutex_unlock(&g_pmu); return; }
    at = drops; uint8_t *live = calloc(g_blk_made / 8 + 1, 1); if (live) for (int i = 0; i < g_nblk; i++) live[g_blk[i]->id >> 3] |= (uint8_t)(1 << (g_blk[i]->id & 7)); pthread_mutex_unlock(&g_pmu); if (!live) return;
    for (uint32_t i = 0; i < g_bufv.cap;) { bufv_ent *v = g_bufv.vals[i]; bufv_key k; if (v) memcpy(&k, g_bufv.keys + (size_t)i * sizeof k, sizeof k); if (!v || !k.blk || live[k.blk >> 3] >> (k.blk & 7) & 1) { i++; continue; } nvn_hm_del(&g_bufv, &k); bury((dead){.bv = v->v}); free(v); }
    free(live);
}
// And those not looked up for a minute, once there are many: a play of ten minutes had 38,000 and rising. A few places of the table with each new one, so that no frame pays for all. One still in use through
// a remembered lookup or a kept set may go as well: the memo is cleared here, the set goes by gone_note, and the next draw makes it again. DM_VK_BUFV=<n>: how many may stay (16384; 0: all)
static void bufv_age(void) {
    static int most = -1; static uint32_t at; if (most < 0) { const char *e = getenv("DM_VK_BUFV"); most = e ? atoi(e) : 16384; } if (!most || g_bufv.n < (uint32_t)most) return;
    uint64_t old = most < 1000 ? 2 : 3600; for (int n = 0; n < 64; n++) { if (at >= g_bufv.cap) at = 0; bufv_ent *v = g_bufv.vals[at]; if (!v || v->at + old > N.presents) { at++; continue; }
        bufv_key k; memcpy(&k, g_bufv.keys + (size_t)at * sizeof k, sizeof k); nvn_hm_del(&g_bufv, &k); for (int m = 0; m < 256; m++) if (g_tmemo[m].b == v->v) g_tmemo[m].key = 0; bury((dead){.bv = v->v}); free(v); }
}
int vk_bufv_count(void) { return (int)g_bufv.n; }   // for the self-test
static VkBufferView bufv_look(int id, int store, uint32_t *lead) {
    if (lead) *lead = 0; g_bufv_wide = NULL;
    static VkBufferView none; bufv_key k; memset(&k, 0, sizeof k); uint64_t left; const blk_memo *m;
    pthread_mutex_lock(&g_reg_mu); treg *r = treg_at(id); int ok = r && r->ok, hv = ok && r->has_v; tex_t t; view_t v; if (ok) t = r->t; if (hv) v = r->v; pthread_mutex_unlock(&g_reg_mu);
    if (ok && t.d.target != NVN_TEXTURE_TARGET_BUFFER) RED_FEW(8, "texture ID %d (target %d) is read as a buffer texture", id, t.d.target);
    else if (ok && !(m = blk_seen((uintptr_t)t.mem))) RED_FEW(8, "buffer texture ID %d at %p lies in no pool", id, (void *)t.mem);
    else if (ok) {
        k.b = m->buf; k.blk = m->id; k.off = (uintptr_t)t.mem - m->lo; left = m->hi - (uintptr_t)t.mem;
        int f = hv && v.set_format ? v.format : t.d.format, bpb = nvn_fmt_bpb(f, NULL, NULL); if (bpb < 1) bpb = 1;
        uint64_t mx = (uint64_t)g_props.limits.maxTexelBufferElements * (uint64_t)bpb; k.f = fmt_vk(f).f; k.st = (uint64_t)store; k.n = (uint64_t)t.d.width * (uint64_t)bpb; if (k.n > left) k.n = left;
        if (k.n > mx) { RED_FEW(4, "a buffer texture of %u elements is cut to %u", t.d.width, g_props.limits.maxTexelBufferElements); k.n = mx; }
        k.n -= k.n % (uint64_t)bpb;
        uint64_t wn = k.n / (uint64_t)bpb; wide_ent *wb = NULL; if (wn > g_props.limits.maxTexelBufferElements) wn = g_props.limits.maxTexelBufferElements;
        if (lead && fmt_int(f) && bpb < 4 && nvn_fmt_bpb(f, NULL, NULL) == (k.f == VK_FORMAT_R16_UINT || k.f == VK_FORMAT_R16_SINT ? 2 : k.f == VK_FORMAT_R8_UINT || k.f == VK_FORMAT_R8_SINT ? 1 : 0) && wide_on() && (wb = wide_buf((uintptr_t)t.mem, wn, id, f, (t.d.flags & NVN_TEXTURE_FLAGS_IMAGE) != 0, store))) {
            g_bufv_wide = wb; k.b = wb->b; k.blk = 0; k.off = 0; k.n = wn * 4; k.f = store == 2 ? VK_FORMAT_R32_UINT : VK_FORMAT_R32_SFLOAT; bpb = 4; }
        else if (lead) {
            uint64_t al = g_props.limits.minTexelBufferOffsetAlignment, l = k.off % al; if (al < 64) l = k.off % 64;   // 64 everywhere, so that a PC tests what the Thor does
            if (l % (uint64_t)bpb) RED_FEW(8, "buffer texture %d (format %#x) starts %llu bytes past a multiple of 64, which is no whole element", id, f, (unsigned long long)l); else { k.off -= l; k.n += l; *lead = (uint32_t)(l / (uint64_t)bpb); if (k.n > mx) k.n = mx; }
            if (store == 2) { if (bpb == 4) k.f = VK_FORMAT_R32_UINT; } else switch (k.f) { case VK_FORMAT_R32_UINT: case VK_FORMAT_R32_SINT: k.f = VK_FORMAT_R32_SFLOAT; break; case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT: k.f = VK_FORMAT_R32G32_SFLOAT; break;
                case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT: k.f = VK_FORMAT_R32G32B32A32_SFLOAT; break; default: { static uint64_t said[16]; static int ns; int k_ = 0; while (k_ < ns && said[k_] != g_bv_sh) k_++;
                    if (fmt_int(f) && k_ == ns && ns < 16) { said[ns++] = g_bv_sh; LOG("[RED] [vk] buffer texture %d holds %d integers of format %#x, and shader %016llx declares floats (texture flags %#x)", id, (int)t.d.width, f, (unsigned long long)g_bv_sh, (unsigned)t.d.flags); } } } }
        bufv_ent *be = nvn_hm_get(&g_bufv, &k); VkBufferView b; if (be) { g_bufv_known++; be->at = N.presents; return be->v; }
        bufv_sweep(); bufv_age();
        VkFormatProperties fp = {0}; if (k.f) g_fmtprops(g_pd, (VkFormat)k.f, &fp);
        VkBufferView av; if (k.off % g_props.limits.minTexelBufferOffsetAlignment && k.n && k.f && (av = aside_view((uintptr_t)t.mem, k.b, k.off, k.n, (uint32_t)k.f, store))) return av;
        if (k.off % g_props.limits.minTexelBufferOffsetAlignment) RED_FEW(40, "buffer texture %d (format %#x, %llu bytes%s) starts %#llx into its block, not at a multiple of %u", id, f, (unsigned long long)k.n, store ? ", written" : "", (unsigned long long)k.off, (unsigned)g_props.limits.minTexelBufferOffsetAlignment);
        else if (!(fp.bufferFeatures & (store ? VK_FORMAT_FEATURE_STORAGE_TEXEL_BUFFER_BIT : VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT))) RED_FEW(4, "buffer textures of format %#x are not supported here", f);
        else if (k.n) { VkBufferViewCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = k.b, .format = (VkFormat)k.f, .offset = k.off, .range = k.n}; CK(vkCreateBufferView(g_dev, &bc, NULL, &b)); if (!(be = malloc(sizeof *be))) die("[vk] memory"); *be = (bufv_ent){b, N.presents}; nvn_hm_put(&g_bufv, &k, be); return b; }
    }
    if (store) {   // what is written there must not reach what others read
        static VkBufferView lost; if (!lost) { VkBuffer lb; uint8_t *lp; host_buffer(4096, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT, &lb, &lp); VkBufferViewCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = lb, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .range = 4096}; CK(vkCreateBufferView(g_dev, &bc, NULL, &lost)); }
        return lost; }
    if (!none) { VkBufferViewCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = g_const, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .range = 4096}; CK(vkCreateBufferView(g_dev, &bc, NULL, &none)); }
    return none;
}

// DM_VK_TRACE: the buffer textures a dispatch's handles name, and what they hold now
static int tid_of(uint32_t h);
static void trace_bufs(uint64_t ub, uint64_t ub0) {
    if (ub0) { const uint32_t *u = (const uint32_t *)(uintptr_t)ub0; LOG("[vk trace]   constants %u %u %u %u  %u %u %u %u", u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7]); }
    if (!ub) return;
    const uint32_t *h = (const uint32_t *)(uintptr_t)ub; for (int i = 0; i < 64; i++) { int id = (int)(h[i] & 0xfffff); if (!id || h[i] >> 20 == 0xfff) continue;
        pthread_mutex_lock(&g_reg_mu); treg *r = treg_at(tid_of(h[i])); int ok = r && r->ok && r->t.d.target == NVN_TEXTURE_TARGET_BUFFER; tex_t t; if (ok) t = r->t; pthread_mutex_unlock(&g_reg_mu); if (!ok) continue;
        const uint32_t *w = (const uint32_t *)(uintptr_t)t.mem; int bpb = nvn_fmt_bpb(t.d.format, NULL, NULL); uint32_t n = (uint32_t)t.d.width * (uint32_t)bpb / 4, minus = 0, zero = 0, top = 0; for (uint32_t k = 0; k < n; k++) { minus += w[k] == ~0u; zero += !w[k]; if (w[k] != ~0u && w[k] > top) top = w[k]; }
        LOG("[vk trace]   word %d: buffer %d at %p (+%u) format %#x, %u elements: %u words -1, %u zero, the rest up to %#x; first %#x %#x %#x %#x", i, id, (void *)w, (unsigned)((uintptr_t)w & 63), t.d.format, t.d.width, minus, zero, top, w[0], n > 1 ? w[1] : 0, n > 2 ? w[2] : 0, n > 3 ? w[3] : 0); }
}

// ================= What the bound state says =================
// The CPU reads handles and addresses from uniform memory while it records. An update recorded earlier that the GPU has not done yet is not in that memory: the newest are kept here (their bytes stay
// in command memory until the GPU is past them)
typedef struct { uint64_t at, n, fence; const uint8_t *data; } upd; enum { NUPD = 1024 }; static upd g_upd[NUPD]; static uint32_t g_nupd; static uint64_t g_upd_lo = UINT64_MAX, g_upd_hi;
static void upd_note(uint64_t at, uint64_t n, const void *data) {
    g_upd[g_nupd++ % NUPD] = (upd){at, n, atomic_load(&g_fence) + 1, data}; if (at < g_upd_lo) g_upd_lo = at;
    if (at + n > g_upd_hi) g_upd_hi = at + n;
    if (g_nupd % NUPD) return;
    g_upd_lo = UINT64_MAX; g_upd_hi = 0; uint64_t d = atomic_load(&g_done);   // the range that matters, narrowed now and then
    for (int i = 0; i < NUPD; i++) if (g_upd[i].fence > d) { if (g_upd[i].at < g_upd_lo) g_upd_lo = g_upd[i].at; if (g_upd[i].at + g_upd[i].n > g_upd_hi) g_upd_hi = g_upd[i].at + g_upd[i].n; }
}
static uint32_t g_upd_old;   // before this one the GPU has done them all: they are noted in the order of their submissions
static uint32_t upd_open(void) {   // how many it may not have done
    uint64_t d = atomic_load(&g_done); if (g_nupd - g_upd_old > NUPD) g_upd_old = g_nupd - NUPD; while (g_upd_old != g_nupd && g_upd[g_upd_old % NUPD].fence <= d) g_upd_old++; return g_nupd - g_upd_old; }
static __attribute__((noinline)) void upd_over(uint64_t at, void *out, uint32_t n) {
    for (uint32_t i = upd_open(); i--;) {   // oldest first
        const upd *u = &g_upd[(g_nupd - 1 - i) % NUPD]; if (u->at >= at + n || u->at + u->n <= at) continue;
        uint64_t a = u->at > at ? u->at : at, b = u->at + u->n < at + n ? u->at + u->n : at + n; memcpy((uint8_t *)out + (a - at), u->data + (a - u->at), b - a); }
}
static void peek_old(uint64_t at, void *out, uint32_t n) {   // gpu_peek as it was before 2026-12-23, to compare with (DM_VK_LOOKCHECK)
    uint64_t lo, hi; memset(out, 0, n); if (!at || !mtl_pool_span(at, &lo, &hi) || n > hi - at) return;
    memcpy(out, (const void *)at, n); uint64_t d = atomic_load(&g_done); uint32_t c = g_nupd < NUPD ? g_nupd : NUPD;
    for (uint32_t i = c; i--;) { const upd *u = &g_upd[(g_nupd - 1 - i) % NUPD]; if (u->fence <= d || u->at >= at + n || u->at + u->n <= at) continue;
        uint64_t a = u->at > at ? u->at : at, b = u->at + u->n < at + n ? u->at + u->n : at + n; memcpy((uint8_t *)out + (a - at), u->data + (a - u->at), b - a); }
}
static inline __attribute__((always_inline)) void gpu_peek(uint64_t at, void *out, uint32_t n) {
    const blk_memo *m; if (!at || !(m = blk_seen(at)) || !m->live || n > m->hi - at) { memset(out, 0, n); return; }
    memcpy(out, (const void *)at, n); if (at + n > g_upd_lo && at < g_upd_hi) upd_over(at, out, n);
}
static const uint8_t *gpu_span(uint64_t at, uint64_t n) {   // where the CPU may read all of it as it is, or NULL: gpu_peek has to look
    const blk_memo *m; if (!at || g_look_old || !(m = blk_seen(at)) || !m->live || n > m->hi - at) return NULL;
    if (at + n > g_upd_lo && at < g_upd_hi) for (uint32_t i = upd_open(); i--;) { const upd *u = &g_upd[(g_nupd - 1 - i) % NUPD]; if (u->at < at + n && u->at + u->n > at) return NULL; }
    return (const uint8_t *)at;
}
static uint64_t ucb_handle(uint64_t a, uint64_t size) { uint64_t s = (size + 15) >> 4; return (a >> 4 & ((1ull << 45) - 1)) | (s < (1u << 19) ? s : (1u << 19) - 1) << 45; }   // NVN2's bindless constant buffer handle
static uint64_t ucb_addr(uint64_t v) { return v >> 45 ? (v & ((1ull << 45) - 1)) << 4 : v; }   // an address in uniform memory may be such a handle
static uint32_t c2_word(int st, uint32_t off) {   // the driver's handle tables
    if (off < DMSH_C2_TEX || (off & 7)) return 0;
    if (off >= DMSH_C2_SAMP) { uint32_t r = (off - DMSH_C2_SAMP) / DMSH_C2_ROW; return r < DMSH_C2_SEP_SLOTS ? (uint32_t)S.samp[st][r] : 0; }
    if (off >= DMSH_C2_SEPTEX) return (uint32_t)S.tex[st][DMSH_SEPTEX_SLOT0 + (off - DMSH_C2_SEPTEX) / DMSH_C2_ROW];
    if (off >= DMSH_C2_IMG) { uint32_t r = (off - DMSH_C2_IMG) / DMSH_C2_ROW; return S.img[st][r] ? (uint32_t)S.img[st][r] : (uint32_t)S.tex[st][32 + r]; }
    return (uint32_t)S.tex[st][(off - DMSH_C2_TEX) / DMSH_C2_ROW];
}
static uint32_t handle_word(int st, int bank, uint32_t off) {
    if (bank == 2) return c2_word(st, off);
    uint32_t w = 0; if (bank == DMSH_PUSH_BANK) { if (off + 4 <= sizeof S.push[0]) memcpy(&w, S.push[st == 5] + off, 4); }
    else if (bank >= 3 && bank < 19) { const p_bind_buf *b = &S.ubo[st][bank - 3]; if (b->addr && off + 4 <= b->size) gpu_peek(b->addr + off, &w, 4); }
    return w;
}
static uint32_t handle_of(int st, const vks_bind *b) {
    uint32_t h = handle_word(st, b->bank[0], b->off[0]);
    if (b->ty == 1) h |= handle_word(st, b->bank[1], b->off[1]); else if (b->ty == 2) h = (h & 0xfffff) | handle_word(st, b->bank[1], b->off[1]) << 20; else if (b->ty == 3) h = (h & 0xfffff) | (uint32_t)b->off[1] << 20;
    return h;
}
static void hand_check(int st, const vks_bind *b, uint32_t h) {
    uint32_t w[2] = {0}; for (int k = 0; k < 2; k++) { int bank = b->bank[k]; if (k && b->ty != 1 && b->ty != 2) break; if (bank < 3 || bank >= 19) return; const p_bind_buf *u = &S.ubo[st][bank - 3]; if (u->addr && b->off[k] + 4u <= u->size) peek_old(u->addr + b->off[k], &w[k], 4); }
    uint32_t o = b->ty == 1 ? w[0] | w[1] : b->ty == 2 ? (w[0] & 0xfffff) | w[1] << 20 : b->ty == 3 ? (w[0] & 0xfffff) | (uint32_t)b->off[1] << 20 : w[0]; g_look_n++; if (o != h && h != handle_of(st, b) && g_look_bad++ < 8) LOG("[RED] [vk] a handle is read wrong: %#x, not %#x", h, o);   // handle_of: a submission may end meanwhile
}
typedef struct { const uint8_t *p; uint64_t n; } hands;   // uniform slot 13 of a stage, where nearly every handle lies (nvn's own table of the bound ones)
static inline uint32_t hand_word(int st, int bank, uint32_t off, const hands *t) { uint32_t w; if (bank == 16 && t->p && off + 4ull <= t->n) { memcpy(&w, t->p + off, 4); return w; } return handle_word(st, bank, off); }
static inline uint32_t hand_of(int st, const vks_bind *b, const hands *t) {   // handle_of
    uint32_t h = hand_word(st, b->bank[0], b->off[0], t);
    if (b->ty == 1) h |= hand_word(st, b->bank[1], b->off[1], t); else if (b->ty == 2) h = (h & 0xfffff) | hand_word(st, b->bank[1], b->off[1], t) << 20; else if (b->ty == 3) h = (h & 0xfffff) | (uint32_t)b->off[1] << 20;
    if (g_look_check) hand_check(st, b, h); return h;
}
static int tid_of(uint32_t h) { return h & 0xfffff ? (int)(h & 0xfffff) + S.tex_base : -1; }   // handles count from the pools bound when they are used
static int sid_of(uint32_t h) { return h >> 20 ? (int)(h >> 20) + S.samp_base : 0; }

// The table of memory blocks, in which shaders look up raw addresses
static void gmap_get(VkDescriptorBufferInfo *o) {
    enum { SZ = DMSH_GMEM_MAP_ENTRIES * DMSH_GMEM_MAP_ENTRY, COPIES = 16 }; static VkBuffer b; static uint8_t *p; static uint64_t gen; static uint32_t at;
    if (!b) host_buffer((uint64_t)SZ * COPIES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &b, &p);
    pthread_mutex_lock(&g_pmu); uint64_t now = g_blk_made + g_blk_drops + 1;
    if (gen != now) {
        gen = now; at = (at + 1) % COPIES; uint64_t *t = (uint64_t *)(p + (uint64_t)at * SZ); memset(t, 0, SZ); for (int i = 1; i < DMSH_GMEM_MAP_ENTRIES; i++) t[4 * i] = ~0ull;
        if (g_nblk >= DMSH_GMEM_MAP_ENTRIES) RED_FEW(1, "%d memory blocks, more than the shaders' table holds", g_nblk);
        for (int i = 0; i < g_nblk && i < DMSH_GMEM_MAP_ENTRIES - 1; i++) { uint64_t *e = t + 4 * (i + 1), n = g_blk[i]->hi - g_blk[i]->lo; e[0] = g_blk[i]->lo; e[1] = g_blk[i]->hi; e[2] = g_blk[i]->va - g_blk[i]->lo; e[3] = n <= UINT32_MAX && e[0] >> 32 == (e[1] - 1) >> 32 ? n << 32 : 0; }
    }
    pthread_mutex_unlock(&g_pmu); *o = (VkDescriptorBufferInfo){b, (uint64_t)at * SZ, SZ};
}
// The sizes of the registered textures, for a size query by an indexed handle (dmsh_abi.h DMSH_TEX_QUERY_WORDS; nvn_mtl.m tex_query_row)
static VkBuffer g_texq; static uint64_t g_texq_off, g_texq_n; static uint32_t g_texq_gen;
static void texq_get(VkDescriptorBufferInfo *o) {
    uint32_t gen = atomic_load(&g_reg_gen);
    if (!g_texq || g_texq_gen != gen) {
        pthread_mutex_lock(&g_reg_mu); int n = g_ntreg - S.tex_base; if (n < 0) n = 0;
        g_texq_n = 4 * (1 + (uint64_t)(n + 1) * DMSH_TEX_QUERY_WORDS); uint32_t *w = (uint32_t *)stage_take(g_texq_n, &g_texq, &g_texq_off); memset(w, 0, g_texq_n); *w++ = (uint32_t)n;
        for (int i = 0; i < n; i++, w += DMSH_TEX_QUERY_WORDS) {
            const treg *r = g_treg[S.tex_base + i]; if (!r || !r->ok) continue;
            const nvn_texdesc *d = &r->t.d; int tg = r->has_v && r->v.set_target ? r->v.target : d->target; sublevel s = sub_of(&r->v, r->has_v); uint32_t lvls = d->levels ? d->levels : 1, la = r->t.L.layers ? r->t.L.layers : 1; if (s.level >= lvls || s.layer >= la) continue;
            uint32_t nl = lvls - s.level, nla = la - s.layer; if (r->has_v && r->v.set_levels && r->v.nlevels && r->v.nlevels < nl) nl = r->v.nlevels;
            if (r->has_v && r->v.set_layers && r->v.nlayers && r->v.nlayers < nla) nla = r->v.nlayers;
            w[0] = lv(d->width, s.level); w[1] = lv(d->height, s.level); w[2] = 1; w[3] = nl; w[4] = d->samples > 1 ? (uint32_t)d->samples : 1; w[5] = 3;
            if (tg == NVN_TEXTURE_TARGET_3D) { w[2] = lv(d->depth, s.level); w[5] = 7; } else if (tg == NVN_TEXTURE_TARGET_1D || tg == NVN_TEXTURE_TARGET_BUFFER) { w[1] = 1; w[5] = 1; } else if (tg == NVN_TEXTURE_TARGET_1D_ARRAY) { w[1] = nla; w[5] = 1; }
            else if (tg == NVN_TEXTURE_TARGET_2D_ARRAY || tg == NVN_TEXTURE_TARGET_2D_MULTISAMPLE_ARRAY) w[2] = nla; else if (tg == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY) w[2] = nla / 6; }
        pthread_mutex_unlock(&g_reg_mu); g_texq_gen = gen; }
    *o = (VkDescriptorBufferInfo){g_texq, g_texq_off, g_texq_n};
}

// ================= Descriptor sets =================
typedef union { VkDescriptorBufferInfo b; VkDescriptorImageInfo i; VkBufferView t; uint64_t w[3]; } dinfo; _Static_assert(sizeof(dinfo) == 24, "shader_get: the templates' stride");
struct dpool { struct dpool *next; VkDescriptorPool p; uint64_t fence; };
static struct { const shader *sh; dinfo d[128]; VkDescriptorSet set; } g_last[4];   // by VKS_VS ...: the set last written in this submission
static struct { uint8_t b[sizeof(((state *)0)->push[0])]; VkBuffer buf; uint64_t off; } g_pushed[2];
static struct dpool *g_dpool_free; static uint32_t g_dim[3]; static uint64_t g_c0_at; static VkBuffer g_c0_buf; static int32_t g_binst;
static void dsets_begin(void) {   // nothing a former submission uploaded or allocated is used in this one
    for (int i = 0; i < 4; i++) g_last[i].sh = NULL;
    g_pushed[0].buf = g_pushed[1].buf = g_texq = VK_NULL_HANDLE;
    for (struct dpool *d; (d = C->dp);) { C->dp = d->next; CK(vkResetDescriptorPool(g_dev, d->p, 0)); d->next = g_dpool_free; g_dpool_free = d; }
}
static VkDescriptorSet set_from(struct dpool **from, VkDescriptorSetLayout l) {
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorSetCount = 1, .pSetLayouts = &l}; VkDescriptorSet s;
    if (*from) { ai.descriptorPool = (*from)->p; if (!vkAllocateDescriptorSets(g_dev, &ai, &s)) return s; }
    struct dpool *d = g_dpool_free; if (d) g_dpool_free = d->next;
    else {
        if (!(d = calloc(1, sizeof *d))) die("[vk] memory");
        VkDescriptorPoolSize z[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2048}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1024}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 512}, {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 256}, {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 256}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2048}};
        VkDescriptorPoolCreateInfo pc = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 512, .poolSizeCount = sizeof z / sizeof *z - !dyn_max(), .pPoolSizes = z}; CK(vkCreateDescriptorPool(g_dev, &pc, NULL, &d->p)); }
    d->next = *from; *from = d; ai.descriptorPool = d->p; CK(vkAllocateDescriptorSets(g_dev, &ai, &s)); return s;
}
#include "sets.inc"
#include "drv.inc"
static void buf_at(uint64_t a, uint64_t size, uint64_t al, uint64_t mx, VkDescriptorBufferInfo *o) {   // size 0: up to the end of the block
    VkBuffer b; uint64_t off, left; if (!a || !addr_find(a, &b, &off, &left)) { if (a) RED_FEW(8, "a buffer at %#llx lies in no pool: it reads 0", (unsigned long long)a); *o = (VkDescriptorBufferInfo){g_const, 0, ZERO_SIZE}; return; }
    uint64_t lead = off % al; if (size > left || !size) size = left;
    size += lead; *o = (VkDescriptorBufferInfo){b, off - lead, size < mx ? size : mx};
}
static void hand_at(const p_bind_buf *u, int hand, uint64_t um, uint64_t sm, VkDescriptorBufferInfo *o) {   // a uniform slot read through its address; hand: as constants (handles.inc)
    uint32_t al = ubo_al(); if (!hand || u->addr % al < VK_SB_ALIGN) { buf_at(u->addr, u->size, hand ? al : VK_SB_ALIGN, hand ? um : sm, o); return; }
    const void *p = gpu_span(u->addr, u->size); uint32_t lead = (uint32_t)(u->addr % VK_SB_ALIGN); VkBuffer b; uint64_t off; if (!p || !u->size || u->size > 65536 - lead) { *o = (VkDescriptorBufferInfo){g_const, 0, ZERO_SIZE}; return; }
    uint8_t *c = stage_take(lead + u->size, &b, &off); memcpy(c + lead, p, u->size); *o = (VkDescriptorBufferInfo){b, off, lead + u->size};   // not where the console would have it: a copy that starts as the shader takes it
}
static uint32_t g_lead[2 * VKS_BUF_SLOTS];   // the push constants: the first element of each buffer texture, by slot
static struct { VkCommandBuffer cb; uint32_t v[2 * VKS_BUF_SLOTS]; } PU;   // as they were given last, while the pipeline they were given for stays bound
enum { PUSH_STAGES = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT };
static uint8_t has_find(const shader *sh) { uint8_t h = HAS_KNOWN; for (int i = 0; i < sh->e->nb; i++) { const vks_bind *b = &sh->b[i]; if ((b->flags & VKS_WRITTEN) || b->kind == VKS_IMG || b->kind == VKS_IBUF || b->kind == VKS_GLOG) h |= HAS_WRITES; if (b->kind == VKS_TBUF && b->pad) h |= HAS_LEAD; if (b->kind == VKS_SSBO_UBO && b->reg < 16) h |= HAS_BASE; } return h; }
static inline int has_of(const shader *sh, int what) { if (!sh->has) ((shader *)sh)->has = has_find(sh); return sh->has & what; }
static int writes(const shader *sh) { return has_of(sh, HAS_WRITES) != 0; }
static int has_lead(const shader *sh) { return has_of(sh, HAS_LEAD) != 0; }
// Do a shader and a texture it is given agree on whether that holds whole numbers? Said once for each shader that reads some, and each time (up to a number) that they do not. is: -1 for a shader of the pool, whose bindings hold many
static void whole_check(shader *sh, int id, int is, int bind) {
    pthread_mutex_lock(&g_reg_mu); treg *r = treg_at(id); if (!r || !r->ok || !r->i) { pthread_mutex_unlock(&g_reg_mu); return; }
    int f = r->has_v && r->v.set_format ? r->v.format : r->t.d.format; img *i = r->i; int ds = i->asp == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT), st = i->asp == VK_IMAGE_ASPECT_STENCIL_BIT || (ds && (r->t.stencil || (r->has_v && r->v.set_dsmode && r->v.dsmode == 1)));
    int wh = st || (i->asp == VK_IMAGE_ASPECT_COLOR_BIT && fmt_whole(fmt_vk(f).f)); uint32_t x = i->w, y = i->h_; pthread_mutex_unlock(&g_reg_mu);
    if (is < 0 ? wh && !sh->nwhole : wh != is) { static int n; if (n++ < 24) LOG("[RED] [vk] texture ID %d (%ux%u format %#x%s) holds %s, shader %016llx %s (binding %d)", id, x, y, f, st ? ", its stencil" : "", wh ? "whole numbers" : "no whole numbers", (unsigned long long)sh->key, is > 0 ? "reads such" : "reads none", bind); }
    else if (wh && !(sh->wsaid & 0x8000)) { static int n; sh->wsaid |= 0x8000; if (n++ < 24) VLOG("texture ID %d (%ux%u format %#x%s) holds whole numbers, and shader %016llx reads it so (binding %d)", id, x, y, f, st ? ", its stencil" : "", (unsigned long long)sh->key, bind); }
}
// The descriptors of a shader from the bound state: a new set, or the last one if nothing changed. May record copies, which end an open pass
static VkDescriptorSet set_for_(const shader *sh, int st);
static VkDescriptorSet set_for(const shader *sh, int st) { uint64_t ct = ct0(); VkDescriptorSet s = set_for_(sh, st); ct1(CT_SETS, ct); return s; }
static VkDescriptorSet set_for_(const shader *sh, int st) {
    const vks_ent *e = sh->e; static dinfo d[128]; if (!e->nb) return VK_NULL_HANDLE; uint64_t gone = atomic_load_explicit(&g_ngone, memory_order_acquire); g_reads_any = 0; g_bv_sh = sh->key; const p_bind_buf *hb = &S.ubo[st][13]; hands ht = {gpu_span(hb->addr, hb->size), hb->size};
    memset(d, 0, e->nb * sizeof *d); uint64_t ua = g_props.limits.minUniformBufferOffsetAlignment, um = g_props.limits.maxUniformBufferRange, sm = g_props.limits.maxStorageBufferRange;
    for (int i = 0; i < e->nb; i++) {
        const vks_bind *b = &sh->b[i]; dinfo *o = &d[i]; const p_bind_buf *u = b->reg < 16 ? &S.ubo[st][b->reg] : NULL; uint64_t v = 0;
        switch (b->kind) {
            case VKS_UBO: if (!u) break; if (u->addr % ua) RED_FEW(4, "a uniform buffer at %#llx, not a multiple of %u", (unsigned long long)u->addr, (unsigned)ua); buf_at(u->addr, u->size, ua, um, &o->b); break;
            case VKS_C0: { uint32_t ptrs = 0; for (int k = 0; st == 5 && k < e->nb; k++) if (sh->b[k].kind == VKS_UBO_PTR) ptrs |= 1u << (sh->b[k].reg & 31); drv_get(st, 0, ptrs, &o->b); break; }
            case VKS_C1: o->b = (VkDescriptorBufferInfo){g_const, e->c1 ? sh->c1_at : 0, e->c1 ? e->c1 : ZERO_SIZE}; break;
            case VKS_C2: drv_get(st, 1, 0, &o->b); break;
            case VKS_PUSH: { typeof(g_pushed[0]) *p = &g_pushed[st == 5]; if (!p->buf || memcmp(p->b, S.push[st == 5], sizeof p->b)) { memcpy(p->b, S.push[st == 5], sizeof p->b); memcpy(stage_take(sizeof p->b, &p->buf, &p->off), p->b, sizeof p->b); } o->b = (VkDescriptorBufferInfo){p->buf, p->off, sizeof p->b}; break; }
            case VKS_SUPPORT: o->b = (VkDescriptorBufferInfo){g_const, SUPPORT_AT, SUPPORT_SIZE}; break;
            case VKS_SSBO: if (b->reg < 16) buf_at(S.ssbo[st][b->reg].addr, S.ssbo[st][b->reg].size, VK_SB_ALIGN, sm, &o->b); break;
            case VKS_UBO_PTR: if (u) hand_at(u, sh->hand && b->reg == 13, um, sm, &o->b); break;
            case VKS_SSBO_UBO: if (u && u->addr && b->off[0] + 8u <= u->size) gpu_peek(u->addr + b->off[0], &v, 8); { int fx = i < 32 && sh->fix >> i & 1; buf_at(ucb_addr(v), 0, fx ? ubo_al() : VK_SB_ALIGN, fx ? um : sm, &o->b); } break;
            case VKS_SSBO_PUSH: if (b->off[0] + 8u <= sizeof S.push[0]) memcpy(&v, S.push[st == 5] + b->off[0], 8); buf_at(ucb_addr(v), 0, VK_SB_ALIGN, sm, &o->b); break;
            case VKS_GMAP: gmap_get(&o->b); break;
            case VKS_GLOG: o->b = (VkDescriptorBufferInfo){g_sink, 0, ZERO_SIZE}; break;
            case VKS_TEXQ: texq_get(&o->b); break;
            case VKS_TEX: { uint32_t h = hand_of(st, b, &ht); o->i.sampler = samp_of(sid_of(h)); o->i.imageView = reg_view(tid_of(h), b->dim, 0); if (sh->whole && b->binding < 32 && sh->whole >> b->binding & 1) { o->i.sampler = whole_samp(); if (o->i.imageView == dummy_view(b->dim, 0)) o->i.imageView = dummy_whole(b->dim); } o->i.imageLayout = VK_IMAGE_LAYOUT_GENERAL; break; }
            case VKS_IMG: o->i.imageView = reg_view(tid_of(hand_of(st, b, &ht)), b->dim, 1); o->i.imageLayout = VK_IMAGE_LAYOUT_GENERAL; break;
            case VKS_TBUF: case VKS_IBUF: o->t = reg_bufview(tid_of(hand_of(st, b, &ht)), b->kind == VKS_IBUF, b->pad ? &g_lead[(st == 1 ? VKS_BUF_SLOTS : 0) + ((b->pad - 1) & 7)] : NULL); break;
        }
    }
    if (st != 1 && st != 5) g_reads_vs |= g_reads_any;
    typeof(g_last[0]) *l = &g_last[e->stage]; if (l->sh == sh && !memcmp(l->d, d, e->nb * sizeof *d)) { ND.reuse++; return l->set; }
    if (g_ct_on > 0) { if (l->sh != sh) g_set_new_sh++; else { int first = -1; for (int i = 0; i < e->nb; i++) if (memcmp(&l->d[i], &d[i], sizeof *d)) { g_set_nb++; if (first < 0) first = i; } if (first >= 0) g_set_why[sh->b[first].kind & 31]++; } }   // DM_VK_CPUTIME
    if ((sh->wsaid & 0x7fff) < 32 && whole_on()) { ((shader *)sh)->wsaid++; for (int i = 0; i < e->nb; i++) if (sh->b[i].kind == VKS_TEX && sh->b[i].binding < 32) whole_check((shader *)sh, tid_of(hand_of(st, &sh->b[i], &ht)), sh->whole >> sh->b[i].binding & 1, sh->b[i].binding); }
    uint64_t ct = ct0(); memcpy(l->d, d, e->nb * sizeof *d); l->sh = sh; VkDescriptorSet s; int keep = g_perf & DM_PERF_SETS;
    if (sh->ndyn) dyn_split(sh, d, g_doff[e->stage], keep);
    if (keep && (s = kept_get(sh, d, gone))) { l->set = s; ct1(CT_UPD, ct); return s; }
    s = keep ? kept_new((shader *)sh, d) : set_from(&C->dp, sh->set); ND.sets++;
    if (sh->tm) vkUpdateDescriptorSetWithTemplate(g_dev, s, sh->tm, d); else { VkWriteDescriptorSet w[128]; for (int i = 0; i < e->nb; i++) w[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, s, sh->b[i].binding, 0, 1, bind_type(sh, i), &d[i].i, &d[i].b, &d[i].t};
    vkUpdateDescriptorSets(g_dev, e->nb, w, 0, NULL); } l->set = s; ct1(CT_UPD, ct); return s;
}
// Set 2: the texture pool itself, for compute shaders that pick a handle while they run. An ID's entries are written before a dispatch whose uniform memory names it
static VkDescriptorType pool_type(int b) { return b == VKS_BUF || b == VKS_P_LEAD ? VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER : b == VKS_P_BIAS ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : b < VKS_P_SAMP ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : b == VKS_P_SAMP ? VK_DESCRIPTOR_TYPE_SAMPLER : b < VKS_P_IBUF ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER; }
static uint32_t *g_pool_lead;   // binding 13, by ID
static void pool_make(void) {
    if (g_pool_set) return;
    uint32_t n = g_tpool > 0 ? (uint32_t)g_tpool : 16384, mx = g_props12.maxPerStageDescriptorUpdateAfterBindSampledImages / 8, mi = g_props12.maxPerStageDescriptorUpdateAfterBindStorageImages / 5; if (n > mx) n = mx;
    if (n > mi) n = mi;
    if (n > 65536) n = 65536;
    g_pool_n = n; VkDescriptorSetLayoutBinding b[VKS_P_N]; VkDescriptorBindingFlags f[VKS_P_N];
    for (int i = 0; i < VKS_P_N; i++) {
        b[i] = (VkDescriptorSetLayoutBinding){(uint32_t)i, pool_type(i), i == VKS_P_SAMP ? POOL_SAMPLERS : i == VKS_2DMS || i == VKS_P_BIAS ? 1 : n, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
        f[i] = i == VKS_P_BIAS ? 0 : VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT; }
    VkDescriptorSetLayoutBindingFlagsCreateInfo fc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = VKS_P_N, .pBindingFlags = f};
    VkDescriptorSetLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &fc, VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, VKS_P_N, b}; CK(vkCreateDescriptorSetLayout(g_dev, &lc, NULL, &g_pool_lay));
    VkDescriptorPoolSize z[6] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, n * 6}, {VK_DESCRIPTOR_TYPE_SAMPLER, POOL_SAMPLERS}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, n * 3}, {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, n * 2}, {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, n * 2}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}}; VkDescriptorPool p;
    VkDescriptorPoolCreateInfo pc = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT, .maxSets = 1, .poolSizeCount = 6, .pPoolSizes = z}; CK(vkCreateDescriptorPool(g_dev, &pc, NULL, &p));
    if (!g_f12.descriptorBindingUniformTexelBufferUpdateAfterBind || !g_f12.descriptorBindingStorageTexelBufferUpdateAfterBind) RED_FEW(1, "the driver cannot change buffer textures of the indexed pool while it is bound");
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, p, 1, &g_pool_lay}; CK(vkAllocateDescriptorSets(g_dev, &ai, &g_pool_set));
    VkBuffer bb; uint8_t *bp; host_buffer(n * 4ull, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &bb, &bp); memset(bp, 0, n * 4ull); g_pool_lead = (uint32_t *)bp; VkDescriptorBufferInfo bi = {bb, 0, n * 4ull};
    VkWriteDescriptorSet bw = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_pool_set, .dstBinding = VKS_P_BIAS, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi}; vkUpdateDescriptorSets(g_dev, 1, &bw, 0, NULL);
    VLOG("texture pool for indexed handles: %u entries of each kind", n);
}
static int reg_dim(int id, int *image) {   // the kind of texture an ID holds, as shaders name it; -1 = none
    static const int8_t D[11] = {VKS_2D, VKS_2D, VKS_3D, VKS_2DA, VKS_2DA, VKS_2DMS, -1, VKS_2D, VKS_CUBE, VKS_CUBEA, VKS_BUF}; pthread_mutex_lock(&g_reg_mu); treg *r = treg_at(id);
    int t = r && r->ok ? r->has_v && r->v.set_target ? r->v.target : r->t.d.target : -1; *image = t >= 0 && ((r->t.d.flags & NVN_TEXTURE_FLAGS_IMAGE) || (img_wants(&r->t) & WANT_STORAGE)); pthread_mutex_unlock(&g_reg_mu); return t >= 0 && t < 11 ? D[t] : -1;
}
static void pool_word(uint32_t h, uint32_t want) {
    static VkImageView (*have)[VKS_P_N]; static VkSampler hs[POOL_SAMPLERS]; static uint64_t gen; if (!have && !(have = calloc(g_pool_n, sizeof *have))) die("[vk] memory");
    uint64_t now = (uint64_t)atomic_load(&g_img_gen) << 32 ^ g_blk_drops; if (gen != now) { gen = now; memset(have, 0, g_pool_n * sizeof *have); }   // a view's handle may name another one after an image went
    uint32_t id = h & 0xfffff, s = h >> 20; VkDescriptorImageInfo ii = {.imageLayout = VK_IMAGE_LAYOUT_GENERAL}; VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_pool_set, .descriptorCount = 1, .pImageInfo = &ii};
    if (want >> VKS_P_SAMP & 1) { VkSampler x = samp_of(sid_of(h)); if (hs[s] != x) { hs[s] = ii.sampler = x; w.dstBinding = VKS_P_SAMP; w.dstArrayElement = s; w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; vkUpdateDescriptorSets(g_dev, 1, &w, 0, NULL); ii.sampler = VK_NULL_HANDLE; } }
    int image, dim = id && id < g_pool_n ? reg_dim(tid_of(h), &image) : -1; if (dim < 0) return;
    for (int b = 0; b < VKS_P_N; b++) {
        int whole = b == VKS_P_WHOLE, store = (b >= VKS_P_IMG && b <= VKS_P_IBUF) || whole, lead = b == VKS_P_LEAD, k = store ? b - VKS_P_IMG : b; if (b == VKS_P_SAMP || b == VKS_2DMS || b == VKS_P_BIAS || !(want >> b & 1)) continue;
        if (b == VKS_BUF || b == VKS_P_IBUF || lead || whole || dim == VKS_BUF) {
            if (dim != VKS_BUF || (b != VKS_BUF && b != VKS_P_IBUF && !lead && !whole)) continue;
            uint32_t l = 0; int by = lead || (store && g_lib_v); VkBufferView v = reg_bufview(tid_of(h), whole ? 2 : store, by ? &l : NULL); if (by && g_pool_lead[id] != l) g_pool_lead[id] = l;
            if (have[id][b] == (VkImageView)v) continue;
            have[id][b] = (VkImageView)v; VkWriteDescriptorSet t = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_pool_set, .dstBinding = (uint32_t)b, .dstArrayElement = id, .descriptorCount = 1, .descriptorType = pool_type(b), .pTexelBufferView = &v}; vkUpdateDescriptorSets(g_dev, 1, &t, 0, NULL); continue; }
        if (store && !image) continue;
        if (k != dim && !(k <= VKS_2DA && dim <= VKS_2DA) && !(k == VKS_2DA && (dim == VKS_CUBE || dim == VKS_CUBEA))) continue;
        VkImageView x = reg_view(tid_of(h), k, store); if (have[id][b] == x) continue;
        have[id][b] = ii.imageView = x; w.dstBinding = (uint32_t)b; w.dstArrayElement = id; w.descriptorType = store ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; vkUpdateDescriptorSets(g_dev, 1, &w, 0, NULL);
    }
}
static void pool_fill(const shader *sh) {
    static uint32_t buf[1024]; int any = 0; g_bv_sh = sh->key; pool_make(); pool_word(0, sh->e->pool);
    for (int pass = 0; pass < 2 && !any; pass++) for (int i = 0; i < sh->e->nb; i++) {   // the slots read through their address hold the handles; without one, every slot the shader reads
        const vks_bind *b = &sh->b[i]; if (b->reg > 15 || (b->kind != (pass ? VKS_UBO : VKS_UBO_PTR) && !(b->kind == VKS_UBO && b->reg == 13))) continue;
        const p_bind_buf *u = &S.ubo[5][b->reg]; uint32_t n = u->size < sizeof buf ? (uint32_t)u->size & ~3u : sizeof buf; if (!u->addr || !n) continue;
        gpu_peek(u->addr, buf, n); any = 1; for (uint32_t k = 0; k < n / 4; k++) if (buf[k]) pool_word(buf[k], sh->e->pool);
    }
    if (!any) RED_FEW(8, "compute shader %016llx picks textures by index, and no uniform buffer names them", (unsigned long long)sh->key);
}

// ================= Programs =================
typedef struct { shader *sh[4]; uint8_t n, missing; } vkprog;   // by VKS_VS ...
static nvn_hmap g_vkprog = {.klen = 8};
static vkprog *prog_of(const prog_t *p) {
    static vkprog none; if (!p || !p->serial) return &none;
    static struct { uint64_t serial; vkprog *v; } seen[512]; typeof(seen[0]) *m = &seen[p->serial & 511]; if (m->serial == p->serial) return m->v;   // an entry stays for good, and so does a program's
    vkprog *v = nvn_hm_get(&g_vkprog, &p->serial); if (v) { m->v = v; m->serial = p->serial; return v; }
    if (!(v = calloc(1, sizeof *v))) die("[vk] memory");
    for (unsigned i = 0; i < p->nstage && i < 6; i++) {
        uint64_t k; uint8_t b[8]; if (!prog_key(p, i, b)) continue;
        memcpy(&k, b, 8); k = __builtin_bswap64(k); shader *s = shader_get(k); v->n++;
        if (s) v->sh[s->e->stage] = s; else { v->missing++; ND.miss++; RED_FEW(64, "shader %016llx is not in the library (program %llu, stage %u of %u)", (unsigned long long)k, (unsigned long long)p->serial, i, p->nstage); }
    }
    nvn_hm_put(&g_vkprog, &p->serial, v); return v;
}
void vk_test_prog(uint64_t serial, const uint64_t *key, int n) { vkprog *v = calloc(1, sizeof *v); for (int i = 0; i < n; i++) { shader *s = shader_get(key[i]); v->n++; if (s) v->sh[s->e->stage] = s; else v->missing++; } nvn_hm_put(&g_vkprog, &serial, v); }   // vk_test.c: a program by its shaders' keys
const vks_bind *vk_test_binds(uint64_t key, int *n, uint32_t *attrs) { shader *s = shader_get(key); if (!s) return NULL; *n = s->e->nb; *attrs = s->e->attrs; return s->b; } int vk_test_fmt(int f) { return (int)fmt_vk(f).f; }   // vk_bench.inc
static inline vkprog *prog_at(int i) { static struct { const prog_t *p; vkprog *v; } m[3]; const prog_t *p = S.bst[i]; if (m[i].p != p || !m[i].v) { m[i].v = prog_of(p); m[i].p = p; } return m[i].v; }   // the program bound to stage i: a record stays, and so does what is made of it
static const prog_t *prog_own(const prog_t *p) {   // own_prog_record, without its lock for one seen before
    static struct { const prog_t *p, *own; uint64_t serial; } m[256]; typeof(m[0]) *k = &m[(uint64_t)(uintptr_t)p * 0x9e3779b97f4a7c15ull >> 56]; if (k->p == p && k->serial == p->serial && p->serial) return k->own;
    const prog_t *o = own_prog_record(p); k->p = p; k->serial = p->serial; k->own = o; return o;
}
static void bind_program(const p_bind_program *b) {
    const prog_t *p = b->prog ? prog_own(b->prog) : NULL; int st = b->stages & 0x1f; prog_seen(p, b->stages);
    if (b->stages & 0x20) S.cprog = p;
    if (p && (st & 1)) { vkprog *v = prog_of(p); if (!v->missing && v->n && !v->sh[VKS_VS]) st &= ~1; }   // a program without a vertex stage, bound with every stage's bit, leaves the vertex stage
    for (int i = 0; i < 5; i++) if (st >> i & 1) S.bst[i] = p;
}

// ================= Pipelines =================
#include "clip.inc"
#include "ins.inc"
#include "vec.inc"
typedef struct { const shader *sh[3]; uint64_t blend[8]; uint32_t attr[32]; VkFormat cf[8], df, sf; uint32_t chmask, divisor; uint8_t nrt, samples, topo, mode, clamp, blend_en, logic, a2c, zs, nc, in, mis, pad[4]; } pipe_key;   // nc: without clip distances (clip.inc); in: vertex inputs left out (ins.inc); zs: 0, or 4 + depth test + 2 * depth write, built in (zs_of)
typedef struct pmake pmake;
typedef struct { VkPipeline p; VkPipelineLayout lay; uint32_t streams; _Atomic int st; uint8_t fresh; pmake *m; } pipe_t_;   // st, m: ahead.inc; fresh: made in play and not drawn with yet (1 foreseen, 2 at the draw)
static nvn_hmap g_pipes = {.klen = sizeof(pipe_key)};
static VkFormat vtx_fmt(int f, int *cls) {
    static const struct { uint8_t f, c; VkFormat v; } X[] = {{0x19, 0, VK_FORMAT_R8G8B8_UNORM}, {0x1A, 0, VK_FORMAT_R8G8B8_SNORM}, {0x1B, 1, VK_FORMAT_R8G8B8_UINT}, {0x1C, 2, VK_FORMAT_R8G8B8_SINT}, {0x1D, 0, VK_FORMAT_R16G16B16_SFLOAT}, {0x1E, 0, VK_FORMAT_R16G16B16_UNORM},
        {0x1F, 0, VK_FORMAT_R16G16B16_SNORM}, {0x20, 1, VK_FORMAT_R16G16B16_UINT}, {0x21, 2, VK_FORMAT_R16G16B16_SINT}, {0x22, 0, VK_FORMAT_R32G32B32_SFLOAT}, {0x23, 1, VK_FORMAT_R32G32B32_UINT}, {0x24, 2, VK_FORMAT_R32G32B32_SINT},
        {0x69, 0, VK_FORMAT_A2B10G10R10_SNORM_PACK32}, {0x9A, 0, VK_FORMAT_B8G8R8A8_UNORM}};
    for (size_t i = 0; i < sizeof X / sizeof *X; i++) if (X[i].f == f) { *cls = X[i].c; return X[i].v; }
    *cls = fmt_int(f); return f <= 0x3F && !is_depth(f) ? fmt_vk(f).f : VK_FORMAT_UNDEFINED;
}
static VkBlendFactor bfac(int f) {
    static const uint8_t T[12] = {1, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,
        VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR, VK_BLEND_FACTOR_SRC_ALPHA_SATURATE};
    switch (f) { case 0x10: return VK_BLEND_FACTOR_SRC1_COLOR; case 0x11: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR; case 0x12: return VK_BLEND_FACTOR_SRC1_ALPHA; case 0x13: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
        case 0x61: return VK_BLEND_FACTOR_CONSTANT_COLOR; case 0x62: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR; case 0x63: return VK_BLEND_FACTOR_CONSTANT_ALPHA; case 0x64: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA; }
    return f >= 1 && f <= 11 ? (VkBlendFactor)T[f] : VK_BLEND_FACTOR_ONE;
}
static VkBlendOp bop(int e) { return e == 2 ? VK_BLEND_OP_SUBTRACT : e == 3 ? VK_BLEND_OP_REVERSE_SUBTRACT : e == 4 ? VK_BLEND_OP_MIN : e == 5 ? VK_BLEND_OP_MAX : VK_BLEND_OP_ADD; }
static VkPipelineLayout layout_of(const shader *a, const shader *b, const shader *c) {   // set 0 vertex or compute, 1 pixel, 2 geometry or the texture pool
    static nvn_hmap m = {.klen = 24}; const shader *k[3] = {a, b, c}; VkPipelineLayout l = (VkPipelineLayout)nvn_hm_get(&m, k); if (l) return l;
    int pool = a->e->stage == VKS_CS && a->e->pool; if (pool) pool_make();
    VkDescriptorSetLayout s[3] = {a->set, b ? b->set : g_no_lay, pool ? g_pool_lay : c ? c->set : g_no_lay};
    VkPushConstantRange pr = {PUSH_STAGES, 0, sizeof g_lead}; VkPipelineLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = a->e->stage == VKS_CS && !pool ? 1 : 3, .pSetLayouts = s, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr}; CK(vkCreatePipelineLayout(g_dev, &lc, NULL, &l)); nvn_hm_put(&m, k, (void *)l); return l;
}
static int vkfmt_int(VkFormat v) { for (int f = 1; f < 0x40 && v; f++) if (fmt_vk(f).f == v) return fmt_int(f); return 0; }
// The stock Adreno driver (seen on the Thor, Adreno 740) loses everything the vertex shader passes on where a pipeline's depth test or depth write is dynamic state and its pixel shader leaves no
// colour (no target, all masked, or no output): the inputs hold leftovers of other draws. Unreal's masked depth prepass then discards at random: lamps, foliage and railings flickered. Found
// 2026-12-21 with one draw and no game (the other 15 dynamic states are harmless, NVIDIA has no such fault, Turnip draws the lamps whole). Such pipelines get the two states built
// in, as a variant for each pair of values. (The driver seems to take such a shader for one without effect unless depth writing is built in as on. With writing off its inputs stay lost, built in
// or not: nothing to see then, but an occlusion query or a stencil write behind a discard would go wrong.) DM_VK_ZSTATIC=0: dynamic everywhere, as before. -> pipe_key.zs
static int zs_of(shader *ps, uint32_t chmask, int nrt, int test, int write) {
    static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_ZSTATIC"); on = !(e && *e == '0'); VLOG("depth test and write of pipelines without colour: %s", on ? "built in (DM_VK_ZSTATIC=0: dynamic)" : "dynamic (DM_VK_ZSTATIC=0)"); }
    if (!on || !ps) return 0;
    io_find(ps); for (int i = 0; i < nrt; i++) if (ps->io[1] >> i & 1 && chmask >> 4 * i & 15) return 0;
    return 4 | (test != 0) | (test && write) << 1;
}
#include "ahead.inc"
static pipe_t_ *pipe_prep(const pipe_key *k) {   // everything but the driver's work, which is left in ->m
    pipe_t_ *o = calloc(1, sizeof *o); pmake *m = calloc(1, sizeof *m); if (!o || !m) die("[vk] memory");
    uint64_t t0 = now_ns(); uint32_t iu = 0, is = 0, ou = 0, os = 0, na = 0, nb = 0, ns = 0; VkVertexInputAttributeDescription *va = m->va; VkVertexInputBindingDescription *vb = m->vb;
    for (uint32_t i = 0; i < 32; i++) {
        if (!((k->sh[0]->e->attrs & ~ins_locs(k->in)) >> i & 1)) continue;
        va_st a; memcpy(&a, &k->attr[i], 4); int cls = 0; VkFormat f = a.fmt ? vtx_fmt(a.fmt, &cls) : VK_FORMAT_UNDEFINED; uint32_t b = a.stream, off = a.offset; VkFormatProperties fp = {0}; if (f) g_fmtprops(g_pd, f, &fp);
        if (a.fmt && !(fp.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT)) { RED_FEW(8, "vertex format %#x is not supported here", a.fmt); f = 0; }
        if (!f || b > 15) { f = VK_FORMAT_R32G32B32A32_SFLOAT; b = 16; off = 0; cls = 0; }   // an attribute the game does not give reads 0
        if (cls == 1) iu |= 1u << i; else if (cls == 2) is |= 1u << i;
        va[na++] = (VkVertexInputAttributeDescription){i, b, f, off}; if (!(o->streams >> b & 1)) { o->streams |= 1u << b; vb[nb++] = (VkVertexInputBindingDescription){b, 0, b < 16 && (k->divisor >> b & 1) ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX}; }
    }
    VkPipelineColorBlendAttachmentState *ba = m->ba;
    for (int i = 0; i < k->nrt; i++) {
        ba[i].colorWriteMask = k->chmask >> 4 * i & 15; int n = vkfmt_int(k->cf[i]); if (n == 1) ou |= 1u << i; else if (n == 2) os |= 1u << i;
        if (!k->cf[i] || n || !(k->blend_en >> i & 1)) continue;
        blend_st b; memcpy(&b, &k->blend[i], 8); if (b.adv) RED_FEW(4, "advanced blend mode %#x is drawn as a plain blend", (unsigned)b.adv);
        ba[i].blendEnable = 1; ba[i].srcColorBlendFactor = bfac(b.src_rgb); ba[i].dstColorBlendFactor = bfac(b.dst_rgb); ba[i].colorBlendOp = bop(b.eq_rgb); ba[i].srcAlphaBlendFactor = bfac(b.src_a); ba[i].dstAlphaBlendFactor = bfac(b.dst_a); ba[i].alphaBlendOp = bop(b.eq_a);
    }
    uint32_t miss = 0; if (k->sh[1]) { shader *a = (shader *)(k->sh[2] ? k->sh[2] : k->sh[0]), *b = (shader *)k->sh[1]; io_find(a); io_find(b); miss = b->io[0] & ~a->io[1];
        if (miss && k->sh[2]) { RED_FEW(4, "pixel shader %016llx reads locations %#x that geometry shader %016llx does not write", (unsigned long long)b->key, miss, (unsigned long long)a->key); miss = 0; } }
    static const VkShaderStageFlagBits SF[3] = {VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_FRAGMENT_BIT, VK_SHADER_STAGE_GEOMETRY_BIT}; VkPipelineShaderStageCreateInfo *st = m->st;
    for (int i = 0; i < 3; i++) if (k->sh[i]) st[ns++] = (VkPipelineShaderStageCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = SF[i], .module = module_make((shader *)k->sh[i], i ? 3 : 1, i == 0 ? iu : i == 1 ? ou : 0, i == 0 ? is : i == 1 ? os : 0, i ? 0 : miss, !i && (k->nc || (k->sh[2] && !takes_size(k->sh[2]))), (i ? 0 : k->in) | (k->mis >> i & 1) << 2), .pName = "main"};
    static const VkDynamicState ds[] = {VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE, VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE,
        VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
        VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE};
    _Static_assert(sizeof ds <= sizeof m->dl, "dynamic states"); VkDynamicState *dl = m->dl; uint32_t nd = 0; for (uint32_t i = 0; i < sizeof ds / sizeof *ds; i++) if (!k->zs || (ds[i] != VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE && ds[i] != VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE)) dl[nd++] = ds[i];
    static const VkPrimitiveTopology TC[3] = {VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    m->vi = (VkPipelineVertexInputStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .vertexBindingDescriptionCount = nb, .pVertexBindingDescriptions = vb, .vertexAttributeDescriptionCount = na, .pVertexAttributeDescriptions = va};
    m->ia = (VkPipelineInputAssemblyStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = TC[k->topo]}; m->vp = (VkPipelineViewportStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    m->rs = (VkPipelineRasterizationStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .depthClampEnable = k->clamp && g_feat.depthClamp, .polygonMode = k->mode == NVN_POLYGON_MODE_LINE && g_feat.fillModeNonSolid ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL, .lineWidth = 1};
    m->ms = (VkPipelineMultisampleStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = (VkSampleCountFlagBits)k->samples, .alphaToCoverageEnable = k->a2c}; m->dz = (VkPipelineDepthStencilStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = k->zs & 1, .depthWriteEnable = k->zs >> 1 & 1};
    m->bs = (VkPipelineColorBlendStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .logicOpEnable = k->logic != NVN_LOGIC_OP_COPY && g_feat.logicOp, .logicOp = (VkLogicOp)k->logic, .attachmentCount = k->nrt, .pAttachments = ba};
    m->dy = (VkPipelineDynamicStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = nd, .pDynamicStates = dl};
    memcpy(m->cf, k->cf, sizeof m->cf); m->rc = (VkPipelineRenderingCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = k->nrt, .pColorAttachmentFormats = m->cf, .depthAttachmentFormat = k->df, .stencilAttachmentFormat = k->sf};
    m->gc = (VkGraphicsPipelineCreateInfo){VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &m->rc, .stageCount = ns, .pStages = st, .pVertexInputState = &m->vi, .pInputAssemblyState = &m->ia, .pViewportState = &m->vp, .pRasterizationState = &m->rs, .pMultisampleState = &m->ms, .pDepthStencilState = &m->dz, .pColorBlendState = &m->bs,
        .pDynamicState = &m->dy, .layout = o->lay = layout_of(k->sh[0], k->sh[1], k->sh[2])};
    m->ns = (int)ns; m->a = k->sh[0]->key; m->b = k->sh[1] ? k->sh[1]->key : 0; m->o = o; o->m = m; ND.pipes++; ND.pipe_ns += now_ns() - t0; return o;
}

// A list of pipelines: VKP1 (vk_pipes.py, from recordings of another host) or VKP2, which this host writes itself: what a game had to make while it ran goes to <DM_VK_CACHE>.seen, to be made ahead at the next start
// (a new pipeline costs the frame that needs it 20 to 130 ms on an Adreno 740). The count of a VKP2 is its size. DM_VK_SEEN=0: not written, not read
typedef struct { uint64_t sh[2], blend[8]; uint32_t attr[32]; int32_t cf[8], df, sf; uint32_t chmask, divisor; uint8_t nrt, samples, topo, mode, clamp, blend_en, logic, a2c; } vkp_row;
typedef struct { vkp_row r; uint64_t gs; uint8_t zs, clip, in, pad[5]; } vkp_row2;   // clip: 1 = drawn with its clip distances; in: 0 unknown, else 4 + the inputs left out
_Static_assert(sizeof(vkp_row) == 264 && sizeof(vkp_row2) == 280, "the lists' rows");
static const char *seen_path(void) { static char p[512]; static int on = -1; if (on < 0) { const char *c = getenv("DM_VK_CACHE"), *e = getenv("DM_VK_SEEN"); on = c && *c && !(e && *e == '0'); if (on) snprintf(p, sizeof p, "%s.seen", c); } return on ? p : NULL; }
static void pipe_seen(const pipe_key *k) {   // made at a draw: into the list
    const char *f = seen_path(); if (!f) return;
    vkp_row2 w; memset(&w, 0, sizeof w); w.r.sh[0] = k->sh[0]->key; w.r.sh[1] = k->sh[1] ? k->sh[1]->key : 0; w.gs = k->sh[2] ? k->sh[2]->key : 0; w.zs = k->zs; w.clip = !k->nc; w.in = 4 | k->in; memcpy(w.r.blend, k->blend, sizeof w.r.blend); memcpy(w.r.attr, k->attr, sizeof w.r.attr); memcpy(w.r.cf, k->cf, sizeof w.r.cf);
    w.r.df = k->df; w.r.sf = k->sf; w.r.chmask = k->chmask; w.r.divisor = k->divisor; w.r.nrt = k->nrt; w.r.samples = k->samples; w.r.topo = k->topo; w.r.mode = k->mode; w.r.clamp = k->clamp; w.r.blend_en = k->blend_en; w.r.logic = k->logic; w.r.a2c = k->a2c;
    FILE *o = fopen(f, "ab"); if (!o) return; fseek(o, 0, SEEK_END); if (!ftell(o)) { uint32_t h[4] = {0x32504b56, 0, 0, 0}; fwrite(h, 16, 1, o); } fwrite(&w, sizeof w, 1, o); fclose(o);
}

// ================= Draws =================
static VkStencilOp sop(int o) {
    static const uint8_t T[9] = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_ZERO, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_INCREMENT_AND_CLAMP, VK_STENCIL_OP_DECREMENT_AND_CLAMP, VK_STENCIL_OP_INVERT, VK_STENCIL_OP_INCREMENT_AND_WRAP, VK_STENCIL_OP_DECREMENT_AND_WRAP}; return o < 9 ? (VkStencilOp)T[o] : VK_STENCIL_OP_KEEP; }
static VkCompareOp cmpf(int f) { return f >= 1 && f <= 8 ? (VkCompareOp)(f - 1) : VK_COMPARE_OP_ALWAYS; }
static uint32_t idx_at(const uint8_t *p, int it, uint32_t i) { if (!it) return p[i]; if (it == 1) { uint16_t v; memcpy(&v, p + 2 * (size_t)i, 2); return v; } uint32_t v; memcpy(&v, p + 4 * (size_t)i, 4); return v; }
// Indices Vulkan cannot take as they are, as 32-bit ones: bytes, quads, quad strips, line loops, an unusual restart index. src NULL: an unindexed draw. -> their number, 0 = none
static uint32_t idx_expand(int prim, const uint8_t *src, int it, uint32_t first, uint32_t n, VkBuffer *b, uint64_t *off) {
    uint32_t m = prim == 7 ? n / 4 * 6 : prim == 8 ? n < 4 ? 0 : (n - 2) / 2 * 6 : prim == 2 ? n + 1 : n; if (!n || !m || n > 1 << 24) return 0;
    uint32_t *o = (uint32_t *)stage_take((uint64_t)m * 4, b, off);
#define IX(i) (src ? idx_at(src, it, (i)) : first + (i))
    if (prim == 7 || prim == 8) for (uint32_t i = 0; i < m / 6; i++) { uint32_t q = prim == 7 ? 4 * i : 2 * i, a = IX(q), c = IX(q + 1), d = IX(prim == 7 ? q + 2 : q + 3), e = IX(prim == 7 ? q + 3 : q + 2), t[6] = {a, c, d, a, d, e}; memcpy(o + 6 * i, t, 24); }
    else { for (uint32_t i = 0; i < n; i++) { uint32_t v = IX(i); o[i] = src && S.restart.on && v == S.restart.index ? ~0u : v; } if (prim == 2) o[n] = IX(0); }
#undef IX
    return m;
}
// DM_VK_ZEQ (test): a draw testing depth EQUAL (2: or GEQUAL / LEQUAL, facing the same way) without writing it (Unreal's base pass after its depth pre-pass) tests GEQUAL / LEQUAL instead, the way the last depth-writing draw
// faced, with DM_VK_ZEQ_BIAS units (default 4) of depth bias toward the viewer: a GPU whose compiler gives the two passes' vertex shaders slightly different depths then still draws the surface
static int g_zdir;   // the last depth-writing draw's compare: 1 greater (reversed depth), 2 less
static int zeq_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_ZEQ"); on = e ? atoi(e) : 0; } return on; }
static float zeq_bias(void) { static float b = -1; if (b < 0) { const char *e = getenv("DM_VK_ZEQ_BIAS"); b = e ? (float)atof(e) : 4; } return b; }
// What the command list has set already is not set again: Unreal's hall in Tartarus is ~1,700 draws a frame, most with the state of the one before, and each sent some 25 calls the driver writes out for the GPU
// (2026-12-22). A command list keeps its dynamic state from draw to draw; it is forgotten with a new list (gathered draws have their own), after another list ran inside it, and depth test and write after a
// pipeline that has them built in. The default is everything at every draw (DM_VK_RESTATE=1) since 2026-12-25: with state
// left out (DM_VK_RESTATE=0) the people of Tartarus' hall are black on the Thor (Adreno 740); the self-test on the PC does not show it. Which of the calls the driver needs is not known: setting the depth and stencil state again (after
// each pipeline, or at each draw with a stencil test), or everything once a pass, did not help. All of it costs nothing that shows in the hall (58.0 frames a second, 56.8 and 57.3 without)
enum { DY_SC, DY_VP, DY_TOPO, DY_RESTART, DY_OFF, DY_CULL, DY_FRONT, DY_ZF, DY_STN, DY_SOP, DY_SCMP, DY_SWR, DY_SREF, DY_BIASON, DY_BIAS, DY_BLEND, DY_ZT, DY_ZW, DY_IB, DY_VB, DY_N = DY_VB + 17 };
static struct { VkCommandBuffer cb; uint64_t have; uint8_t v[DY_N][36]; } DY;
static void dy_forget(void) { DY.have = 0; DY.cb = VK_NULL_HANDLE; BS.cb = VK_NULL_HANDLE; PU.cb = VK_NULL_HANDLE; }
static int dy_all(void) { static int all = -1; if (all < 0) { const char *e = getenv("DM_VK_RESTATE"); all = !(e && *e == '0'); VLOG("draw state: %s (DM_VK_RESTATE)", all ? "set at every draw" : "set where it changes"); } return all; }
static inline __attribute__((always_inline)) int dy_new(int k, const void *v, size_t n) {   // to be set; the value is noted
    if (!dy_all() && DY.have >> k & 1 && !memcmp(DY.v[k], v, n)) { N.st_kept++; return 0; }
    memcpy(DY.v[k], v, n); DY.have |= 1ull << k; N.st_sent++; return 1;
}
#define DY_FIRST(k) (!(DY.have >> (k) & 1))
#define DYN(k, t, x, call) do { t v_ = (x); if (dy_new(k, &v_, sizeof v_)) call; } while (0)
static int g_dt, g_dw;   // the draw's depth test and write (state_apply), set after its pipeline is bound
// All that state_apply looks at. Most draws have it as the one before had: then it is all set
enum { SA_TAIL = offsetof(state, push) - offsetof(state, st_vmask), SA_CALLS = 16 }; static const uint64_t SA_HAVE = (1ull << DY_ZT) - 1;
typedef struct { uint8_t tail[SA_TAIL]; p_scissor sc; poly_st poly; ds_st ds; VkExtent2D size; VkFormat df, sf; int prim; uint8_t has_sc, has_vp, ll, qll; } sa_key;
static int state_set(int prim);
static int state_apply(int prim) {   // the dynamic state but those two; 0 = the draw covers nothing
    static sa_key l; static int ok; sa_key k; memset(&k, 0, sizeof k); memcpy(k.tail, S.st_vmask, SA_TAIL); k.sc = S.sc; k.poly = S.poly; k.ds = S.ds; k.size = g_rp_size; k.df = g_rpf.df; k.sf = g_rpf.sf; k.prim = prim; k.has_sc = S.has_sc; k.has_vp = S.has_vp; k.ll = (uint8_t)g_origin_ll; k.qll = (uint8_t)g_queue_ll;
    if (ok && DY.cb == C->cb && (DY.have & SA_HAVE) == SA_HAVE && !memcmp(&l, &k, sizeof k) && !g_time && !g_look_old && !zeq_on() && !dy_all()) { N.st_kept += SA_CALLS; return 1; }   // g_dt, g_dw and g_zdir are its still
    l = k; return ok = state_set(prim);
}
static int state_set(int prim) {
    if (DY.cb != C->cb) { DY.have = 0; DY.cb = C->cb; }
    VkCommandBuffer cb = C->cb; int off = S.rast_discard != 0, dt = S.ds.dt && g_rpf.df, stn = S.ds.st && g_rpf.sf, bias = (S.poly.offset_en & NVN_POLYGON_OFFSET_ENABLE_FILL) != 0; int64_t x0 = 0, y0 = 0, x1 = g_rp_size.width, y1 = g_rp_size.height;
    if (S.has_sc && !off) { if (S.sc.x > x0) x0 = S.sc.x; if (S.sc.y > y0) y0 = S.sc.y; if ((int64_t)S.sc.x + S.sc.w < x1) x1 = (int64_t)S.sc.x + S.sc.w; if ((int64_t)S.sc.y + S.sc.h < y1) y1 = (int64_t)S.sc.y + S.sc.h; if (x1 <= x0 || y1 <= y0) return 0; }
    VkRect2D sc = {{(int32_t)x0, (int32_t)y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}}; VkViewport v = {0, 0, (float)g_rp_size.width, (float)g_rp_size.height, S.dr[0], S.dr[1]}; if (S.has_vp) { v.x = S.vp[0][0]; v.y = S.vp[0][1]; v.width = S.vp[0][2]; v.height = S.vp[0][3]; }
    if (!(v.width > 0) || v.height == 0) return 0;
    if (g_rpf.n >= 6) { time_view((uint32_t)(v.width + 0.5f)); if (g_rpf.df) screen_note(v.width, v.height, N.presents); }
    if (!(S.vp_origin ? S.vp_origin == NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT + 1 : g_origin_ll)) { v.y += v.height; v.height = -v.height; }   // NVN's clip space points up, Vulkan's down: the viewport turns it over, except from a lower-left origin
    if (dy_new(DY_SC, &sc, sizeof sc)) vkCmdSetScissorWithCount(cb, 1, &sc); if (dy_new(DY_VP, &v, sizeof v)) vkCmdSetViewportWithCount(cb, 1, &v);
    static const uint8_t T[14] = {VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY};
    DYN(DY_TOPO, uint32_t, T[prim], vkCmdSetPrimitiveTopology(cb, (VkPrimitiveTopology)v_)); DYN(DY_RESTART, uint32_t, S.restart.on && (prim == 3 || prim == 5 || prim == 6), vkCmdSetPrimitiveRestartEnable(cb, v_)); DYN(DY_OFF, uint32_t, off, vkCmdSetRasterizerDiscardEnable(cb, v_));
    DYN(DY_CULL, uint32_t, (uint32_t)S.poly.cull, vkCmdSetCullMode(cb, v_)); DYN(DY_FRONT, uint32_t, (S.poly.front == NVN_FRONT_FACE_CCW) != g_queue_ll ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE, vkCmdSetFrontFace(cb, (VkFrontFace)v_));
    int df = S.ds.df; float zb = 0; if (dt && S.ds.dw) g_zdir = df == 5 || df == 7 ? 1 : df == 2 || df == 4 ? 2 : g_zdir;   // NVN: 1 never 2 less 3 equal 4 lequal 5 greater 6 notequal 7 gequal 8 always
    if (dt && !S.ds.dw && g_zdir && zeq_on() && (df == 3 || (zeq_on() >= 2 && df == (g_zdir == 1 ? 7 : 4)))) { df = g_zdir == 1 ? 7 : 4; zb = g_zdir == 1 ? zeq_bias() : -zeq_bias(); N.zeq++; }   // 2: GEQUAL / LEQUAL ones too
    g_dt = dt; g_dw = dt && S.ds.dw; DYN(DY_ZF, uint32_t, cmpf(df), vkCmdSetDepthCompareOp(cb, (VkCompareOp)v_)); DYN(DY_STN, uint32_t, (uint32_t)stn, vkCmdSetStencilTestEnable(cb, v_));
    // Without the stencil test, or the bias, their values wait until they matter; one call where both faces have the same
    const uint8_t so[2][4] = {{(uint8_t)S.ds.fail_f, (uint8_t)S.ds.zpass_f, (uint8_t)S.ds.zfail_f, (uint8_t)S.ds.sf_f}, {(uint8_t)S.ds.fail_b, (uint8_t)S.ds.zpass_b, (uint8_t)S.ds.zfail_b, (uint8_t)S.ds.sf_b}}; int ops = !memcmp(so[0], so[1], 4);
    if ((stn || DY_FIRST(DY_SOP) || dy_all()) && dy_new(DY_SOP, so, sizeof so)) for (int f = 0; f < 2 - ops; f++) vkCmdSetStencilOp(cb, ops ? VK_STENCIL_FACE_FRONT_AND_BACK : f ? VK_STENCIL_FACE_BACK_BIT : VK_STENCIL_FACE_FRONT_BIT, sop(so[f][0]), sop(so[f][1]), sop(so[f][2]), cmpf(so[f][3]));
#define DY_FACES(k, x, call) do { const uint8_t v_[2] = {(uint8_t)(x)[0], (uint8_t)(x)[1]}; if ((stn || DY_FIRST(k) || dy_all()) && dy_new(k, v_, sizeof v_)) { if (v_[0] == v_[1]) call(cb, VK_STENCIL_FACE_FRONT_AND_BACK, v_[0]); else { call(cb, VK_STENCIL_FACE_FRONT_BIT, v_[0]); call(cb, VK_STENCIL_FACE_BACK_BIT, v_[1]); } } } while (0)
    DY_FACES(DY_SCMP, S.st_vmask, vkCmdSetStencilCompareMask); DY_FACES(DY_SWR, S.st_wmask, vkCmdSetStencilWriteMask); DY_FACES(DY_SREF, S.st_ref, vkCmdSetStencilReference);
    float pb[3] = {(bias ? S.po.units : 0) + zb, bias && g_feat.depthBiasClamp ? S.po.clamp : 0, bias ? S.po.factor : 0}; DYN(DY_BIASON, uint32_t, bias || zb != 0, vkCmdSetDepthBiasEnable(cb, v_));
    if ((bias || zb != 0 || DY_FIRST(DY_BIAS) || dy_all()) && dy_new(DY_BIAS, pb, sizeof pb)) vkCmdSetDepthBias(cb, pb[0], pb[1], pb[2]); if (dy_new(DY_BLEND, S.blend_color, sizeof S.blend_color)) vkCmdSetBlendConstants(cb, S.blend_color); return 1;
}
typedef struct { int prim, itype, indexed; uint32_t first, count, inst, binst; int32_t bvert; uint64_t ibuf, ind, cnt; uint32_t stride, max; } drawcall;
// Unreal clears with a quad over the whole target in one colour (DrawClearQuad: these two shaders, the colour in the pixel shader's first constants). As a real clear it can wait for the pass that follows
static int clear_quad(const drawcall *d, const shader *vs, const shader *ps, const shader *gs) {
    if (!ps || ps->key != 0xb36ed110d92ab978ull || vs->key != 0x1eee5433e8764fc4ull || gs || d->ind || d->indexed || d->prim != 5 || d->count != 4 || d->inst != 1 || whole_passes()) return 0;
    if (S.nrt < 1 || !S.has_color[0] || S.rast_discard || (S.chmask.mask & 15) != 15 || S.cst.blend_en & 1 || (S.ds.dt && S.has_depth) || (S.ds.st && S.has_depth) || !(S.ubo[1][0].addr) || S.ubo[1][0].size < 16 || (S.poly.cull != 0)) return 0;
    uint32_t n; int any; VkExtent2D e = rt_ext(&n, &any); if (!any || !S.has_vp) return 0;
    int64_t x0 = (int64_t)S.vp[0][0], y0 = (int64_t)S.vp[0][1], x1 = x0 + (int64_t)S.vp[0][2], y1 = y0 + (int64_t)S.vp[0][3]; int all = S.vp[0][0] <= 0 && S.vp[0][1] <= 0 && S.vp[0][0] + S.vp[0][2] >= e.width && S.vp[0][1] + S.vp[0][3] >= e.height;
    static int part = -1; if (part < 0) part = getenv("DM_VK_PART") != NULL;
    if (!all && (part || (float)x0 != S.vp[0][0] || (float)y0 != S.vp[0][1] || (float)x1 != S.vp[0][0] + S.vp[0][2] || (float)y1 != S.vp[0][1] + S.vp[0][3] || x1 <= x0 || y1 <= y0)) return 0;   // a light's mask: only its rectangle, the viewport
    va_st t; memcpy(&t, &S.attr[0], 4); NVNbufferRange v = S.vbuf[t.stream & 15]; uint32_t st = S.stream[t.stream & 15].stride, seen = 0; if (!v.address || st < 8) return 0;
    for (uint32_t i = 0; i < 4; i++) { float q[2]; gpu_peek(v.address + (uint64_t)(d->first + i) * st + t.offset, q, 8); if ((q[0] != 1 && q[0] != -1) || (q[1] != 1 && q[1] != -1)) return 0; seen |= 1u << ((q[0] > 0) + 2 * (q[1] > 0)); }
    if (seen != 15) return 0;
    int f = S.has_cview[0] && S.cview[0].set_format ? S.cview[0].format : S.color[0].d.format; if (fmt_int(f)) return 0;
    VkClearAttachment a = {VK_IMAGE_ASPECT_COLOR_BIT, 0}; gpu_peek(S.ubo[1][0].addr, a.clearValue.color.float32, 16); if (all) { clear_rt(&a); return 1; }
    typeof(S.sc) sc = S.sc; int has = S.has_sc; if (has) { if (sc.x > x0) x0 = sc.x; if (sc.y > y0) y0 = sc.y; if ((int64_t)sc.x + sc.w < x1) x1 = (int64_t)sc.x + sc.w; if ((int64_t)sc.y + sc.h < y1) y1 = (int64_t)sc.y + sc.h; if (x1 <= x0 || y1 <= y0) return 1; }
    S.has_sc = 1; S.sc.x = (int)x0; S.sc.y = (int)y0; S.sc.w = (int)(x1 - x0); S.sc.h = (int)(y1 - y0); clear_rt(&a); S.sc = sc; S.has_sc = has; return 1;
}
// The interface (Canvas) clears its layers with a quad of one colour as well: each corner through the matrix in the vertex shader's constants, the colour raised to a power in both shaders. The same
// clear, when the quad covers the whole target and nothing of what is there shows through. DM_VK_PART=1: drawn
static int vtx_read(int a, uint32_t i, float o[4]) {
    va_st t; memcpy(&t, &S.attr[a], 4); if (t.stream > 15) return 0;
    uint64_t v = S.vbuf[t.stream].address; uint32_t st = S.stream[t.stream].stride; if (!v || !st || S.stream[t.stream].divisor) return 0;
    int c; VkFormat f = vtx_fmt(t.fmt, &c); v += (uint64_t)i * st + t.offset; o[0] = o[1] = o[2] = 0; o[3] = 1; uint8_t b[4];
    switch (f) {
        case VK_FORMAT_R32G32B32A32_SFLOAT: gpu_peek(v, o, 16); return 1;
        case VK_FORMAT_R32G32B32_SFLOAT: gpu_peek(v, o, 12); return 1;
        case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_B8G8R8A8_UNORM: gpu_peek(v, b, 4); for (int k = 0; k < 4; k++) o[f == VK_FORMAT_B8G8R8A8_UNORM && k < 3 ? 2 - k : k] = (float)b[k] / 255; return 1;
        default: return 0; }
}
#include "vk_cover.inc"
static float blend_fac(int f, float cs, float a) {   // a blend factor that does not depend on the target, else NaN (the game's numbering)
    switch (f) { case 1: return 0; case 2: return 1; case 3: return cs; case 4: return 1 - cs; case 5: return a; case 6: return 1 - a; default: return NAN; } }
static int clear_canvas(const drawcall *d, const shader *vs, const shader *ps, const shader *gs) {
    if (!ps || ps->key != 0x5603441cee0facd1ull || vs->key != 0x891e8e9093a04dfaull || gs || d->ind || d->count != 4 || d->inst != 1 || (d->prim != 5 && d->prim != 7) || (d->indexed && (d->itype < 1 || d->itype > 2))) return 0;
    static int off = -1; if (off < 0) off = getenv("DM_VK_PART") != NULL || whole_passes(); int why = 0; if (off) return 0;
#define NO(n) do { why = n; goto no; } while (0)
    if (S.nrt != 1 || !S.has_color[0] || S.rast_discard || (S.chmask.mask & 15) != 15 || S.poly.cull) NO(1);
    if (S.has_depth && (S.ds.dt || S.ds.st)) NO(2);
    if (!S.ubo[0][0].addr || S.ubo[0][0].size < 80 || !S.ubo[1][0].addr || S.ubo[1][0].size < 16) NO(3);
    uint32_t n; int any; VkExtent2D e = rt_ext(&n, &any); if (!any || !S.has_vp) NO(4);
    if (S.has_sc && (S.sc.x > 0 || S.sc.y > 0 || (int64_t)S.sc.x + S.sc.w < e.width || (int64_t)S.sc.y + S.sc.h < e.height)) NO(5);
    float m[20], g[4], c0[4] = {0}, c[4], q[4]; gpu_peek(S.ubo[0][0].addr, m, 80); gpu_peek(S.ubo[1][0].addr, g, 16); int seen = 0;
    for (uint32_t i = 0; i < 4; i++) {
        uint32_t x = d->first + i; if (d->indexed) { x = 0; gpu_peek(d->ibuf + ((uint64_t)i << d->itype), &x, 1u << d->itype); x += (uint32_t)d->bvert; }
        if (!vtx_read(0, x, q) || !vtx_read(1, x, c)) NO(6);
        if (!i) memcpy(c0, c, 16); else if (memcmp(c0, c, 16)) NO(7);
        float h[4]; for (int k = 0; k < 4; k++) h[k] = q[0] * m[4 + k] + q[1] * m[8 + k] + q[2] * m[12 + k] + q[3] * m[16 + k];
        if (!(h[3] > 0) || h[2] < 0 || h[2] > h[3]) NO(8);
        float px = S.vp[0][0] + (h[0] / h[3] + 1) * 0.5f * S.vp[0][2], py = S.vp[0][1] + (h[1] / h[3] + 1) * 0.5f * S.vp[0][3]; int l = px <= 0.5f, r = px >= (float)e.width - 0.5f, t = py <= 0.5f, b = py >= (float)e.height - 0.5f;   // a pixel counts at its middle
        if (l == r || t == b) NO(9);
        seen |= 1 << (r + 2 * b); }
    if (seen != 15) NO(10);
    for (int k = 0; k < 3; k++) c[k] = powf(powf(fabsf(c0[k]), m[0]), g[0]);
    if (S.cst.blend_en & 1) {   // nothing of the target's own may be left: the result is then a colour of its own
        blend_st b = S.blend[0]; float r[4]; if (b.adv || b.eq_rgb != 1 || b.eq_a != 1) NO(11);
        for (int k = 0; k < 4; k++) { int sf = k < 3 ? b.src_rgb : b.src_a, df = k < 3 ? b.dst_rgb : b.dst_a; float s_ = blend_fac(sf, c[k], c[3]), d_ = blend_fac(df, c[k], c[3]);
            if (k == 3 && sf == 8 && df == 2 && c[3] == 1) { r[k] = 1; continue; }   // a * (1 - dst a) + dst a
            if (d_ != 0 || s_ != s_) NO(11); r[k] = c[k] * s_; }
        memcpy(c, r, 16); }
    int f = S.has_cview[0] && S.cview[0].set_format ? S.cview[0].format : S.color[0].d.format; if (fmt_int(f)) NO(12);
    if (plog()) LOG("[vk pass]    a clear to %g %g %g %g", c[0], c[1], c[2], c[3]);
    VkClearAttachment a = {VK_IMAGE_ASPECT_COLOR_BIT, 0}; memcpy(a.clearValue.color.float32, c, 16); clear_rt(&a); return 1;
no: if (plog()) LOG("[vk pass]    a quad of one colour is drawn (%d; blending %d: %d %d, %d %d, colour %g %g %g %g)", why, S.cst.blend_en & 1, (int)S.blend[0].src_rgb, (int)S.blend[0].dst_rgb, (int)S.blend[0].src_a, (int)S.blend[0].dst_a, c0[0], c0[1], c0[2], c0[3]);
    return 0;
#undef NO
}
// Early submission: the game hands over a whole stretch of commands as one submission, and the GPU, done with everything before, waits while it is recorded (the Lounge: ~5 ms a frame
// between submissions). At a draw or dispatch that would start a new pass, with nothing of the last one left to join (no clears waiting, no gathered volumes), when the GPU has finished
// all that was submitted and this submission already holds DM_VK_EARLY draws and dispatches (default 24; 0 = never), what is recorded goes to the GPU now and recording continues in a
// new submission. A submission starts from a full barrier, so the order of memory stays as it was
static void split_early(void) {
    static int at = -1; if (at < 0) { const char *e = getenv("DM_VK_EARLY"); at = e ? atoi(e) : 24; if (at) VLOG("early submissions after %d draws and dispatches while the GPU waits (DM_VK_EARLY)", at); }
    if (!at || ++g_sub_work < at || g_rp || g_pend.color || g_pend.ds || g_ngat || g_gathering || g_steps.on) return;
    if (atomic_load(&g_done) < atomic_load(&g_fence)) return;   // the GPU still has work
    mtl_sub_commit(); mtl_sub_begin(); N.split++;
}
typedef typeof(g_rpf) rt_fmts;
// A pixel shader that is one discard and nothing else (Persona's MM_CH_Hide, six shaders: a character's parts that are not to be seen). Its triangles were skinned, sorted into tiles and thrown away in every pass. Such a
// draw changes nothing unless its vertex shader writes memory: no colour, depth, stencil or counted sample. DM_VK_HIDE=0: drawn as before
static int hides(shader *ps, const shader *vs, const shader *gs) {
    if (!ps || S.rast_discard) return 0; static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_HIDE"); on = !(e && *e == '0'); }
    if (!ps->hide) { ps->hide = 1; const uint32_t *w = ps->code; size_t nw = ps->e->code_n / 4, i = 5; while (i < nw && w[i] >> 16 && (w[i] & 0xffff) != 54) i += w[i] >> 16;
        if (i + 5 + 2 + 1 + 1 == nw && w[i] == (5u << 16 | 54) && w[i + 5] == (2u << 16 | 248) && w[i + 7] == (1u << 16 | 252) && w[i + 8] == (1u << 16 | 56)) ps->hide = 2; }
    return on && ps->hide == 2 && !writes(vs) && !(gs && writes(gs));
}
static void key_state(pipe_key *k, const shader *vs, const shader *ps, const shader *gs, int prim, const rt_fmts *f) {   // the part that comes from the bound state alone: the same until g_key_gen counts on
    memset(k, 0, sizeof *k); k->sh[0] = vs; k->sh[1] = ps; k->sh[2] = gs;
    for (int i = 0; i < S.nattr; i++) if (vs->e->attrs >> i & 1) { va_st a; memcpy(&a, &S.attr[i], 4); k->attr[i] = S.attr[i]; if (a.stream < 16 && S.stream[a.stream].divisor) { k->divisor |= 1u << a.stream; if (S.stream[a.stream].divisor > 1) RED_FEW(4, "instance divisor %u counts as 1", S.stream[a.stream].divisor); } }
    k->nrt = (uint8_t)f->n; memcpy(k->cf, f->cf, sizeof k->cf); k->df = f->df; k->sf = f->sf; k->samples = f->samples ? (uint8_t)f->samples : 1; k->topo = !prim ? 0 : prim <= 3 || prim == 10 || prim == 11 ? 1 : 2;
    k->mode = (uint8_t)S.poly.mode; k->clamp = S.depth_clamp != 0; k->logic = (uint8_t)S.cst.logic_op; k->a2c = S.ms.a2c && k->samples > 1;
    for (int i = 0; i < k->nrt; i++) if (k->cf[i]) { k->chmask |= S.chmask.mask & 15u << 4 * i; if (S.cst.blend_en >> i & 1) { k->blend_en |= (uint8_t)(1 << i); memcpy(&k->blend[i], &S.blend[i], 8); } }
}
static void draw_key(pipe_key *k, const shader *vs, const shader *ps, const shader *gs, int prim, const rt_fmts *f, int dt, int dw) {   // the pipeline of a draw with the state that is set, for the draw and for what is read ahead (pre_draw)
    static struct { const shader *sh[3]; uint32_t gen; int prim; rt_fmts f; pipe_key k; } l;   // most draws differ from the one before in their buffers only
    if (l.sh[0] == vs && l.sh[1] == ps && l.sh[2] == gs && l.gen == g_key_gen && l.prim == prim && !memcmp(&l.f, f, sizeof l.f) && !g_look_old) { *k = l.k; if (g_look_check) { pipe_key n; key_state(&n, vs, ps, gs, prim, f); g_look_n++; if (memcmp(&n, k, sizeof n) && g_look_bad++ < 8) LOG("[RED] [vk] the state of a pipeline is remembered wrong"); } }
    else { key_state(k, vs, ps, gs, prim, f); l.sh[0] = vs; l.sh[1] = ps; l.sh[2] = gs; l.gen = g_key_gen; l.prim = prim; l.f = *f; l.k = *k; }
    k->zs = (uint8_t)zs_of((shader *)ps, k->chmask, k->nrt, dt, dw); k->nc = (uint8_t)clip_out((shader *)vs, k->topo, gs); k->in = (uint8_t)ins_out((shader *)vs, k->topo); k->mis = (uint8_t)(vec_mis(vs, 0) | vec_mis(ps, 1) << 1);
}
static int skip_can(const pipe_key *k) {   // g_cov: the pass counts on this draw to fill a target; the last: not with a clip plane, which a mirror or a portrait has
    return skip_new() && pq_on() && !g_cov && !g_gathering && S.has_depth && k->df && (k->nc || k->sh[0]->clip != CLIP_PLANE) && (k->nrt >= 4 || (k->nrt && k->blend_en & 1)) && screen_now(S.has_vp ? S.vp[0][2] : (float)g_rp_size.width, S.has_vp ? S.vp[0][3] : (float)g_rp_size.height, N.presents); }
// How much light comes from the sky: the table Unreal keeps it in (seven vectors, the last number of the first three is the even part), as the passes that light with it find it. A line when it has changed and stayed for a second:
// everybody in a place without a sun is black without it, and a log could not say why (2026-12-25)
static void sky_note(const shader *ps) {
    static uint64_t next; static float told[3] = {-1}, last[3]; static int same, n; if (N.presents < next || n >= 80) return; next = N.presents + 10;
    for (int i = 0; i < ps->e->nb; i++) if (ps->b[i].kind == VKS_SSBO_UBO && ps->b[i].reg < 16) {
        const p_bind_buf *u = &S.ubo[1][ps->b[i].reg]; uint64_t v = 0; float t[12]; if (!u->addr || ps->b[i].off[0] + 8u > u->size) return;
        gpu_peek(u->addr + ps->b[i].off[0], &v, 8); gpu_peek(ucb_addr(v), t, sizeof t); float c[3] = {t[3], t[7], t[11]}; int moved = 0, news = 0;
        for (int k = 0; k < 3; k++) { if (!(fabsf(c[k] - last[k]) <= 0.02f * fabsf(last[k]))) moved = 1; if (!(fabsf(c[k] - told[k]) <= 0.2f * fabsf(told[k]))) news = 1; }
        memcpy(last, c, sizeof c); same = moved ? 0 : same + 1; if (!news || same < 6) return;
        memcpy(told, c, sizeof c); n++; LOG("[vk] light from the sky: %.3g %.3g %.3g%s", c[0], c[1], c[2], c[0] <= 0 && c[1] <= 0 && c[2] <= 0 ? ", none: whoever has no other light is black" : ""); return; }
}
static const uint8_t *g_late; static state g_late_s; static void pre_late(void);   // the list being replayed, not read ahead yet, and the state it began with
static void draw(const drawcall *d) {
    g_nasides = 0; N.draws++; if (S.rc_skip) return;
    split_early();
    if (g_step_each) { g_step_each = 0; rp_end(); }
    rt_none();
    vkprog *pv = prog_at(0), *pf = prog_at(1); shader *vs = pv->sh[VKS_VS], *ps = pf->sh[VKS_PS], *gs = prog_at(2)->sh[VKS_GS];
    if (S.poly.cull == NVN_FACE_FRONT_AND_BACK && !S.rast_discard && d->prim >= 4) return;
    if (!vs || (!ps && pf->missing) || d->prim < 0 || d->prim > 13 || (gs && !g_feat.geometryShader)) { if (!vs && !pv->missing) RED_FEW(4, "a draw without a vertex shader"); if (d->prim > 13) RED_FEW(4, "primitive %d is not drawn yet", d->prim); N.skipped++; return; }
    if (!d->ind && (!d->count || !d->inst)) return;
    if (hides(ps, vs, gs)) { static unsigned k; if (++k == 1 || !(k % 20000)) VLOG("draw %u whose pixel shader only discards: not drawn (DM_VK_HIDE)", k); return; }
    if (clear_quad(d, vs, ps, gs) || clear_canvas(d, vs, ps, gs)) return;
    // First everything that may record a copy (a texture's content at its first use), as that ends an open pass
    int wm = writes(vs) || (ps && writes(ps)), gat = 0; g_ghit = 0;
    g_gathering = S.nrt == 2 && !S.has_depth && S.has_color[0] && !wm && ps && !g_rp && gather_on();   // a draw that may be gathered: set_for notes what it reads (gather_note)
    g_nrds = 0; g_reads_rt = g_reads_vs = 0; g_binst = (int32_t)d->binst; VkDescriptorSet set[3] = {set_for(vs, 0), ps ? set_for(ps, 1) : VK_NULL_HANDLE, gs ? set_for(gs, 2) : VK_NULL_HANDLE}; if (g_split && g_rp && g_reads_rt) rp_end(); if (g_reads_vs & 1 || (g_reads_vs && !g_rp)) { if (g_rp) rp_end(); g_whole = 1; }
    if (g_ghit) { g_gathering = 0; if (g_rp) rp_end(); gather_flush(); }   // it reads what gathered draws drew
    if (g_gathering) gat = !g_nasides && gather_open(wm); else g_gathering = 0;
    if (!gat) asides_in();
    VkBuffer ib = VK_NULL_HANDLE, nb = VK_NULL_HANDLE, qb = VK_NULL_HANDLE; uint64_t io = 0, no = 0, qo = 0, left = 0; uint32_t count = d->count; int indexed = d->indexed, strip = d->prim == 3 || d->prim == 5 || d->prim == 6;
    int conv = d->prim == 7 || d->prim == 8 || d->prim == 2 || (indexed && !d->itype) || (indexed && S.restart.on && strip && S.restart.index != (d->itype == 1 ? 0xffffu : ~0u));
    if (indexed && !addr_find(d->ibuf, &ib, &io, &left)) { RED_FEW(4, "an index buffer at %#llx lies in no pool", (unsigned long long)d->ibuf); N.skipped++; return; }
    if (conv) {
        if (d->ind) { RED_FEW(4, "an indirect draw of primitive %d with index type %d: not drawn yet", d->prim, d->itype); N.skipped++; return; }
        if (indexed && left < (uint64_t)count << d->itype) count = (uint32_t)(left >> d->itype);
        if (!(count = idx_expand(d->prim, indexed ? (const uint8_t *)d->ibuf : NULL, d->itype, d->first, count, &ib, &io))) return;
        indexed = 1;
    }
    if (d->ind && !addr_find(d->ind, &nb, &no, &left)) { RED_FEW(4, "an indirect draw's record at %#llx lies in no pool", (unsigned long long)d->ind); N.skipped++; return; }
    if (d->cnt && (!g_f12.drawIndirectCount || !addr_find(d->cnt, &qb, &qo, &left))) { RED_FEW(4, "a multi-draw with a count on the GPU is not possible here"); N.skipped++; return; }
    if (plog()) LOG("[vk pass]    draw %016llx%s vs %016llx n %u x %d z %d%s%s", (unsigned long long)(ps ? ps->key : vs->key), ps ? "" : " alone", (unsigned long long)vs->key, d->count, (int)d->inst, S.ds.dt ? (int)S.ds.df : 0, S.ds.dt && S.ds.dw ? "w" : "", S.ds.st ? " st" : "");
    uint64_t ct = ct0();
    if (!gat && !g_rp) { uint32_t cv = cover_targets(d, vs, ps, gs); g_drop |= cv; g_cov |= cv; }   // vk_cover.inc
    if (!gat) { pass_fit(vs->key, ps ? ps->key : 0, d->prim >= 4 && d->prim <= 9 && !gs && S.poly.mode == NVN_POLYGON_MODE_FILL); if (!rp_begin()) { g_fit.ro = 0; g_drop &= ~g_cov; g_cov = 0; g_cvp = 0; N.skipped++; ct1(CT_PASS, ct); return; }
        if (g_rpo.ro & RO_N && S.has_depth && (S.ds.dt || S.ds.st)) N.zbroken++;   // for the self-test: must not happen
        occ_draw(); if (wm) g_pass_wrote = 1; }
    ct1(CT_PASS, ct); ct = ct0();
    if (!state_apply(d->prim)) { gather_close(); ct1(CT_STATE, ct); return; }
    ct1(CT_STATE, ct); ct = ct0();
    pipe_key k; draw_key(&k, vs, ps, gs, d->prim, &g_rpf, g_dt, g_dw);
    static pipe_key lk; static pipe_t_ *lp; pipe_t_ *p = lp && !memcmp(&lk, &k, sizeof k) ? lp : nvn_hm_get(&g_pipes, &k); if (!p) { p = pipe_prep(&k); p->fresh = 2; nvn_hm_put(&g_pipes, &k, p); PA.missed++; if (skip_can(&k)) pq_put(p->m); else if (g_late) { pq_put(p->m); pre_late(); pipe_need(p); } else { uint64_t t = now_ns(); pq_build(p->m); ND.pipe_ns += now_ns() - t; } if (pq_on() && PA.missed <= 40) VLOG("pipeline of %016llx + %016llx was not foreseen (zs %d, clip %d, inputs %d, %d targets, primitive %d)", (unsigned long long)vs->key, (unsigned long long)(ps ? ps->key : 0), k.zs, !k.nc, k.in, k.nrt, d->prim); }
    if (p != lp && atomic_load_explicit(&p->st, memory_order_acquire) != PQ_DONE) { if (skip_can(&k)) { PA.left++; gather_close(); ct1(CT_PIPE, ct); return; } pipe_need(p); }
    if (p != lp && ps && (ps->key == 0xb6e377d0c80a4e27ull || ps->key == 0xda326343f500e654ull)) sky_note(ps);
    if (p->fresh) { if (p->fresh == 1) PA.used++; p->fresh = 0; if (p->p) pipe_seen(&k); }
    lk = k; lp = p; ct1(CT_PIPE, ct); ct = ct0(); if (!p->p) { N.skipped++; gather_close(); return; }
    if (S.cst.alpha_func && S.cst.alpha_func != NVN_ALPHA_FUNC_ALWAYS) RED_FEW(2, "the alpha test (function %d) is not done yet", (int)S.cst.alpha_func);
    VkCommandBuffer cb = C->cb; if (C->bound != p->p) { vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p->p); C->bound = p->p; PU.cb = VK_NULL_HANDLE; }
    if (k.zs) DY.have &= ~(1ull << DY_ZT | 1ull << DY_ZW); else { DYN(DY_ZT, uint32_t, (uint32_t)g_dt, vkCmdSetDepthTestEnable(cb, v_)); DYN(DY_ZW, uint32_t, (uint32_t)g_dw, vkCmdSetDepthWriteEnable(cb, v_)); }   // never while a pipeline with them built in is bound
    sets_bind(cb, p->lay, (const shader *const[3]){vs, ps, gs}, set);
    if (has_lead(vs) || (ps && has_lead(ps))) {   // every draw gave them until 2026-12-25: a quarter of all calls, nearly all the same as before
        if (PU.cb != cb || memcmp(PU.v, g_lead, sizeof g_lead) || dy_all()) { vkCmdPushConstants(cb, p->lay, PUSH_STAGES, 0, sizeof g_lead, g_lead); PU.cb = cb; memcpy(PU.v, g_lead, sizeof g_lead); N.st_sent++; } else N.st_kept++; }
    VkBuffer sb[17]; VkDeviceSize so[17], sn[17], ss[17]; uint32_t s0 = 0, ns = 0;   // streams next to each other go in one call
    uint32_t streams = p->streams ? p->streams : 1u << 16;   // the strides are dynamic: one has to be set even for a shader without vertex inputs
    for (uint32_t m = streams; m; m &= m - 1) { uint32_t i = (uint32_t)__builtin_ctz(m);
        VkBuffer b = g_const; VkDeviceSize o = 0, n = ZERO_SIZE, s = 0; uint64_t l, bo; VkBuffer vb; if (i < 16 && S.vbuf[i].address && S.vbuf[i].size && addr_find(S.vbuf[i].address, &vb, &bo, &l)) { b = vb; o = bo; n = S.vbuf[i].size < l ? S.vbuf[i].size : l; s = S.stream[i].stride; }
        uint64_t vv[4] = {(uint64_t)(uintptr_t)b, o, n, s}; if (!dy_new(DY_VB + (int)i, vv, sizeof vv)) continue;
        if (ns && i != s0 + ns) { vkCmdBindVertexBuffers2(cb, s0, ns, sb, so, sn, ss); ns = 0; } if (!ns) s0 = i; sb[ns] = b; so[ns] = o; sn[ns] = n; ss[ns++] = s; }
    if (ns) vkCmdBindVertexBuffers2(cb, s0, ns, sb, so, sn, ss);
    uint32_t i0 = 0;   // the first index: a block of memory is bound once, not anew at the place of each mesh in it
    if (indexed) { int w = conv || d->itype == 2 ? 2 : 1; if (!d->ind && !d->cnt && !(io & ((1u << w) - 1)) && io >> w <= UINT32_MAX && !dy_all()) { i0 = (uint32_t)(io >> w); io = 0; }
        uint64_t iv[3] = {(uint64_t)(uintptr_t)ib, io, w == 2 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16}; if (dy_new(DY_IB, iv, sizeof iv)) vkCmdBindIndexBuffer(cb, ib, io, (VkIndexType)iv[2]); }
    if ((d->cnt || d->ind) && binst_on()) { static unsigned ni; if (++ni == 1 || !(ni % 10000)) VLOG("indirect draw %u with DM_VK_BINST=1: its first instance comes from the GPU, the driver constants hold %u", ni, d->binst); }
    if (d->cnt) { if (indexed) vkCmdDrawIndexedIndirectCount(cb, nb, no, qb, qo, d->max, d->stride ? d->stride : 20); else vkCmdDrawIndirectCount(cb, nb, no, qb, qo, d->max, d->stride ? d->stride : 16); }
    else if (d->ind) { if (indexed) vkCmdDrawIndexedIndirect(cb, nb, no, 1, 20); else vkCmdDrawIndirect(cb, nb, no, 1, 16); }
    else if (indexed) vkCmdDrawIndexed(cb, count, d->inst, i0, d->indexed ? d->bvert : 0, d->binst); else vkCmdDraw(cb, count, d->inst, d->first, d->binst);
    ct1(CT_CMDS, ct);
    { static int upto = -1; if (upto < 0) { const char *e = getenv("DM_VK_STEPDRAW"); upto = e ? atoi(e) : 0; } if (g_steps.on && g_steps.k < upto) g_step_each = 1; }   // DM_VK_STEPDRAW=<n>: in a steps frame, the pictures after each draw up to step n (the pass ends after it)
    gather_close();
    if (g_steps.on) { g_step_sh[0] = vs->key; g_step_sh[1] = ps ? ps->key : 0; fprintf(g_steps.t, "%d draw %u x %u %016llx %016llx%s", g_steps.k + 1, count, d->inst, (unsigned long long)vs->key, (unsigned long long)g_step_sh[1], d->ind ? " indirect" : "");
        if (gs || g_rp_layers > 1) fprintf(g_steps.t, " geometry %016llx, %u layers", gs ? (unsigned long long)gs->key : 0, g_rp_layers);
        fputc('\n', g_steps.t);
        if (gs) { const p_bind_buf *u = &S.ubo[0][0]; uint32_t q[8] = {0}; if (u->addr && u->size >= 32) memcpy(q, (const void *)u->addr, 32);   // a volume's slices: the constants that place them, and what could drop them
            fprintf(g_steps.t, "    constants %#llx + %llu: %08x %08x %08x %08x / %08x %08x %08x %08x; cull %d front %d discard %d write mask %x blend %x; viewport %g %g %g %g, scissor %d: %d %d %d %d; pass %u x %u, depth test %d %d\n", (unsigned long long)u->addr, (unsigned long long)u->size, q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7],
                (int)S.poly.cull, (int)S.poly.front, (int)S.rast_discard, (unsigned)k.chmask, (unsigned)k.blend_en, S.vp[0][0], S.vp[0][1], S.vp[0][2], S.vp[0][3], (int)S.has_sc, S.sc.x, S.sc.y, S.sc.w, S.sc.h, g_rp_size.width, g_rp_size.height, (int)S.ds.dt, (int)S.ds.df); }
        { static uint64_t want = 1; if (want == 1) { const char *e = getenv("DM_VK_STEPUBO"); want = e ? strtoull(e, NULL, 16) : 0; }   // DM_VK_STEPUBO=<vertex shader key>: its uniform buffers' first 160 words in steps.txt (test)
          if (want && vs->key == want) for (int r = 0; r < 16; r++) { const p_bind_buf *u = &S.ubo[0][r]; if (!u->addr || u->size < 16) continue; float m[160]; uint32_t n = u->size < sizeof m ? (uint32_t)u->size / 4 : 160; gpu_peek(u->addr, m, n * 4);
              fprintf(g_steps.t, "    vs constants %d at %#llx, %llu bytes:", r, (unsigned long long)u->addr, (unsigned long long)u->size); for (uint32_t j = 0; j < n; j++) fprintf(g_steps.t, "%s%.9g", j % 4 ? " " : " | ", m[j]); fputc('\n', g_steps.t); } }
        for (int i = 0; i < S.nattr; i++) if (vs->e->attrs >> i & 1) { va_st t; memcpy(&t, &S.attr[i], 4); NVNbufferRange v = S.vbuf[t.stream & 15]; uint32_t q[4] = {0}; if (v.address && v.size >= 16) memcpy(q, (const void *)(v.address + t.offset), 16); else if (v.address && v.size >= 4) memcpy(q, (const void *)v.address, 4);
            fprintf(g_steps.t, "    attr %d format %#x offset %d stream %d at %#llx size %llu stride %d divisor %d: %08x %08x %08x %08x; base instance %u vertex %d\n", i, (unsigned)t.fmt, (int)t.offset, (int)t.stream, (unsigned long long)v.address, (unsigned long long)v.size, (int)S.stream[t.stream & 15].stride, (int)S.stream[t.stream & 15].divisor, q[0], q[1], q[2], q[3], d->binst, d->bvert); }
        if (count > 10000 && vs->e->attrs >> 4 & 1) {   // a skinned draw: its indices and the constants that place it
            if (indexed) { fprintf(g_steps.t, "    indices at %#llx type %d conv %d into %#llx:", (unsigned long long)d->ibuf, d->itype, conv, (unsigned long long)io); for (int j = 0; j < 12; j++) fprintf(g_steps.t, " %u", d->itype == 2 ? ((const uint32_t *)d->ibuf)[j] : ((const uint16_t *)d->ibuf)[j]); fputc('\n', g_steps.t); }
            for (int r = 0; r < 16; r++) { const p_bind_buf *u = &S.ubo[0][r]; if (!u->addr || u->size < 80) continue; float m[20]; gpu_peek(u->addr, m, 80); fprintf(g_steps.t, "    constants %d at %#llx + %llu:", r, (unsigned long long)u->addr, (unsigned long long)u->size); for (int j = 0; j < 20; j++) fprintf(g_steps.t, "%s%g", j % 4 ? " " : " / ", m[j]); fputc('\n', g_steps.t);
                if (u->size >= 2048) { gpu_peek(u->addr + 70 * 16, m, 16); fprintf(g_steps.t, "      row 70: %g %g %g %g\n", m[0], m[1], m[2], m[3]); } } }
        for (int i = 0; i < vs->e->nb; i++) if (vs->b[i].kind == VKS_TBUF) {   // a buffer texture the vertex shader reads (bones, transforms): where it is and its first rows
            uint32_t h = handle_of(0, &vs->b[i]); int id = tid_of(h); pthread_mutex_lock(&g_reg_mu); treg *r = treg_at(id); tex_t t = {0}; int ok = r && r->ok, hv = ok && r->has_v, vf = hv ? (int)r->v.format : 0; if (ok) t = r->t; pthread_mutex_unlock(&g_reg_mu); VkBuffer bb; uint64_t bo = 0, l = 0; int in = ok && addr_find((uintptr_t)t.mem, &bb, &bo, &l);
            fprintf(g_steps.t, "    buffer slot %d handle %#x id %d ok %d target %d format %#x/%#x width %d at %p block + %#llx left %llu lead %u\n", (int)vs->b[i].pad, h, id, ok, (int)t.d.target, (int)t.d.format, vf, (int)t.d.width, (void *)t.mem, (unsigned long long)bo, (unsigned long long)l, vs->b[i].pad ? g_lead[vs->b[i].pad - 1] : 0);
            if (in && l >= 4096) { const float *m = (const float *)(uintptr_t)t.mem; for (int j = 0; j < 24; j++) fprintf(g_steps.t, "      %d: %g %g %g %g\n", j, m[4 * j], m[4 * j + 1], m[4 * j + 2], m[4 * j + 3]); } }
        for (int i = 0; i < vs->e->nb; i++) if (vs->b[i].kind == VKS_SSBO_UBO && vs->b[i].reg < 16 && S.ubo[0][vs->b[i].reg].addr) { va_st t; memcpy(&t, &S.attr[1], 4); NVNbufferRange v = S.vbuf[t.stream & 15]; uint64_t q = 0; uint32_t id = 0; memcpy(&q, (const void *)(S.ubo[0][vs->b[i].reg].addr + vs->b[i].off[0]), 8); q = ucb_addr(q); VkBuffer bb; uint64_t bo, l; if (v.address) memcpy(&id, (const void *)v.address, 4);
            if (id < 4096 && addr_find(q + id * 592ull, &bb, &bo, &l) && l >= 128) { const float *m = (const float *)(q + id * 592ull); fprintf(g_steps.t, "    table %#llx id %x: %g %g %g %g / %g %g %g %g / %g %g %g %g / %g %g %g %g\n", (unsigned long long)q, id, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]); } } }
    if (UR.on > 0) unread_draw(ps ? ps->key : vs->key); time_draw(ps ? ps->key : vs->key, d->ind || k.topo != 2 ? 0 : (uint64_t)(count / 3) * d->inst); g_trace_rec = d->ind; trace(1000, count, d->inst, (uint32_t)k.cf[0], vs->key, ps ? ps->key : 0);
    N.drawn++;
}
static void draw_arrays(const p_draw *w) {
    if (w->prim == DM_PRIM_MESH_TASKS) { RED_FEW(1, "mesh shader draws are not there yet"); N.skipped++; return; }
    if (w->mdi_cnt) RED_FEW(2, "a draw of a counted multi-draw is drawn whatever the count");
    draw(&(drawcall){.prim = w->prim, .first = (uint32_t)w->first, .count = (uint32_t)w->count, .inst = w->instances ? (uint32_t)w->instances : 1, .binst = (uint32_t)w->base_instance, .ind = w->ind}); }
static void draw_elements(const p_draw_idx *w) {
    if (w->mdi_cnt) RED_FEW(2, "a draw of a counted multi-draw is drawn whatever the count");
    draw(&(drawcall){.prim = w->prim, .itype = w->itype, .indexed = 1, .count = (uint32_t)w->count, .inst = w->instances ? (uint32_t)w->instances : 1, .binst = (uint32_t)w->base_instance, .bvert = w->base_vertex, .ibuf = w->ibuf, .ind = w->ind}); }
static void draw_multi(const p_multi_draw *w) { draw(&(drawcall){.prim = w->prim, .itype = w->itype < 0 ? 0 : w->itype, .indexed = w->itype >= 0, .ibuf = w->ibuf, .ind = w->ind, .cnt = w->cnt, .stride = (uint32_t)w->stride, .max = (uint32_t)w->max}); }
static pipe_t_ *cs_prep(shader *sh) {
    uint64_t t0 = now_ns(); pipe_t_ *o = calloc(1, sizeof *o); pmake *m = calloc(1, sizeof *m); if (!o || !m) die("[vk] memory");
    m->cs = m->ns = 1; m->a = sh->key; m->o = o; o->m = m; sh->cj = o; sh->cs_lay = layout_of(sh, NULL, NULL);
    m->st[0] = (VkPipelineShaderStageCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module_make(sh, 0, 0, 0, 0, 0, 0), .pName = "main"};
    m->cc = (VkComputePipelineCreateInfo){VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = m->st[0], .layout = sh->cs_lay}; ND.pipes++; ND.pipe_ns += now_ns() - t0; return o;
}
static void cs_seen(uint64_t key) {   // made in play: into a list of its own, keys alone, which a host from before 2026-12-22 does not look at
    const char *f = seen_path(); if (!f) return; char p[520]; snprintf(p, sizeof p, "%s.cs", f); FILE *o = fopen(p, "ab"); if (o) { fwrite(&key, 8, 1, o); fclose(o); }
}
static void cs_pipe(shader *sh) {
    if (sh->cs || sh->bad) return;
    pipe_t_ *o = sh->cj; if (!o) { o = cs_prep(sh); o->fresh = 2; PA.missed++; if (g_late) { pq_put(o->m); pre_late(); pipe_need(o); } else pq_build(o->m); } else pipe_need(o);
    if (!(sh->cs = o->p)) sh->bad = 1; else if (o->fresh) cs_seen(sh->key); if (o->fresh == 1) PA.used++; o->fresh = 0;
}
static int skip_key(uint64_t k) {   // DM_VK_SKIP=<key>[,<key>...]: for tests, the draws and dispatches of these shaders are left out; DM_VK_TELL=<key>: a compute shader's first constants, logged
    static uint64_t v[16]; static int n = -1; if (n < 0) { n = 0; const char *e = getenv("DM_VK_SKIP"); while (e && *e && n < 16) { char *q; v[n++] = strtoull(e, &q, 16); e = *q == ',' ? q + 1 : NULL; } }
    for (int i = 0; i < n; i++) if (v[i] == k) return 1;
    return 0;
}
static void tell_consts(uint64_t k) {
    static uint64_t v; static int on = -1, left = 40; if (on < 0) { const char *e = getenv("DM_VK_TELL"); on = e && *e; if (on) v = strtoull(e, NULL, 16); } if (!on || k != v || left-- <= 0) return;
    for (int s = 0; s < 2; s++) { const p_bind_buf *b = &S.ubo[5][s]; uint32_t w[16] = {0}; if (b->addr && b->size >= 64) memcpy(w, (const void *)b->addr, 64); VLOG("constants %d of %016llx at %#llx, %llu bytes: %#x %#x %#x %#x  %#x %#x %#x %#x  %#x %#x %#x %#x  %#x %#x %#x %#x", s, (unsigned long long)k, (unsigned long long)b->addr, (unsigned long long)b->size, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], w[12], w[13], w[14], w[15]); }
}
static void dispatch(const p_dispatch *w) {
    g_step_nimg = 0; g_nasides = 0; N.dispatches++; split_early(); vkprog *p = prog_of(S.cprog); shader *sh = p->sh[VKS_CS]; if (!sh) { if (!p->missing) RED_FEW(4, "a dispatch without a compute shader"); N.skipped++; return; }
    tell_consts(sh->e->key); if (skip_key(sh->e->key)) return;
    VkBuffer nb = VK_NULL_HANDLE; uint64_t no = 0, left; if (w->ind) { if (!addr_find(w->ind, &nb, &no, &left) || left < 12) { RED_FEW(4, "an indirect dispatch's record at %#llx lies in no pool", (unsigned long long)w->ind); N.skipped++; return; } } else if (w->x <= 0 || w->y <= 0 || w->z <= 0) return;
    g_dim[0] = w->ind ? 0 : (uint32_t)w->x; g_dim[1] = w->ind ? 0 : (uint32_t)w->y; g_dim[2] = w->ind ? 0 : (uint32_t)w->z; g_c0_buf = VK_NULL_HANDLE; if (sh->e->pool) pool_fill(sh);
    VkDescriptorSet s = set_for(sh, 5); asides_in();
    cs_pipe(sh);
    if (!sh->cs) { N.skipped++; return; }
    if (w->ind && g_c0_buf) { VkBufferCopy r[2] = {{no, g_c0_at + DMSH_C0_DISPATCH, 12}, {no, g_c0_at + DMSH_C0_DISPATCH_NVN2, 12}}; vkCmdCopyBuffer(xfer(), nb, g_c0_buf, 2, r); }
    rp_end(); gather_flush(); barrier(); VkCommandBuffer cb = C->cb; vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, sh->cs); if (s) vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, sh->cs_lay, 0, 1, &s, sh->ndyn, g_doff[VKS_CS]);
    if (has_lead(sh)) { vkCmdPushConstants(cb, sh->cs_lay, PUSH_STAGES, 0, sizeof g_lead, g_lead); PU.cb = VK_NULL_HANDLE; }
    if (sh->e->pool) vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, sh->cs_lay, 2, 1, &g_pool_set, 0, NULL);
    time_open(sh->key, g_dim[0], g_dim[1], (w->ind ? 0xffffff : g_dim[2]) << 8);
    if (w->ind) vkCmdDispatchIndirect(cb, nb, no); else vkCmdDispatch(cb, g_dim[0], g_dim[1], g_dim[2]);
    if (g_time_open) { g_wrote = 2; barrier(); }   // an Adreno writes the closing time before the groups are done unless something waits for them: their cost stood on the pass after them (2026-12-23)
    time_close();
    g_trace_rec = w->ind; g_trace_ub[0] = S.ubo[5][13].addr; g_trace_ub[1] = S.ubo[5][0].addr; trace(1001, g_dim[0], g_dim[1], g_dim[2], sh->key, w->ind);
    g_wrote = 2; N.drawn++; asides_out();
    if (g_steps.on) { g_steps.k++; g_step_sh[0] = sh->key; g_step_sh[1] = 0; fprintf(g_steps.t, "%d dispatch %u %u %u %016llx%s\n", g_steps.k, g_dim[0], g_dim[1], g_dim[2], (unsigned long long)sh->key, w->ind ? " indirect" : ""); for (int i = 0; i < g_step_nimg; i++) step_img(g_step_img[i], g_step_lv[i], 0, i == 0 ? "c0" : i == 1 ? "c1" : i == 2 ? "c2" : "c3"); }
}
// The pipelines of a recorded list (vk_pipes.py), made before the game draws with them
__attribute__((weak)) void front_progress(const char *title, long done, long total) { (void)title; (void)done; (void)total; }
// DM_VK_FINDALL=<folder>: what clip.inc and ins.inc make of every vertex shader of the library; the patched ones go there, for spirv-val
static void find_all(const char *dir) {
    unsigned n = 0, c[4] = {0}, sk = 0, b = 0, m = 0, hb = 0, hm = 0, wr = 0; lib_open(); g_const_at = 0;
    for (uint32_t i = 0; i < g_nent; i++) { if (g_ent[i].stage != VKS_VS) continue; uint32_t at = g_const_at; shader *s = shader_get(g_ent[i].key); g_const_at = at; if (!s) continue; n++; clip_find(s); ins_find(s); c[s->clip & 3]++; sk += (g_ent[i].attrs >> 3 & 3) == 3; hb += (g_ent[i].attrs >> 14 & 3) == 3; hm += (g_ent[i].attrs >> 11 & 3) == 3; b += s->ins & 1; m += s->ins >> 1 & 1;
        if (s->ins & 3 && wr < 400 && !(n % 5)) { size_t w = s->e->code_n / 4; uint32_t *p = ins_patch(s, &w, s->ins & 3), *q = clip_patch(p, w); if (q) { free(p); p = q; } if ((q = pos_patch(p, &w))) { free(p); p = q; } char f[400]; snprintf(f, sizeof f, "%s/%016llx.spv", dir, (unsigned long long)s->key); FILE *o = fopen(f, "wb"); if (o) { fwrite(p, 4, w, o); fclose(o); wr++; } free(p); } }
    { unsigned h[4] = {0}; for (uint32_t i = 0; i < g_nent; i++) { if (g_ent[i].stage != VKS_CS) continue; uint32_t at = g_const_at; shader *q = shader_get(g_ent[i].key); g_const_at = at; if (!q || handles_at(q) < 0) continue; h[0]++; unsigned k; size_t w = q->e->code_n / 4; uint32_t *x = handles_patch(q, &w, &k); if (!x) { if (++h[3] < 6) LOG("[vk] %016llx keeps its handles", (unsigned long long)q->key); continue; } h[1]++; h[2] += k;
        for (int b = 0; b < 2; b++) { char f[400]; snprintf(f, sizeof f, "%s/%s/%016llx_cs.spv", dir, b ? "after" : "before", (unsigned long long)q->key); FILE *o = fopen(f, "wb"); if (o) { fwrite(b ? x : q->code, 4, b ? w : q->e->code_n / 4, o); fclose(o); } } free(x); }
      LOG("[vk] compute shaders with a table of handles: %u, as constants %u with %u loads, as written %u", h[0], h[1], h[2], h[3]); }
    LOG("[vk] %u vertex shaders: clip plane %u, only zeros %u, kept %u; %u with bones; a second set %u, understood %u; morph offsets %u, understood %u; %u written", n, c[3], c[2], c[1], sk, hb, b, hm, m, wr);
}
static void pq_start(pipe_t_ *o) { if (!pq_on()) { pq_build(o->m); return; } pq_put(o->m); pq_drain(64); }   // from a list; the shader modules that wait take memory
void vk_pipes_make(const char *path) {   // NULL: the ones seen in play
    int seen = !path; if (!path) { FILE *q = (path = seen_path()) ? fopen(path, "rb") : NULL; if (!q) return; fclose(q); }
    mtl_init(); { const char *fa = getenv("DM_VK_FINDALL"); if (fa && *fa) { find_all(fa); return; } }
    FILE *f = fopen(path, "rb"); if (!f) { RED_FEW(1, "no list of pipelines at %s", path); return; }
    uint32_t h[4]; if (fread(h, 16, 1, f) != 1 || (h[0] != 0x31504b56 && h[0] != 0x32504b56)) { RED_FEW(1, "%s is no list of pipelines", path); fclose(f); return; }
    uint64_t t0 = now_ns(), k64, slow; int n = 0, bad = PQ.bad, two = h[0] == 0x32504b56; size_t each = two ? sizeof(vkp_row2) : sizeof(vkp_row); if (two) { fseek(f, 0, SEEK_END); h[1] = (uint32_t)((ftell(f) - 16) / (long)each); h[2] = 0; fseek(f, 16, SEEK_SET); } PQ.slow = 0; pq_on(); uint64_t p0 = ND.pipe_ns;
    for (uint32_t i = 0; i < h[2] && fread(&k64, 8, 1, f) == 1; i++) { shader *s = shader_get(k64); if (s && s->e->stage == VKS_CS && !s->cj) { pq_start(cs_prep(s)); n++; } }
    vkp_row2 rr; rows: for (uint32_t i = 0; i < h[1] && fread(&rr, each, 1, f) == 1; i++) { vkp_row r = rr.r;
        shader *vs = shader_get(r.sh[0]), *ps = r.sh[1] ? shader_get(r.sh[1]) : NULL, *gs = two && rr.gs ? shader_get(rr.gs) : NULL; if (!vs || (r.sh[1] && !ps) || r.nrt > 8 || (two && rr.gs && !gs)) continue;
        pipe_key k; memset(&k, 0, sizeof k); k.sh[0] = vs; k.sh[1] = ps; k.sh[2] = gs; for (int a = 0; a < 32; a++) if (vs->e->attrs >> a & 1) k.attr[a] = r.attr[a];
        for (int a = 0; a < 8; a++) { k.cf[a] = (VkFormat)r.cf[a]; if (r.blend_en >> a & 1) memcpy(&k.blend[a], &r.blend[a], 8); } k.df = (VkFormat)r.df; k.sf = (VkFormat)r.sf; k.chmask = r.chmask; k.divisor = r.divisor;
        k.nrt = r.nrt; k.samples = r.samples; k.topo = r.topo; k.mode = NVN_POLYGON_MODE_FILL; k.blend_en = r.blend_en; k.logic = NVN_LOGIC_OP_COPY; k.a2c = r.a2c;
        k.zs = (uint8_t)zs_of(ps, k.chmask, k.nrt, k.df != 0, 1);   // the list has no depth state: tested and written, as a depth prepass is; others are made when drawn
        if (two) { k.mode = r.mode; k.clamp = r.clamp; k.logic = r.logic; k.zs = rr.zs ? (uint8_t)zs_of(ps, k.chmask, k.nrt, rr.zs & 1, rr.zs >> 1 & 1) : 0; }
        k.nc = clip_can(vs, k.topo, gs) && !(two && rr.clip); k.in = (uint8_t)(two && rr.in ? ins_can(vs, k.topo) & rr.in : ins_can(vs, k.topo) & (ins_same(k.attr) ? 3 : INS_BONES));
        if (nvn_hm_get(&g_pipes, &k)) continue;
        pipe_t_ *p = pipe_prep(&k); nvn_hm_put(&g_pipes, &k, p); pq_start(p); n++; if (!(n % 8)) front_progress("Preparing shaders", n, (long)(h[1] + h[2])); }
    if (!two) {   // behind a VKP1 list there may be a VKP2 one (vk_pipes.py add): what was seen in play elsewhere
        long at = ftell(f); if (at >= 0 && fread(h, 16, 1, f) == 1 && h[0] == 0x32504b56) { fseek(f, 0, SEEK_END); h[1] = (uint32_t)((ftell(f) - at - 16) / (long)sizeof(vkp_row2)); h[2] = 0; fseek(f, at + 16, SEEK_SET); two = 1; each = sizeof(vkp_row2); goto rows; } }
    if (seen) { char q[520]; snprintf(q, sizeof q, "%s.cs", path); FILE *c = fopen(q, "rb"); while (c && fread(&k64, 8, 1, c) == 1) { shader *s = shader_get(k64); if (s && s->e->stage == VKS_CS && !s->cj) { pq_start(cs_prep(s)); n++; } } if (c) fclose(c); }
    pq_drain(0); bad = PQ.bad - bad; slow = PQ.slow;
    front_progress(NULL, 0, 0); fclose(f); LOG("[vk] %d pipelines %smade ahead in %.1f s (%.1f of them preparing the shaders), the slowest in %.0f ms, %d refused", n, seen ? "seen in play " : "", (double)(now_ns() - t0) / 1e9, (double)(ND.pipe_ns - p0) / 1e9, (double)slow / 1e6, bad);
    LOG("[vk] so far %u graphics shaders read a short table as constants, %u compute shaders their texture handles (uniform buffers at multiples of %u)", g_fixed, g_handed, ubo_al());
}

// ================= State records =================
static void state_init(state *s) {   // NVN's defaults (nvn_mtl.m state_reset)
    memset(s, 0, sizeof *s); s->cst = (color_st){0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; s->chmask.mask = ~0u; s->poly = (poly_st){NVN_FACE_NONE, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0}; s->ds = (ds_st){0, 1, NVN_DEPTH_FUNC_LESS, 0, NVN_STENCIL_FUNC_ALWAYS, NVN_STENCIL_FUNC_ALWAYS, 1, 1, 1, 1, 1, 1};
    s->dr[1] = 1; for (int i = 0; i < 2; i++) s->st_vmask[i] = s->st_wmask[i] = 255;
    for (unsigned i = 0; i < 8; i++) s->blend[i] = (blend_st){i, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO, NVN_BLEND_EQUATION_ADD, NVN_BLEND_EQUATION_ADD};
}
static void binds(uint64_t *t, int cap, const p_bind_handles *b) {
    if ((unsigned)b->stage >= NVN_RESOURCE_STAGES || b->first < 0 || b->n < 0 || b->n > 32 || b->first + b->n > cap) { RED_FEW(4, "a bind of %d handles from slot %d, stage %d", b->n, b->first, b->stage); return; }
    memcpy(t + b->stage * cap + b->first, b->defer && b->src ? (const void *)(uintptr_t)b->src : b->h, 8 * (size_t)b->n); g_drv_gen++;
}
static inline void set_key(void *to, const void *from, size_t n) { if (memcmp(to, from, n)) { memcpy(to, from, n); g_key_gen++; } }   // state a pipeline's key is made from (key_state)
static int state_rec(uint32_t op, const void *a) {   // 0 = not a state record
    switch (op) {
        case OP_BIND_PROGRAM: bind_program(a); break;
        case OP_BIND_STATE: { const p_bind_state *b = a; switch (b->kind) { case 0: { blend_st x; memcpy(&x, b->bytes, sizeof x); x.pad = 0; set_key(&S.blend[x.target], &x, sizeof x); break; } case 1: set_key(&S.cst, b->bytes, sizeof S.cst); break; case 2: set_key(&S.chmask, b->bytes, sizeof S.chmask); break;
            case 3: set_key(&S.ms, b->bytes, sizeof S.ms); break; case 4: set_key(&S.poly, b->bytes, sizeof S.poly); break; case 5: memcpy(&S.ds, b->bytes, sizeof S.ds); break; } break; }
        case OP_BIND_VATTR: { const p_bind_vattr *b = a; if (b->n >= 0 && b->n <= 32) { set_key(S.attr, b->st, 4 * (size_t)b->n); set_key(&S.nattr, &b->n, sizeof S.nattr); } break; }
        case OP_BIND_VSTREAM: { const p_bind_vstream *b = a; if (b->n >= 0 && b->n <= 16) set_key(S.stream, b->st, 8 * (size_t)b->n); break; }
        case OP_BIND_VBUF: case OP_BIND_VBUF1: { p_bind_vbuf t; const p_bind_vbuf *b = vbuf_rec(op, a, &t); for (int i = 0; i < b->n && i < 16; i++) if ((unsigned)(b->first + i) < 16) S.vbuf[b->first + i] = b->r[i]; break; }
        case OP_BIND_UBO: case OP_BIND_UBO_SMALL: case OP_BIND_SSBO: { p_bind_buf t; const p_bind_buf *b = bind_buf_rec(op, a, &t); if ((unsigned)b->stage < NVN_RESOURCE_STAGES && (unsigned)b->index < 16) (op == OP_BIND_SSBO ? S.ssbo : S.ubo)[b->stage][b->index] = *b; if (op == OP_BIND_SSBO) g_ssbo_gen++; break; }
        case OP_BIND_TEX: case OP_BIND_TEX1: { p_bind_handles t; binds(&S.tex[0][0], 256, bind_rec(op, a, &t)); break; }
        case OP_BIND_SAMP: binds(&S.samp[0][0], 128, a); break;
        case OP_BIND_IMG: binds(&S.img[0][0], 32, a); break;
        case OP_STENCIL: { const p_stencil *b = a; for (int f = 0; f < 2; f++) if (b->face >> f & 1) { if (!b->which) S.st_vmask[f] = b->value_mask; else if (b->which == 1) S.st_wmask[f] = b->mask; else S.st_ref[f] = b->ref; } break; }
        case OP_POLY_OFFSET: S.po = *(const p_poly_offset *)a; break;
        case OP_DEPTH_RANGE: { const p_depth_range *b = a; S.dr[0] = b->n; S.dr[1] = b->f; break; }
        case OP_DEPTH_CLAMP: { int on = ((const p_depth_clamp *)a)->on; set_key(&S.depth_clamp, &on, sizeof on); break; }
        case OP_SCISSOR: S.sc = *(const p_scissor *)a; S.has_sc = 1; break;
        case OP_VIEWPORTS: { const p_viewports *b = a; if (b->first || b->n < 1) break; memcpy(S.vp[0], b->v[0], 16); S.vp_origin = b->origin; S.has_vp = 1; break; }
        case OP_VP_SWIZZLE: { const p_vp_swizzle *b = a; static const uint8_t no[4]; if (!b->first && memcmp(b->sw[0], no, 4)) RED_FEW(2, "a viewport swizzle is not applied yet"); break; }
        case OP_BLEND_COLOR: memcpy(S.blend_color, ((const p_blend_color *)a)->rgba, 16); break;
        case OP_PRIM_RESTART: S.restart = *(const p_prim_restart *)a; break;
        case OP_RAST_DISCARD: S.rast_discard = ((const p_rast_discard *)a)->on; break;
        case OP_PUSH_CONST: { const p_push_const *b = a; if (b->offset + (uint64_t)b->size <= sizeof S.push[0]) memcpy(S.push[b->compute != 0] + b->offset, b->data, b->size); break; }
        case OP_SET_TEX_POOL: S.tex_base = nvn_dpool_base(((const p_set_pool *)a)->pool, 1); break;
        case OP_SET_SAMP_POOL: S.samp_base = nvn_dpool_base(((const p_set_pool *)a)->pool, 0); break;
        case OP_RENDER_COND: { const p_render_cond *b = a; S.rc_skip = b->mode == 3; if (b->mode < 2) RED_FEW(2, "conditional rendering draws always for now"); break; }
        default: return 0;
    }
    return 1;
}

// ================= Reading ahead =================
static void rt_take(const p_set_rt *r) {   // a record's targets into the state
    S.nrt = r->n < 0 ? 0 : r->n > 8 ? 8 : r->n;
    for (int i = 0; i < 8; i++) { S.has_color[i] = i < S.nrt && r->color[i]; if (S.has_color[i]) { S.color[i] = *r->color[i]; S.cview[i] = r->cview[i]; S.has_cview[i] = r->has_cview[i]; } }
    if ((S.has_depth = r->depth != NULL)) { S.depth = *r->depth; S.dview = r->dview; S.has_dview = r->has_dview; }
}
static VkFormat rt_fmt(const tex_t *t, const view_t *v, int has) { VkFormat f = t->mem ? fmt_vk(t->d.format).f : VK_FORMAT_UNDEFINED; if (f && has && v->set_format) { vfmt x = fmt_vk(v->format); if (x.f) f = x.f; } return f; }   // as rt_view
static rt_fmts g_pre_f; static int g_pre_f_ok;
static void pre_start(pipe_t_ *o) { o->fresh = 1; PA.foreseen++; pq_put(o->m); }
static void pre_draw(int prim) {
    vkprog *pv = prog_of(S.bst[0]), *pf = prog_of(S.bst[1]); shader *vs = pv->sh[VKS_VS], *ps = pf->sh[VKS_PS], *gs = prog_of(S.bst[2])->sh[VKS_GS];
    if (S.rc_skip || !vs || (!ps && pf->missing) || prim < 0 || prim > 13 || (gs && !g_feat.geometryShader) || (S.poly.cull == NVN_FACE_FRONT_AND_BACK && !S.rast_discard && prim >= 4) || hides(ps, vs, gs)) return;
    if (!g_pre_f_ok) { g_pre_f_ok = 1; memset(&g_pre_f, 0, sizeof g_pre_f); if (!S.no_rt) { g_pre_f.n = S.nrt;
        for (int k = 0; k < S.nrt; k++) if (S.has_color[k] && (g_pre_f.cf[k] = rt_fmt(&S.color[k], &S.cview[k], S.has_cview[k]))) g_pre_f.samples = S.color[k].d.samples > 1 ? (uint32_t)S.color[k].d.samples : 1;
        if (S.has_depth) { VkFormat f = rt_fmt(&S.depth, &S.dview, S.has_dview); if (f) { VkImageAspectFlags a = aspects(fmt_vk(S.depth.d.format).f); g_pre_f.samples = S.depth.d.samples > 1 ? (uint32_t)S.depth.d.samples : 1; if (a & VK_IMAGE_ASPECT_DEPTH_BIT) g_pre_f.df = f; if (a & VK_IMAGE_ASPECT_STENCIL_BIT) g_pre_f.sf = f; } } } }
    int any = g_pre_f.df || g_pre_f.sf; for (int k = 0; k < g_pre_f.n; k++) any |= g_pre_f.cf[k] != 0; if (!any) return;
    static pipe_key l; pipe_key k; int dt = S.ds.dt && g_pre_f.df; draw_key(&k, vs, ps, gs, prim, &g_pre_f, dt, dt && S.ds.dw); if (!memcmp(&k, &l, sizeof k)) return;
    l = k; if (nvn_hm_get(&g_pipes, &k)) return;
    pipe_t_ *p = pipe_prep(&k); nvn_hm_put(&g_pipes, &k, p); pre_start(p);
}
static void pre_list(const uint8_t *p) {   // exec without the work
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h); const void *a = p + 8;
        switch (h.op) {
            case OP_END: return;
            case OP_JUMP: { const uint8_t *t; memcpy(&t, a, 8); p = t; continue; }
            case OP_CALL: { const uint8_t *t; memcpy(&t, a, 8); pre_list(t); break; }
            case OP_BIND_PROGRAM: case OP_BIND_STATE: case OP_BIND_VATTR: case OP_BIND_VSTREAM: case OP_BIND_VBUF: case OP_BIND_VBUF1: case OP_BIND_UBO: case OP_BIND_UBO_SMALL: case OP_DEPTH_CLAMP: case OP_RAST_DISCARD: case OP_RENDER_COND: state_rec(h.op, a); break;
            case OP_SET_RT: { const p_set_rt *r = a; int none = !r->depth; for (int i = 0; i < r->n && i < 8; i++) if (r->color[i]) none = 0; if (!(S.no_rt = (uint8_t)none)) rt_take(r); g_pre_f_ok = 0; break; }
            case OP_DRAW: { p_draw t; const p_draw *d = draw_rec(a, h.size, &t); if (d->ind || d->count) pre_draw(d->prim); break; }
            case OP_DRAW_IDX: { p_draw_idx t; const p_draw_idx *d = draw_idx_rec(a, h.size, &t); if (d->ind || d->count) pre_draw(d->prim); break; }
            case OP_MULTI_DRAW: pre_draw(((const p_multi_draw *)a)->prim); break;
            case OP_DISPATCH: { shader *sh = prog_of(S.cprog)->sh[VKS_CS]; if (sh && !sh->cj && !sh->bad) pre_start(cs_prep(sh)); break; }
            default: break;
        }
        if (h.size < 8) return;   // exec tells
        p += h.size;
    }
}
static void pre_scan(const uint8_t *p) {
    if (!pq_on()) return;
    static state keep; uint64_t t = now_ns(); g_late = NULL; if (g_perf & DM_PERF_LAZY) { g_late = p; g_late_s = S; PA.scan_ns += now_ns() - t; return; }
    keep = S; g_pre_f_ok = 0; pre_list(p); S = keep; state_new(); PA.scans++; PA.scan_ns += now_ns() - t;
}
// DM_PERF 64: nearly every list has nothing new in it, and reading one ahead takes ~7 % of its replay. The first pipeline that is missing goes to the threads, and only then the list is read, from its start and
// with the state it began with, for the others. That first one starts later than it would have; the rest of what a new enemy or room asks for is made side by side all the same
static void pre_late(void) { if (!g_late || !pq_on()) return; static state keep; const uint8_t *p = g_late; uint64_t t = now_ns(); g_late = NULL; keep = S; S = g_late_s; state_new(); g_pre_f_ok = 0; pre_list(p); S = keep; state_new(); PA.scans++; PA.scan_ns += now_ns() - t; }
void vk_pipes_ahead(unsigned *foreseen, unsigned *used, unsigned *missed) { *foreseen = (unsigned)PA.foreseen; *used = (unsigned)PA.used; *missed = (unsigned)PA.missed; }   // vk_test.c
unsigned vk_left_out(void) { return (unsigned)PA.left; }   // vk_test.c
static void pre_tell(void) {   // every 300th present
    static typeof(PA) o; if (!pq_on()) return;
    VLOG("pipelines ahead: %llu foreseen, %llu of them drawn with, %llu not foreseen; the replay waited %llu times, %.0f ms, %llu draws left out until theirs was ready; reading ahead %.3f ms a frame", (unsigned long long)(PA.foreseen - o.foreseen), (unsigned long long)(PA.used - o.used), (unsigned long long)(PA.missed - o.missed), (unsigned long long)(PA.waited - o.waited), (double)(PA.wait_ns - o.wait_ns) / 1e6, (unsigned long long)(PA.left - o.left), (double)(PA.scan_ns - o.scan_ns) / 300e6); o = PA;
}
void vk_look_told(uint64_t *n, uint64_t *bad) { *n = g_look_n; *bad = g_look_bad; }   // vk_test.c, vk_bench.inc
void vk_state_calls(uint64_t *sent, uint64_t *kept) { *sent = N.st_sent; *kept = N.st_kept; }   // vk_test.c
