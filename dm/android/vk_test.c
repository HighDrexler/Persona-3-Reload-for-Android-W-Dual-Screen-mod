// The replay layer against known bytes, without the game: DM_VK_TEST=1. Memory of the kind the game has, records as hle_nvn.c writes them, results read back by the CPU from the same addresses.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/mman.h>
#include "../host/hle.h"
#include "../gfx/nvn/nvn_mtl.h"
#include "../gfx/nvn/nvn_obj.h"
#include "../gfx/tex/nvn_deswizzle.h"
#include "../gfx/nvn/nvn_dirty.h"
void mtl_guest_released(uintptr_t lo, uintptr_t hi);
static int g_bad; static uint8_t g_rec[65536] __attribute__((aligned(16))); static size_t g_at;
static void ok(int c, const char *what) { LOG("[vk test] %s: %s", c ? "ok  " : "FAIL", what); g_bad += !c; }
static void *rec(uint32_t op, size_t n) { op_hdr h = {op, (uint32_t)(8 + ((n + 7) & ~7ull))}; if (g_at + h.size > sizeof g_rec) { LOG("[vk test] a submission of more than %zu bytes", sizeof g_rec); exit(3); } memcpy(g_rec + g_at, &h, 8); void *p = g_rec + g_at + 8; memset(p, 0, h.size - 8); g_at += h.size; return p; }
static uint64_t go(void) { rec(OP_END, 0); mtl_sub_begin(); mtl_exec(g_rec); g_at = 0; return mtl_sub_commit(); }   // without waiting
static void run(void) { uint64_t f = go(); if (!mtl_wait(f, 5000000000ull)) ok(0, "a submission finished within 5 s"); }
static tex_t tex(pool_t *p, int64_t off, int target, int fmt, int flags, uint32_t w, uint32_t h, uint32_t d, uint32_t levels) {
    tex_t t; memset(&t, 0, sizeof t); t.magic = MAGIC('T', 'E', 'X', 0); t.d = (nvn_texdesc){.target = target, .format = fmt, .flags = flags, .width = w, .height = h, .depth = d, .levels = levels, .gob_order = 1};
    t.pool = p; t.off = off; t.mem = p->mem + off; t.serial = nvn_new_serial(); nvn_tex_layout(&t.d, &t.L); return t;
}
static void to_buf(const tex_t *t, unsigned level, int z, int w, int h, int n, uint64_t dst, int64_t row) {
    p_copy_b2t *c = rec(OP_COPY_T2B, COPY_STRIDES_OFF + (row ? sizeof(p_copy_strides) : 0)); c->src = dst; c->tex = t; c->has_view = level != 0; c->view.set_levels = 1; c->view.base_level = (uint8_t)level; c->r = (NVNcopyRegion){0, 0, z, w, h, n};
    if (row) *(p_copy_strides *)((uint8_t *)c + COPY_STRIDES_OFF) = (p_copy_strides){row, 0};
}
static void from_buf(const tex_t *t, int z, int w, int h, int n, uint64_t src, int64_t row) { to_buf(t, 0, z, w, h, n, src, row); for (size_t a = 0, b; a < g_at; a = b) { op_hdr x; memcpy(&x, g_rec + a, 8); b = a + x.size; if (b == g_at) { x.op = OP_COPY_B2T; memcpy(g_rec + a, &x, 8); } } }
static int same(const uint8_t *a, const uint8_t *b, size_t n, const char *what) { size_t bad = 0, at = 0; for (size_t i = 0; i < n; i++) if (a[i] != b[i] && !bad++) at = i; char s[200]; snprintf(s, sizeof s, "%s%s", what, ""); if (bad) snprintf(s, sizeof s, "%s: %zu of %zu bytes differ, first at %zu (%02x, not %02x)", what, bad, n, at, a[at], b[at]); ok(!bad, s); return !bad; }
static void noise(uint8_t *p, size_t n, uint32_t seed) { for (size_t i = 0; i < n; i++) { seed = seed * 1664525 + 1013904223; p[i] = (uint8_t)(seed >> 24); } }
// Draws and dispatches, with the shaders of test_shaders.py (DM_VK_SHADERS)
void vk_test_prog(uint64_t serial, const uint64_t *key, int n);
static const prog_t *prog(int n, uint64_t k0, uint64_t k1) { static prog_t p[256]; static int np; if (np == 256) { LOG("[vk test] more than 256 programs: make prog()'s table larger"); exit(3); } prog_t *q = &p[np++]; q->nstage = (uint8_t)n; q->serial = nvn_new_serial(); vk_test_prog(q->serial, (uint64_t[]){k0, k1}, n); return q; }
static void bind(const prog_t *p, int stages) { p_bind_program *b = rec(OP_BIND_PROGRAM, sizeof *b); b->prog = p; b->stages = stages; }
static void ubo(int stage, int slot, uint64_t at, uint64_t n) { p_bind_buf *b = rec(OP_BIND_UBO, sizeof *b); *b = (p_bind_buf){stage, slot, at, n}; }
static void handle(uint32_t op, int stage, int slot, uint32_t h) { p_bind_handles *b = rec(op, sizeof *b); b->stage = stage; b->first = slot; b->n = 1; b->h[0] = h; }
static void tiles(void); static void tex_bench(uint8_t *g); static void more(pool_t *P, uint8_t *g, uint8_t *w, const prog_t *dr, const tex_t *c, const tex_t *z);
static void update(uint64_t at, const void *d, size_t n) { uint64_t *v = rec(OP_UPDATE_UB, 16 + n); v[0] = at; v[1] = n; memcpy(v + 2, d, n); }
static void near(const uint8_t *a, const uint8_t *b, size_t n, const char *what) { size_t bad = 0, at = 0; for (size_t i = 0; i < n; i++) if (abs(a[i] - b[i]) > 1 && !bad++) at = i; char s[200]; snprintf(s, sizeof s, "%s", what); if (bad) snprintf(s, sizeof s, "%s: %zu of %zu bytes differ, first at %zu (%02x, not %02x)", what, bad, n, at, a[at], b[at]); ok(!bad, s); }
static void show(const uint8_t *p, const uint8_t *q, int w) { if (!getenv("DM_VK_TEST_SHOW")) return; for (int y = 0; y < w; y += 4) { char s[400]; int n = 0; for (int k = 0; k < 2; k++) { for (int x = 0; x < w; x += 8) { uint32_t v; memcpy(&v, (k ? q : p) + (y * w + x) * 4, 4); n += snprintf(s + n, sizeof s - (size_t)n, "%08x ", v); } n += snprintf(s + n, sizeof s - (size_t)n, "| "); } LOG("%s", s); } }
// An instance for every slice of a layered target, the slice picked in a geometry shader
// Gathered passes (nvn_vk.c gather_open): draws added into two pairs of volumes, a pass over another target between, a clear of one between two of them, all read back after
static void gathered(pool_t *P, uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, vb = a + 57 * MB + 8192, cb = vb + 1024; enum { W = 32, D = 8 }; static const float Q[16] = {-1, 1, 0, 1, -1, -1, 0, 0, 1, 1, 1, 1, 1, -1, 1, 0}, K[8] = {0, 0, 0, 0, 1, 1, 0, 0}, Cq[4] = {0.25f, 0.125f, 0, 0.25f};
    memcpy((void *)vb, Q, sizeof Q); memcpy((void *)(vb + 256), K, sizeof K); for (int i = 0; i < 4; i++) memcpy((void *)(cb + 256 * i), Cq, 16);
    tex_t v[4]; for (int i = 0; i < 4; i++) v[i] = tex(P, (int64_t)(40 + i) * MB, NVN_TEXTURE_TARGET_3D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, D, 1); tex_t c = tex(P, 61 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), c2 = tex(P, 62 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1);
    mtl_queue_activate(nvn_new_serial()); bind(prog(1, 12, 0), 1); bind(prog(1, 13, 0), 4); bind(prog(1, 22, 0), 2);
    p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 2; { va_st s2[2] = {{0x16, 0, 0}, {0x16, 8, 0}}; memcpy(va->st, s2, 8); } p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof Q}; ubo(0, 0, vb + 256, 256);
    p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W};
    for (int t = 0; t < 2; t++) { blend_st b = {(uint64_t)t, 2, 2, 2, 2, 1, 1}; p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); memcpy(bs->bytes, &b, sizeof b); } { p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st cs = {3, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &cs, sizeof cs); }
    for (int i = 0; i < 4; i++) { p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &v[i]; ct->r = (NVNcopyRegion){0, 0, 0, W, W, D}; ct->mask = 15; }
    p_set_rt *r; int n = 0;
#define PAIR(i) (r = rec(OP_SET_RT, sizeof *r), r->n = 2, r->color[0] = &v[i], r->color[1] = &v[(i) + 1])
#define ADD() (ubo(1, 0, cb + 256 * (n++ & 3), 256), *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4, .instances = D})
    PAIR(0); ADD(); rec(OP_SET_RT, sizeof *r); r = rec(OP_SET_RT, sizeof *r); r->n = 2; r->color[0] = &c; r->color[1] = &c2; ADD(); PAIR(0); ADD(); PAIR(2); ADD();
    *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 0}}; ADD();
    for (int i = 0; i < 4; i++) to_buf(&v[i], 0, 0, W, W, D, a + (uint64_t)(24 + i) * MB, 0); run();
    const uint8_t want[4][4] = {{128, 64, 0, 128}, {255, 128, 0, 255}, {64, 32, 0, 64}, {255, 128, 0, 255}}; int bad = 0;
    for (int i = 0; i < 4; i++) for (int k = 0; k < W * W * D; k++) for (int ch = 0; ch < 4; ch++) bad += abs(g[(24 + i) * MB + 4 * (size_t)k + ch] - want[i][ch]) > 2;
    ok(!bad, "draws into volumes gathered, with a pass and a clear between them");
    // The list's own draws before and after the gathered ones run in it: those have another scissor, which must not stay
#define OWN() (r = rec(OP_SET_RT, sizeof *r), r->n = 2, r->color[0] = &c, r->color[1] = &c2)
    for (int k = 0; k < 2; k++) { p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = k ? &c2 : &c; ct->r = (NVNcopyRegion){0, 0, 0, W, W, 1}; ct->mask = 15; }
    PAIR(0); *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, 4, 4}; ADD(); *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W}; OWN(); ADD(); to_buf(&v[0], 0, 0, W, W, D, a + 25 * MB, 0); OWN(); ADD(); to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run();
    bad = 0; const uint8_t *m = g + 24 * MB; for (int k = 1; k < W * W; k++) bad += memcmp(m, m + 4 * k, 4) != 0; ok(!bad && m[0] > 200, "a list's own draws around gathered ones that ran in it");
#undef OWN
#undef PAIR
#undef ADD
}
static void slices(pool_t *P, uint8_t *g, uint8_t *w) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, vb = a + 57 * MB + 8192; enum { W = 32, D = 8 }; static const float Q[16] = {-1, 1, 0, 1, -1, -1, 0, 0, 1, 1, 1, 1, 1, -1, 1, 0}, K[8] = {0, 0, 0, 0, 1, 1, 0, 0}; memcpy((void *)vb, Q, sizeof Q); memcpy((void *)(vb + 256), K, sizeof K);   // places and texture coordinates; the constants of Unreal's own shader
    struct row { int tg; uint64_t vs, gs, ps; const char *n; } T[40] = {{NVN_TEXTURE_TARGET_2D, 12, 14, 11, "a geometry shader, one layer"}, {NVN_TEXTURE_TARGET_2D_ARRAY, 12, 13, 11, "a geometry shader picks the layer of an array"}, {NVN_TEXTURE_TARGET_3D, 12, 13, 11, "and the slice of a volume"},
        {NVN_TEXTURE_TARGET_3D, 12, 13, 10, "the pixel shader reads the slice"}, {NVN_TEXTURE_TARGET_3D, 8, 9, 10, "the slice as a float's bits"}, {NVN_TEXTURE_TARGET_3D, 8, 0, 11, "no geometry shader: the first slice alone"}, {NVN_TEXTURE_TARGET_3D, 15, 16, 10, "stages whose built-in outputs and inputs differ"}, {NVN_TEXTURE_TARGET_3D, 23, 24, 10, "a geometry shader with constants of its own"}};
    static const float KV[4] = {3}, KG[4] = {3, 1}; memcpy((void *)(vb + 512), KV, 16); memcpy((void *)(vb + 768), KG, 16);
    int nt = 8; const char *x = getenv("DM_VK_TEST_SLICES"); for (; x && *x && nt < 40; nt++) { char *e; T[nt] = (struct row){NVN_TEXTURE_TARGET_3D, 0, 0, 10, x}; T[nt].vs = strtoull(x, &e, 16); if (*e == ':') T[nt].gs = strtoull(e + 1, &e, 16); if (*e == ':') T[nt].ps = strtoull(e + 1, &e, 16); x = *e ? e + 1 : e; }   // DM_VK_TEST_SLICES=<vertex key>:<geometry key>[:<pixel key>],...: a game's pairs, from a library that has them too
    for (int k = 0; k < nt; k++) {
        int flat = T[k].tg == NVN_TEXTURE_TARGET_2D; tex_t c = tex(P, 61 * MB, T[k].tg, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, flat ? 1 : D, 1); mtl_queue_activate(nvn_new_serial());
        bind(prog(1, T[k].vs, 0), 1); if (T[k].gs) bind(prog(1, T[k].gs, 0), 4); bind(prog(1, T[k].ps, 0), 2);
        p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 2; { va_st s[2] = {{0x16, 0, 0}, {0x16, 8, 0}}; memcpy(va->st, s, 8); } p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof Q}; ubo(0, 0, vb + 256, 256);
        ubo(0, 0, vb + 512, 256); ubo(2, 0, vb + 768, 256);
        p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W};
        p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &c; ct->r = (NVNcopyRegion){0, 0, 0, W, W, flat ? 1 : D}; ct->mask = 15;
        *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4, .instances = D}; to_buf(&c, 0, 0, W, W, flat ? 1 : D, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, W * W * 4 * D); run();
        int n = flat ? 1 : D; for (int z = 0; z < n; z++) for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t s[4] = {(uint8_t)((x * 2 + 1) * 255 / (2 * W)), (uint8_t)(((W - 1 - y) * 2 + 1) * 255 / (2 * W)), (uint8_t)(T[k].ps == 10 ? z : 51), 255}; if (!T[k].gs && z) memset(s, 0, 4); memcpy(w + ((z * W + y) * W + x) * 4, s, 4); }
        if (k >= 8) { uint32_t s[8]; for (int z = 0; z < 4; z++) { memcpy(&s[2 * z], g + 24 * MB + (z * W * W) * 4, 4); memcpy(&s[2 * z + 1], g + 24 * MB + (z * W * W + W * (W / 2) + W / 2) * 4, 4); } LOG("[vk test]   corner and middle of slices 0 to 3: %08x %08x, %08x %08x, %08x %08x, %08x %08x", s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7]); }
        near(g + 24 * MB, w, (size_t)n * W * W * 4, T[k].n); }
}
// A clip plane of zeros (the vertex shader's variant without clip distances), then two real ones, from the same shader and buffer
static void clips(pool_t *P, uint8_t *g, uint8_t *w) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, vb = a + 57 * MB + 8192; enum { W = 32 }; static const float Q[8] = {-1, 1, -1, -1, 1, 1, 1, -1}, K[3][4] = {{0, 0, 0, 0}, {1, 0, 0, 0}, {0, 0, 0, -1}}; memcpy((void *)vb, Q, sizeof Q);
    static const char *const T[3] = {"clip distances, a plane of zeros", "a real plane cuts half", "a plane that takes everything"};
    for (int k = 0; k < 3; k++) {
        tex_t c = tex(P, 61 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1); mtl_queue_activate(nvn_new_serial()); memset((void *)(vb + 512), 0, 256); memcpy((void *)(vb + 512 + 80), K[k], 16);
        bind(prog(1, 28, 0), 1); bind(prog(1, 11, 0), 2);
        p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 1; { va_st s = {0x16, 0, 0}; memcpy(va->st, &s, 4); } p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){8, 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof Q};
        ubo(0, 0, vb + 512, 256); p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W};
        p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &c; ct->r = (NVNcopyRegion){0, 0, 0, W, W, 1}; ct->mask = 15;
        *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4, .instances = 1}; to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, W * W * 4); run();
        for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t s[4] = {(uint8_t)((x * 2 + 1) * 255 / (2 * W)), (uint8_t)(((W - 1 - y) * 2 + 1) * 255 / (2 * W)), 51, 255}; if (k == 2 || (k == 1 && x < W / 2)) memset(s, 0, 4); memcpy(w + (y * W + x) * 4, s, 4); }
        near(g + 24 * MB, w, W * W * 4, T[k]); }
}
// A skinned draw's inputs: with 4 bones and a morph buffer of zeros that stands still both are left out (ins.inc); with 8 bones, or offsets that say something, they count
static void inputs(pool_t *P, uint8_t *g, uint8_t *w) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, vb = a + 57 * MB + 8192; enum { W = 32 }; static const float Q[8] = {-1, 1, -1, -1, 1, 1, 1, -1}; memcpy((void *)vb, Q, sizeof Q);
    static const struct { uint32_t n; float m, mt; int stride, off, want; const char *t; } T[6] = {{4, 0, 0, 0, 0, 51, "4 bones, no morph offsets"}, {8, 0, 0, 0, 0, 153, "8 bones"}, {4, 0.2f, 0.4f, 24, 12, 204, "4 bones and morph offsets"}, {4, 0.2f, 0.2f, 0, 0, 153, "offsets that stand still and are not zero"}, {8, 0.2f, 0.2f, 24, 12, 255, "8 bones and morph offsets"}, {4, 0, 0, 0, 0, 51, "4 bones, no morph offsets again"}};
    for (int k = 0; k < 6; k++) {
        tex_t c = tex(P, 61 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1); mtl_queue_activate(nvn_new_serial()); memset((void *)(vb + 512), 0, 256); memcpy((void *)(vb + 512), &T[k].n, 4);
        for (int v = 0; v < 4; v++) { uint8_t *s = (uint8_t *)vb + 1024 + 16 * v; memset(s, 0, 16); s[0] = 1; s[4] = 51; s[8] = 1; s[12] = 102; float f[6] = {T[k].m, 0, 0, T[k].mt, 0, 0}; memcpy((uint8_t *)vb + 2048 + 24 * v, f, 24); }
        bind(prog(1, 29, 0), 1); bind(prog(1, 11, 0), 2);
        p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 16; { va_st s[16]; memset(s, 0, sizeof s); for (int i = 0; i < 16; i++) s[i].stream = 31; s[0] = (va_st){0x16, 0, 0}; s[3] = (va_st){0x27, 0, 1}; s[4] = (va_st){0x25, 4, 1}; s[14] = (va_st){0x27, 8, 1}; s[15] = (va_st){0x25, 12, 1}; s[11] = (va_st){0x22, 0, 2}; s[12] = (va_st){0x22, (unsigned)T[k].off, 2}; memcpy(va->st, s, sizeof s); }
        p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 3; vs->st[0] = (vs_st){8, 0}; vs->st[1] = (vs_st){16, 0}; vs->st[2] = (vs_st){(unsigned)T[k].stride, 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 3; bv->r[0] = (NVNbufferRange){vb, sizeof Q}; bv->r[1] = (NVNbufferRange){vb + 1024, 64}; bv->r[2] = (NVNbufferRange){vb + 2048, 96};
        ubo(0, 0, vb + 512, 256); p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W};
        p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &c; ct->r = (NVNcopyRegion){0, 0, 0, W, W, 1}; ct->mask = 15;
        *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4, .instances = 1}; to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, W * W * 4); run();
        for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t s[4] = {(uint8_t)T[k].want, (uint8_t)(((W - 1 - y) * 2 + 1) * 255 / (2 * W)), 51, 255}; memcpy(w + (y * W + x) * 4, s, 4); }
        near(g + 24 * MB, w, W * W * 4, T[k].t); }
}
// Buffer textures that start anywhere, read as translated shaders read them: in rows of 16384
static void rows(pool_t *P, uint8_t *g, uint8_t *w) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096; enum { W = 64 }; tex_t c = tex(P, 61 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), t[4];
    size_t at[4] = {62 * MB + 24, 62 * MB + 4096 + 12, 62 * MB + 8192 + 60, 62 * MB + 8192 + 60}; int fmt[4] = {0x16, 0x25, 0x0A, 0x0B}; for (int i = 0; i < 4; i++) { t[i] = tex(P, at[i], NVN_TEXTURE_TARGET_BUFFER, fmt[i], 0, i < 2 ? 4 : 20004, 1, 1, 1); mtl_reg_tex(306 + i, &t[i], NULL); }
    static const float Q[8] = {-1, 1, -1, -1, 1, 1, 1, -1}; memcpy(g + at[0], Q, sizeof Q); memset(g + at[1], 255, 16); for (int i = 0; i < 20004; i++) { float f = i < 20000 ? (float)i : 0.2f * (float)(i - 19999); memcpy(g + at[2] + 4 * i, &f, 4); }
    memcpy((void *)(ub + 1536), (uint32_t[]){306, 307, 0, 0}, 16); memcpy((void *)(ub + 1792), (uint32_t[]){308, 309, 0, 0}, 16);
    mtl_queue_activate(nvn_new_serial()); bind(prog(1, 17, 0), 1); bind(prog(1, 18, 0), 2); ubo(0, 13, ub + 1536, 256); ubo(1, 13, ub + 1792, 256);
    p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W};
    *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 0}}; *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4}; to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run();
    for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t v = (uint8_t)(51 * (x / 16 + 1)), s[4] = {v, v, v, 255}; memcpy(w + (y * W + x) * 4, s, 4); } near(g + 24 * MB, w, W * W * 4, "vertices and pixels read buffer textures as rows, from any start");
    // A picture drawn two passes ago, read by vertices: the passes between wait for pixels alone, this one for everything. Twice: the first uses of the pictures are copies, which wait for everything
    tex_t f[2] = {tex(P, 61 * MB + 256 * 1024, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), tex(P, 61 * MB + 512 * 1024, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1)}; mtl_reg_tex(310, &f[0], NULL); samp_par sp = {.ws = 7, .wt = 7, .wr = 7, .lod_max = 15, .aniso = 1}; mtl_reg_samp(0, &sp); memcpy((void *)(ub + 1536 + 8), (uint32_t[]){310}, 4);
    const tex_t *to[4] = {&f[0], &f[1], &c, &f[1]}; for (int i = 0; i < 8; i++) { int k = i & 3; if (k == 2) bind(prog(1, 21, 0), 1), bind(prog(1, 11, 0), 2); if (k == 3) bind(prog(1, 17, 0), 1), bind(prog(1, 18, 0), 2);
        r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = to[k]; *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4}; *(int32_t *)rec(OP_BARRIER, 8) = 1; }
    to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run(); for (int i = 0; i < W * W; i++) memcpy(w + i * 4, (uint8_t[]){153, 153, 51, 255}, 4); near(g + 24 * MB, w, W * W * 4, "vertices read a picture drawn two passes before");
    uint64_t out = a + 58 * MB + 8192; memset((void *)out, 0xee, 256); bind(prog(1, 19, 0), 0x20); ubo(5, 13, ub + 1792, 256); p_bind_buf *sb = rec(OP_BIND_SSBO, sizeof *sb); *sb = (p_bind_buf){5, 0, out, 1024}; *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run();
    uint32_t e[16]; for (int i = 0; i < 16; i++) { float f = (float)i; memcpy(&e[i], &f, 4); } same((uint8_t *)out, (uint8_t *)e, sizeof e, "and a dispatch, by index, whatever number type they hold");
    uint32_t in[64], m[4] = {~0u, 0, 0, 0}; for (uint32_t i = 0; i < 64; i++) { in[i] = i % 5 == 3 ? 77 : (i * 2654435761u >> 12) + 9; if (in[i] != 77) { if (in[i] < m[0]) m[0] = in[i]; if (in[i] > m[1]) m[1] = in[i]; m[2] |= in[i]; m[3] += in[i]; } } memcpy((void *)(ub + 2048), in, 256); memset((void *)out, 0xee, 256);
    bind(prog(1, 20, 0), 0x20); ubo(5, 13, ub + 2048, 256); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run(); same((uint8_t *)out, (uint8_t *)m, 16, "minimum, maximum, or and sum over 32 lanes");
    uint64_t off = a + 58 * MB + 16384 + 192; memset((void *)(off - 192), 0, 1024); memcpy((void *)off, (void *)(ub + 2048), 256); memset((void *)out, 0xee, 256); bind(prog(1, 20, 0), 0x20); ubo(5, 13, off, 256); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run(); same((uint8_t *)out, (uint8_t *)m, 16, "  its numbers at a multiple of 64");
}
// Descriptor sets that are kept (sets.inc, DM_PERF=8): the same 64 draws in 24 frames, their constants at another place every time and their textures in another order; every third frame the textures go and
// others come at the same place, whose views may get the old ones' handles. Off, the same picture
static void fresh_state(const prog_t *dr, uint64_t vb, const tex_t *c) { enum { W = 64 };
    bind(dr, 0x1f); p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 3; va_st st[3] = {{0x16, 0, 0}, {0x25, 8, 0}, {0x03, 12, 0}}; memcpy(va->st, st, 12); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0};
    p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, 64}; handle(OP_BIND_SAMP, 1, 0, 5u << 20); p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = c;
    p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W};
}
// 32 textures that come into being between the draws of one pass, each with its own bytes: every draw shows its own, and the pass goes on (nvn_vk.c up_cb). Then again with bytes the CPU wrote anew
static void fresh_tex(pool_t *P, uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, vb = a + 57 * MB + 16384, ring = a + 59 * MB + 4096; enum { W = 64, T = 32, S = 128 }; static pool_t Q; Q = (pool_t){.mem = g, .size = 64 * MB}; static tex_t t[T]; const prog_t *dr = prog(2, 1, 2); unsigned vk_passes(void), vk_ahead_in_pass(void);
    struct vtx { float x, y; uint8_t c[4]; uint8_t k, pad[3]; } q[4] = {{-1, 1, {255, 255, 255, 0}, 255}, {-1, 0.75f, {255, 255, 255, 0}, 255}, {-0.75f, 0.75f, {255, 255, 255, 0}, 255}, {-0.75f, 1, {255, 255, 255, 0}, 255}}; memcpy((void *)vb, q, sizeof q); static uint8_t px[S * S * 4];
    tex_t c = tex(P, 61 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1); mtl_queue_activate(nvn_new_serial()); unsigned took[2] = {0}, in = vk_ahead_in_pass(); int bad = 0; char s[300]; const char *e = getenv("DM_VK_AHEAD"); int on = !(e && *e == '0');
    for (int f = 0; f < 2; f++) {
        for (int k = 0; k < T; k++) { if (!f) { t[k] = tex(&Q, (int64_t)(26 * MB + (size_t)k * 131072), NVN_TEXTURE_TARGET_2D, 0x25, 0, S, S, 1, 4); mtl_reg_tex(340 + k, &t[k], NULL); } for (int i = 0; i < S * S; i++) { px[i * 4] = (uint8_t)(k * 7); px[i * 4 + 1] = (uint8_t)(255 - k * 5); px[i * 4 + 2] = (uint8_t)(40 + f * 100); px[i * 4 + 3] = 255; } for (unsigned l = 0; l < 4; l++) nvn_swizzle(&t[k].d, l, 0, px, (size_t)(S >> l) * 4, t[k].mem); if (f) mtl_tex_storage_cpu_written(&t[k]); }
        fresh_state(dr, vb, &c); *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}};
        for (int j = 0; j < 64; j++) { uint64_t ub = ring + (uint64_t)j * 256; float o[4] = {0.25f * (float)(j % 8), -0.25f * (float)(j / 8), 0.25f, 0}; memcpy((void *)ub, o, 16); ubo(0, 2, ub, 256); handle(OP_BIND_TEX, 1, 128, 340 + (uint32_t)(j % T)); *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4}; }
        to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, W * W * 4); unsigned n = vk_passes(); run(); took[f] = vk_passes() - n;
        for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { int k = (y / 8 * 8 + x / 8) % T, v[4] = {k * 7, 255 - k * 5, 40 + f * 100, 255}; const uint8_t *p = g + 24 * MB + (y * W + x) * 4; for (int i = 0; i < 4; i++) if (abs(p[i] - v[i]) > 1) bad++; }
    }
    in = vk_ahead_in_pass() - in; snprintf(s, sizeof s, "%d new textures between the draws of a pass: %d wrong bytes, %u passes (%u with bytes written anew), %u of them came while it was open", T, bad, took[0], took[1], in); ok(!bad && in >= T / 2 && (on ? took[0] <= 2 : took[0] > T / 2), s);
    // One submission of two command lists; between them the CPU writes a texture anew that the first has drawn with. Its new bytes must not be copied ahead: the first draw shows the old ones
    size_t at[2]; for (int p = 0; p < 2; p++) {
        if (p) { for (int i = 0; i < S * S; i++) px[i * 4] = 200, px[i * 4 + 1] = 30, px[i * 4 + 2] = 90, px[i * 4 + 3] = 255; for (unsigned l = 0; l < 4; l++) nvn_swizzle(&t[0].d, l, 0, px, (size_t)(S >> l) * 4, t[0].mem); mtl_tex_storage_cpu_written(&t[0]); }
        at[p] = g_at; fresh_state(dr, vb, &c); if (!p) *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}};
        uint64_t ub = ring + (uint64_t)(64 + p) * 256; float o[4] = {0.25f * (float)p, 0, 0.25f, 0}; memcpy((void *)ub, o, 16); ubo(0, 2, ub, 256); handle(OP_BIND_TEX, 1, 128, 340); *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4};
        if (p) to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); rec(OP_END, 0); if (!p) mtl_sub_begin(); mtl_exec(g_rec + at[p]);
    }
    uint64_t fe = mtl_sub_commit(); g_at = 0; if (!mtl_wait(fe, 5000000000ull)) ok(0, "a submission of two lists finished within 5 s");
    const uint8_t *o = g + 24 * MB + (4 * W + 4) * 4, *n = o + 8 * 4; snprintf(s, sizeof s, "a texture written anew between two draws of a submission: the first shows %u %u %u (wanted 0 255 140), the second %u %u %u (200 30 90)", o[0], o[1], o[2], n[0], n[1], n[2]);
    ok(o[0] <= 1 && o[1] >= 254 && abs(o[2] - 140) <= 1 && abs(n[0] - 200) <= 1 && abs(n[1] - 30) <= 1 && abs(n[2] - 90) <= 1, s); mtl_alias_drop_pool(&Q);
}
// Draws whose pipeline is still being made (ahead.inc DM_VK_SKIP_NEW; DM_VK_PIPE_SLOW holds each up): in the picture of the world, once it has stood on the screen for a while, one is left out and there a little later, without
// holding the replay. Everything a game may draw once and keep waits: without a depth, a square picture (the sky that lights a place), the first pictures after a pause (another place), a picture that is small
static void left_out(uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, vb = a + 57 * MB + 16384, ub = a + 59 * MB + 32768; enum { W = 320, H = 180, S = 320 }; unsigned vk_left_out(void); void vk_test_presents(unsigned); const char *e = getenv("DM_VK_SKIP_NEW"), *sl = getenv("DM_VK_PIPE_SLOW"), *th = getenv("DM_VK_PIPE_THREADS"); int on = e && atoi(e) && !(th && *th == '0'), slow = sl ? atoi(sl) : 0; char s[300];
    static pool_t P; P = (pool_t){.mem = g, .size = 64 * MB}; static tex_t c[6], z, t; for (int i = 0; i < 6; i++) c[i] = tex(&P, (int64_t)((28 + (size_t)i) * MB), NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, S, S, 1, 1); z = tex(&P, 35 * MB, NVN_TEXTURE_TARGET_2D, 0x34, NVN_TEXTURE_FLAGS_COMPRESSIBLE, S, S, 1, 1);
    t = tex(&P, 62 * MB + 65536, NVN_TEXTURE_TARGET_2D, 0x25, 0, 4, 4, 1, 1); static uint8_t px[64]; memset(px, 255, 64); nvn_swizzle(&t.d, 0, 0, px, 16, t.mem); mtl_reg_tex(341, &t, NULL); mtl_tex_storage_cpu_written(&t); const prog_t *pr = prog(2, 1, 2);
    struct vtx { float x, y; uint8_t c[4]; uint8_t k, pad[3]; } q[4] = {{-1, 1, {255, 0, 0, 0}, 255}, {-1, -1, {255, 0, 0, 0}, 255}, {1, -1, {255, 0, 0, 0}, 255}, {1, 1, {255, 0, 0, 0}, 255}}; memcpy((void *)vb, q, sizeof q); float o[4] = {0, 0, 0.25f, 0}; memcpy((void *)ub, o, 16);
    // what: targets, a depth, the picture's size, frames of the world's picture before it, a pause then, and whether the draw may be missing at first
    static const struct { const char *t; int n, z, w, h, before, pause, may; } T[9] = {{"in the picture of the world", 1, 1, W, H, 40, 0, 1}, {"without a depth", 1, 0, W, H, 40, 0, 0}, {"a surface of the world", 6, 1, W, H, 40, 0, 1}, {"a square picture", 6, 1, S, S, 40, 0, 0}, {"a square see-through one", 1, 1, S, S, 40, 0, 0},
        {"after a pause", 6, 1, W, H, 40, 9, 0}, {"soon after a pause", 1, 1, W, H, 20, 0, 0}, {"a small picture", 1, 1, 256, 144, 40, 0, 0}, {"a see-through one after a pause", 1, 1, W, H, 40, 9, 0}};
    static const uint8_t DST[9] = {5, 6, 0, 0, 7, 0, 8, 9, 10};
    for (int k = 0; k < 9; k++) { unsigned n0 = 0; int first = -1, last = -1; uint64_t longest = 0;
        for (int f = -T[k].before; f < 2; f++) { int w = f < 0 ? W : T[k].w, h = f < 0 ? H : T[k].h, n = f < 0 ? 6 : T[k].n;
            if (!f) { vk_test_presents((unsigned)T[k].pause); n0 = vk_left_out(); } if (f == 1) usleep((unsigned)(slow + 700) * 1000);   // by then it is there
            mtl_queue_activate(nvn_new_serial()); fresh_state(pr, vb, &c[0]); p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = n; for (int i = 0; i < n; i++) r->color[i] = &c[i]; if (f < 0 || T[k].z) r->depth = &z;
            p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = (float)w; vp->v[0][3] = (float)h; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, w, h};
            blend_st b = {0, 2, f < 0 || !DST[k] ? 4 : DST[k], 2, 2, 1, 1}; p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); memcpy(bs->bytes, &b, sizeof b); bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st cs = {1, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; if (f >= 0 && !DST[k]) cs.blend_en = (uint8_t)(1 << (k == 2 ? 1 : k == 3 ? 2 : 3)); memcpy(bs->bytes, &cs, sizeof cs);
            *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}}; ubo(0, 2, ub, 256); handle(OP_BIND_TEX, 1, 128, 341); *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4};
            if (f >= 0) to_buf(&c[0], 0, 0, w, h, 1, a + 24 * MB, 0); uint64_t t0 = now_ns(); run(); t0 = now_ns() - t0; vk_test_presents(1); if (f < 0) continue; if (t0 > longest) longest = t0;
            int red = g[24 * MB + (size_t)(h / 2 * w + w / 2) * 4] > 250; if (f) last = red; else first = red; }
        unsigned n = vk_left_out() - n0; int out = on && T[k].may; snprintf(s, sizeof s, "a new pipeline, %s: %s at first, %s later, %u left out, %.0f ms at most", T[k].t, first ? "drawn" : "not drawn", last ? "drawn" : "not drawn", n, (double)longest / 1e6);
        ok(last == 1 && (out ? slow ? !first && n == 1 && longest < (uint64_t)slow * 500000 : 1 : first == 1 && !n), s); }
    mtl_alias_drop_pool(&P);
}
// The light a place gets from its sky, as Unreal takes it once, when the place is entered: the sky into a corner of the main picture's targets for each side of a cube, copied to that side, the cube's smaller levels, then nine times:
// the cube times a function into a second cube, its levels in turns with a third down to one pixel, and the sum of the six sides into one pixel of nine, which the CPU reads. Everything in between is drawn once and never again
static float half_of(const uint8_t *p) { uint16_t h; memcpy(&h, p, 2); int e = h >> 10 & 31, m = h & 1023; float v = e ? ldexpf((float)(m | 1024), e - 25) : ldexpf((float)m, -24); return e == 31 ? NAN : h >> 15 ? -v : v; }
static struct { uint64_t ring; uint8_t *g; int n; } SK;
static void sky_quad(const prog_t *p, const tex_t *const *to, int nt, const tex_t *z, int level, int face, int x, int y, int w, int h, float u, float v, const float *k, uint32_t from, int add) {   // from: a texture's number, 0 none; u, v: the corner of it that is shown
    if (g_at > sizeof g_rec * 3 / 4) run();
    uint64_t m = SK.ring + (uint64_t)(SK.n++ % 4096) * 512; float q[16] = {-1, 1, 0, 0, -1, -1, 0, v, 1, -1, u, v, 1, 1, u, 0}, o[4] = {0, 0, 0.25f, 0}; memcpy((void *)m, q, sizeof q); memcpy((void *)(m + 128), o, 16); memcpy((void *)(m + 256), k, 16);
    bind(p, 0x1f); p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 3; va_st at[3] = {{0x16, 0, 0}, {0x16, 8, 0}, {0x03, 12, 0}}; memcpy(va->st, at, 12); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){m, sizeof q};
    ubo(0, 2, m + 128, 64); ubo(1, 0, m + 256, 256); if (from) { handle(OP_BIND_TEX, 1, 128, from); handle(OP_BIND_SAMP, 1, 0, 9u << 20); }
    p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = nt; for (int i = 0; i < nt; i++) { r->color[i] = to[i]; if (face >= 0) { r->has_cview[i] = 1; r->cview[i].set_levels = r->cview[i].set_layers = 1; r->cview[i].base_level = (uint8_t)level; r->cview[i].nlevels = 1; r->cview[i].min_layer = (uint16_t)face; r->cview[i].nlayers = 1; } } r->depth = z;
    p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][0] = (float)x; vp->v[0][1] = (float)y; vp->v[0][2] = (float)w; vp->v[0][3] = (float)h; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){x, y, w, h};
    p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 5; ds_st d = {z != NULL, z && !add, add ? NVN_DEPTH_FUNC_LEQUAL : NVN_DEPTH_FUNC_LESS, 0, 8, 8, 1, 1, 1, 1, 1, 1}; memcpy(bs->bytes, &d, sizeof d); blend_st b = {0, 2, 2, 2, 2, 1, 1}; bs = rec(OP_BIND_STATE, sizeof *bs); memcpy(bs->bytes, &b, sizeof b); bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st cs = {add != 0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &cs, sizeof cs);
    if (z && !add) { *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}}; *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 0}; }
    *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4};
}
static void sky_capture(uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g; enum { W = 512, H = 288, S = 128, L = 8, I = 32, IL = 6 }; const int64_t F = NVN_TEXTURE_FLAGS_COMPRESSIBLE; static pool_t P; P = (pool_t){.mem = g, .size = 64 * MB}; static tex_t c[6], z, sky, irr[2], sum; char s[300]; const int RG = 0x29; void vk_test_presents(unsigned);
    for (int i = 0; i < 6; i++) c[i] = tex(&P, (int64_t)(26 * MB + (size_t)i * MB * 3 / 2), NVN_TEXTURE_TARGET_2D, RG, (int)F, W, H, 1, 1); z = tex(&P, 36 * MB, NVN_TEXTURE_TARGET_2D, 0x34, (int)F, W, H, 1, 1); sky = tex(&P, 38 * MB, NVN_TEXTURE_TARGET_CUBEMAP, RG, 0, S, S, 1, L);
    for (int i = 0; i < 2; i++) irr[i] = tex(&P, (int64_t)((42 + (size_t)i) * MB), NVN_TEXTURE_TARGET_CUBEMAP, RG, 0, I, I, 1, IL); sum = tex(&P, 45 * MB, NVN_TEXTURE_TARGET_2D, RG, 0, 9, 1, 1, 1);
    samp_par sp = {.minf = 5, .magf = 1, .ws = 1, .wt = 1, .wr = 1, .lod_max = 14, .aniso = 1}; mtl_reg_samp(9, &sp); mtl_reg_tex(345, &c[0], NULL); mtl_reg_tex(346, &sky, NULL);
    for (int l = 0; l < L; l++) { view_t v; memset(&v, 0, sizeof v); v.set_levels = 1; v.base_level = (uint8_t)l; v.nlevels = 1; mtl_reg_tex(350 + l, &sky, &v); if (l < IL) for (int i = 0; i < 2; i++) mtl_reg_tex(360 + 10 * i + l, &irr[i], &v); }
    SK.ring = a + 47 * MB; SK.g = g; SK.n = 0; const prog_t *six = prog(2, 1, 42), *pic = prog(2, 1, 40), *side = prog(2, 1, 41), *all = prog(2, 1, 43); const tex_t *cp[6]; for (int i = 0; i < 6; i++) cp[i] = &c[i]; const tex_t *skp = &sky, *sup = &sum;
    mtl_queue_activate(nvn_new_serial());
    for (int turn = 0; turn < 3; turn++) { float lit = turn == 1 ? 3 : 1;   // three places
        for (int f = 0; f < 4; f++) { sky_quad(six, cp, 6, &z, 0, -1, 0, 0, W, H, 1, 1, (float[4]){9, 9, 9, 1}, 0, 0); sky_quad(six, cp, 1, &z, 0, -1, 0, 0, W, H, 1, 1, (float[4]){1, 1, 1, 0}, 0, 1); run(); vk_test_presents(1); }   // the picture of the world in the same targets, whole
        for (int f = 0; f < 6; f++) { float k[4] = {lit * (float)(1 + f), lit * 0.5f * (float)(1 + f), lit * 8, 1};
            sky_quad(six, cp, 6, &z, 0, -1, 0, 0, S, S, 1, 1, k, 0, 0); sky_quad(six, cp, 1, &z, 0, -1, 0, 0, S, S, 1, 1, (float[4]){lit, 0, 0, 0}, 0, 1);   // the sky, a haze added to it
            sky_quad(pic, &skp, 1, NULL, 0, f, 0, 0, S, S, (float)S / W, (float)S / H, (float[4]){1}, 345, 0); run(); }
        for (int l = 1; l < L; l++) { for (int f = 0; f < 6; f++) sky_quad(side, &skp, 1, NULL, l, f, 0, 0, S >> l, S >> l, 1, 1, (float[4]){1, (float)f, 0}, (uint32_t)(350 + l - 1), 0); if (l % 2) run(); }
        for (int n = 0; n < 9; n++) {
            for (int f = 0; f < 6; f++) { const tex_t *t = &irr[0]; sky_quad(side, &t, 1, NULL, 0, f, 0, 0, I, I, 1, 1, (float[4]){0.25f * (float)(n + 1), (float)f, 2}, 346, 0); }
            for (int l = 1; l < IL; l++) for (int f = 0; f < 6; f++) { const tex_t *t = &irr[l & 1]; sky_quad(side, &t, 1, NULL, l, f, 0, 0, I >> l, I >> l, 1, 1, (float[4]){1, (float)f, 0}, (uint32_t)(360 + 10 * (1 - (l & 1)) + l - 1), 0); }
            sky_quad(all, &sup, 1, NULL, 0, -1, n, 0, 1, 1, 1, 1, (float[4]){1, 0, 0}, (uint32_t)(360 + 10 * ((IL - 1) & 1) + IL - 1), 0); run(); }
        to_buf(&sum, 0, 0, 9, 1, 1, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, 9 * 8); run(); int bad = 0; float w0 = 0, h0 = 0;
        for (int n = 0; n < 9; n++) { float want[3] = {27, 10.5f, 48}; for (int k = 0; k < 3; k++) { float h = half_of(g + 24 * MB + 8 * n + 2 * k), w = want[k] * lit * 0.25f * (float)(n + 1); if (!(fabsf(h - w) <= w * 0.01f) && !bad++) { w0 = w; h0 = h; } } }
        snprintf(s, sizeof s, "the light of the sky, place %d: %d of 27 numbers wrong%s", turn + 1, bad, ""); if (bad) snprintf(s + strlen(s), sizeof s - strlen(s), ", the first %.3f, not %.3f", h0, w0); ok(!bad, s); }
    mtl_alias_drop_pool(&P);
}
// Buffer textures of small integers whose size and place change, as Unreal's light grid with dynamic resolution: the memory of the old ones is used again, and one that is still read later stays
static void light_grids(uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096, lo = a + 58 * MB + 16384; enum { K = 12 }; static tex_t t[K][2]; static pool_t Q; Q = (pool_t){.mem = g, .size = 64 * MB}; int vk_wide_count(void), c0 = vk_wide_count(), bad = 0; void vk_test_presents(unsigned); char s[300]; const char *e = getenv("DM_VK_WIDE_KEEP");
    for (int k = 0; k < K + 2; k++) { int j = k < K ? k : 0;   // the last two: the first one again, read alone
        if (k < K) for (int i = 0; i < 2; i++) { t[k][i] = tex(&Q, (int64_t)(28 * MB + (size_t)(k * 5 % K) * MB / 2 + 0x30), NVN_TEXTURE_TARGET_BUFFER, 0x08, i ? 0 : NVN_TEXTURE_FLAGS_IMAGE, 90112 + (uint32_t)(k * 7 % 5) * 24576, 1, 1, 1); }
        for (int i = 0; i < 2; i++) mtl_reg_tex(308 + i, &t[j][i], NULL);
        uint32_t h[4] = {308, 700, 2741 + (uint32_t)j, 0}, h2[4] = {309, 700, 0, 0}; memcpy((void *)(ub + 2304), h, 16); memcpy((void *)(ub + 2560), h2, 16); memset((void *)lo, 0xee, 256);
        if (k < K) { bind(prog(1, 26, 0), 0x20); ubo(5, 13, ub + 2304, 256); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run(); }
        for (int again = 0; again < (k ? 1 : 2); again++) { bind(prog(1, 27, 0), 0x20); ubo(5, 13, ub + 2560, 256); p_bind_buf *lb = rec(OP_BIND_SSBO, sizeof *lb); *lb = (p_bind_buf){5, 0, lo, 1024}; *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run(); if (!k) vk_test_presents(20); }   // the first is read long after it was written: it stays
        const uint32_t *q = (const uint32_t *)lo; for (uint32_t i = 0; i < 16; i++) bad += q[i] != ((2741 + (uint32_t)j) * i + 5 & 0xffff); vk_test_presents(130); }
    int n = vk_wide_count() - c0; snprintf(s, sizeof s, "%d lists of small integers of changing size: %d buffers, %d wrong numbers", K, n, bad); ok(!bad && (e ? n == K : n <= 3), s); mtl_alias_drop_pool(&Q);
    // Small ones at ever new places, as they come in play: used again once they rested, and when the table is full of ones that did not rest long
    static const struct { int n; unsigned rest; const char *t; } R[2] = {{40, 1300, "small lists at new places, each a while after the last"}, {1100, 1, "small lists at new places, more than the table holds"}};
    for (int q = 0; q < 2 && !e; q++) { int c1 = vk_wide_count(); bad = 0; static tex_t u[2]; const prog_t *wr = prog(1, 26, 0), *rd = prog(1, 27, 0);
        for (int k = 0; k < R[q].n; k++) { for (int i = 0; i < 2; i++) { u[i] = tex(&Q, (int64_t)(28 * MB + (size_t)(q * 40 + k) * 16384 + 0x30), NVN_TEXTURE_TARGET_BUFFER, 0x08, i ? 0 : NVN_TEXTURE_FLAGS_IMAGE, 8192, 1, 1, 1); mtl_reg_tex(308 + i, &u[i], NULL); }
            uint32_t m = 3 + 2 * (uint32_t)k, h[4] = {308, 700, m, 0}, h2[4] = {309, 700, 0, 0}; memcpy((void *)(ub + 2304), h, 16); memcpy((void *)(ub + 2560), h2, 16); memset((void *)lo, 0xee, 256);
            bind(wr, 0x20); ubo(5, 13, ub + 2304, 256); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run();
            bind(rd, 0x20); ubo(5, 13, ub + 2560, 256); p_bind_buf *lb = rec(OP_BIND_SSBO, sizeof *lb); *lb = (p_bind_buf){5, 0, lo, 1024}; *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run();
            const uint32_t *x = (const uint32_t *)lo; for (uint32_t i = 0; i < 16; i++) bad += x[i] != (m * i + 5 & 0xffff); vk_test_presents(R[q].rest); }
        n = vk_wide_count(); int vk_wide_no(void), no = vk_wide_no(); snprintf(s, sizeof s, "%s: %d of %d made, %d in the table, %d without one, %d wrong numbers", R[q].t, n - c1, R[q].n, n, no, bad); ok(!bad && !no && (q ? n <= 1024 : n - c1 <= 2), s); }
    mtl_alias_drop_pool(&Q);
}
// Memory blocks that come and go, as the game's do while it streams a level: buffer textures in them are read right, and what named the old ones goes with them
static void views_go(uint8_t *g) {
    const size_t MB = 1 << 20; enum { R = 6, BLK = 65536, F = 400 }; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096; uint8_t *m = mmap(NULL, 2 * R * BLK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); int vk_bufv_count(void), bad = 0, most = 0, c0 = vk_bufv_count(); const prog_t *p = prog(1, 19, 0); void vk_kept(uint64_t *); int dm_perf_any(void); uint64_t s0[5], s1[5]; vk_kept(s0);
    static pool_t Q; Q = (pool_t){.mem = m, .size = 2 * R * BLK}; static tex_t t; memcpy((void *)(ub + 2816), (uint32_t[]){346, 346, 0, 0}, 16);
    for (int k = 0; k < F; k++) { uint8_t *b = m + (size_t)(k * 5 % R) * 2 * BLK; if (k >= R) { mtl_pool_del(b); mtl_guest_released((uintptr_t)b, (uintptr_t)b + BLK); } mtl_pool_add(b, BLK);
        for (int i = 0; i < 4096; i++) { float f = (float)(i + k); memcpy(b + 4 * i, &f, 4); } t = tex(&Q, b - m, NVN_TEXTURE_TARGET_BUFFER, 0x0A, 0, 4096, 1, 1, 1); mtl_reg_tex(346, &t, NULL); uint64_t out = (uintptr_t)b + BLK / 2; memset((void *)out, 0xee, 256);   // what it writes to lies in the block as well: a set that names it
        bind(p, 0x20); ubo(5, 13, ub + 2816, 256); p_bind_buf *sb = rec(OP_BIND_SSBO, sizeof *sb); *sb = (p_bind_buf){5, 0, out, 1024}; *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run();
        for (int i = 0; i < 16; i++) { float f; memcpy(&f, (void *)(out + 4 * (uint64_t)i), 4); bad += f != (float)(i + k); } int n = vk_bufv_count() - c0; if (n > most) most = n; }
    vk_kept(s1); int outs = (int)(s1[3] - s0[3]), want = dm_perf_any() & 8 && !getenv("DM_VK_KEPT") && !getenv("DM_PERF_AB");
    char s[200]; snprintf(s, sizeof s, "buffer textures in %d memory blocks that come and go: %d wrong numbers, %d views at most, %d sets named one that went", F, bad, most, outs); ok(!bad && most <= 80 && (!want || outs >= 200), s); for (int r = 0; r < R; r++) mtl_pool_del(m + (size_t)r * 2 * BLK); mtl_guest_released((uintptr_t)m, (uintptr_t)m + 2 * R * BLK);
}
// What a draw reads of the driver's own segments follows each bind and each draw: they are built again only when something in them changed
static void drv_words(pool_t *P, uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, vb = a + 57 * MB + 16384, ring = a + 59 * MB + 4096; enum { W = 64 }; int bad = 0; void vk_kept(uint64_t *); uint64_t s0[5], s1[5]; vk_kept(s0); const prog_t *dr = prog(2, 1, 32); tex_t c = tex(P, 61 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1);
    struct vtx { float x, y; uint8_t c[4]; uint8_t k, pad[3]; } q[4] = {{-1, 1, {255, 255, 255, 0}, 255}, {-1, 0.75f, {255, 255, 255, 0}, 255}, {-0.75f, 0.75f, {255, 255, 255, 0}, 255}, {-0.75f, 1, {255, 255, 255, 0}, 255}}; memcpy((void *)vb, q, sizeof q);
    bind(dr, 0x1f); p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 3; va_st st[3] = {{0x16, 0, 0}, {0x25, 8, 0}, {0x03, 12, 0}}; memcpy(va->st, st, 12); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0};
    p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof q}; p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c;
    p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W}; *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}};
    int e[64][3], inst = 1, size = 1040, hand = 7; for (int j = 0; j < 64; j++) {   // one of the three changes at a time, or none
        uint64_t ub = ring + (uint64_t)j * 256; float o[4] = {0.25f * (float)(j % 8), -0.25f * (float)(j / 8), 0.25f, 0}; memcpy((void *)ub, o, 16); ubo(0, 2, ub, 256);
        if (!j || j % 4 == 2) { size += 36; p_bind_buf *sb = rec(OP_BIND_SSBO, sizeof *sb); *sb = (p_bind_buf){1, 0, ring, (uint64_t)size}; } if (!j || j % 4 == 3) handle(OP_BIND_TEX, 1, 0, (uint32_t)(hand += 3)); if (j % 4 == 1) inst += j & 4 ? 1024 : 7;
        *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4, .base_instance = inst}; e[j][0] = inst ^ inst >> 10; e[j][1] = size; e[j][2] = hand; if (j % 4 == 3) run(); }   // four draws a submission: with few sets (DM_VK_KEPT) old ones get new content
    to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, W * W * 4); run(); int at = -1;
    for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { int j = y / 8 * 8 + x / 8; const uint8_t *p = g + 24 * MB + (y * W + x) * 4; for (int i = 0; i < 3; i++) if (abs(p[i] - (e[j][i] & 255)) > 1 && !bad++) at = j * 10 + i; }
    int vk_kept_ok(void), tab = vk_kept_ok(); vk_kept(s1); char u[160]; snprintf(u, sizeof u, "the table of kept sets after %d old ones got new content, all dropped %d times", (int)(s1[4] - s0[4]), (int)(s1[2] - s0[2])); int dm_perf_any(void); const char *few = getenv("DM_VK_KEPT"); ok(tab && (!few || atoi(few) > 16 || !(dm_perf_any() & 8) || s1[4] > s0[4]), u);
    char s[160]; snprintf(s, sizeof s, "base instance, storage buffer and handle of 64 draws: %d wrong bytes (first: draw and word %d)", bad, at); ok(!bad, s); mtl_queue_activate(nvn_new_serial());
}
static void kept_sets(pool_t *P, uint8_t *g, uint8_t *w) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, vb = a + 57 * MB + 16384, ring = a + 59 * MB + 4096; enum { W = 64, F0 = 24, F = F0 + 12 }; int bad = 0, at = -1; uint64_t fe = 0;   // the last twelve frames are not waited for, and each has pictures of its own
    static pool_t Q; Q = (pool_t){.mem = g, .size = 64 * MB}; static tex_t t[4]; const prog_t *dr = prog(2, 1, 2);
    struct vtx { float x, y; uint8_t c[4]; uint8_t k, pad[3]; } q[4] = {{-1, 1, {255, 255, 255, 0}, 255}, {-1, 0.75f, {255, 255, 255, 0}, 255}, {-0.75f, 0.75f, {255, 255, 255, 0}, 255}, {-0.75f, 1, {255, 255, 255, 0}, 255}}; memcpy((void *)vb, q, sizeof q);
    void vk_kept(uint64_t *); uint64_t s0[5], s1[5]; vk_kept(s0); tex_t c = tex(P, 61 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1);
    for (int f = 0; f < F; f++) {
        mtl_queue_activate(nvn_new_serial());
        int late = f >= F0, base = late ? f : f / 3 * 3; if (late) for (int i = 0; i < 6; i++) { uint64_t *v = rec(OP_COPY_B2B, 24); v[0] = a + 28 * MB; v[1] = a + 40 * MB; v[2] = 12 * MB; }
        if (f == base) { if (f) mtl_alias_drop_pool(&Q); for (int k = 0; k < 4; k++) { t[k] = tex(&Q, (int64_t)(62 * MB + (size_t)k * 65536), NVN_TEXTURE_TARGET_2D, 0x25, 0, 4u << (base / 3 & 1), 4, 1, 1); mtl_reg_tex(310 + k, &t[k], NULL);
            p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &t[k]; ct->r = (NVNcopyRegion){0, 0, 0, (int)t[k].d.width, 4, 1}; ct->mask = 15; ct->c.f[0] = (float)(f % 28 * 9) / 255; ct->c.f[1] = (float)(k * 80) / 255; ct->c.f[2] = 0.2f; ct->c.f[3] = 1; } }
        bind(dr, 0x1f); p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 3; va_st st[3] = {{0x16, 0, 0}, {0x25, 8, 0}, {0x03, 12, 0}}; memcpy(va->st, st, 12); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0};
        p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof q}; handle(OP_BIND_SAMP, 1, 0, 5u << 20); p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c;
        p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W}; *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}};
        for (int j = 0; j < 64; j++) { uint64_t ub = ring + (uint64_t)(late ? 512 + (f - F0) * 64 + j : (f * 67 + j) % 512) * 256; float o[4] = {0.25f * (float)(j % 8), -0.25f * (float)(j / 8), 0.25f, 0}; memcpy((void *)ub, o, 16); ubo(0, 2, ub, 256); handle(OP_BIND_TEX, 1, 128, 310 + (uint32_t)((j + f) % 4)); *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4}; }
        size_t o = 24 * MB + (late ? (size_t)(1 + f - F0) * W * W * 4 : 0); to_buf(&c, 0, 0, W, W, 1, a + o, 0); memset(g + o, 0xee, W * W * 4); if (late) fe = go(); else run();
        if (late && f == F - 1 && !mtl_wait(fe, 5000000000ull)) ok(0, "twelve submissions finished within 5 s");
        for (int n = !late ? f : f == F - 1 ? F0 : F; n <= f; n++) { const uint8_t *q_ = g + 24 * MB + (n >= F0 ? (size_t)(1 + n - F0) * W * W * 4 : 0); int b = n >= F0 ? n : n / 3 * 3;
            for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { int j = y / 8 * 8 + x / 8, e[4] = {b % 28 * 9, (j + n) % 4 * 80, 51, 255}; const uint8_t *p = q_ + (y * W + x) * 4; for (int i = 0; i < 4; i++) if (abs(p[i] - e[i]) > 1) { if (!bad++) at = n * 100000 + j * 1000 + p[i]; } } }
#ifndef __ANDROID__
        { void dm_perf_frame(uint64_t); dm_perf_frame(0); }   // DM_PERF_AB: on and off in turns
#endif
    }
    (void)w; char s[300]; int vk_kept_ok(void), tab = vk_kept_ok(); vk_kept(s1); for (int i = 0; i < 5; i++) s1[i] -= s0[i]; int dm_perf_any(void), on = dm_perf_any() & 8; snprintf(s, sizeof s, "descriptor sets kept over frames: %d wrong bytes (first %d), %llu found, %llu written, %llu named what went, %llu given new content, all dropped %llu times", bad, at, (unsigned long long)s1[0], (unsigned long long)s1[1], (unsigned long long)s1[3], (unsigned long long)s1[4], (unsigned long long)s1[2]);
    ok(tab, "the table of kept sets holds what is in use and nothing else"); ok(!bad && (getenv("DM_PERF_AB") || (on ? s1[0] > s1[1] && s1[3] >= 20 && (getenv("DM_VK_KEPT") || !s1[2]) : !s1[1])), s);   // in turns the numbers depend on their order mtl_alias_drop_pool(&Q);
}
// Unreal's enlarging step (nvn_vk_draw.inc upscale_load): a picture in the corner of a larger texture, as dynamic resolution leaves it, against the same filter on the CPU; the rest of the texture must not show
static float up_px(const uint8_t *p, int W, int x, int y, int ch) { return p[(y * W + x) * 4 + ch] / 255.0f; }
static float up_bil(const uint8_t *p, int W, int w, int h, float x, float y, int ch) {   // x and y in texels; clamped to the picture's outermost centres
    x = fminf(fmaxf(x, 0.5f), (float)w - 0.5f) - 0.5f; y = fminf(fmaxf(y, 0.5f), (float)h - 0.5f) - 0.5f; int i = (int)x, j = (int)y, i1 = i + 1 < w ? i + 1 : i, j1 = j + 1 < h ? j + 1 : j; float u = x - (float)i, v = y - (float)j;
    return (up_px(p, W, i, j, ch) * (1 - u) + up_px(p, W, i1, j, ch) * u) * (1 - v) + (up_px(p, W, i, j1, ch) * (1 - u) + up_px(p, W, i1, j1, ch) * u) * v;
}
static float up_ref(const uint8_t *p, int W, int w, int h, float x, float y, float sharp) {   // what is added to all three colours
    int i = (int)floorf(x - 0.5f), j = (int)floorf(y - 0.5f); if (i < 1 || j < 1 || i > w - 3 || j > h - 3) return 0; float u = x - 0.5f - (float)i, v = y - 0.5f - (float)j, c = up_bil(p, W, w, h, x, y, 1), dx = 0, dy = 0, len = 0, lo = 1, hi = 0, sum = 0, all = 0;
    for (int k = 0; k < 4; k++) { float q = up_px(p, W, i + (k & 1), j + (k >> 1), 1); lo = fminf(lo, q); hi = fmaxf(hi, q); } if (hi - lo < 2.0f / 255) return 0;
    for (int k = 0; k < 4; k++) { int X = i + (k & 1), Y = j + (k >> 1); float wt = (k & 1 ? u : 1 - u) * (k >> 1 ? v : 1 - v), C = up_px(p, W, X, Y, 1), A[2] = {up_px(p, W, X - 1, Y, 1), up_px(p, W, X, Y - 1, 1)}, B[2] = {up_px(p, W, X + 1, Y, 1), up_px(p, W, X, Y + 1, 1)};
        for (int a = 0; a < 2; a++) { float d = B[a] - A[a], q = fminf(fabsf(d) / fmaxf(fmaxf(fabsf(B[a] - C), fabsf(C - A[a])), 1e-5f), 1); *(a ? &dy : &dx) += d * wt; len += q * q * wt; } }
    float r = dx * dx + dy * dy; if (r < 1 / 32768.0f) dx = 1, dy = 0; else r = 1 / sqrtf(r), dx *= r, dy *= r; len = len * 0.5f * len * 0.5f; float al = 1 + (1 / fmaxf(fabsf(dx), fabsf(dy)) - 1) * len, ac = 1 - 0.5f * len, lob = 0.5f - 0.29f * len;
    for (int Y = -1; Y < 3; Y++) for (int X = -1; X < 3; X++) { if ((X == -1 || X == 2) && (Y == -1 || Y == 2)) continue; float ox = (float)X - u, oy = (float)Y - v, s = (ox * dx + oy * dy) * al, t = (oy * dx - ox * dy) * ac, d = fminf(s * s + t * t, 1 / lob), a = 0.4f * d - 1, b = lob * d - 1, k = (1.5625f * a * a - 0.5625f) * b * b; sum += k * up_px(p, W, i + X, j + Y, 1); all += k; }
    float room = (hi - lo) * 0.05f; return fminf(fmaxf((sum / all - c) * sharp, lo - room - c), hi + room - c);
}
static void up_draw(uint64_t key, samp_par sp, const tex_t *s, const tex_t *d, uint64_t mem, uint8_t *g, int w, int h) {   // the whole of d from the corner w x h of s
    uint64_t a = (uintptr_t)g; int TW = (int)s->d.width, TH = (int)s->d.height, OW = (int)d->d.width, OH = (int)d->d.height; float U = (float)w / (float)TW, V = (float)h / (float)TH, q[16] = {-1, 1, 0, 0, -1, -1, 0, V, 1, -1, U, V, 1, 1, U, 0}, k[8] = {1.0f / (float)TW, 1.0f / (float)TH, 0.5f / (float)TW, 0.5f / (float)TH, ((float)w - 0.5f) / (float)TW, ((float)h - 0.5f) / (float)TH, 0, 0};
    memcpy((void *)mem, q, sizeof q); memset((void *)(mem + 256), 0, 256); memcpy((void *)(mem + 512), k, sizeof k); mtl_queue_activate(nvn_new_serial()); bind(prog(2, 1, key), 0x1f); mtl_reg_samp(9, &sp); mtl_reg_tex(330, s, NULL);
    p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 3; va_st at[3] = {{0x16, 0, 0}, {0x16, 8, 0}, {0x03, 12, 0}}; memcpy(va->st, at, 12); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){mem, sizeof q};
    ubo(0, 2, mem + 256, 256); ubo(1, 0, mem + 512, 256); handle(OP_BIND_TEX, 1, 128, 330); handle(OP_BIND_SAMP, 1, 0, 9u << 20); p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = d; p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = (float)OW; vp->v[0][3] = (float)OH; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1;
    *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, OW, OH}; *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4}; to_buf(d, 0, 0, OW, OH, 1, a + 24 * (1 << 20), 0); run();
}
static float up_truth(float x, float y) { float a = 0.45f + 0.35f * tanhf((x * 0.8f + y * 0.6f - 34) * 2.5f); if (y > 30) a = 0.5f + 0.4f * tanhf(sinf((x * 0.35f - y * 0.94f) * 0.9f) * 4); return x > 70 ? 0.3f + x * 0.001f : a; }   // an edge, slanted bars, a flat wall
static void upscaled(pool_t *P, uint8_t *g) {
    const size_t MB = 1 << 20; enum { TW = 128, TH = 72, w = 101, h = 57, OW = 288, OH = 162 }; static uint8_t px[TW * TH * 4]; const char *e = getenv("DM_VK_UPSCALE"); float sharp = e && *e ? (float)atoi(e) / 100 : 1.4f; char s[300]; unsigned vk_upscale(void);
    for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) { uint8_t *q = px + (y * TW + x) * 4; float t = 0; for (int k = 0; k < 16; k++) t += up_truth((float)x + ((float)(k & 3) + 0.5f) / 4, (float)y + ((float)(k >> 2) + 0.5f) / 4) / 16; int in = x < w && y < h; q[0] = in ? (uint8_t)(t * 200) : 255; q[1] = in ? (uint8_t)(t * 255 + 0.5f) : 255; q[2] = in ? (uint8_t)(x * 2) : 255; q[3] = 255; }
    tex_t t = tex(P, 46 * (int64_t)MB, NVN_TEXTURE_TARGET_2D, 0x25, 0, TW, TH, 1, 1), c = tex(P, 47 * (int64_t)MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, OW, OH, 1, 1); nvn_swizzle(&t.d, 0, 0, px, TW * 4, t.mem); mtl_tex_storage_cpu_written(&t); up_draw(0x5199e5f62b777c76ull, (samp_par){.minf = 1, .magf = 1, .ws = 2, .wt = 2, .wr = 2, .lod_max = 15, .aniso = 1}, &t, &c, (uintptr_t)g + 57 * MB + 40960, g, w, h);
    const uint8_t *o = g + 24 * MB; int off = 0, worst = 0, wx = 0, wy = 0; double plain = 0, real = 0; int n = 0;
    for (int y = 0; y < OH; y++) for (int x = 0; x < OW; x++) { float X = ((float)x + 0.5f) * w / OW, Y = ((float)y + 0.5f) * h / OH, d = sharp > 0 ? up_ref(px, TW, w, h, X, Y, sharp) : 0; for (int k = 0; k < 3; k++) { float want = fminf(fmaxf(up_bil(px, TW, w, h, X, Y, k) + d, 0), 1); int b = abs(o[(y * OW + x) * 4 + k] - (int)(want * 255 + 0.5f)); off += b > 2; if (b > worst) worst = b, wx = x, wy = y; }
        if (X > 2 && Y > 2 && X < 68 && Y < h - 3) { double T = up_truth(X, Y) * 255; real += fabs(o[(y * OW + x) * 4 + 1] - T); plain += fabs(up_bil(px, TW, w, h, X, Y, 1) * 255 - T); n++; } }
    snprintf(s, sizeof s, "the picture enlarged, strength %.2f: %d of %d values off by more than 2, worst %d at %d,%d", sharp, off, OW * OH * 3, worst, wx, wy); ok(off <= OW * OH * 3 / 500 && worst < 12 && vk_upscale() == (unsigned)(sharp * 100 + 0.5f), s);
    snprintf(s, sizeof s, "enlarged edges against the true ones: off by %.2f on average, a plain sample by %.2f", real / n, plain / n); ok(sharp > 0 ? real < plain * 0.8 : fabs(real - plain) < 0.3 * n, s);
}
// A texture whose levels are red, green and blue, drawn at half its size: a surface's sampler (more than one sample along the slope) reads half a level finer (nvn_vk_draw.inc samp_make), every other one as asked
static void levels(pool_t *P, uint8_t *g) {
    const size_t MB = 1 << 20; enum { T = 64, W = 32 }; static uint8_t px[T * T * 4]; const char *e = getenv("DM_VK_LODBIAS"); float bias = e && *e ? (float)atoi(e) / 100 : -0.5f; int many = getenv("DM_VK_ANISO") && atoi(getenv("DM_VK_ANISO")) > 8; char s[300]; void vk_samplers(unsigned *, unsigned *); unsigned a0, s0, a1, s1; vk_samplers(&a0, &s0);
    tex_t t = tex(P, 46 * (int64_t)MB + 262144, NVN_TEXTURE_TARGET_2D, 0x25, 0, T, T, 1, 3), c = tex(P, 47 * (int64_t)MB + 524288, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1);
    for (unsigned l = 0; l < 3; l++) { for (int i = 0; i < T * T; i++) for (int k = 0; k < 4; k++) px[i * 4 + k] = k == (int)l || k == 3 ? 255 : 0; nvn_swizzle(&t.d, l, 0, px, (size_t)(T >> l) * 4, t.mem); } mtl_tex_storage_cpu_written(&t);
    static const struct { samp_par p; float extra; int surface; const char *n; } Q[] = {{{.minf = 5, .magf = 1, .ws = 1, .wt = 1, .wr = 1, .lod_max = 15, .aniso = 1}, 0, 0, "one sample"}, {{.minf = 5, .magf = 1, .ws = 1, .wt = 1, .wr = 1, .lod_max = 15, .aniso = 4}, 0, 1, "a surface"},
        {{.minf = 5, .magf = 1, .ws = 1, .wt = 1, .wr = 1, .lod_max = 15, .lod_bias = 0.75f, .aniso = 4}, 0.75f, 1, "a surface the game blurs"}, {{.minf = 1, .magf = 1, .ws = 1, .wt = 1, .wr = 1, .lod_max = 15, .aniso = 4}, -1, 0, "a surface without levels"}};
    for (int i = 0; i < 4; i++) { up_draw(31, Q[i].p, &t, &c, (uintptr_t)g + 57 * MB + 45056, g, T, T); float l = 1 + Q[i].extra + (Q[i].surface ? bias : 0); int bad = 0, n = (int)l; float lo = l - (float)n, hi = Q[i].p.aniso > 1 ? fminf(1, lo * (many ? 2 : 1.75f)) : lo; const uint8_t *o = g + 24 * MB;   // with anisotropic filtering NVIDIA goes over to the next level 1.75 times as fast as asked, with up to 16 samples twice
        for (int j = 0; j < W * W; j++) { float next = (float)o[j * 4 + n + 1] / 255; bad += abs(o[j * 4 + n] + o[j * 4 + n + 1] - 255) > 6 || next < lo - 0.025f || next > hi + 0.025f; } snprintf(s, sizeof s, "texture levels, %s: level %.2f, %02x%02x%02x, %d wrong", Q[i].n, l, o[2112], o[2113], o[2114], bad); ok(!bad, s); }
    vk_samplers(&a1, &s1); snprintf(s, sizeof s, "%u of %u samplers made for these are for surfaces", s1 - s0, a1 - a0); ok(s1 - s0 == 2 && a1 - a0 == 4, s);
}
static void two_sizes(uint8_t *g) {   // dispatches of other sizes in one submission: each has its own numbers in c0 (shader 4, as draws() has it bound)
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096, out = a + 58 * MB + 16384; static const int D[4][2] = {{1, 1}, {3, 1}, {1, 2}, {2, 3}}; int bad = 0; memset((void *)out, 0xee, 4096);
    for (int k = 0; k < 4; k++) { uint64_t o = out + 1024 * (uint64_t)k; memcpy((void *)(ub + 2048 + 256 * (uint64_t)k), (uint32_t[]){0, 0, (uint32_t)o, (uint32_t)(o >> 32)}, 16); ubo(5, 1, ub + 2048 + 256 * (uint64_t)k, 256); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){D[k][0], D[k][1], 1}; }
    ubo(5, 1, ub + 768, 256); run(); for (int k = 0; k < 4; k++) for (uint32_t x = 0; x < 4; x++) bad += ((uint32_t *)(out + 1024 * (uint64_t)k))[x] != 7000000 + (uint32_t)D[k][0] * 1000 + (uint32_t)D[k][0] * 100 + x;
    char s[160]; snprintf(s, sizeof s, "four dispatches of other sizes in one submission: %d wrong numbers (first %u)", bad, *(uint32_t *)out); ok(!bad, s);
}
static void draws(pool_t *P, uint8_t *g, uint8_t *w) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g; enum { W = 64 };
    tex_t c = tex(P, 52 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), z = tex(P, 53 * MB, NVN_TEXTURE_TARGET_2D, 0x34, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), t = tex(P, 54 * MB, NVN_TEXTURE_TARGET_2D, 0x25, 0, 4, 4, 1, 1), u = tex(P, 55 * MB, NVN_TEXTURE_TARGET_2D, 0x0B, 0, W, W, 1, 1),
        m = tex(P, 56 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_IMAGE, 16, 16, 1, 1);
    uint64_t q0 = nvn_new_serial(); mtl_queue_activate(q0);   // the state starts at its defaults
    samp_par sp = {.minf = 1, .magf = 1, .ws = 7, .wt = 7, .wr = 7, .lod_max = 15, .aniso = 1}; mtl_set_tex_pool_n(1024); mtl_set_samp_pool_n(64); mtl_reg_tex(300, &t, NULL); mtl_reg_samp(5, &sp); mtl_reg_image(301, &m, NULL);
    view_t v; memset(&v, 0, sizeof v); v.set_swizzle = 1; v.swz[0] = 4; v.swz[1] = 3; v.swz[2] = 2; v.swz[3] = 1; mtl_reg_tex(302, &t, &v);   // blue and red change places, alpha 1
    // One corner of the target each, as quads counter-clockwise: upper left; then offsets
    struct vtx { float x, y; uint8_t c[4]; uint8_t k, pad[3]; } q[4] = {{-1, 1, {255, 128, 64, 0}, 200}, {-1, 0, {255, 128, 64, 0}, 200}, {0, 0, {255, 128, 64, 0}, 200}, {0, 1, {255, 128, 64, 0}, 200}}; uint64_t vb = a + 57 * MB + 48, ix = a + 57 * MB + 1024, ub = a + 57 * MB + 4096; memcpy((void *)vb, q, sizeof q);
    memcpy((void *)ix, (uint8_t[]){0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2}, 12); memcpy((void *)(ix + 64), (uint16_t[]){1, 2, 0, 3, 0xffff, 0, 1}, 14); float o0[4] = {0, 0, 0.25f, 0}, o1[4] = {1, -1, 0.25f, 0}; memcpy((void *)ub, o0, 16); memset((void *)(ub + 256), 0, 256);
    const prog_t *dr = prog(2, 1, 2), *di = prog(2, 1, 3); bind(dr, 0x1f); p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 3; va_st at[3] = {{0x16, 0, 0}, {0x25, 8, 0}, {0x03, 12, 0}}; memcpy(va->st, at, 12); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0};
    p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof q}; ubo(0, 2, ub, 256); handle(OP_BIND_TEX, 1, 128, 300); handle(OP_BIND_SAMP, 1, 0, 5u << 20);
    p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &t; ct->r = (NVNcopyRegion){0, 0, 0, 4, 4, 1}; ct->mask = 15; ct->c.f[0] = 1; ct->c.f[1] = 0.5f; ct->c.f[2] = 1; ct->c.f[3] = 1;
    p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z; p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W};
    *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}}; *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 0};
    p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 4; poly_st po = {NVN_FACE_BACK, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0}; memcpy(bs->bytes, &po, sizeof po); bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 5; ds_st dz = {1, 1, NVN_DEPTH_FUNC_LESS, 0, 8, 8, 1, 1, 1, 1, 1, 1}; memcpy(bs->bytes, &dz, sizeof dz);
    *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4}; update(ub, o1, 16); ubo(0, 2, ub, 256); *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 40, 60, 100};
    *(p_draw_idx *)rec(OP_DRAW_IDX, sizeof(p_draw_idx)) = (p_draw_idx){.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .itype = 0, .count = 6, .ibuf = ix}; float o2[4] = {1, 0, 0.25f, 0}; update(ub, o2, 16); *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W};
    *(p_draw_idx *)rec(OP_DRAW_IDX, sizeof(p_draw_idx)) = (p_draw_idx){.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .itype = 0, .count = 6, .ibuf = ix + 6}; float o3[4] = {0, 0, 0.75f, 0}; update(ub, o3, 16);   // clockwise: culled; then one behind the first
    bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 4; po.cull = 0; memcpy(bs->bytes, &po, sizeof po); *(p_draw_idx *)rec(OP_DRAW_IDX, sizeof(p_draw_idx)) = (p_draw_idx){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .itype = 1, .count = 4, .ibuf = ix + 64};
    float o4[4] = {0, -1, 0.75f, 0}; update(ub, o4, 16); *(p_prim_restart *)rec(OP_PRIM_RESTART, sizeof(p_prim_restart)) = (p_prim_restart){1, 0xffff}; blend_st bl = {0, 2, 2, 2, 2, 1, 1}; bs = rec(OP_BIND_STATE, sizeof *bs); memcpy(bs->bytes, &bl, sizeof bl); bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st cs = {1, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &cs, sizeof cs);
    uint32_t *in = (uint32_t *)(ix + 128); memcpy(in, (uint32_t[]){7, 1, 0, 0, 0}, 20); *(p_draw_idx *)rec(OP_DRAW_IDX, sizeof(p_draw_idx)) = (p_draw_idx){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .itype = 1, .ibuf = ix + 64, .ind = ix + 128};
    to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run();
    for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t on[4] = {255, 64, 64, 200}, of[4] = {0, 0, 0, 255}, ad[4] = {255, 64, 64, 255}; const uint8_t *s = x < 32 && y < 32 ? on : x >= 32 && x < 60 && y >= 40 ? on : x < 32 && y >= 32 ? ad : of; memcpy(w + (y * W + x) * 4, s, 4); }
    show(g + 24 * MB, w, W);
    near(g + 24 * MB, w, W * W * 4, "draws: quads, 8 and 16-bit indices, restart, indirect, culling, scissor, depth, blending");
    r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &u; *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {9, 0, 0, 0}}; bind(di, 0x1f); update(ub, o0, 16); *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4}; to_buf(&u, 0, 0, W, W, 1, a + 24 * MB, 0); run();
    for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint32_t s = x < 32 && y < 32 ? 1234567u + (uint32_t)y * 1000 : 9; memcpy(w + (y * W + x) * 4, &s, 4); } same(g + 24 * MB, w, W * W * 4, "an integer render target, rows from the top");
    // Compute: 3 x 2 groups of 4 x 4, then the same from an indirect record; the output starts 20 bytes past a multiple of 64
    const prog_t *c4 = prog(1, 4, 0), *c5 = prog(1, 5, 0), *c6 = prog(1, 6, 0); uint64_t out = a + 58 * MB + 20, raw = a + 59 * MB + 64; uint32_t p13[4] = {300u | 5u << 20, 7000000, 302u, 0}, adr[4] = {0, 0, (uint32_t)out, (uint32_t)(out >> 32)}, gr[3] = {4, 1, 1};
    memcpy((void *)(ix + 256), gr, 12); memcpy((void *)(ub + 512), p13, 16); bind(c4, 0x20); ubo(5, 13, ub + 512, 256); ubo(5, 1, ub + 768, 256); update(ub + 768, adr, 16); handle(OP_BIND_IMG, 5, 0, 301); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){3, 2, 1}; to_buf(&m, 0, 0, 16, 16, 1, a + 24 * MB, 0);
    memset((void *)(out - 20), 0xee, 4096); m.mem[0] = 0; memset(m.mem, 0, m.L.size); run(); { uint32_t e[256]; uint8_t *x = w; for (int y = 0; y < 16; y++) for (int h = 0; h < 16; h++, x += 4) { int in_ = h < 12 && y < 8; e[y * 16 + h] = in_ ? 7000000u + 3000 + 300 + (uint32_t)h : 0xeeeeeeeeu; uint8_t s[4] = {(uint8_t)h, (uint8_t)y, 255, 255}; memset(x, 0, 4); if (in_) memcpy(x, s, 4); }
        same((uint8_t *)out, (uint8_t *)e, sizeof e, "a dispatch: uniform memory as storage, an address in uniform memory, its group counts"); same(g + 24 * MB, w, 1024, "its image"); }
    *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){.ind = ix + 256}; run(); ok(((uint32_t *)out)[15] == 7000000u + 4000 + 400 + 15 && ((uint32_t *)out)[16 * 5 + 2] == 7000000u + 3302, "an indirect dispatch, and the counts the shader sees"); two_sizes(g);
    bind(c5, 0x20); p_bind_buf *sb = rec(OP_BIND_SSBO, sizeof *sb); *sb = (p_bind_buf){5, 0, out, 1024}; *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run(); { uint32_t e = ((uint32_t *)out)[0], f = ((uint32_t *)out)[2]; char s[160]; snprintf(s, sizeof s, "textures picked by index (%08x %08x)", e, f); ok((e & 0xff00ffffu) == 0xff0080ffu || (e & 0xff00ffffu) == 0xff007fffu, s); ok((f >> 24) == 255 && (f & 0xff) == 255, "a swizzled view of one"); }
    tex_t b0 = tex(P, 60 * MB, NVN_TEXTURE_TARGET_BUFFER, 0x0B, 0, 64, 1, 1, 1), b1 = tex(P, 60 * MB + 4096, NVN_TEXTURE_TARGET_BUFFER, 0x0B, 0, 64, 1, 1, 1); mtl_reg_tex(304, &b0, NULL); mtl_reg_tex(305, &b1, NULL); uint32_t bh[4] = {304, 305, 0, 0}; memcpy((void *)(ub + 1280), bh, 16);
    for (uint32_t i = 0; i < 64; i++) ((uint32_t *)(a + 60 * MB))[i] = i + 5, ((uint32_t *)(a + 60 * MB + 4096))[i] = 1; bind(prog(1, 7, 0), 0x20); ubo(5, 13, ub + 1280, 256); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run();
    { uint32_t e[64]; for (uint32_t i = 0; i < 64; i++) e[i] = i < 16 ? (i + 5) * 3 : 1; same((uint8_t *)(a + 60 * MB + 4096), (uint8_t *)e, sizeof e, "buffer textures picked by index"); }
    { uint64_t ca = a + 60 * MB + 16384 + 0x50, aa = a + 60 * MB + 32768 + 0x10; tex_t t0 = tex(P, ca - a, NVN_TEXTURE_TARGET_BUFFER, 0x0B, 0, 2048, 1, 1, 1), t1 = tex(P, aa - a, NVN_TEXTURE_TARGET_BUFFER, 0x0B, 0, 600, 1, 1, 1); mtl_reg_tex(306, &t0, NULL); mtl_reg_tex(307, &t1, NULL);
      uint32_t *cn = (uint32_t *)ca, *ar = (uint32_t *)aa, h[4] = {306, 307, 300, 0}; memset((void *)(a + 60 * MB + 16384), 0, 32768); cn[300] = 5; cn[301] = 0x37960000; cn[302] = 0xfffffff0; cn[303] = 0x7f800001; memcpy((void *)(ub + 1536), h, 16);
      bind(prog(1, 25, 0), 0x20); ubo(5, 13, ub + 1536, 256); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run(); char s[400]; const uint32_t was[4] = {5, 0x37960000, 0xfffffff0, 0x7f800001}; int good = 1;   // small numbers, a float's bits, and two that are no numbers as floats
      for (int i = 0; i < 4; i++) good &= cn[300 + i] == was[i] + 3 && ar[i * 2] == was[i] + 3 && ar[i * 2 + 1] == was[i];
      snprintf(s, sizeof s, "a count of particles in a large buffer at an uneven start (%#x %#x %#x %#x: %#x %#x, %#x %#x, %#x %#x, %#x %#x)", cn[300], cn[301], cn[302], cn[303], ar[0], ar[1], ar[2], ar[3], ar[4], ar[5], ar[6], ar[7]); ok(good, s); }
    { uint64_t la = a + 60 * MB + 49152 + 0x30, lo = a + 58 * MB + 16384; tex_t t2 = tex(P, la - a, NVN_TEXTURE_TARGET_BUFFER, 0x08, NVN_TEXTURE_FLAGS_IMAGE, 4096, 1, 1, 1), t3 = tex(P, la - a, NVN_TEXTURE_TARGET_BUFFER, 0x08, 0, 4096, 1, 1, 1); mtl_reg_tex(308, &t2, NULL); mtl_reg_tex(309, &t3, NULL); uint32_t h[4] = {308, 700, 2741, 0}, h2[4] = {309, 700, 0, 0}; /* the reader knows it under another ID, as in the game */ memcpy((void *)(ub + 2304), h, 16); memcpy((void *)(ub + 2560), h2, 16); memset((void *)la, 0, 8192); memset((void *)lo, 0xee, 256);
      bind(prog(1, 26, 0), 0x20); ubo(5, 13, ub + 2304, 256); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run(); bind(prog(1, 27, 0), 0x20); ubo(5, 13, ub + 2560, 256); p_bind_buf *lb = rec(OP_BIND_SSBO, sizeof *lb); *lb = (p_bind_buf){5, 0, lo, 1024}; *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run();
      const uint32_t *q = (const uint32_t *)lo; int good = 1; char s[400]; for (uint32_t i = 0; i < 16; i++) good &= q[i] == 2741 * i + 5;
      snprintf(s, sizeof s, "16-bit numbers in a buffer texture, written and read as a float's bits (%#x %#x %#x %#x .. %#x; in memory %u %u %u .. %u)", q[0], q[1], q[2], q[3], q[15], ((uint16_t *)la)[700], ((uint16_t *)la)[701], ((uint16_t *)la)[702], ((uint16_t *)la)[715]); ok(good, s); }
    *(uint32_t *)raw = 0x12345678; bind(c6, 0x20); ubo(5, 0, ub + 1024, 256); uint32_t ra[4] = {(uint32_t)raw, (uint32_t)(raw >> 32), 0, 0}; memcpy((void *)(ub + 1024), ra, 16); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){1, 1, 1}; run(); ok(((uint32_t *)raw)[1] == ~0x12345678u, "a raw address through the table of memory blocks");
    slices(P, g, w); clips(P, g, w); inputs(P, g, w); gathered(P, g); rows(P, g, w); kept_sets(P, g, w); drv_words(P, g); fresh_tex(P, g); left_out(g); sky_capture(g); light_grids(g); views_go(g); upscaled(P, g); levels(P, g); if (getenv("DM_VK_TEXBENCH")) tex_bench(g); mtl_queue_activate(q0);   // and the state from before
    tiles(); more(P, g, w, dr, &c, &z);
}
// A picture between each two of the game's (fgen.inc), as the window gets them: a patch that moves over a still ground is halfway in the first of a present's two, where it is in the second; after a cut the first is the new
// picture too. After that presents of another size, for which the game's are shown alone: what follows this test
extern uint8_t *vk_window_peek, *vk_window_peek2; void vk_window_size(uint32_t *w, uint32_t *h);
enum { FW = 640, FH = 360 };
static void fg_scene(uint8_t *o, float at, int other) {   // at: how far the patch has come
    for (int y = 0; y < FH; y++) for (int x = 0; x < FW; x++) { float u = (float)x, v = (float)y, r = 90 + 50 * sinf(u / 11) * cosf(v / 9), k = 100 + 60 * sinf(u / 23 + v / 17); int in = !other && u >= 150 + at && u < 310 + at && y >= 100 && y < 260; if (in) { u -= at; r = 170 + 70 * sinf(u / 5) * sinf(v / 6); k = 60 + 50 * cosf(u / 7 - v / 8); }
        if (other) { r = 40 + 200 * (float)((x / 20 + y / 14) & 1); k = 30; } uint8_t *e = o + 4 * (y * FW + x); e[0] = (uint8_t)r; e[1] = (uint8_t)k; e[2] = (uint8_t)((r + k) / 2); e[3] = 255; }
}
static float fg_off(const uint8_t *win, uint32_t W, uint32_t H, const uint8_t *pic) {   // the mean difference to a picture shown at half its size, as the window has it
    float d = 0; uint32_t y0 = (H - W * FH / FW) / 2; for (int y = 0; y < FH / 2; y++) for (int x = 0; x < FW / 2; x++) for (int c = 0; c < 3; c++) { int m = 0; for (int k = 0; k < 4; k++) m += pic[4 * ((2 * y + (k >> 1)) * FW + 2 * x + (k & 1)) + c]; d += fabsf((float)m / 4 - win[4 * ((y0 + (uint32_t)y) * W + (uint32_t)x) + c]); } return d / (FW * FH / 4 * 3);
}
static void between(pool_t *P, uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, cp; tex_t p = tex(P, 51 * MB, NVN_TEXTURE_TARGET_2D, 0x25, 0, FW, FH, 1, 1); uint8_t *w1 = malloc(3840 * 2160 * 4), *w2 = malloc(3840 * 2160 * 4), *t[4]; char s[200]; for (int i = 0; i < 4; i++) t[i] = malloc(FW * FH * 4); uint32_t W, H;
    for (int k = 0; k < 6; k++) { int cut = k == 5; fg_scene(g + 20 * MB, 20.0f * (float)k, cut); from_buf(&p, 0, FW, FH, 1, a + 20 * MB, 0); run(); fg_scene(t[0], 20.0f * (float)k - 10, 0); fg_scene(t[1], 20.0f * (float)k, 0); fg_scene(t[2], 20.0f * (float)k - 20, 0); fg_scene(t[3], 0, 1);
        vk_window_peek = w1; vk_window_peek2 = k ? w2 : NULL; mtl_present(&p, 0.0333, NULL, 0, &cp); vk_window_size(&W, &H); if (W != FW / 2) { LOG("[vk test] a window %u wide: no pictures between looked at", W); break; }
        if (!k) { ok(fg_off(w1, W, H, t[1]) < 1.5f, "the first present alone"); continue; }
        float h = fg_off(w1, W, H, t[0]), n = fg_off(w1, W, H, t[1]), o = fg_off(w1, W, H, t[2]), own = fg_off(w2, W, H, cut ? t[3] : t[1]);
        if (cut) { snprintf(s, sizeof s, "after a cut the new picture twice (%.2f, %.2f off)", fg_off(w1, W, H, t[3]), own); ok(fg_off(w1, W, H, t[3]) < 1.5f && own < 1.5f, s); }
        else { snprintf(s, sizeof s, "present %d: first the picture halfway (%.2f off; from the one before %.2f, the next %.2f), then its own (%.2f)", k, h, o, n, own); ok(h * 3 < o && h * 3 < n && own < 1.5f, s); LOG("[vk test] %s", s); } }
    for (int i = 0; i < 4; i++) free(t[i]); free(w1); free(w2);
}
// What the CPU and the GPU see of each other's pictures, occlusion queries and the window
uint64_t mtl_upload_bytes(void); int mtl_present_screen_wait_timeout(double period, uint64_t ns, uint64_t *waited);
extern uint8_t *vk_window_peek; void vk_window_size(uint32_t *w, uint32_t *h);
static void counter(uint32_t op, uint64_t at) { uint64_t *v = rec(op, op == OP_RESET_COUNTER ? 8 : 16); v[0] = NVN_COUNTER_TYPE_SAMPLES_PASSED; if (op == OP_REPORT_COUNTER) v[1] = at; }
static void quad(uint64_t ub, float x, float y, float z) { float o[4] = {x, y, z, 0}; update(ub, o, 16); *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_QUADS, .count = 4}; }
// What a pass loads, stores and covers: clears that move on to the next targets, an area that has to grow, a depth only read until it is written, Unreal's clear quad
static void set_ds(int dt, int dw, int st) { p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 5; ds_st d = {(uint8_t)dt, (uint8_t)dw, NVN_DEPTH_FUNC_LESS, (uint8_t)st, 8, 8, 1, 1, 1, 1, 1, 1}; memcpy(bs->bytes, &d, sizeof d); }
static void scis(int x, int y, int w, int h) { *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){x, y, w, h}; }
static void passes(pool_t *P, uint8_t *g, uint8_t *w, const prog_t *dr) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096, rp = a + 58 * MB + 8192; enum { W = 128, H = 64 }; uint64_t *q = (uint64_t *)rp; const prog_t *cq = prog(2, 0x1eee5433e8764fc4ull, 0xb36ed110d92ab978ull);
    tex_t c = tex(P, 48 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), z = tex(P, 49 * MB, NVN_TEXTURE_TARGET_2D, 0x34, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1); bind(dr, 0x1f); memset((void *)rp, 0xee, 64);
    blend_st bl = {0, 2, 1, 2, 1, 1, 1}; p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); memcpy(bs->bytes, &bl, sizeof bl); bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st cs = {0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &cs, sizeof cs);
    p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; scis(0, 0, W, W); set_ds(1, 1, 0);
    p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 1, 0, 1}};
    r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z; *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 0}; quad(ub, 0, 0, 0.25f);   // upper left
    for (int k = 0; k < 2; k++) {   // the second time every pass opens as the first time taught
        to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); set_ds(1, 0, 0); scis(0, 0, H, H); counter(OP_RESET_COUNTER, 0); quad(ub, 0, 0, 0.5f); counter(OP_REPORT_COUNTER, rp); scis(0, 0, W, W); quad(ub, 1, -1, 0.1f);   // hidden, in a small area; then lower right, outside it
        set_ds(1, 1, 0); if (!k) quad(ub, 1, 0, 0.1f); counter(OP_RESET_COUNTER, 0); quad(ub, 1, 0, 0.5f); counter(OP_REPORT_COUNTER, rp + 16); run(); }   // upper right, its depth written: the next is hidden
    to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run(); ok(!q[0] && !q[2], "a depth only read, then written, in passes of different areas");
    for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t on[4] = {255, 64, 64, 200}, of[4] = {0, 255, 0, 255}; memcpy(w + (y * W + x) * 4, x < H && y >= H ? of : on, 4); } near(g + 24 * MB, w, W * W * 4, "a clear moved on to the next targets, and what lies outside a small area");
    // No targets between two passes over the same ones, and clears that wait across that; a clear while there are none does nothing
    r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 1, 1}}; rec(OP_SET_RT, sizeof *r); r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z;
    *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 0}; quad(ub, 0, 0, 0.5f); rec(OP_SET_RT, sizeof *r); *(int32_t *)rec(OP_BARRIER, 8) = 1; *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {1, 1, 1, 1}};
    r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z; quad(ub, 0, 0, 0.75f); quad(ub, 1, -1, 0.1f); rec(OP_SET_RT, sizeof *r); run();   // the second is hidden by the first
    to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run(); for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t on[4] = {255, 64, 64, 200}, of[4] = {0, 0, 255, 255}; memcpy(w + (y * W + x) * 4, (x < H) == (y < H) ? on : of, 4); } near(g + 24 * MB, w, W * W * 4, "no targets between passes over the same ones");
    // The quad: alone, then before the same target with a depth; in a part of the target it stays a draw
    static const float Q[16] = {-1, 1, 0, 1, 1, 1, 0, 1, -1, -1, 0, 1, 1, -1, 0, 1}, C[4] = {0, 0, 1, 1}; uint64_t vb = a + 57 * MB + 8192; memcpy((void *)vb, Q, sizeof Q); memcpy((void *)(ub + 2560), C, 16);
    for (int k = 0; k < 2; k++) {
        r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; bind(cq, 0x1f); ubo(0, 0, ub + 2560, 256); ubo(1, 0, ub + 2560, 256); p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 1; va_st at = {0x2e, 0, 0}; memcpy(va->st, &at, 4);
        p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof Q}; set_ds(0, 0, 0); scis(0, 0, W, W); bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 4; poly_st po = {0, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0}; memcpy(bs->bytes, &po, sizeof po);
        *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4}; if (k) { r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z; vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = H + 0.25f; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4}; }
        to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run(); for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t on[4] = {255, 0, 0, 255}, of[4] = {0, 0, 255, 255}; memcpy(w + (y * W + x) * 4, k && x < H && y < H ? on : of, 4); } near(g + 24 * MB, w, W * W * 4, k ? "a quad over a part of it, drawn after" : "a quad over the whole target is a clear"); }
    // A light's mask: a rectangle of the target cleared alone, then the same target with the depth; and one that waits when other targets come
    for (int k = 0; k < 2; k++) {
        r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 1, 0, 1}}; to_buf(&c, 0, 0, W, W, 1, a + 25 * MB, 0);
        vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][0] = H; vp->v[0][2] = vp->v[0][3] = H; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; static const float MC[4] = {1, 0, 1, 1}; update(ub + 2560, MC, 16); bind(cq, 0x1f);
        *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4}; r = rec(OP_SET_RT, sizeof *r); if (!k) { r->n = 1; r->color[0] = &c; } r->depth = &z; scis(H, 0, 8, 8);
        if (!k) *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4}; scis(0, 0, W, W); to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run();
        int bad = 0; for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { const uint8_t *q4 = g + 24 * MB + (y * W + x) * 4, *b4 = g + 25 * MB + (y * W + x) * 4; int in = x >= H && y < H; static const uint8_t in4[4] = {255, 0, 255, 255}; bad += memcmp(q4, in ? in4 : b4, 4) != 0; } ok(!bad, k ? "a rectangle cleared, then other targets" : "a rectangle cleared, then the same target with a depth"); }
    // The interface's, in pixels through a matrix: over everything, then the right half only, then over everything but half transparent
    typedef struct { float p[4]; uint8_t c[4]; } cv; const prog_t *cp = prog(2, 0x891e8e9093a04dfaull, 0x5603441cee0facd1ull); const float M[20] = {2, 0, 0, 0, 2.0f / W, 0, 0, 0, 0, 2.0f / W, 0, 0, 0, 0, 1, 0, -1, -1, 0, 1}, G[4] = {1, 1, 1, 1}; cv cq4[16];
    for (int k = 0; k < 16; k++) cq4[k] = (cv){{k & 1 ? W : k / 4 == 1 ? H : 0, k & 2 ? W : 0, 0, 1}, {255, (uint8_t)(k / 4 == 1 ? 255 : 0), 128, k / 4 == 2 ? 128 : k / 4 == 3 ? 0 : 255}};
    memcpy((void *)vb, cq4, sizeof cq4); memcpy((void *)(ub + 2560), M, sizeof M); memcpy((void *)(ub + 3072), G, 16);
    for (int k = 0; k < 4; k++) {   // the last: transparent, by its own alpha over nothing kept (the game's clear of a layer)
        r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; bind(cp, 0x1f); ubo(0, 0, ub + 2560, 256); ubo(1, 0, ub + 3072, 256); vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1;
        p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 2; va_st at[2] = {{0x2e, 0, 0}, {0x25, 16, 0}}; memcpy(va->st, at, 8); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){sizeof(cv), 0};
        p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof cq4}; blend_st b2 = k == 3 ? (blend_st){0, 5, 1, 5, 1, 1, 1} : (blend_st){0, 5, 6, 2, 1, 1, 1}; bs = rec(OP_BIND_STATE, sizeof *bs); memcpy(bs->bytes, &b2, sizeof b2); bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st c2 = {1, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &c2, sizeof c2);
        *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .first = 4 * k, .count = 4};
        to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run(); for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t on[4] = {255, (uint8_t)(k && x >= H ? k == 1 ? 255 : 127 : 0), 64, (uint8_t)(k == 2 ? 128 : 255)}; if (k == 3) memset(on, 0, 4); memcpy(w + (y * W + x) * 4, on, 4); }
        near(g + 24 * MB, w, W * W * 4, k ? k > 2 ? "the interface's transparent quad over everything is a clear" : k > 1 ? "the interface's quad, half transparent" : "the interface's quad over a half" : "the interface's quad over everything is a clear"); }
    // Draws over a whole target, without blending: the target is not loaded first (vk_cover.inc; under the test a missed pixel would be magenta). Shades differ, so none is a clear:
    // a quad over everything, then one over the right half (the left half keeps the first's), then one big triangle over everything
    cv cq5[12]; for (int k = 0; k < 8; k++) cq5[k] = (cv){{k & 1 ? W : k / 4 == 1 ? H : 0, k & 2 ? W : 0, 0, 1}, {255, (uint8_t)(k / 4 ? 255 : 0), 128, (uint8_t)(k & 1 ? 254 : 255)}};
    cq5[8] = (cv){{0, 0, 0, 1}, {0, 255, 0, 255}}; cq5[9] = (cv){{2 * W, 0, 0, 1}, {0, 255, 0, 254}}; cq5[10] = (cv){{0, 2 * W, 0, 1}, {0, 255, 0, 255}}; memcpy((void *)vb, cq5, sizeof cq5);
    for (int k = 0; k < 3; k++) {
        r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; bind(cp, 0x1f); ubo(0, 0, ub + 2560, 256); ubo(1, 0, ub + 3072, 256); vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1;
        p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 2; va_st at[2] = {{0x2e, 0, 0}, {0x25, 16, 0}}; memcpy(va->st, at, 8); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){sizeof(cv), 0};
        p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof cq5}; bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st c2 = {0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &c2, sizeof c2);
        *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = k < 2 ? (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .first = 4 * k, .count = 4} : (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .first = 8, .count = 3};
        to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run();
        for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { uint8_t on[4] = {255, (uint8_t)(k == 1 && x >= H ? 255 : 0), 64, 255}; if (k == 2) on[0] = 0, on[1] = 255, on[2] = 0; memcpy(w + (y * W + x) * 4, on, 4); }
        near(g + 24 * MB, w, W * W * 4, k ? k > 1 ? "a big triangle over everything, not loaded" : "a quad over a half: the rest kept" : "a quad over everything, not loaded"); }
    bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; memcpy(bs->bytes, &cs, sizeof cs); bs = rec(OP_BIND_STATE, sizeof *bs); memcpy(bs->bytes, &bl, sizeof bl);
}
// The same clear again and again: left out only while nothing else wrote the picture (clear_again), and then really left out
unsigned vk_clears_left_out(void);
static void recleared(pool_t *P, uint8_t *g, uint8_t *w, const prog_t *dr) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096; enum { W = 64 }; tex_t c = tex(P, 48 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), o = tex(P, 50 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1); bind(dr, 0x1f);
    p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; scis(0, 0, W, W); set_ds(0, 0, 0);
    const char *e = getenv("DM_VK_RECLEAR"); int on = !(e && *e == '1'); static const struct { int what; float col[4]; uint8_t want[4]; const char *t; } T[8] = {{0, {1, 0, 0, 1}, {255, 0, 0, 255}, "a picture cleared"}, {0, {1, 0, 0, 1}, {255, 0, 0, 255}, "the same again"}, {1, {1, 0, 0, 1}, {255, 0, 0, 255}, "the same after a draw"}, {2, {1, 0, 0, 1}, {255, 0, 0, 255}, "after a copy into it"},
        {0, {0, 1, 0, 1}, {0, 255, 0, 255}, "another colour"}, {3, {0, 1, 0, 1}, {0, 255, 0, 255}, "after a texture clear to a third"}, {4, {0, 1, 0, 1}, {0, 255, 0, 255}, "after a clear of a part to a third"}, {5, {0, 1, 0, 1}, {0, 255, 0, 255}, "after a draw in a pass of its own"}};
    memset(g + 26 * MB, 0x33, W * W * 4);
    for (int k = 0; k < 8; k++) {
        { p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; p_clear_color *cc = rec(OP_CLEAR_COLOR, sizeof *cc); *cc = (p_clear_color){0, 15, {0}}; memcpy(cc->rgba, T[k == 4 ? 0 : k].col, 16); r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &o; quad(ub, 0, 0, 0.25f); run(); }   // clear already, but for what comes now
        if (T[k].what == 5) { p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; quad(ub, 0, 0, 0.25f); r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &o; quad(ub, 0, 0, 0.25f); }
        else if (T[k].what == 1) { p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; quad(ub, 0, 0, 0.25f); } else if (T[k].what == 2) from_buf(&c, 0, W, W, 1, a + 26 * MB, 0);
        else if (T[k].what == 3) { p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &c; ct->r = (NVNcopyRegion){0, 0, 0, W, W, 1}; ct->mask = 15; ct->c.f[2] = 1; }
        else if (T[k].what == 4) { p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; scis(4, 4, 20, 20); *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 1, 1}}; r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &o; scis(0, 0, W, W); quad(ub, 0, 0, 0.25f); }
        p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; p_clear_color *cc = rec(OP_CLEAR_COLOR, sizeof *cc); *cc = (p_clear_color){0, 15, {0}}; memcpy(cc->rgba, T[k].col, 16); r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &o; quad(ub, 0, 0, 0.25f);
        to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, W * W * 4); unsigned was = vk_clears_left_out(); run(); for (int i = 0; i < W * W; i++) memcpy(w + 4 * i, T[k].want, 4); near(g + 24 * MB, w, W * W * 4, T[k].t);
        unsigned out = vk_clears_left_out() - was, due = !T[k].what && k != 4 && on; char s[96]; snprintf(s, sizeof s, "  clears left out: %u, due %u", out, due); ok(out == due, s); }
    // A larger picture cleared beside a smaller one, which bounds the pass: its rest is not clear, so the same clear of it alone must be done. Then once more: left out
    tex_t b = tex(P, 52 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, 2 * W, 2 * W, 1, 1); p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &b; ct->r = (NVNcopyRegion){0, 0, 0, 2 * W, 2 * W, 1}; ct->mask = 15; ct->c.f[2] = 1;
    unsigned was = vk_clears_left_out(); for (int k = 0; k < 3; k++) { p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = k ? 1 : 2; r->color[0] = &b; if (!k) r->color[1] = &c; if (k) scis(0, 0, 2 * W, 2 * W); *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {1, 0, 0, 1}};
        r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &o; scis(0, 0, W, W); quad(ub, 0, 0, 0.25f); }
    to_buf(&b, 0, 0, 2 * W, 2 * W, 1, a + 24 * MB, 0); run(); for (int i = 0; i < 4 * W * W; i++) memcpy(w + 4 * i, (uint8_t[]){255, 0, 0, 255}, 4); near(g + 24 * MB, w, 4 * W * W * 4, "a clear beside a smaller target, then alone"); ok(vk_clears_left_out() - was == (unsigned)on, "  and once more: left out");
    // A target the game discards beside a cleared one, then a copy into it: a skipped clear must not leave the discard behind for the pass after the copy
    for (int k = 0; k < 2; k++) { p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 2; r->color[0] = &o; r->color[1] = &c; *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){1, 15, {1, 0, 0, 1}}; *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 0x100, {0}};
        from_buf(&o, 0, W, W, 1, a + 26 * MB, 0); }
    scis(4, 4, 8, 8); quad(ub, 0, 0, 0.25f); scis(0, 0, W, W);   // the same two targets still
    to_buf(&o, 0, 0, W, W, 1, a + 24 * MB, 0); run(); int bad = 0; for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) if (x < 4 || y < 4 || x >= 12 || y >= 12) bad += *(uint32_t *)(g + 24 * MB + 4 * (y * W + x)) != 0x33333333u;
    ok(!bad, "a discard beside a clear that is left out, then a copy");
}
// Draw state left out as already set (dy_new): what makes it unknown again. 1: a pipeline with depth test and write built in between two that have them dynamic; 2: a command list used anew after others without draws;
// 3, in gathered(): gathered draws run inside the list between two of its own. Each was caught with its reset taken out (2026-12-22): 1 by the picture, 2 and 3 by the validation layer
static void restated(pool_t *P, uint8_t *g, uint8_t *w, const prog_t *dr) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096; enum { W = 64 }; static const uint8_t ON[4] = {255, 64, 64, 200}, OF[4] = {0, 255, 0, 255};
    tex_t c = tex(P, 48 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), z = tex(P, 49 * MB, NVN_TEXTURE_TARGET_2D, 0x34, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1); bind(dr, 0x1f);
    p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 3; va_st at[3] = {{0x16, 0, 0}, {0x25, 8, 0}, {0x03, 12, 0}}; memcpy(va->st, at, 12); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0};
    p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){a + 57 * MB + 48, 64}; ubo(0, 2, ub, 256);   // as draws() has them: passes() left its own
    p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; scis(0, 0, W, W);
#define MASK(m) do { p_bind_state *b_ = rec(OP_BIND_STATE, sizeof *b_); b_->kind = 2; uint32_t m_ = (m); memcpy(b_->bytes, &m_, 4); } while (0)
#define GREEN() (*(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 1, 0, 1}})
    p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z; GREEN(); *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 0};
    set_ds(1, 1, 0); quad(ub, 0, 0, 0.25f); MASK(0); quad(ub, 1, 0, 0.25f); set_ds(0, 0, 0); quad(ub, 0, -1, 0.25f); MASK(~0u); set_ds(1, 1, 0); quad(ub, 1, 0, 0.5f); quad(ub, 1, -1, 0.5f);   // drawn; its depth alone; nothing at all; hidden by the second; drawn
    to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run(); for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) memcpy(w + (y * W + x) * 4, (x < W / 2) == (y < W / 2) ? ON : OF, 4); near(g + 24 * MB, w, W * W * 4, "depth test built in, then dynamic again");
    int bad = 0; for (int gap = 0; gap < 49; gap += gap == 25 ? 20 : 1) {   // 23 and 47: the same list of the 24 (NSUB)
        for (int i = 0; i < gap; i++) { to_buf(&c, 0, 0, W, W, 1, a + 25 * MB, 0); run(); }
        r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z; GREEN(); *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 0}; quad(ub, 0, 0, 0.25f); quad(ub, 1, -1, 0.25f); to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run();
        for (size_t i = 0; i < W * W * 4; i++) bad += abs(g[24 * MB + i] - w[i]) > 1; }
    ok(!bad, "a command list used again after others without draws");
#undef MASK
#undef GREEN
}
// What stays set from draw to draw (dy_new, the push constants, streams bound together, the first index in place of an index buffer's offset, sets kept): draws that each change a few things at random, in one submission and
// then each in a submission of its own, where nothing is left from the one before, give the same picture; and so without waiting for any, behind work that keeps the GPU busy, where nothing in use may be written again
static void faces(pool_t *P, uint8_t *g, uint8_t *w, const prog_t *dr) {   // stencil state that differs between front and back faces: on the left a quad that faces the viewer, on the right one that does not
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096, ib = a + 57 * MB + 262144; enum { W = 64 }; static const uint16_t I[2][6] = {{0, 1, 2, 0, 2, 3}, {0, 2, 1, 0, 3, 2}}; static const uint8_t ON[4] = {255, 64, 64, 200}, OF[4] = {0, 255, 0, 255}; memcpy((void *)ib, I, sizeof I);
    enum { AL = NVN_DEPTH_FUNC_ALWAYS, EQ = NVN_DEPTH_FUNC_EQUAL, RE = NVN_STENCIL_OP_REPLACE, IN = NVN_STENCIL_OP_INCR, KE = NVN_STENCIL_OP_KEEP }; static const struct { uint8_t sf, zp[2], vm[2], wm[2], ref[2], show; } T[5] = {   // front and back; show: seen where the test passes
        {AL, {RE, IN}, {255, 255}, {255, 255}, {5, 9}, 0}, {EQ, {KE, KE}, {255, 255}, {255, 255}, {5, 1}, 1}, {EQ, {KE, KE}, {15, 1}, {255, 255}, {0x15, 0x13}, 1}, {AL, {RE, RE}, {255, 255}, {0x0f, 0xf0}, {255, 255}, 0}, {EQ, {KE, KE}, {255, 255}, {255, 255}, {0x0f, 0xf1}, 1}};
    tex_t c = tex(P, 48 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), z = tex(P, 49 * MB, NVN_TEXTURE_TARGET_2D, 0x35, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1); p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z; *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 255};
    for (int k = 0; k < 5; k++) { *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 1, 0, 1}}; p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 5; ds_st d = {0, 0, AL, 1, T[k].sf, T[k].sf, KE, KE, T[k].zp[0], KE, KE, T[k].zp[1]}; memcpy(bs->bytes, &d, sizeof d);
        for (int q = 0; q < 3; q++) for (int f = 0; f < 2; f++) { int x = (q == 0 ? T[k].vm : q == 1 ? T[k].wm : T[k].ref)[f]; *(p_stencil *)rec(OP_STENCIL, sizeof(p_stencil)) = (p_stencil){.face = 1 + f, .value_mask = x, .mask = x, .ref = x, .which = q}; }
        for (int f = 0; f < 2; f++) for (int y = 0; y < 2; y++) { float o[4] = {(float)f, (float)-y, 0.25f, 0}; update(ub, o, 16); *(p_draw_idx *)rec(OP_DRAW_IDX, sizeof(p_draw_idx)) = (p_draw_idx){.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .itype = 1, .count = 6, .instances = 1, .ibuf = ib + 12 * (uint64_t)f}; }
        if (T[k].show) { to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, W * W * 4); run(); for (int i = 0; i < W * W; i++) memcpy(w + i * 4, ON, 4); char q[100]; snprintf(q, sizeof q, "stencil state of front and back faces, %d", k); near(g + 24 * MB, w, W * W * 4, q); } }
    (void)dr; (void)OF; p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 5; ds_st d = {0, 0, NVN_DEPTH_FUNC_LESS, 0, 8, 8, 1, 1, 1, 1, 1, 1}; memcpy(bs->bytes, &d, sizeof d); for (int q = 0; q < 3; q++) *(p_stencil *)rec(OP_STENCIL, sizeof(p_stencil)) = (p_stencil){.face = 3, .value_mask = 255, .mask = 255, .ref = 0, .which = q}; run();
}
// Whole numbers read and written as the translator does, through floats (whole.inc): the stencil on a channel other than the first, a volume of four small numbers, the same written by a compute shader and read back
unsigned vk_wholes(int i);
static void whole(pool_t *P, uint8_t *g, uint8_t *w) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096, vb = a + 57 * MB + 8192, hb = a + 57 * MB + 12288; enum { W = 16, H3 = 2 }; static const float Q[16] = {-1, 1, 0, 1, -1, -1, 0, 0, 1, 1, 1, 1, 1, -1, 1, 0}; memcpy((void *)vb, Q, sizeof Q);
    tex_t c = tex(P, 48 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), z = tex(P, 49 * MB, NVN_TEXTURE_TARGET_2D, 0x35, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), v = tex(P, 50 * MB, NVN_TEXTURE_TARGET_3D, 0x27, 0, W, W, H3, 1), o = tex(P, 51 * MB, NVN_TEXTURE_TARGET_3D, 0x27, NVN_TEXTURE_FLAGS_IMAGE, W, W, H3, 1); static view_t sv; sv.set_dsmode = 1; sv.dsmode = 1;
    mtl_reg_tex(340, &z, &sv); mtl_reg_tex(341, &v, NULL); mtl_reg_tex(342, &o, NULL); uint32_t *h = (uint32_t *)hb; h[0] = 340; h[64] = 341; h[128] = 342; h[192] = 341; h[193] = 342; h[194] = 0x010203;
    uint8_t *s = g + 26 * MB; for (int i = 0; i < W * W * H3; i++) { s[4 * i] = (uint8_t)(i & 63); s[4 * i + 1] = (uint8_t)(i >> 3 & 63); s[4 * i + 2] = (uint8_t)(i % 7); s[4 * i + 3] = (uint8_t)(1 << (i & 3)); } mtl_queue_activate(nvn_new_serial()); from_buf(&v, 0, W, W, H3, a + 26 * MB, 0); run();
    bind(prog(1, 12, 0), 1); p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 1; { va_st s1 = {0x16, 0, 0}; memcpy(va->st, &s1, 4); } p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){16, 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof Q}; ubo(0, 0, ub, 256);
    p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)rec(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, W, W}; { p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st cs = {3, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &cs, sizeof cs); }
    p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z; *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0x35, 255};
    for (int k = 0; k < 3; k++) {   // the stencil 0x35: channels 3 ^ 1 and the low bits 5; the volume's second slice; that slice with a number added, as written by the dispatch
        if (k == 2) { rec(OP_SET_RT, sizeof(p_set_rt)); bind(prog(1, 46, 0), 32); ubo(5, 13, hb + 768, 256); *(p_dispatch *)rec(OP_DISPATCH, sizeof(p_dispatch)) = (p_dispatch){W / 4, W / 4, H3 / 2}; }
        r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; bind(prog(1, k ? 45 : 44, 0), 2); ubo(1, 13, hb + 256 * (uint64_t)k, 256); *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .count = 4, .instances = 1}; to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, W * W * 4); run();
        for (int i = 0; i < W * W; i++) { uint8_t *q = w + 4 * i, *x = s + 4 * (W * W + i); int n = x[0] + (x[1] << 8) + x[2] * 65536 + (k == 2 ? 0x010203 : 0); if (!k) q[0] = 2, q[1] = 5, q[2] = 0, q[3] = 255; else q[0] = (uint8_t)n, q[1] = (uint8_t)(n >> 8), q[2] = (uint8_t)(n >> 16), q[3] = (uint8_t)(255.0f / x[3] + 0.5f); }
        near(g + 24 * MB, w, W * W * 4, !k ? "the stencil, read as whole numbers on the second channel" : k == 1 ? "a volume of whole numbers, read through floats" : "one written through floats by a compute shader"); }
    for (int i = 0; i < 3; i++) mtl_reg_tex(340 + i, NULL, NULL);
    const char *e = getenv("DM_VK_NUMS"); if (!(e && *e == '0')) ok(vk_wholes(0) == 3 && vk_wholes(1) == 3 && vk_wholes(2) == 1, "three shaders read whole numbers, one of them writes some: a desktop GPU hands bits on either way");
}
static void hashes(void) {   // the 128 bits a kept set is found by: every bit of every word counts, and the shader
    void vk_nh128(const void *, uint32_t, uint64_t, uint64_t *); uint64_t d[24], h[2], q[2]; int bad = 0; noise((uint8_t *)d, sizeof d, 3); for (uint32_t n = 1; n <= 24; n++) { vk_nh128(d, n, 1, h); vk_nh128(d, n, 2, q); bad += h[0] == q[0] && h[1] == q[1]; for (uint32_t b = 0; b < n * 64; b++) { d[b >> 6] ^= 1ull << (b & 63); vk_nh128(d, n, 1, q); d[b >> 6] ^= 1ull << (b & 63); bad += h[0] == q[0] && h[1] == q[1]; } }
    ok(!bad, "each bit of what a set names changes the number it is found by");
}
static void mixed(pool_t *P, uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, vb = a + 57 * MB + 65536, ib = a + 57 * MB + 262144, ring = a + 59 * MB + 4096, tb = a + 62 * MB + 131072; enum { W = 64, N = 72, SEEDS = 10, NV = 1024 }; const prog_t *pr[5] = {prog(1, 1, 0), prog(1, 17, 0), prog(1, 11, 0), prog(1, 18, 0), prog(1, 32, 0)}; static uint8_t pic[3][W * W * 4]; int seen = 0;
    noise((uint8_t *)vb, 3 * NV * 16, 5); float *v = (float *)vb; for (int i = 0; i < NV * 2; i++) v[i] = (float)((int)(((uint32_t *)v)[i] >> 8 & 255) - 128) / 100.0f; uint16_t *ix = (uint16_t *)ib; uint32_t sd = 77; for (int i = 0; i < 8192; i++) { sd = sd * 1664525 + 1013904223; ix[i] = (uint16_t)(sd >> 25); } uint32_t *iw = (uint32_t *)(ib + 16384); for (int i = 0; i < 4096; i++) { sd = sd * 1664525 + 1013904223; iw[i] = sd >> 24; }
    noise((uint8_t *)tb, 65536, 9); for (int i = 0; i < 8192; i++) ((float *)tb)[i] = (float)((int)(((uint32_t *)tb)[i] >> 8 & 255) - 128) / 100.0f; static tex_t t[12]; for (int i = 0; i < 12; i++) { t[i] = tex(P, (int64_t)(tb - a) + 64 * i * 5 + 8 * i + (i >= 8 ? 32768 - 80000 : 0), NVN_TEXTURE_TARGET_BUFFER, i < 4 ? 0x16 : i < 8 ? 0x25 : 0x0A, 0, i < 8 ? 256 : 20004, 1, 1, 1); mtl_reg_tex(320 + i, &t[i], NULL); }   // each starts somewhere else in its 64 bytes
    for (int seed = 0; seed < SEEDS; seed++) for (int own = 0; own < 3; own++) {
        uint32_t r = (uint32_t)seed * 7919 + 3; tex_t c = tex(P, 61 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), z = tex(P, 61 * MB + 256 * 1024, NVN_TEXTURE_TARGET_2D, 0x35, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1);
#define R(n) (((r = r * 1664525 + 1013904223) >> 12) % (uint32_t)(n))
        mtl_queue_activate(nvn_new_serial()); if (own == 2) for (int i = 0; i < 6; i++) { uint64_t *q = rec(OP_COPY_B2B, 24); q[0] = a + 28 * MB; q[1] = a + 40 * MB; q[2] = 12 * MB; }
        p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 3; va_st at[3] = {{0x16, 0, 0}, {0x25, 0, 1}, {0x03, 0, 2}}; memcpy(va->st, at, 12); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 3; vs->st[0] = (vs_st){8, 0}; vs->st[1] = (vs_st){4, 0}; vs->st[2] = (vs_st){4, 0};
        p_set_rt *rt = rec(OP_SET_RT, sizeof *rt); rt->n = 1; rt->color[0] = &c; rt->depth = &z; p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; scis(0, 0, W, W);
        *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}}; *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 255}; uint32_t hv[2][2] = {{320, 324}, {328, 0}}; int vsn = 0, psn = 2; ds_st ds = {1, 1, NVN_DEPTH_FUNC_LESS, 0, 8, 8, 1, 1, 1, 1, 1, 1};
        for (int j = 0; j < N; j++) { uint64_t ub = ring + (uint64_t)j * 1024; int all = !j;
            if (all || !R(3)) { vsn = (int)R(2); bind(pr[vsn], 1); } if (all || !R(3)) { psn = 2 + (int)R(3); bind(pr[psn], 2); }
            for (int k = 0; k < 3; k++) if (all || !R(2)) *(p_bind_vbuf1 *)rec(OP_BIND_VBUF1, sizeof(p_bind_vbuf1)) = (p_bind_vbuf1){(uint32_t)k, 4096, vb + (k ? 8192 + 4096 * (uint64_t)(k - 1) : 0) + 64 * (uint64_t)R(32)};
            if (all || !R(4)) { ds.dt = R(4) != 0; ds.dw = R(2) != 0; ds.df = 1 + R(8); } if (all || !R(4)) ds.st = R(2) != 0; if (all || !R(4)) { ds.sf_f = 1 + R(8); ds.sf_b = R(2) ? ds.sf_f : 1 + R(8); } if (all || !R(4)) { ds.fail_f = 1 + R(8); ds.zfail_f = 1 + R(8); ds.zpass_f = 1 + R(8); if (R(2)) ds.fail_b = ds.fail_f, ds.zfail_b = ds.zfail_f, ds.zpass_b = ds.zpass_f; else ds.fail_b = 1 + R(8), ds.zfail_b = 1 + R(8), ds.zpass_b = 1 + R(8); }
            { p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 5; memcpy(bs->bytes, &ds, sizeof ds); }
            for (int w = 0; w < 3; w++) if (all || !R(4)) { int f = all || R(2) ? 3 : 1 + (int)R(2), x = w == 1 ? 255 : (int)R(256); *(p_stencil *)rec(OP_STENCIL, sizeof(p_stencil)) = (p_stencil){.face = f, .value_mask = x, .mask = x, .ref = x, .which = w}; }
            if (all || !R(5)) { p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 4; poly_st po = {NVN_FACE_NONE, R(2), NVN_POLYGON_MODE_FILL, R(2) ? NVN_POLYGON_OFFSET_ENABLE_FILL : 0}; memcpy(bs->bytes, &po, sizeof po); } if (all || !R(4)) *(p_poly_offset *)rec(OP_POLY_OFFSET, sizeof(p_poly_offset)) = (p_poly_offset){(float)R(3), (float)R(5) * 1000, 0};
            float o[4] = {0, 0, (float)R(8) / 8, 0}; memcpy((void *)ub, o, 16); ubo(0, 2, ub, 256); if (!R(2)) hv[0][0] = 320 + R(4); if (!R(2)) hv[0][1] = 324 + R(4); if (!R(3)) hv[1][0] = 328 + R(4); memcpy((void *)(ub + 256), hv[0], 8); memcpy((void *)(ub + 512), hv[1], 8); ubo(0, 13, ub + 256, 256); ubo(1, 13, ub + 512, 256);
            if (all || !R(4)) { p_bind_buf *sb = rec(OP_BIND_SSBO, sizeof *sb); *sb = (p_bind_buf){1, 0, ring, 1024 + 4 * (uint64_t)R(200)}; }
            int kind = (int)R(4), first = (int)R(60) * 2, inst = 1024 * (int)R(4) + (int)R(3); if (kind == 3) *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .first = first, .count = 6, .base_instance = inst, .instances = 1};
            else *(p_draw_idx *)rec(OP_DRAW_IDX, sizeof(p_draw_idx)) = (p_draw_idx){.prim = R(2) ? NVN_DRAW_PRIMITIVE_TRIANGLES : NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .itype = kind, .count = 6, .base_vertex = (int)R(16), .base_instance = inst, .instances = 1, .ibuf = kind == 2 ? ib + 16384 + 4 * (uint64_t)R(3000) : ib + (uint64_t)R(3000) * (kind ? 2 : 1)};
            if (own == 1) run(); if (own == 2) go(); }
#undef R
        to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); memset(g + 24 * MB, 0xee, W * W * 4); run(); memcpy(pic[own], g + 24 * MB, W * W * 4); int d = 0;
        for (int i = 0; i < W * W; i++) { d += memcmp(pic[0] + 4 * i, pic[own] + 4 * i, 4) != 0; seen += !own && memcmp(pic[0] + 4 * i, (uint8_t[]){0, 0, 0, 255}, 4); }
        if (d) { char q[160]; snprintf(q, sizeof q, "72 draws that change a few things each, seed %d: %d pixels are others than %s", seed, d, own == 1 ? "one by one" : "in submissions not waited for"); ok(0, q); }
    }
    char q[120]; snprintf(q, sizeof q, "%d times 72 draws, state left from draw to draw, as one by one (%d pixels drawn)", SEEDS, seen); ok(seen > SEEDS * W * W / 8, q); mtl_queue_activate(nvn_new_serial());
}
// Dynamic resolution: draws through a viewport smaller than the target (vp_area). The pass covers that part alone, is not loaded where the first draw covers it, keeps what lies outside, and grows for a draw that needs more
unsigned vk_areas(void), vk_covered_parts(void);
static void parts(pool_t *P, uint8_t *g, uint8_t *w) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096, vb = a + 57 * MB + 8192; enum { W = 128, H = 64 }; const prog_t *cp = prog(2, 0x891e8e9093a04dfaull, 0x5603441cee0facd1ull); const char *e = getenv("DM_VK_VPAREA"); int on = !(e && *e == '0') && !getenv("DM_VK_WHOLE"); e = getenv("DM_VK_COVER"); int cov = on && !(e && *e == '0');
    tex_t c = tex(P, 48 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1); const float M[20] = {2, 0, 0, 0, 2.0f / W, 0, 0, 0, 0, 2.0f / W, 0, 0, 0, 0, 1, 0, -1, -1, 0, 1}, G[4] = {1, 1, 1, 1}; typedef struct { float p[4]; uint8_t c[4]; } cv; cv q[8];
    for (int k = 0; k < 8; k++) q[k] = (cv){{k & 1 ? W : k / 4 ? H : 0, k & 2 ? W : 0, 0, 1}, {255, (uint8_t)(k / 4 ? 255 : 0), 0, (uint8_t)(k & 1 ? 254 : 255)}}; memcpy((void *)vb, q, sizeof q); memcpy((void *)(ub + 2560), M, sizeof M); memcpy((void *)(ub + 3072), G, 16);
    static const struct { int x, y, w, h, sc, half, more, area, cov; const char *what; } T[] = {{0, 0, H, H, 0, 0, 0, 1, 1, "a quad over a small viewport"}, {0, 0, H, H, 0, 1, 0, 1, 0, "a quad over half of a small viewport"}, {13, 9, 37, 41, 0, 0, 0, 1, 1, "a small viewport of odd size, off the corner"},
        {0, 0, H, H, 1, 0, 0, 1, 0, "a small viewport and a smaller scissor"}, {0, 0, 120, 120, 0, 0, 0, 0, 0, "a viewport nearly as large as the target"}, {-10, -10, 60, 60, 0, 0, 0, 1, 0, "a viewport over the edge"}, {0, 0, H, H, 0, 0, 1, 1, 1, "a small viewport, then a draw over the whole target"}, {0, 0, H, H, 0, 0, 1, 0, 0, "the same again, opened whole"}};
    for (int k = 0; k < 8; k++) {
        noise(g + 24 * MB, W * W * 4, 77u + (unsigned)k); memcpy(w, g + 24 * MB, W * W * 4); from_buf(&c, 0, W, W, 1, a + 24 * MB, 0); p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; bind(cp, 0x1f); ubo(0, 0, ub + 2560, 256); ubo(1, 0, ub + 3072, 256); set_ds(0, 0, 0);
        p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 2; va_st at[2] = {{0x2e, 0, 0}, {0x25, 16, 0}}; memcpy(va->st, at, 8); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){sizeof(cv), 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof q};
        p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st cs = {0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &cs, sizeof cs); bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 4; poly_st po = {0, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0}; memcpy(bs->bytes, &po, sizeof po);
        p_viewports *vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][0] = (float)T[k].x; vp->v[0][1] = (float)T[k].y; vp->v[0][2] = (float)T[k].w; vp->v[0][3] = (float)T[k].h; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; int sx = T[k].sc ? 20 : W; scis(0, 0, sx, W);
        unsigned na = vk_areas(), nc = vk_covered_parts(); *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .first = T[k].half ? 4 : 0, .count = 4};
        if (T[k].more) { vp = rec(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = W; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .first = 4, .count = 4}; }
        to_buf(&c, 0, 0, W, W, 1, a + 25 * MB, 0); run();
        for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { int in = x >= T[k].x + (T[k].half ? T[k].w / 2 : 0) && x < T[k].x + T[k].w && y >= T[k].y && y < T[k].y + T[k].h && x < sx, all = T[k].more && x >= H; if (!in && !all) continue; uint8_t o[4] = {255, (uint8_t)(all || T[k].half ? 255 : 0), 0, 255}; memcpy(w + (y * W + x) * 4, o, 4); }
        near(g + 25 * MB, w, W * W * 4, T[k].what); na = vk_areas() - na; nc = vk_covered_parts() - nc; unsigned da = (unsigned)(T[k].sc && !on ? !getenv("DM_VK_WHOLE") : on && T[k].area), dc = (unsigned)(cov && T[k].cov); char s[96]; snprintf(s, sizeof s, "  passes over a part %u, due %u; not loaded %u, due %u", na, da, nc, dc); ok(na == da && nc == dc, s); }
}
// What need not be loaded (2026-12-22): a target drawn over whole by a draw that reads the pass before it, unless it reads that very picture; a depth no draw of the pass tests, which must still be there for one that does
unsigned vk_chained(void), vk_depths_left(void), vk_depths_broken(void);
static void unloaded(pool_t *P, uint8_t *g, uint8_t *w) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096, vb = a + 57 * MB + 8192; enum { W = 128, H = 64 }; const prog_t *cp = prog(2, 0x891e8e9093a04dfaull, 0x5603441cee0facd1ull), *rd = prog(2, 0x891e8e9093a04dfaull, 2); const char *e = getenv("DM_VK_COVER"); int whole = getenv("DM_VK_WHOLE") != NULL, on = !whole && !(e && (*e == '0' || *e == '1')); e = getenv("DM_VK_ZLOAD"); int zon = !whole && !(e && *e == '0');
    tex_t c = tex(P, 48 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), z = tex(P, 49 * MB, NVN_TEXTURE_TARGET_2D, 0x34, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), d = tex(P, 50 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 1), m = tex(P, 51 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, W, W, 1, 2);
    samp_par sp = {.minf = 1, .magf = 1, .ws = 7, .wt = 7, .wr = 7, .lod_max = 15, .aniso = 1}; mtl_reg_samp(6, &sp); view_t v0; memset(&v0, 0, sizeof v0); v0.set_levels = 1; v0.nlevels = 1; view_t v1 = v0; v1.base_level = 1; mtl_reg_tex(310, &c, NULL); mtl_reg_tex(311, &m, &v0);
    const float M[20] = {2, 0, 0, 0, 2.0f / W, 0, 0, 0, 0, 2.0f / W, 0, 0, 0, 0, 1, 0, -1, -1, 0, 1}, G[4] = {1, 1, 1, 1}; memcpy((void *)(ub + 2560), M, sizeof M); memcpy((void *)(ub + 3072), G, 16);
    typedef struct { float p[4]; uint8_t c[4]; } cv; cv q[20]; static const uint8_t K[5][4] = {{0, 255, 0, 255}, {255, 0, 0, 255}, {0, 0, 255, 255}, {255, 255, 0, 255}, {255, 255, 255, 255}}; static const float Z[5] = {0.25f, 0.75f, 0.75f, 0.5f, 0.5f};
    for (int k = 0; k < 20; k++) { q[k] = (cv){{k & 1 ? W : k / 4 ? 0 : H, k & 2 ? W : 0, Z[k / 4], 1}, {0}}; memcpy(q[k].c, K[k / 4], 4); if (k & 1) q[k].c[3] = 254; } memcpy((void *)vb, q, sizeof q);   // quads: 0 the right half, near; 1, 2 all, far; 3, 4 all, between
    p_bind_vattr *va = rec(OP_BIND_VATTR, sizeof *va); va->n = 2; va_st at[2] = {{0x2e, 0, 0}, {0x25, 16, 0}}; memcpy(va->st, at, 8); p_bind_vstream *vs = rec(OP_BIND_VSTREAM, sizeof *vs); vs->n = 1; vs->st[0] = (vs_st){sizeof(cv), 0}; p_bind_vbuf *bv = rec(OP_BIND_VBUF, sizeof *bv); bv->n = 1; bv->r[0] = (NVNbufferRange){vb, sizeof q};
    p_bind_state *bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 1; color_st cs = {0, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &cs, sizeof cs); bs = rec(OP_BIND_STATE, sizeof *bs); bs->kind = 4; poly_st po = {0, NVN_FRONT_FACE_CCW, NVN_POLYGON_MODE_FILL, 0}; memcpy(bs->bytes, &po, sizeof po);
    ubo(0, 0, ub + 2560, 256); ubo(1, 0, ub + 3072, 256); scis(0, 0, W, W); p_viewports *vp; p_set_rt *r; char s[96];
#define VP(n_) (vp = rec(OP_VIEWPORTS, sizeof *vp), vp->n = 1, vp->v[0][2] = vp->v[0][3] = (n_), vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1)
#define TO(t_, z_) (r = rec(OP_SET_RT, sizeof *r), r->n = 1, r->color[0] = &(t_), r->depth = (z_))
#define QD(k_) (*(p_draw *)rec(OP_DRAW, sizeof(p_draw)) = (p_draw){.prim = NVN_DRAW_PRIMITIVE_TRIANGLE_STRIP, .first = 4 * (k_), .count = 4})
    set_ds(0, 0, 0); handle(OP_BIND_TEX, 1, 128, 310); handle(OP_BIND_SAMP, 1, 0, 6u << 20); unsigned n0 = vk_chained();
    VP(W); TO(c, NULL); bind(cp, 0x1f); QD(1); TO(d, NULL); bind(rd, 0x1f); QD(4); to_buf(&d, 0, 0, W, W, 1, a + 24 * MB, 0); run();
    for (int i = 0; i < W * W; i++) memcpy(w + 4 * i, K[1], 4); near(g + 24 * MB, w, W * W * 4, "a draw over everything that reads the pass before"); unsigned n = vk_chained() - n0; snprintf(s, sizeof s, "  its target not loaded %u, due %d", n, on); ok(n == (unsigned)on, s);
    n0 = vk_chained(); handle(OP_BIND_TEX, 1, 128, 311); TO(m, NULL); r->has_cview[0] = 1; r->cview[0] = v0; bind(cp, 0x1f); QD(3); TO(m, NULL); r->has_cview[0] = 1; r->cview[0] = v1; VP(H); scis(0, 0, H, H); bind(rd, 0x1f); QD(4); to_buf(&m, 1, 0, H, H, 1, a + 24 * MB, 0); run();
    for (int i = 0; i < H * H; i++) memcpy(w + 4 * i, K[3], 4); near(g + 24 * MB, w, H * H * 4, "a draw into a picture's second size that reads the first"); n = vk_chained() - n0; snprintf(s, sizeof s, "  not loaded %u, due 0", n); ok(!n, s);
    // The depth: made by quad 0 (its right half near), then not tested, then tested after a draw that does not, twice (the second time the pass opens with it)
    bind(cp, 0x1f); VP(W); scis(0, 0, W, W); TO(c, &z); *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}}; *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 0}; set_ds(1, 1, 0); QD(0); to_buf(&c, 0, 0, W, W, 1, a + 25 * MB, 0); run();
    static const char *what[4] = {"a depth that is not tested", "one tested after a draw that does not", "the same again", "not tested, after that"}; static const unsigned due[4] = {1, 1, 0, 0}; unsigned bk = vk_depths_broken();
    for (int k = 0; k < 4; k++) { n0 = vk_depths_left(); TO(c, &z); set_ds(0, 0, 0); QD(1); if (k == 1 || k == 2) { set_ds(1, 0, 0); QD(3); } to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run();
        for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) memcpy(w + 4 * (y * W + x), K[(k == 1 || k == 2) && x < H ? 3 : 1], 4); near(g + 24 * MB, w, W * W * 4, what[k]);
        n = vk_depths_left() - n0; snprintf(s, sizeof s, "  depths not loaded %u, due %u", n, zon ? due[k] : 0); ok(n == (zon ? due[k] : 0), s); }
    ok(vk_depths_broken() == bk, "no draw tests a depth that was not loaded");
    // Targets nobody reads (unread.inc): c drawn twice in one pass (cleared inside it: nothing lost that a pass was for), d from c, c again, d again before anything read it (lost), d copied and drawn again. With the switch on from the start, what c and d held before counts too
    { extern unsigned vk_test_unread(int on, unsigned *made); unsigned made, lost, was = getenv("DM_VK_UNREAD") && *getenv("DM_VK_UNREAD") == '1'; vk_test_unread(1, &made); set_ds(0, 0, 0); handle(OP_BIND_TEX, 1, 128, 310); VP(W); scis(0, 0, W, W);
#define CLR() (*(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {0, 0, 0, 1}})
      static const char O[7] = "ccdcd.d"; for (int k = 0; k < 7; k++) { if (O[k] == '.') { to_buf(&d, 0, 0, W, W, 1, a + 24 * MB, 0); continue; } int isd = O[k] == 'd'; TO(*(isd ? &d : &c), NULL); CLR(); bind(isd ? rd : cp, 0x1f); QD(isd ? 4 : 1); }
      run(); lost = vk_test_unread((int)was, &made); made -= 2 * was; snprintf(s, sizeof s, "  pictures drawn over %u, due 3; %u of them read by nobody, due 1", made, lost); ok(made == 3 && lost == 1, s); }
    // The CPU reads a picture straight after the submission that drew it was given, eight colours in a row: with a second thread (split.inc) the driver may not have that submission yet
    { static uint8_t px[W * W * 4]; int bad = 0; NVNcopyRegion all = {0, 0, 0, W, W, 1}; for (int k = 0; k < 8; k++) { float v = k & 1 ? 1 : 0, u = k & 2 ? 1 : 0; TO(c, NULL); *(p_clear_color *)rec(OP_CLEAR_COLOR, sizeof(p_clear_color)) = (p_clear_color){0, 15, {v, u, 0, 1}}; rec(OP_END, 0); mtl_sub_begin(); mtl_exec(g_rec); mtl_sub_commit(); g_at = 0;
        mtl_read_texels(&c, 0, 0, &all, px, W * 4, 0); for (int i = 0; i < W * W; i++) bad += px[4 * i] != (k & 1 ? 255 : 0) || px[4 * i + 1] != (k & 2 ? 255 : 0); } mtl_finish(); ok(!bad, "a picture read right after its submission"); }
#undef CLR
    // A short table behind an address, at bases of every kind: a multiple of 256, of 64, of 16, of 4 alone
    { extern unsigned vk_fixed(void); enum { NB = 10 }; static const unsigned B[NB] = {0, 48, 16, 52, 4, 64, 128, 144, 192, 244}; static const uint8_t V[4] = {40, 90, 160, 220}; static const int AT[4] = {4, 9, 14, 27}; const prog_t *tp = prog(2, 0x891e8e9093a04dfaull, 30); const char *v = getenv("DM_VK_VEC"), *f = getenv("DM_VK_FIX"); int fx = !(v && *v == '0') && f && *f == '1';
      uint64_t tb = a + 55 * MB; set_ds(0, 0, 0); TO(c, NULL); VP(W); scis(0, 0, W, W);
      for (int k = 0; k < NB; k++) { uint64_t base = tb + 4096 * (uint64_t)k + B[k]; float *t = (float *)base; for (int i = -(int)(B[k] / 4); i < 128; i++) t[i] = 1; for (int i = 0; i < 4; i++) t[AT[i]] = (float)V[i] / 255; memcpy((void *)(ub + 4096 - 1024 + 256 * (uint64_t)(k & 1)), &base, 8);
        bind(tp, 0x1f); ubo(1, 0, ub + 4096 - 1024 + 256 * (uint64_t)(k & 1), 256); QD(1); to_buf(&c, 0, 0, W, W, 1, a + 24 * MB, 0); run(); for (int i = 0; i < W * W; i++) memcpy(w + 4 * i, V, 4); snprintf(s, sizeof s, "a short table at a base of ..%u", B[k]); near(g + 24 * MB, w, W * W * 4, s); }
      ok((vk_fixed() != 0) == fx, "  read as constants where it should be"); ubo(1, 0, ub + 3072, 256); }
    handle(OP_BIND_TEX, 1, 128, 300); handle(OP_BIND_SAMP, 1, 0, 5u << 20);   // as the next test expects them
#undef VP
#undef TO
#undef QD
}
// Textures read by texjob.inc's threads: every byte as nvn_deswizzle reads it, for formats, sizes, levels, layers and slices of all kinds. DM_VK_TEXBENCH=1: how long large ones take
static void tiles(void) {
    int vk_test_tiles(const nvn_texdesc *d, unsigned level, unsigned layer, const uint8_t *mem, uint8_t *lin, size_t pitch, int how); static const int FM[8] = {0x25, 0x4D, 0x42, 0x01, 0x0D, 0x29, 0x2E, 0x3B}; uint32_t r = 4711; int bad = 0, n = 0, big = 0; enum { M = 48 << 20 };
    uint8_t *s = malloc(M), *x = malloc(M), *y = malloc(M); noise(s, M, 99); if (!s || !x || !y) { ok(0, "memory for the tiles test"); return; }
    for (int k = 0; k < 700; k++) {
#define RND(m) (r = r * 1664525 + 1013904223, (uint32_t)((r >> 8) % (uint32_t)(m)))
        int tg = RND(5) == 0 ? NVN_TEXTURE_TARGET_3D : RND(3) == 0 ? NVN_TEXTURE_TARGET_2D_ARRAY : NVN_TEXTURE_TARGET_2D, big_one = k % 9 == 0; uint32_t w = 1 + RND(big_one ? 2048 : 300), h = 1 + RND(big_one ? 1500 : 300), dp = tg == NVN_TEXTURE_TARGET_2D ? 1 : 1 + RND(big_one ? 4 : 20); uint32_t lv = 1; while (lv < 12 && (w >> lv || h >> lv) && RND(4)) lv++;
        nvn_texdesc d; memset(&d, 0, sizeof d); d.target = tg; d.format = FM[RND(8)]; d.width = w; d.height = h; d.depth = dp; d.levels = lv; d.gob_order = (int)RND(2); nvn_texlayout L; nvn_tex_layout(&d, &L); if (L.size > M || !L.size) continue;
        for (unsigned l = 0; l < lv; l++) for (unsigned a = 0; a < (tg == NVN_TEXTURE_TARGET_2D_ARRAY ? dp : 1); a++) { uint32_t rb, rows, sl, bpb; uint64_t base; unsigned th, td; if (nvn_deswizzle_geom(&d, l, a, &rb, &rows, &sl, &base, &th, &td, &bpb)) { bad++; continue; }
            size_t pitch = rb + (RND(3) ? 0 : RND(40)), all = (size_t)rows * pitch * sl; if (all + 64 > M) continue; memset(x, 0x5a, all + 64); memset(y, 0x5a, all + 64); if (nvn_deswizzle(&d, l, a, s, x, pitch) || vk_test_tiles(&d, l, a, s, y, pitch, k & 1)) { bad++; continue; } n++; big += all > 256 << 10; if (memcmp(x, y, all + 64)) { if (!bad++) LOG("[vk test] %ux%ux%u format %#x target %d level %u layer %u order %d", w, h, dp, d.format, tg, l, a, d.gob_order); } }
#undef RND
    }
    char t[200]; snprintf(t, sizeof t, "%d levels of textures put in order in pieces (%d of them large), %d wrong", n, big, bad); ok(!bad && n > 1000 && big > 50, t);
    if (getenv("DM_VK_TEXBENCH")) for (int k = 0; k < 4; k++) { static const struct { int f; uint32_t w, h; const char *n; } B[4] = {{0x4D, 4096, 4096, "BC7 4096"}, {0x4D, 2048, 2048, "BC7 2048"}, {0x42, 2048, 2048, "BC1 2048"}, {0x25, 1024, 1024, "RGBA8 1024"}}; nvn_texdesc d; memset(&d, 0, sizeof d); d.target = NVN_TEXTURE_TARGET_2D; d.format = B[k].f; d.width = B[k].w; d.height = B[k].h; d.depth = 1; d.levels = 1; d.gob_order = 1;
        uint32_t rb, rows, sl, bpb; uint64_t base; unsigned th, td; nvn_deswizzle_geom(&d, 0, 0, &rb, &rows, &sl, &base, &th, &td, &bpb); double best[3] = {1e9, 1e9, 1e9};
        for (int j = 0; j < 12; j++) for (int m = 0; m < 3; m++) { for (int i = 0; i < M; i += 64) y[i] ^= 1; uint64_t t0 = now_ns(); if (!m) nvn_deswizzle(&d, 0, 0, s, x, rb); else vk_test_tiles(&d, 0, 0, s, x, rb, m - 1); double e = (double)(now_ns() - t0) / 1e6; if (e < best[m]) best[m] = e; }
        LOG("[vk test] %s, %.1f MB: %.2f ms row by row, %.2f tile by tile, %.2f on the threads too", B[k].n, (double)rb * rows / 1048576, best[0], best[1], best[2]); }
    free(s); free(x); free(y);
}
static void tex_bench(uint8_t *g) {   // DM_VK_TEXBENCH=1: 12 new textures of 2 MB each between the draws of a pass, what that costs the recording thread
    const size_t MB = 1 << 20; enum { T = 12 }; static pool_t Q; Q = (pool_t){.mem = g, .size = 64 * MB}; static tex_t t[T]; extern uint64_t vk_test_tex_ns(void); double best = 1e9, sum = 0; noise(g + 26 * MB, T * 2 * MB + MB, 5);
    for (int k = 0; k < 16; k++) { for (int i = 0; i < T; i++) { t[i] = tex(&Q, (int64_t)(26 * MB + (size_t)i * 2 * MB), NVN_TEXTURE_TARGET_2D, 0x4D, 0, 2048, 1024, 1, 1); mtl_reg_tex(340 + i, &t[i], NULL); }
        uint64_t n0 = vk_test_tex_ns(); for (int i = 0; i < T; i++) to_buf(&t[i], 0, 0, 4, 4, 1, (uintptr_t)g + 24 * MB, 0); run(); double e = (double)(vk_test_tex_ns() - n0) / 1e6; if (e < best) best = e; if (k > 3) sum += e / 12; mtl_alias_drop_pool(&Q); }
    LOG("[vk test] 12 new textures, 24 MB: %.2f ms of the recording thread at best, %.2f on average, the wait before the submission included", best, sum);
}
static void more(pool_t *P, uint8_t *g, uint8_t *w, const prog_t *dr, const tex_t *c, const tex_t *z) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g, ub = a + 57 * MB + 4096, rp = a + 58 * MB + 8192; nvn_dirty_add_range(g, 60 * MB);
    // Storage the CPU writes without a word, and a neighbour in the texture's last page
    tex_t t = tex(P, 50 * MB, NVN_TEXTURE_TARGET_2D, 0x25, 0, 100, 60, 1, 1); size_t n = 100 * 60 * 4; uint64_t up; int bad = 0;
    for (int k = 0; k < 2; k++) { noise(w, n, 77 + (uint32_t)k); nvn_swizzle(&t.d, 0, 0, w, 400, t.mem); to_buf(&t, 0, 0, 100, 60, 1, a + 24 * MB, 0); run(); if (k) same(g + 24 * MB, w, n, "storage the CPU wrote again, unannounced"); else bad = memcmp(g + 24 * MB, w, n) != 0; }
    ok(!bad, "and its first bytes"); up = mtl_upload_bytes(); t.mem[t.L.size] ^= 1; to_buf(&t, 0, 0, 100, 60, 1, a + 24 * MB, 0); run(); ok(mtl_upload_bytes() == up, "a write beside a texture uploads nothing");
    t.mem[0] ^= 0xff; nvn_deswizzle(&t.d, 0, 0, t.mem, w, 400); to_buf(&t, 0, 0, 100, 60, 1, a + 24 * MB, 0); run(); same(g + 24 * MB, w, n, "one byte written");
    // A picture the GPU drew, read by the CPU
    uint8_t *px = malloc(20 * 100); p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &t; ct->r = (NVNcopyRegion){0, 0, 0, 100, 60, 1}; ct->mask = 15; ct->c.f[1] = 1; ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &t; ct->r = (NVNcopyRegion){12, 12, 0, 100 - 12, 60 - 12, 1}; ct->mask = 15; ct->c.f[0] = 1; run();
    memset(px, 7, 2000); NVNcopyRegion rr = {10, 10, 0, 20, 20, 1}; mtl_read_texels(&t, 0, 0, &rr, px, 100, 0); for (int y = 0; y < 20; y++) for (int x = 0; x < 25; x++) { uint32_t v = x >= 20 ? 0x07070707u : x < 2 || y < 2 ? 0x0000ff00u : 0x000000ffu; memcpy(w + y * 100 + x * 4, &v, 4); } same(px, w, 2000, "the CPU reads what the GPU drew"); free(px);
    // Samples counted
    counter(OP_REPORT_COUNTER, rp); run(); ok(*(uint64_t *)rp != 0, "a counter before counting began says visible"); memset((void *)rp, 0xee, 64); bind(dr, 0x1f);
    p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = c; r->depth = z; *(p_clear_ds *)rec(OP_CLEAR_DS, sizeof(p_clear_ds)) = (p_clear_ds){1, 1, 0, 0};
    counter(OP_RESET_COUNTER, 0); quad(ub, 0, 0, 0.25f); counter(OP_REPORT_COUNTER, rp); quad(ub, 0, 0, 0.75f); counter(OP_REPORT_COUNTER, rp + 16); counter(OP_RESET_COUNTER, 0); quad(ub, 0, 0, 0.75f); counter(OP_REPORT_COUNTER, rp + 32); quad(ub, 0, -1, 0.5f); run(); counter(OP_REPORT_COUNTER, rp + 48); run();
    uint64_t *q = (uint64_t *)rp; char s[200]; snprintf(s, sizeof s, "occlusion queries: seen %llu, then hidden %llu, hidden after a reset %llu, across submissions %llu", (unsigned long long)q[0], (unsigned long long)q[2], (unsigned long long)q[4], (unsigned long long)q[6]); ok(q[0] == 1024 && q[2] == 1024 && !q[4] && q[6] == 1024, s);
    snprintf(s, sizeof s, "counter times in stream order: %llu, %llu, %llu, then the next submission %llu", (unsigned long long)q[1], (unsigned long long)q[3], (unsigned long long)q[5], (unsigned long long)q[7]);
    ok(q[1] && q[1] <= q[3] && q[3] <= q[5] && q[5] < q[7], s);   // a pass's reports get its end time (written when it ends); the next submission's is later
    passes(P, g, w, dr); recleared(P, g, w, dr); parts(P, g, w); unloaded(P, g, w); restated(P, g, w, dr); faces(P, g, w, dr); whole(P, g, w); mixed(P, g); hashes();
    if (mtl_has_window() && getenv("DM_FRAMEGEN")) between(P, g);
    if (mtl_has_window()) {
        tex_t p = tex(P, 51 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, 64, 48, 1, 1); static const float C[4][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 1}};   // quarters of the upper 64 x 32: the crop
        for (int k = 0; k < 4; k++) { ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &p; ct->r = (NVNcopyRegion){k & 1 ? 32 : 0, k & 2 ? 16 : 0, 0, 32, 16, 1}; ct->mask = 15; memcpy(ct->c.f, C[k], 12); ct->c.f[3] = 1; } run();
        uint8_t *pic = malloc(3840 * 2160 * 4); uint32_t W = 0, H = 0; int crop[4] = {0, 0, 64, 32}; uint64_t cp;
        // Vulkan's own words for a turn: "rotated 90 degrees clockwise". The picture's top left corner is then the image's top right one, at 270 the bottom left
        { void vk_turn_at(int, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *); static const uint32_t at_[4][4] = {{0, 0, 1919, 0}, {1079, 0, 1079, 1919}, {1919, 1079, 0, 1079}, {0, 1919, 0, 0}}; int bad = 0;   // of 1920 x 1080: where the top left and the top right corner go
          for (int t = 0; t < 4; t++) { uint32_t a[2], b[2]; vk_turn_at(90 * t, 1920, 1080, 0, 0, a); vk_turn_at(90 * t, 1920, 1080, 1919, 0, b); bad += a[0] != at_[t][0] || a[1] != at_[t][1] || b[0] != at_[t][2] || b[1] != at_[t][3]; } ok(!bad, "a picture's corners in a turned window"); }
        for (int ll = 0; ll < 2; ll++) { if (ll) crop[1] = 16; vk_window_peek = pic; mtl_present(&p, 0, crop, ll ? PRESENT_ORIGIN_LL : 0, &cp); ok(!vk_window_peek, "a picture reached the window"); vk_window_size(&W, &H); int wrong = 0; uint32_t h = W / 2 < H ? W / 2 : H, ww = h * 2, x0 = (W - ww) / 2, y0 = (H - h) / 2;
            for (int k = 0; k < 4; k++) { const uint8_t *e = pic + 4 * ((size_t)(y0 + h / 4 + (k & 2 ? h / 2 : 0)) * W + x0 + ww / 4 + (k & 1 ? ww / 2 : 0)); int f = ll ? k ^ 2 : k; for (int b = 0; b < 3; b++) wrong += abs(e[b] - (int)(255 * C[f][b])) > 2; } if (y0 > 2) wrong += pic[4 * (W * (y0 / 2) + W / 2)] || pic[4 * (W * (y0 / 2) + W / 2) + 1];
            snprintf(s, sizeof s, "its colours in their places%s, %ux%u in %ux%u, turned by %s", ll ? ", rows from the bottom" : "", ww, h, W, H, getenv("DM_VK_TURN") ? getenv("DM_VK_TURN") : "none"); ok(!wrong, s); }
        if (W <= 640 && H <= 400) {   // a picture of the window's own size: every byte as it is, whichever way the panel stands
            tex_t q = tex(P, 53 * MB, NVN_TEXTURE_TARGET_2D, 0x25, 0, (int)W, (int)H, 1, 1); uint32_t *px = (uint32_t *)(g + 20 * MB), seed = 77; for (uint32_t k = 0; k < W * H; k++) { seed = seed * 1664525u + 1013904223u; px[k] = seed >> 8 | 0xff000000; } from_buf(&q, 0, (int)W, (int)H, 1, a + 20 * MB, 0); run();
            uint32_t *was = malloc(W * H * 4); memcpy(was, px, W * H * 4); vk_window_peek = pic; mtl_present(&q, 0, NULL, 0, &cp); int off = 0; for (uint32_t k = 0; k < W * H; k++) off += ((uint32_t *)pic)[k] != was[k]; free(was); snprintf(s, sizeof s, "a picture of the window's size goes through unchanged (%d pixels differ)", off); ok(!off, s); }
        free(pic); uint64_t t0 = now_ns(); for (int k = 0; k < 60; k++) { mtl_present_screen_wait_timeout(0, 1000000000ull, &up); mtl_present(&p, 0, NULL, 0, &cp); } LOG("[vk test] 60 presents in %.0f ms", (double)(now_ns() - t0) / 1e6);
        { int vk_frame_tell(uint64_t, char *, size_t); void dm_longframe_note(const char *); char b[400]; int k = 0; while (k < 256 && !vk_frame_tell((uint64_t)k, b, sizeof b)) k++; ok(k < 256 && strstr(b, "GPU busy"), "what a frame's recording was made of is known"); snprintf(b, sizeof b, "frame %d (99.00 s) whole frame 77.0 ms, submit+present 5.0 ms, GPU -1.0 ms; new pipelines 0 + shader libraries 0, 0.0 ms in all; texture uploads 0 first + 0 re-uploads, 0.0 MB / 0.0 ms; draws with a hybrid pipeline 0", k); void dm_side(int, uint64_t, uint64_t), dm_side_frame(uint64_t); int dm_side_tell(uint64_t, char *, size_t); char q[600]; dm_side_frame((uint64_t)k + 1); dm_side(0, 4000000, 3 << 20); dm_side(0, 1000000, 1 << 20); dm_side(3, 2500000, 0); dm_side_frame((uint64_t)k); ok(dm_side_tell((uint64_t)k, q, sizeof q) && strstr(q, "2 reads 4.0 MB 5.0 ms") && strstr(q, "gave way 1 times 2.5 ms") && !dm_side_tell((uint64_t)k + 5, q, sizeof q), "what the game did in a frame is known"); dm_longframe_note(b); } mtl_finish();
    } else LOG("[vk test] no window: nothing shown");
    nvn_dirty_remove_range(g);
}
void vk_pipes_make(const char *path);
// The sheets of button pictures under another controller's buttons (pads.inc): known by their bytes whichever way those come, changed between two submissions, and the game's own again. Two sheets of one size
void vk_pad_style(int s); enum { PW = 64, PH = 32, PB = PW * PH }; static uint8_t g_pad[2][3][PB];   // sheet, style: all its blocks as they should be
static const uint16_t PR[3][4] = {{1, 1, 3, 2}, {8, 0, 8, 8}, {0, 7, 16, 1}};   // the first two in sheet 0
static void pads_file(void) {   // before the first texture is made
    if (getenv("DM_PADS")) return; const char *name = "pads_test.bin"; FILE *f = fopen(name, "wb"); if (!f) { ok(0, "pads_test.bin can be written"); return; } uint32_t h[2] = {2, 2}; fwrite("P3RPADS1", 1, 8, f); fwrite(h, 4, 2, f);
    for (int k = 0; k < 2; k++) { noise(g_pad[k][0], PB, 901 + (uint32_t)k); for (int i = 1; i < 3; i++) memcpy(g_pad[k][i], g_pad[k][0], PB); uint64_t x = 0x9e3779b97f4a7c15ull; for (int i = 0; i < PB; i += 8) { uint64_t v; memcpy(&v, g_pad[k][0] + i, 8); x = (x ^ v) * 0xff51afd7ed558ccdull; x ^= x >> 32; }
        uint32_t q[4] = {PW, PH, k ? 1 : 2, k ? 16 : 70}; fwrite(q, 4, 4, f); fwrite(&x, 8, 1, f); }
    fwrite(PR, 8, 3, f); uint8_t b[16]; uint32_t seed = 77;
    for (int k = 0; k < 2; k++) for (int st = 1; st < 3; st++) for (int i = k ? 2 : 0; i < (k ? 3 : 2); i++) for (int y = 0; y < PR[i][3]; y++) for (int x = 0; x < PR[i][2]; x++) { noise(b, 16, seed += 13); fwrite(b, 1, 16, f); memcpy(g_pad[k][st] + ((PR[i][1] + y) * (PW / 4) + PR[i][0] + x) * 16, b, 16); }
    fclose(f); setenv("DM_PADS", name, 1);
}
static const uint8_t *pad_as(int f, const uint8_t *want) {   // what a texture holds of these BC7 blocks where they are converted
    void bcx_rows(int, const uint8_t *, size_t, uint32_t, uint32_t, uint32_t, uint32_t, uint8_t *); static uint8_t *b; if (!getenv("DM_VK_NOBC")) return want; if (!b) b = malloc(PW * PH * 4); bcx_rows(f, want, PW * 4, PW, PH, 0, PH / 4, b); return b;
}
static void pads(uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g; pool_t Q = {.mem = g, .size = 64 * MB}; tex_t t[5]; uint8_t *o = g + 24 * MB, other[PB]; char s[160]; noise(other, PB, 5); int own = getenv("DM_PADS") && !strcmp(getenv("DM_PADS"), "pads_test.bin"); if (!own) return;
    for (int k = 0; k < 5; k++) t[k] = tex(&Q, (int64_t)(61 * MB + (size_t)k * 65536), NVN_TEXTURE_TARGET_2D, k == 3 ? 0x4E : 0x4D, 0, PW, PH, 1, 1);
    #define SHOW(k, want, what) (to_buf(&t[k], 0, 0, PW, PH, 1, a + 24 * MB, 0), run(), same(o, pad_as(k == 3 ? 0x4E : 0x4D, want), nobc ? (size_t)bcx_size(0x4D, PW, PH) : PB, what))
    int nobc = getenv("DM_VK_NOBC") != NULL; uint64_t bcx_size(int, uint32_t, uint32_t);
    nvn_swizzle(&t[0].d, 0, 0, g_pad[0][0], PW * 4, t[0].mem); mtl_tex_storage_cpu_written(&t[0]); SHOW(0, g_pad[0][0], "buttons: a sheet from storage, the game's own");
    for (int y = 0; y < PH / 4; y++) memcpy(g + 26 * MB + y * 320, g_pad[1][0] + y * PW * 4, PW * 4); from_buf(&t[1], 0, PW, PH, 1, a + 26 * MB, 320); SHOW(1, g_pad[1][0], "buttons: a sheet from a buffer with gaps between its rows");
    memcpy(g + 27 * MB, other, PB); from_buf(&t[2], 0, PW, PH, 1, a + 27 * MB, 0); SHOW(2, other, "buttons: a texture of the same size");
    static const int turn[] = {1, 2, 7, 1, 0}; for (int i = 0; i < 5; i++) { vk_pad_style(turn[i]); int st = turn[i] > 2 ? 0 : turn[i]; for (int k = 0; k < 2; k++) { snprintf(s, sizeof s, "buttons: style %d asked for, sheet %d", turn[i], k); SHOW(k, g_pad[k][st], s); } SHOW(2, other, "buttons: the texture that is none stays"); }
    vk_pad_style(2); nvn_swizzle(&t[3].d, 0, 0, g_pad[1][0], PW * 4, t[3].mem); mtl_tex_storage_cpu_written(&t[3]); SHOW(3, g_pad[1][2], "buttons: a new sheet from storage while style 2 shows (sRGB)");
    memcpy(g + 26 * MB, g_pad[0][0], PB); from_buf(&t[4], 0, PW, PH, 1, a + 26 * MB, 0); SHOW(4, g_pad[0][2], "buttons: a new sheet from a buffer while style 2 shows");
    // A change between recording and the upload: the submission shows one style, the next the other
    vk_pad_style(1); rec(OP_END, 0); mtl_sub_begin(); vk_pad_style(0); g_at = 0; memcpy(g + 26 * MB, g_pad[0][0], PB); from_buf(&t[4], 0, PW, PH, 1, a + 26 * MB, 0); to_buf(&t[4], 0, 0, PW, PH, 1, a + 24 * MB, 0); rec(OP_END, 0); mtl_exec(g_rec); uint64_t f = mtl_sub_commit(); g_at = 0;
    if (!mtl_wait(f, 5000000000ull)) ok(0, "a submission finished within 5 s"); same(o, pad_as(0x4D, g_pad[0][1]), nobc ? (size_t)bcx_size(0x4D, PW, PH) : PB, "buttons: changed again while a submission is recorded: it keeps its style"); SHOW(4, g_pad[0][0], "buttons: and the next one has the new"); SHOW(0, g_pad[0][0], "buttons: so has a sheet written long before");
    // A sheet's texture written over with something else is none any more; one that is dropped is left alone
    memcpy(g + 26 * MB, other, PB); from_buf(&t[4], 0, PW, PH, 1, a + 26 * MB, 0); run(); vk_pad_style(1); SHOW(4, other, "buttons: a sheet written over stays what it became"); mtl_alias_drop_pool(&Q); for (int i = 0; i < 4; i++) { vk_pad_style(i & 1 ? 1 : 2); run(); } vk_pad_style(0); run(); ok(1, "buttons: styles changed after the sheets were dropped");
    #undef SHOW
}
#include "vk_bench.inc"
// The game's own sheets (DM_VK_SHEETS=<folder of w_h_name.bc7>) with the real DM_PADS: each one read back in every style into <file>.<style>
static void sheets(uint8_t *g) {
    const size_t MB = 1 << 20; uint64_t a = (uintptr_t)g; mtl_pool_add(g, 64 * MB); pool_t Q = {.mem = g, .size = 64 * MB}; char list[600], n[8][200], f[300]; int k = 0; snprintf(list, sizeof list, "%s/list.txt", getenv("DM_VK_SHEETS")); FILE *l = fopen(list, "r"), *o; tex_t t[8]; uint32_t w[8], h[8]; if (!l) { ok(0, "list.txt"); return; }
    while (k < 8 && fscanf(l, "%u %u %199s", &w[k], &h[k], n[k]) == 3) { o = fopen(n[k], "rb"); if (!o || fread(g + 20 * MB, 1, w[k] * h[k], o) != w[k] * h[k]) { ok(0, n[k]); return; } fclose(o); t[k] = tex(&Q, (int64_t)k * (int64_t)MB, NVN_TEXTURE_TARGET_2D, 0x4D, 0, w[k], h[k], 1, 1);
        if (k & 1) from_buf(&t[k], 0, (int)w[k], (int)h[k], 1, a + 20 * MB, 0); else { nvn_swizzle(&t[k].d, 0, 0, g + 20 * MB, w[k] * 4, t[k].mem); mtl_tex_storage_cpu_written(&t[k]); to_buf(&t[k], 0, 0, 4, 4, 1, a + 30 * MB, 0); } run(); k++; }
    fclose(l); for (int st = 4; st >= 0; st--) { vk_pad_style(st); for (int i = 0; i < k; i++) { to_buf(&t[i], 0, 0, (int)w[i], (int)h[i], 1, a + 24 * MB, 0); run(); snprintf(f, sizeof f, "%s.%d", n[i], st); if (!(o = fopen(f, "wb"))) { ok(0, f); return; } fwrite(g + 24 * MB, 1, w[i] * h[i], o); fclose(o); } }
    ok(k > 0, "sheets read back in every style"); LOG("[vk test] %s", g_bad ? "FAILED" : "all passed");
}
// DM_VK_FGTEST=<folder>, for fgtest.py: list.txt has a line "<name> <width> <height>" for each of three pictures <name>.0 to .2 (RGBA); the one made between the last two becomes <name>.out
static void fgtest(const char *dir) {
    double vk_fg_try(const uint8_t *const pic[3], uint32_t w, uint32_t h, uint8_t *out); char f[600], n[64]; unsigned w, h; snprintf(f, sizeof f, "%s/list.txt", dir); FILE *l = fopen(f, "r"), *o; if (!l) { ok(0, f); return; }
    while (fscanf(l, "%63s %u %u", n, &w, &h) == 3) { uint8_t *p[4]; for (int i = 0; i < 4; i++) { p[i] = calloc(w * h, 4); if (i == 3) break; snprintf(f, sizeof f, "%s/%s.%d", dir, n, i); if (!(o = fopen(f, "rb")) || fread(p[i], 4, w * h, o) != w * h) { ok(0, f); return; } fclose(o); }
        double ms = vk_fg_try((const uint8_t *const *)p, w, h, p[3]); snprintf(f, sizeof f, "%s/%s.out", dir, n); if ((o = fopen(f, "wb"))) { fwrite(p[3], 4, w * h, o); fclose(o); } LOG("[vk test] made %s %.3f ms", n, ms); for (int i = 0; i < 4; i++) free(p[i]); }
    fclose(l);
}
void vk_selftest(void) {
    if (getenv("DM_VK_FGTEST")) { fgtest(getenv("DM_VK_FGTEST")); return; }
    if (getenv("DM_VK_BENCH")) { bench(atoi(getenv("DM_VK_BENCH"))); return; }
    if (getenv("DM_VK_PIPES")) { mtl_set_tex_pool_n(1024); mtl_set_samp_pool_n(64); vk_pipes_make(getenv("DM_VK_PIPES")); return; }   // only whether the driver takes a game's pipelines
    if (getenv("DM_VK_SHEETS")) { mtl_set_tex_pool_n(1024); mtl_set_samp_pool_n(64); sheets(mmap(NULL, 128 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0)); return; }
    pads_file(); const size_t MB = 1 << 20; uint8_t *g = mmap(NULL, 128 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0), *ref = malloc(32 * MB); uint64_t a = (uintptr_t)g;
    // Pools: content from before the pool, a second pool in the same block, one that outlives another, one reaching past a live one
    noise(g, 16 * MB, 1); memcpy(ref, g, 16 * MB); mtl_pool_add(g, 64 * MB); same(g, ref, 16 * MB, "a pool keeps what the memory held"); pool_t P = {.mem = g, .size = 64 * MB};
    ok(mtl_addr_known(a + 5, 64 * MB - 5) && !mtl_addr_known(a + 5, 64 * MB) && !mtl_addr_known(a + 100 * MB, 1), "addresses in and out of a pool");
    uint64_t *v = rec(OP_COPY_B2B, 24); v[0] = a; v[1] = a + 20 * MB; v[2] = 4 * MB; run(); same(g + 20 * MB, ref, 4 * MB, "buffer copy");
    p_clear_buf *cb = rec(OP_CLEAR_BUF, sizeof *cb); cb->addr = a + 20 * MB + 4; cb->size = 64; cb->value = 0x11223344; v = rec(OP_UPDATE_UB, 16 + 12); v[0] = a + 20 * MB + 16; v[1] = 12; memcpy(v + 2, "hello world", 12); run();
    { uint32_t w[18]; memcpy(w, ref, sizeof w); for (int i = 1; i < 17; i++) w[i] = 0x11223344; memcpy(w + 4, "hello world", 12); same(g + 20 * MB, (uint8_t *)w, sizeof w, "fill, then update, in order"); }
    static volatile uint32_t ev = 7; uint8_t *e = rec(OP_SIGNAL_EVENT, 16); { volatile uint32_t *p = &ev; uint32_t m[2] = {0, 42}; memcpy(e, &p, 8); memcpy(e + 8, m, 8); }
    p_report_value *rv = rec(OP_REPORT_VALUE, sizeof *rv); rv->addr = a + 30 * MB; rv->value = 99; run(); ok(ev == 42, "an event is written by the time its fence is"); ok(*(uint64_t *)(g + 30 * MB) == 99 && *(uint64_t *)(g + 30 * MB + 8), "a counter record and its time");
    mtl_pool_add(g + 60 * MB, 10 * MB); memcpy(g + 66 * MB, ref, MB); v = rec(OP_COPY_B2B, 24); v[0] = a + 63 * MB; v[1] = a + 40 * MB; v[2] = 4 * MB; memcpy(g + 63 * MB, ref, 3 * MB); run();
    same(g + 40 * MB, ref, 3 * MB, "a pool that reaches past a live one"); same(g, ref, 16 * MB, "and the first pool's bytes after it");
    // Textures: upload, levels, layers, compressed, strides, clears, render target clears
    tex_t t = tex(&P, 16 * MB, NVN_TEXTURE_TARGET_2D, 0x25, 0, 300, 200, 1, 1); from_buf(&t, 0, 300, 200, 1, a, 0); to_buf(&t, 0, 0, 300, 200, 1, a + 24 * MB, 0); run(); same(g + 24 * MB, ref, 300 * 200 * 4, "RGBA8 there and back");
    from_buf(&t, 0, 300, 200, 1, a + 1, 1237); to_buf(&t, 0, 0, 300, 200, 1, a + 24 * MB, 0); run(); { uint8_t *w = malloc(300 * 200 * 4); for (int y = 0; y < 200; y++) memcpy(w + y * 1200, ref + 1 + y * 1237, 1200); same(g + 24 * MB, w, 300 * 200 * 4, "an odd address and stride"); free(w); }
    static const struct { int tg, f; uint32_t w, h, d, l; const char *n; } T[] = {{1, 0x25, 256, 130, 1, 3, "block-linear storage, 3 levels"}, {4, 0x4D, 128, 64, 5, 2, "BC7 array storage"}, {1, 0x42, 60, 36, 1, 3, "BC1 storage, odd sizes"},
        {2, 0x29, 32, 32, 16, 1, "3D RGBA16F storage"}, {8, 0x3F, 64, 64, 1, 2, "cube storage"}, {1, 0x34, 320, 180, 1, 1, "depth storage"}, {1, 0x01, 77, 33, 1, 1, "R8 storage"}};
    const char *nobc = getenv("DM_VK_NOBC");
    if (nobc) for (int f = 0x41; f <= 0x50; f++) {   // converted: storage, and a copy from a buffer into the second layer, against the decoder
        int nvn_bc_decode(uint32_t, const uint8_t *, size_t, uint32_t, uint32_t, uint8_t *, size_t); uint64_t bcx_size(int, uint32_t, uint32_t); char n[60]; snprintf(n, sizeof n, "format %#x converted", f); enum { W_ = 588, H_ = 516 }; tex_t s = tex(&P, 32 * MB, 4, f, 0, W_, H_, 2, 3); noise(s.mem, s.L.size, (uint32_t)f); uint8_t *w = ref + 16 * MB, *raw = malloc(MB); size_t at = 0; int bpb = nvn_fmt_bpb(f, NULL, NULL);
        noise(g + 20 * MB, (size_t)(W_ / 4 * (H_ / 4) * bpb), 3);
        for (unsigned l = 0; l < 3; l++) for (unsigned z = 0; z < 2; z++) { uint32_t lw = W_ >> l, lh = H_ >> l; size_t wb = (lw + 3) / 4 * (size_t)bpb, one = (size_t)bcx_size(f, lw, lh), row = one / lh; nvn_deswizzle(&s.d, l, z, s.mem, raw, wb); nvn_bc_decode((uint32_t)f, raw, wb, lw, lh, w + at, row); if (f == 0x41 || f == 0x45) for (size_t x = 3; x < one; x += 4) w[at + x] = 255; at += one; if (z) { to_buf(&s, l, 0, (int)lw, (int)lh, 2, a + 24 * MB + at - 2 * one, 0); while (at & 15) w[at++] = 0; } }
        memset(g + 24 * MB, 0, at); run(); same(g + 24 * MB, w, at, n);
        from_buf(&s, 0, W_, H_, 1, a + 20 * MB, 0); to_buf(&s, 0, 0, W_, H_, 1, a + 24 * MB, 0); run(); size_t one = (size_t)bcx_size(f, W_, H_); nvn_bc_decode((uint32_t)f, g + 20 * MB, (size_t)(W_ / 4 * bpb), W_, H_, w, one / H_); if (f == 0x41 || f == 0x45) for (size_t x = 3; x < one; x += 4) w[x] = 255; same(g + 24 * MB, w, one, n); free(raw); mtl_alias_drop_pool(&P); }
    for (size_t k = 0; k < sizeof T / sizeof *T; k++) {
        if (nobc && T[k].f >= 0x41 && T[k].f <= 0x50) continue;
        tex_t s = tex(&P, (int64_t)((32 + 2 * k) * MB), T[k].tg, T[k].f, 0, T[k].w, T[k].h, T[k].d, T[k].l); noise(s.mem, s.L.size, (uint32_t)k + 5); uint8_t *w = ref + 16 * MB; size_t at = 0; int bw, bh, bpb = nvn_fmt_bpb(T[k].f, &bw, &bh);
        if (T[k].f == 0x3F || T[k].f == 0x29) for (size_t i = 0; i < s.L.size; i += 4) *(uint32_t *)(s.mem + i) &= 0x3bdf3bdfu & (T[k].f == 0x3F ? 0x3bde7bdfu : ~0u);   // no NaN, which a copy need not keep
        if (T[k].f == 0x34) for (size_t i = 0; i < s.L.size; i += 4) *(float *)(s.mem + i) = (float)(i % 1000) / 1000;
        memset(g + 24 * MB, 0, 4 * MB);
        for (unsigned l = 0; l < T[k].l; l++) { uint32_t lw = T[k].w >> l, lh = T[k].h >> l, wb = (lw + (uint32_t)bw - 1) / (uint32_t)bw * (uint32_t)bpb, rows = (lh + (uint32_t)bh - 1) / (uint32_t)bh, n = T[k].tg == 2 ? T[k].d >> l : s.L.layers;
            if (T[k].tg == 2) nvn_deswizzle(&s.d, l, 0, s.mem, w + at, wb); else for (uint32_t z = 0; z < n; z++) nvn_deswizzle(&s.d, l, z, s.mem, w + at + (size_t)z * wb * rows, wb);
            to_buf(&s, l, 0, (int)lw, (int)lh, (int)n, a + 24 * MB + at, 0); at += (size_t)wb * rows * n; at = (at + 15) & ~15ull; }
        run(); { uint8_t *x = g + 24 * MB; size_t p = 0; for (unsigned l = 0; l < T[k].l; l++) { uint32_t lw = T[k].w >> l, lh = T[k].h >> l, wb = (lw + (uint32_t)bw - 1) / (uint32_t)bw * (uint32_t)bpb, rows = (lh + (uint32_t)bh - 1) / (uint32_t)bh, n = T[k].tg == 2 ? T[k].d >> l : s.L.layers;
            p += (size_t)wb * rows * n; while (p & 15) w[p] = x[p] = 0, p++; } same(x, w, at, T[k].n); }
        if (!k) { noise(s.mem, s.L.size, 77); mtl_tex_storage_cpu_written(&s); nvn_deswizzle(&s.d, 0, 0, s.mem, w, T[k].w * 4); to_buf(&s, 0, 0, 256, 130, 1, a + 24 * MB, 0); run(); same(g + 24 * MB, w, 256 * 130 * 4, "storage the CPU wrote again"); }
    }
    tex_t c = tex(&P, 48 * MB, NVN_TEXTURE_TARGET_2D, 0x25, NVN_TEXTURE_FLAGS_COMPRESSIBLE, 64, 64, 1, 1), z = tex(&P, 50 * MB, NVN_TEXTURE_TARGET_2D, 0x34, NVN_TEXTURE_FLAGS_COMPRESSIBLE, 64, 64, 1, 1); uint8_t *w = ref + 16 * MB;
    p_clear_tex *ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &c; ct->r = (NVNcopyRegion){0, 0, 0, 64, 64, 1}; ct->mask = 15; ct->c.f[0] = 1; ct->c.f[3] = 1; ct = rec(OP_CLEAR_TEX, sizeof *ct); ct->tex = &c; ct->r = (NVNcopyRegion){8, 4, 0, 16, 10, 1}; ct->mask = 15; ct->c.f[1] = 1;
    p_set_rt *r = rec(OP_SET_RT, sizeof *r); r->n = 1; r->color[0] = &c; r->depth = &z; p_scissor *sc = rec(OP_SCISSOR, sizeof *sc); *sc = (p_scissor){0, 0, 64, 64}; p_clear_ds *cd = rec(OP_CLEAR_DS, sizeof *cd); *cd = (p_clear_ds){0.5f, 1, 0, 0};
    sc = rec(OP_SCISSOR, sizeof *sc); *sc = (p_scissor){32, 32, 100, 8}; p_clear_color *cc = rec(OP_CLEAR_COLOR, sizeof *cc); *cc = (p_clear_color){0, 15, {0, 0, 1, 1}}; to_buf(&c, 0, 0, 64, 64, 1, a + 24 * MB, 0); to_buf(&z, 0, 0, 64, 64, 1, a + 25 * MB, 0); run();
    for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) { uint32_t q = x >= 32 && y >= 32 && y < 40 ? 0xffff0000u : x >= 8 && x < 24 && y >= 4 && y < 14 ? 0x0000ff00u : 0xff0000ffu; memcpy(w + (y * 64 + x) * 4, &q, 4); float d = 0.5f; memcpy(w + MB + (y * 64 + x) * 4, &d, 4); }
    same(g + 24 * MB, w, 64 * 64 * 4, "clears: whole, part, render target under a scissor"); same(g + 25 * MB, w + MB, 64 * 64 * 4, "depth clear");
    if (getenv("DM_VK_SHADERS")) draws(&P, g, w); else LOG("[vk test] DM_VK_SHADERS is not set: no draws");
    pads(g);
    // The guest takes memory back and gives it out again
    mtl_pool_del(g); mtl_pool_del(g + 60 * MB); mtl_alias_drop_pool(&P); mtl_guest_released(a, a + 128 * MB); mmap(g, 128 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0); noise(g, MB, 9); memcpy(ref, g, MB); mtl_pool_add(g, 32 * MB);
    v = rec(OP_COPY_B2B, 24); v[0] = a; v[1] = a + 8 * MB; v[2] = MB; run(); same(g + 8 * MB, ref, MB, "a pool over memory given back and mapped again");
    uint64_t t0 = now_ns(); for (int i = 0; i < 1000; i++) { mtl_sub_begin(); mtl_sub_commit(); } mtl_finish(); LOG("[vk test] 1000 empty submissions: %.1f us each", (double)(now_ns() - t0) / 1e6);
    { void vk_pipes_ahead(unsigned *, unsigned *, unsigned *); unsigned f, u, m; vk_pipes_ahead(&f, &u, &m); const char *e = getenv("DM_VK_PIPE_THREADS"); int on = !(e && *e == '0'); char s[200];   // ahead.inc: reading ahead finds what the draws and dispatches ask for
      snprintf(s, sizeof s, "pipelines: %u foreseen, %u of them drawn with, %u made at the draw", f, u, m); int dm_perf_any(void), late = dm_perf_any() & 64; ok(on ? late ? u + m > 20 : u > 20 && !m : !f && m > 20, s); }
    { void vk_state_calls(uint64_t *, uint64_t *); uint64_t st, kp; vk_state_calls(&st, &kp); const char *e = getenv("DM_VK_RESTATE"); int all = !(e && *e == '0'); char s[200]; snprintf(s, sizeof s, "draw state: %llu calls, %llu left out as already set", (unsigned long long)st, (unsigned long long)kp); ok(all ? !kp : kp > 100, s); }
    { int vk_look_bad(uint64_t *); uint64_t n; int b = vk_look_bad(&n); if (n || b) { char s[120]; snprintf(s, sizeof s, "remembered lookups: %llu checked, %d wrong", (unsigned long long)n, b); ok(!b, s); } }
    LOG("[vk test] %s", g_bad ? "FAILED" : "all passed");
}
