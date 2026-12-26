// What recording a frame costs the replay thread, without the game: DM_VK_BENCH=<frames>, with DM_VK_SHADERS and DM_VK_PIPES as the game has them. A frame shaped like Persona 3 Reload's entrance hall of Tartarus
// (1,623 draws: shadows, depth, six targets, lights, the effects after them) from the game's own shaders and vertex formats, its constants and texture handles where the shaders look for them (uniform slot 13), at
// new places in every frame as the game's ring gives them, in as many memory blocks as the game has. Every triangle has no area: the GPU has next to nothing to do. The picture means nothing; pc.sh and the game check that.
#include "vk_shaders.h"
const vks_bind *vk_test_binds(uint64_t key, int *n, uint32_t *attrs); int vk_test_fmt(int f);
typedef struct { uint64_t sh[2], blend[8]; uint32_t attr[32]; int32_t cf[8], df, sf; uint32_t chmask, divisor; uint8_t nrt, samples, topo, mode, clamp, blend_en, logic, a2c; } b_row;   // vkp_row
typedef struct { b_row r; prog_t p; uint32_t slots[2], deep[2]; uint64_t at[2][16]; int streams; } b_draw;   // slots: the uniform slots its shaders read; deep: those of 4 KB; at: the ones that stay from draw to draw
enum { B_BLK = 374, B_BLKSZ = 256 << 10, B_RINGS = 3 };
static uint8_t *b_mem; static uint64_t b_used; static uint8_t *b_rec; static size_t b_at, b_cap = 24 << 20;
static uint64_t b_take(uint64_t n) { uint64_t o = b_used % (2 * B_BLKSZ); if (o + n > B_BLKSZ) b_used += 2 * B_BLKSZ - o; uint64_t a = (uintptr_t)b_mem + b_used; b_used += (n + 255) & ~255ull; if (b_used > (uint64_t)(B_BLK - 1) * 2 * B_BLKSZ) { LOG("[vk bench] out of memory blocks"); exit(3); } return a; }   // blocks with gaps between, as the game's pools lie
static void *b_put(uint32_t op, size_t n) { op_hdr h = {op, (uint32_t)(8 + ((n + 7) & ~7ull))}; if (b_at + h.size > b_cap) { LOG("[vk bench] a frame of more than %zu bytes", b_cap); exit(3); } memcpy(b_rec + b_at, &h, 8); void *p = b_rec + b_at + 8; memset(p, 0, h.size - 8); b_at += h.size; return p; }
static int b_fmt(int vk) { for (int f = 1; f < 256; f++) if (vk_test_fmt(f) == vk) return f; return 0; }
static tex_t *b_tex(int target, int fmt, int flags, uint32_t w, uint32_t h, uint32_t d) { tex_t *t = calloc(1, sizeof *t); static pool_t P; P.mem = b_mem; P.size = (uint64_t)B_BLK * 2 * B_BLKSZ; *t = tex(&P, 0, target, fmt, flags, w, h, d, 1); uint64_t a = b_take(t->L.size + 4096); a = (a + 4095) & ~4095ull; t->off = (int64_t)(a - (uintptr_t)b_mem); t->mem = (uint8_t *)a; return t; }
static int b_id(const vks_bind *b, unsigned k) { if (b->kind == VKS_TBUF) return 450 + (int)(k % 32); if (b->flags & VKS_SHADOW) return 490; switch (b->dim) { case VKS_2D: return 1 + (int)(k % 256); case VKS_3D: return 300 + (int)(k % 64); case VKS_CUBE: return 400 + (int)(k % 4); case VKS_CUBEA: return 410; case VKS_2DA: return 411; default: return 1; } }
static void b_fill(const b_draw *d, int st, const uint64_t at[16], unsigned seed) {   // the words the shader takes its textures' handles and buffers' addresses from
    int n = 0; uint32_t x; const vks_bind *b = d->r.sh[st] ? vk_test_binds(d->r.sh[st], &n, &x) : NULL; static uint64_t table; if (!table) table = b_take(65536);
    for (int i = 0; i < n; i++, b++) {
        if (b->kind == VKS_SSBO_UBO) { memcpy((void *)(at[b->reg] + b->off[0]), &table, 8); continue; } if (b->kind != VKS_TEX && b->kind != VKS_TBUF) continue;
        uint32_t id = (uint32_t)b_id(b, seed + b->off[0] / 4u), s = 1 + (seed + b->off[1] / 4u) % 12, w0 = b->ty ? id : id | s << 20, w1 = b->ty == 1 ? s << 20 : s;
        memcpy((void *)(at[b->bank[0] - 3] + b->off[0]), &w0, 4); if (b->ty == 1 || b->ty == 2) memcpy((void *)(at[b->bank[1] - 3] + b->off[1]), &w1, 4); }
}
static int b_ok(b_draw *d) {   // which slots a pipeline of the list reads; 0: it does more than this frame provides
    d->slots[0] = d->slots[1] = d->deep[0] = d->deep[1] = 0;
    for (int st = 0; st < 2; st++) {
        int n = 0; uint32_t at; if (!d->r.sh[st]) { if (!st) return 0; continue; } const vks_bind *b = vk_test_binds(d->r.sh[st], &n, &at); if (!b) return 0;
        for (int i = 0; i < n; i++, b++) switch (b->kind) {
            case VKS_UBO: case VKS_UBO_PTR: if (b->reg > 15) return 0; d->slots[st] |= 1u << b->reg; break;
            case VKS_SSBO_UBO: if (b->reg > 15 || b->off[0] > 4080) return 0; d->slots[st] |= 1u << b->reg; if (b->off[0] > 1016) d->deep[st] |= 1u << b->reg; break;
            case VKS_TEX: case VKS_TBUF: for (int k = 0; k < (b->ty == 1 || b->ty == 2 ? 2 : 1); k++) { if (b->bank[k] < 3 || b->bank[k] > 18 || b->off[k] > 4080) return 0; d->slots[st] |= 1u << (b->bank[k] - 3); if (b->off[k] > 1016) d->deep[st] |= 1u << (b->bank[k] - 3); } break;
            case VKS_C0: case VKS_C1: case VKS_SUPPORT: break;
            default: return 0; } }
    return d->r.samples <= 1 && d->r.topo == 2;
}
// DM_VK_BENCH_GO=<n>: every nth frame one of the 256 pictures goes and another takes its ID, as while the game streams its textures (1 to 4 times a second in play)
static pool_t b_pools[256]; static tex_t *b_pics[256];
static void b_go(int n) { int i = n % 256; tex_t *t = b_pics[i]; mtl_alias_drop_pool(&b_pools[i]); t->serial = nvn_new_serial(); mtl_reg_tex(1 + i, t, NULL); }
// DM_VK_LOOKCHECK=1: while the frames are recorded, a second thread changes what the replay remembers, as the game's threads do: textures and samplers under other IDs or gone, blocks of memory taken and given back
static _Atomic int b_stirs, b_stir_on; static tex_t *b_alt[6][4];
static void *b_stir(void *a) {
    uint32_t r = 12345; uint8_t *spare = a; static const int ID[4] = {1, 300, 400, 450}, NID[4] = {256, 64, 4, 32};
    while (b_stir_on) { r = r * 1664525 + 1013904223; int k = r >> 28 & 3, id = ID[k] + (int)((r >> 8 & 0xffff) % (uint32_t)NID[k]);
        switch (r >> 25 & 7) { case 0: mtl_reg_tex_gone(id); break; case 1: { samp_par sp = {.minf = 1 + (int)(r >> 5 & 3), .magf = (int)(r >> 7 & 1), .ws = (int)(r >> 3 & 1), .lod_max = 15, .aniso = 1}; mtl_reg_samp(1 + (int)((r >> 9) % 12), &sp); break; }
            case 2: mtl_pool_del(spare); mtl_guest_released((uintptr_t)spare, (uintptr_t)spare + B_BLKSZ); mtl_pool_add(spare, B_BLKSZ); break; case 3: mtl_pool_add(b_mem, B_BLKSZ); mtl_pool_del(b_mem); break; default: mtl_reg_tex(id, b_alt[k][r >> 4 & 3], NULL); }
        struct timespec t = {0, 200000}; nanosleep(&t, NULL); b_stirs++; }
    return NULL;
}
// DM_VK_BENCH_COLD=<MB>: so much other memory is written before each frame, more than the caches hold. In play a frame's commands and constants come fresh from another core and the game has used the caches for its own
// in between; three frames in turns out of warm caches cost a third of that
static __attribute__((noinline)) void b_cold(void) { static uint8_t *m; static size_t n; static uint8_t v; if (!n) { const char *e = getenv("DM_VK_BENCH_COLD"); n = e ? (size_t)atoi(e) << 20 : 1; if (n > 1) m = malloc(n); } if (m) { v++; for (size_t i = 0; i < n; i += 64) m[i] = v; } }
static int b_cmp(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
#ifdef _WIN32
void pc_prof(int on);   // pc_main.c: where the thread is, a thousand times a second
#endif
static void bench(int frames) {
    static const struct { int nrt, cf, df, draws, passes; const char *n; } K[] = {{0, 0, 126, 426, 2, "shadows"}, {0, 0, 130, 451, 2, "depth"}, {6, 97, 130, 239, 1, "six targets"}, {1, 97, 130, 267, 4, "lights"}, {1, 91, 130, 200, 1, "velocity"}, {1, 97, 0, 14, 14, "effects"}, {1, 37, 0, 13, 13, "effects"}, {1, 122, 0, 13, 13, "effects"}}; enum { NK = sizeof K / sizeof *K, MAXR = 48 };
    const char *path = getenv("DM_VK_PIPES"); FILE *f = path ? fopen(path, "rb") : NULL; uint32_t h[4]; if (!f || !getenv("DM_VK_SHADERS")) { LOG("[vk bench] DM_VK_SHADERS and DM_VK_PIPES name the game's library and list"); return; }
    mtl_set_tex_pool_n(1024); mtl_set_samp_pool_n(64); mtl_queue_activate(nvn_new_serial()); b_rec = malloc(b_cap); b_mem = mmap(NULL, (size_t)B_BLK * 2 * B_BLKSZ, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); for (int i = 0; i < B_BLK; i++) mtl_pool_add(b_mem + (size_t)i * 2 * B_BLKSZ, B_BLKSZ);
    // The list: its last part, what the Thor itself drew with, comes first
    static b_draw D[NK][MAXR]; int nd[NK] = {0}; b_row *all = NULL; int na = 0;
    while (fread(h, 16, 1, f) == 1 && (h[0] == 0x31504b56 || h[0] == 0x32504b56)) { size_t each = h[0] == 0x31504b56 ? sizeof(b_row) : sizeof(b_row) + 16; if (h[0] == 0x31504b56) fseek(f, 8l * h[2], SEEK_CUR); uint8_t row[sizeof(b_row) + 16];
        for (uint32_t i = 0; (h[0] == 0x32504b56 || i < h[1]) && fread(row, each, 1, f) == 1; i++) { uint64_t gs = 0; if (each > sizeof(b_row)) memcpy(&gs, row + sizeof(b_row), 8); if (gs) continue; if (!(na & 255)) all = realloc(all, (size_t)(na + 256) * sizeof *all); memcpy(&all[na++], row, sizeof *all); } if (h[0] == 0x32504b56) break; }
    fclose(f);
    for (int i = na; i--;) for (int k = 0; k < NK; k++) { const b_row *r = &all[i]; if (r->nrt != K[k].nrt || (r->nrt && r->cf[0] != K[k].cf) || r->df != K[k].df || nd[k] == (K[k].draws < MAXR ? K[k].draws : MAXR)) continue; b_draw *d = &D[k][nd[k]]; memset(d, 0, sizeof *d); d->r = *r; if (b_ok(d)) nd[k]++; }
    // Textures of each kind, small, and samplers
    for (int i = 0; i < 256; i++) { b_pics[i] = b_tex(NVN_TEXTURE_TARGET_2D, 0x25, 0, 4, 4, 1); b_pools[i] = *b_pics[i]->pool; b_pics[i]->pool = &b_pools[i]; mtl_reg_tex(1 + i, b_pics[i], NULL); } for (int i = 0; i < 64; i++) mtl_reg_tex(300 + i, b_tex(NVN_TEXTURE_TARGET_3D, 0x25, 0, 4, 4, 4), NULL); for (int i = 0; i < 4; i++) mtl_reg_tex(400 + i, b_tex(NVN_TEXTURE_TARGET_CUBEMAP, 0x25, 0, 4, 4, 1), NULL);
    mtl_reg_tex(410, b_tex(NVN_TEXTURE_TARGET_CUBEMAP_ARRAY, 0x25, 0, 4, 4, 6), NULL); mtl_reg_tex(411, b_tex(NVN_TEXTURE_TARGET_2D_ARRAY, 0x25, 0, 4, 4, 2), NULL); mtl_reg_tex(490, b_tex(NVN_TEXTURE_TARGET_2D, 0x34, NVN_TEXTURE_FLAGS_COMPRESSIBLE, 4, 4, 1), NULL); for (int i = 0; i < 32; i++) mtl_reg_tex(450 + i, b_tex(NVN_TEXTURE_TARGET_BUFFER, 0x2B, 0, 1024, 1, 1), NULL);
    for (int i = 1; i <= 12; i++) { samp_par sp = {.minf = 1 + i % 5, .magf = 1, .ws = i % 3, .lod_max = 15, .aniso = 1}; mtl_reg_samp(i, &sp); }
    int stir = getenv("DM_VK_LOOKCHECK") != NULL; for (int i = 0; i < 4; i++) { b_alt[0][i] = b_tex(NVN_TEXTURE_TARGET_2D, 0x25, 0, 8, 4 + i, 1); b_alt[1][i] = b_tex(NVN_TEXTURE_TARGET_3D, 0x25, 0, 8, 4, 4 + i); b_alt[2][i] = b_tex(NVN_TEXTURE_TARGET_CUBEMAP, 0x25, 0, 8 + 4 * i, 8 + 4 * i, 1); b_alt[3][i] = b_tex(NVN_TEXTURE_TARGET_BUFFER, 0x2B, 0, 256 * (i + 1), 1, 1); }
    uint64_t vb = b_take(65536), ib = b_take(4096); static tex_t *C_[NK][8], *Z[NK]; int draws = 0, ubos = 0;
    for (int k = 0; k < NK; k++) { if (!nd[k]) { LOG("[vk bench] the list has no pipelines for %s", K[k].n); continue; } const b_row *r = &D[k][0].r; for (int i = 0; i < r->nrt; i++) C_[k][i] = b_tex(NVN_TEXTURE_TARGET_2D, b_fmt(r->cf[i]), NVN_TEXTURE_FLAGS_COMPRESSIBLE, 64, 64, 1); if (r->df) Z[k] = b_tex(NVN_TEXTURE_TARGET_2D, b_fmt(r->df), NVN_TEXTURE_FLAGS_COMPRESSIBLE, 64, 64, 1);
        for (int j = 0; j < nd[k]; j++) { b_draw *d = &D[k][j]; d->p.nstage = d->r.sh[1] ? 2 : 1; d->p.serial = nvn_new_serial(); vk_test_prog(d->p.serial, d->r.sh, d->p.nstage); for (int st = 0; st < 2; st++) { for (int s = 0; s < 16; s++) if (d->slots[st] >> s & 1) d->at[st][s] = b_take(4096); b_fill(d, st, d->at[st], (unsigned)(k * 50 + j)); }
            int n; uint32_t at = 0; vk_test_binds(d->r.sh[0], &n, &at); for (int a = 0; a < 32; a++) if (at >> a & 1) { va_st v; memcpy(&v, &d->r.attr[a], 4); if (v.stream < 16 && (int)v.stream >= d->streams) d->streams = (int)v.stream + 1; } } }
    // Three frames that differ in where the constants lie
    size_t start[B_RINGS];
    for (int fr = 0; fr < B_RINGS; fr++) { start[fr] = b_at; draws = ubos = 0;
        for (int k = 0; k < NK; k++) { if (!nd[k]) continue; int each = K[k].draws / K[k].passes, last = -1;
            for (int i = 0; i < K[k].draws; i++) {
                if (!(i % each) && i / each < K[k].passes) { p_set_rt *r = b_put(OP_SET_RT, sizeof *r); r->n = K[k].nrt; for (int c = 0; c < r->n; c++) r->color[c] = C_[k][c]; r->depth = Z[k]; p_viewports *vp = b_put(OP_VIEWPORTS, sizeof *vp); vp->n = 1; vp->v[0][2] = vp->v[0][3] = 64; vp->origin = NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT + 1; *(p_scissor *)b_put(OP_SCISSOR, sizeof(p_scissor)) = (p_scissor){0, 0, 64, 64}; last = -1; }
                int j = i * nd[k] / K[k].draws; b_draw *d = &D[k][j]; draws++;
                if (j != last) { last = j; p_bind_program *b = b_put(OP_BIND_PROGRAM, sizeof *b); b->prog = &d->p; b->stages = 0x1f; p_bind_state *bs;
                    for (int t = 0; t < d->r.nrt; t++) if (d->r.blend_en >> t & 1) { bs = b_put(OP_BIND_STATE, sizeof *bs); memcpy(bs->bytes, &d->r.blend[t], 8); }
                    bs = b_put(OP_BIND_STATE, sizeof *bs); bs->kind = 1; { color_st c = {d->r.blend_en, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS}; memcpy(bs->bytes, &c, sizeof c); } bs = b_put(OP_BIND_STATE, sizeof *bs); bs->kind = 2; memcpy(bs->bytes, &d->r.chmask, 4);
                    bs = b_put(OP_BIND_STATE, sizeof *bs); bs->kind = 4; { poly_st c = {NVN_FACE_NONE, (unsigned)j & 1, NVN_POLYGON_MODE_FILL, 0}; memcpy(bs->bytes, &c, sizeof c); } bs = b_put(OP_BIND_STATE, sizeof *bs); bs->kind = 5; { ds_st c = {d->r.df != 0, d->r.df != 0 && !d->r.blend_en, NVN_DEPTH_FUNC_GEQUAL, 0, 8, 8, 1, 1, 1, 1, 1, 1}; memcpy(bs->bytes, &c, sizeof c); }
                    p_bind_vattr *va = b_put(OP_BIND_VATTR, sizeof *va); va->n = 32; memcpy(va->st, d->r.attr, sizeof va->st); p_bind_vstream *vs = b_put(OP_BIND_VSTREAM, sizeof *vs); vs->n = 16; for (int s = 0; s < 16; s++) vs->st[s] = (vs_st){16, d->r.divisor >> s & 1}; }
                uint64_t lasts[16]; for (int st = 0; st < 2; st++) { uint64_t at[16]; memcpy(at, d->at[st], sizeof at); int low = d->slots[st] ? __builtin_ctz(d->slots[st]) : 0;
                    for (int s = 0; s < 16; s++) if (d->slots[st] >> s & 1) { uint32_t n = d->deep[st] >> s & 1 ? 4096 : 1024; if (s == 13 || s == low) at[s] = b_take(n); else n = 4096; *(p_bind_ubo_small *)b_put(OP_BIND_UBO_SMALL, sizeof(p_bind_ubo_small)) = (p_bind_ubo_small){(uint16_t)st, (uint16_t)s, n, at[s]}; ubos++; }
                    b_fill(d, st, at, (unsigned)(k * 50 + i / 2)); memcpy(lasts, at, sizeof at); }
                if (stir && !(i % 7) && d->slots[1] >> 13 & 1) { int n; uint32_t x; const vks_bind *b = vk_test_binds(d->r.sh[1], &n, &x); for (; n--; b++) if (b->kind == VKS_TEX && b->dim == VKS_2D && b->bank[0] == 16) { uint64_t *u = b_put(OP_UPDATE_UB, 20); u[0] = lasts[13] + b->off[0]; u[1] = 4; uint32_t w = 1 + (uint32_t)(i * 3) % 256 | (b->ty ? 0 : 1u << 20); memcpy(u + 2, &w, 4); break; } }   // the list itself changes a handle: the GPU does so later
                for (int s = 0; s < d->streams; s++) *(p_bind_vbuf1 *)b_put(OP_BIND_VBUF1, sizeof(p_bind_vbuf1)) = (p_bind_vbuf1){(uint32_t)s, 65536 - 256 * (uint32_t)(j + s), vb + 256 * (uint64_t)(j + s)};
                *(p_draw_idx *)b_put(OP_DRAW_IDX, sizeof(p_draw_idx)) = (p_draw_idx){.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .itype = 1, .count = 3, .instances = 1, .base_instance = i, .ibuf = ib}; } }
        b_put(OP_END, 0); }
    LOG("[vk bench] a frame: %d draws of %d+%d+%d+%d+%d+%d+%d+%d pipelines, %d uniform binds, %zu KB of records, %llu MB of memory in %d blocks", draws, nd[0], nd[1], nd[2], nd[3], nd[4], nd[5], nd[6], nd[7], ubos, start[1] >> 10, (unsigned long long)(b_used >> 21), B_BLK);
    const char *ge = getenv("DM_VK_BENCH_GO"); int go = ge ? atoi(ge) : 0; double *ms = malloc((size_t)frames * sizeof *ms); int *how = malloc((size_t)frames * sizeof *how), dm_perf(void); void vk_split_tell(uint64_t); uint64_t fence = 0; int warm = 12, dm_perf_any(void); void dm_perf_frame(uint64_t);
    pthread_t th; if (stir) { b_stir_on = 1; pthread_create(&th, NULL, b_stir, b_mem + (size_t)(B_BLK - 1) * 2 * B_BLKSZ); }
    for (int i = -warm; i < frames; i++) {
#ifdef _WIN32
        if (!i) pc_prof(1);
#endif
        if (!i) vk_split_tell(1);
        if (go && i > 0 && !(i % go)) b_go(i / go);
        if (go) { void vk_test_presents(unsigned), vk_tables(char *, size_t); vk_test_presents(1); if (i > 0 && !(i % 5000)) { char b[300]; vk_tables(b, sizeof b); LOG("[vk bench] soak, frame %d: %s", i, b); } }   // each frame shown, for what rests a number of them
        b_cold(); uint64_t t = now_ns(); mtl_sub_begin(); mtl_exec(b_rec + start[(i + warm) % B_RINGS]); fence = mtl_sub_commit(); t = now_ns() - t; if (i >= 0) ms[i] = (double)t / 1e6, how[i] = dm_perf(); else if (i == -warm) LOG("[vk bench] the first frame, with its pipelines: %.0f ms", (double)t / 1e6);
        if (!mtl_wait(fence, 20000000000ull)) { LOG("[vk bench] a frame does not end"); return; } if (dm_perf_any()) dm_perf_frame(0); }
#ifdef _WIN32
    pc_prof(0);
#endif
    if (stir) { b_stir_on = 0; pthread_join(th, NULL); int n = b_stirs; void vk_look_told(uint64_t *, uint64_t *); uint64_t c, bad; vk_look_told(&c, &bad); LOG("[vk bench] %llu handles and what they name checked while another thread made %d changes: %llu wrong", (unsigned long long)c, n, (unsigned long long)bad); }
    for (int p = 0; p < 256 && dm_perf_any(); p++) { double *q = malloc((size_t)frames * sizeof *q); int n = 0; for (int i = 0; i < frames; i++) if (how[i] == p) q[n++] = ms[i]; if (n && n < frames) { qsort(q, (size_t)n, sizeof *q, b_cmp); LOG("[vk bench] switches %3d: %.3f ms in the middle, %.3f at 10 of 100, %.3f the fastest (%d frames)", p, q[n / 2], q[n / 10], q[0], n); } free(q); }
    { int on = 0; for (int i = 0; i < frames; i++) on += (how[i] & 128) != 0; if (on) vk_split_tell((uint64_t)on); } free(how); qsort(ms, (size_t)frames, sizeof *ms, b_cmp); { double sum = 0; for (int i = 0; i < frames; i++) sum += ms[i]; LOG("[vk bench] %d frames: %.3f ms in the middle, %.3f the fastest, %.3f at 90 of 100, %.3f at 99, %.3f on average; %.2f us a draw", frames, ms[frames / 2], ms[0], ms[frames * 9 / 10], ms[frames * 99 / 100], sum / frames, ms[frames / 2] * 1000 / draws); }
}
