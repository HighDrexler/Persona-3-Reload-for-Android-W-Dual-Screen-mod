// Unreal's global clip plane. Every vertex shader of the scene writes the console's eight clip distances: seven zeros and the vertex's distance from View.GlobalClippingPlane, which is all zeros but while a planar
// reflection is drawn. The clipper of a tiled GPU still takes eight planes for every triangle, once to sort it into tiles and once a tile, and a distance of 0 lies on each of them. A draw whose plane is
// zero gets a variant of its vertex shader without them (pos_patch; pipe_key.nc). DM_VK_CLIP=0: as written, 2: never clipped (a test: wrong while a plane is set)
// DM_VK_AB=<frames>: one run compares, taking turns: neither, without clip distances, without needless vertex inputs (ins.inc) and repeated clears, both. DM_VK_TIMES' tables name the turn (ab.py reads them)
static int ab_turn(void) { static int n = -1; if (n < 0) { const char *e = getenv("DM_VK_AB"); n = e ? atoi(e) : 0; } return n > 0 ? (int)(N.presents / (uint64_t)n % 4) : -1; }
static int ab_turn_off(void) { int t = ab_turn(); return t >= 0 && !(t & 2); }
enum { CLIP_KEEP = 1, CLIP_NONE, CLIP_PLANE };   // no such outputs or not understood; nothing but zeros; a plane at byte clip_off of uniform slot clip_reg
static int clip_mode(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_CLIP"); on = e && *e ? atoi(e) : 1; if (!g_feat.shaderClipDistance) on = 0; VLOG("clip distances of draws without a clip plane: %s (DM_VK_CLIP)", on ? on == 2 ? "left out everywhere" : "left out" : "as written"); } int t = ab_turn(); return t < 0 ? on : on && (t & 1); }
static int clip_num(const lean_t *L, uint32_t id, uint32_t *v) { const uint32_t *d = lean_def(L, id, 43); if (!d || *d >> 16 != 4) return 0; *v = d[3]; return 1; }
static void clip_find(shader *s) {
    s->clip = CLIP_KEEP; if (s->e->stage != VKS_VS) return;
    const uint32_t *w = s->code; size_t nw = s->e->code_n / 4; uint32_t ids = w[3], T = 0, M = 0, P = 0, V = 0, var = 0, row = 0; int bad = 0, zero = 0;
    for (size_t i = 5; i < nw && (w[i] & 0xffff) != 54 && w[i] >> 16; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff;
        if (op == 72 && w[i + 3] == 11 && w[i + 4] == 3) { T = w[i + 1]; M = w[i + 2]; } else if (op == 32 && T && w[i + 2] == 3 && w[i + 3] == T) P = w[i + 1]; else if (op == 59 && P && w[i + 1] == P) V = w[i + 2]; }
    if (!V) return;
    lean_t L = {w, ids, calloc(ids, 4), calloc(ids, 4), calloc(ids, 1)}; if (!L.def || !L.val || !L.nst) die("[vk] memory");
    for (size_t i = 5; i < nw && w[i] >> 16; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16;
        if (op == 62) { uint32_t p = w[i + 1]; if (L.nst[p] < 2) L.nst[p]++; L.val[p] = w[i + 2]; }
        else if (op == 59) { L.def[w[i + 2]] = (uint32_t)i; if (w[i + 3] != 7 || n > 4) L.nst[w[i + 2]] = 2; }
        else if (op == 57) for (uint32_t k = 4; k < n; k++) L.nst[w[i + k]] = 2;
        else if (op == 43 || op == 46 || op == 61 || op == 65 || op == 83 || op == 129) L.def[w[i + 2]] = (uint32_t)i; }
    for (size_t i = 5; i < nw && w[i] >> 16 && !bad; i += w[i] >> 16) {
        if ((w[i] & 0xffff) != 62) continue;
        const uint32_t *c = lean_def(&L, w[i + 1], 65), *f, *l, *q; uint32_t m, k, r, x, b0; if (w[i + 1] == V) bad = 1; if (!c || c[3] != V || !clip_num(&L, c[4], &m) || m != M) continue;
        if (lean_const(&L, w[i + 2], 0)) { zero = 1; continue; }
        if (*c >> 16 != 6 || !clip_num(&L, c[5], &k) || k || !(f = lean_def(&L, w[i + 2], 129))) { bad = 1; continue; }
        int hit = 0; for (int o = 3; o < 5 && !hit; o++) if ((l = lean_def(&L, f[o], 61)) && (q = lean_def(&L, l[3], 65)) && *q >> 16 == 7 && clip_num(&L, q[4], &b0) && !b0 && clip_num(&L, q[5], &r) && clip_num(&L, q[6], &x) && x == 3) {   // the last sum: + plane.w
            const uint32_t *u = lean_def(&L, q[3], 59); if (!u || u[3] != 2 || (var && (var != q[3] || row != r))) continue;
            var = q[3]; row = r; hit = 1; }
        if (!hit) bad = 1; }
    if (!bad && var) {   // its x, y and z are read too, from the same place
        uint32_t seen = 0, b0, r, x, bind = ~0u; for (size_t i = 5; i < nw && w[i] >> 16; i += w[i] >> 16) { if ((w[i] & 0xffff) == 71 && w[i + 1] == var && w[i + 2] == 33) bind = w[i + 3]; if (w[i] == (7u << 16 | 65) && w[i + 3] == var && clip_num(&L, w[i + 4], &b0) && !b0 && clip_num(&L, w[i + 5], &r) && r == row && clip_num(&L, w[i + 6], &x) && x < 4) seen |= 1u << x; }
        if (seen == 15) for (int i = 0; i < s->e->nb; i++) if (s->b[i].binding == bind && s->b[i].kind == VKS_UBO && s->b[i].reg < 16) { s->clip = CLIP_PLANE; s->clip_reg = s->b[i].reg; s->clip_off = row * 16; } }
    else if (!bad && zero) s->clip = CLIP_NONE;
    free(L.def); free(L.val); free(L.nst);
    static unsigned n[4]; n[s->clip]++; if (bad || (var && s->clip == CLIP_KEEP)) RED_FEW(8, "the clip distances of vertex shader %016llx are not understood: they stay", (unsigned long long)s->key);
    if (!((n[1] + n[2] + n[3]) % 100)) VLOG("clip distances: %u vertex shaders with a plane, %u with zeros, %u not understood", n[3], n[2], n[1]);
}
static int clip_can(shader *vs, int topo, const shader *gs) { if (!clip_mode() || gs || topo != 2 || vs->e->stage != VKS_VS) return 0; if (!vs->clip) clip_find(vs); return vs->clip != CLIP_KEEP; }   // points take their size from the outputs pos_patch drops as well
static int clip_out(shader *vs, int topo, const shader *gs) {   // the draw about to be recorded can do without
    if (!clip_can(vs, topo, gs)) return 0; if (vs->clip == CLIP_NONE || clip_mode() == 2) return 1;
    const p_bind_buf *u = &S.ubo[0][vs->clip_reg]; float p[4]; if (!u->addr || vs->clip_off + 16u > u->size) return 0;
    gpu_peek(u->addr + vs->clip_off, p, 16); if (p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 0) return 1;
    static unsigned n; if (++n == 1 || !(n % 20000)) VLOG("draw %u with a clip plane: %g %g %g %g", n, p[0], p[1], p[2], p[3]); return 0;
}
