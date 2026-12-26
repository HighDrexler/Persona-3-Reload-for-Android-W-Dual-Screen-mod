// Vertex inputs a character's draw does not need. Unreal's skinned vertex shaders read a second set of four bones (locations 14 and 15) behind "more than 4 bones a vertex?", a uniform, and add morph offsets (11 and 12),
// for which a mesh without morphs binds a buffer of zeros that stands still. The GPU fetches every input of every vertex all the same: on an Adreno 740 the four cost half as much again as the rest of a small skinned
// triangle in a depth pass (0.40 -> 0.60 ms for 348,000 of them). A draw that needs neither gets a variant of its vertex shader without them (pipe_key.in). DM_VK_INS=0: as written
enum { INS_BONES = 1, INS_MORPH = 2 };
static int ins_mode(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_INS"); on = e && *e ? atoi(e) & 3 : 3; VLOG("vertex inputs a draw does not need: %s (DM_VK_INS=%d: 1 a second set of bones, 2 morph offsets)", on ? "left out" : "as written", on); } int t = ab_turn(); return t < 0 ? on : t & 2 ? on : 0; }
static void ins_find(shader *s) {
    s->ins = 0x80; if (s->e->stage != VKS_VS || (~s->e->attrs & (1u << 3 | 1u << 4))) return;
    const uint32_t *w = s->code; size_t nw = s->e->code_n / 4; uint32_t ids = w[3], V[4] = {0}; static const uint8_t LOC[4] = {14, 15, 11, 12}; int bones = 1, morph = 1, nt = 0, nu = 0; struct { size_t a, b, cmp; } t[8]; size_t use[64];
    lean_t L = {w, ids, calloc(ids, 4), calloc(ids, 4), calloc(ids, 1)}; uint32_t *lab = calloc(ids, 4); if (!L.def || !L.val || !L.nst || !lab) die("[vk] memory");
    for (size_t i = 5; i < nw && w[i] >> 16; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16;
        if (op == 71 && w[i + 2] == 30) { for (int k = 0; k < 4; k++) if (w[i + 3] == LOC[k]) L.val[w[i + 1]] = 0x80000000u + (uint32_t)k; }
        else if (op == 62) { uint32_t p = w[i + 1]; if (L.nst[p] < 2) L.nst[p]++; L.val[p] = w[i + 2]; }
        else if (op == 59) { uint32_t v = w[i + 2]; if (w[i + 3] == 1 && L.val[v] >> 31) V[L.val[v] & 3] = v; L.val[v] = 0; L.def[v] = (uint32_t)i; if (w[i + 3] != 7 || n > 4) L.nst[v] = 2; }
        else if (op == 57) for (uint32_t k = 4; k < n; k++) L.nst[w[i + k]] = 2;
        else if (op == 248) lab[w[i + 1]] = (uint32_t)i;
        else if (op == 43 || op == 46 || op == 61 || op == 65 || op == 83 || op == 124 || op == 168 || op == 172) L.def[w[i + 2]] = (uint32_t)i; }
    uint32_t var = 0, at = 0, m = 0;   // the blocks behind the test: "uniform > 4"
    for (size_t i = 5; i < nw && w[i] >> 16; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; const uint32_t *c, *b, *l, *q; uint32_t r, x, z, y;
        if (op == 247) m = w[i + 1]; if (op != 250 || w[i + 3] != m || nt >= 8 || !lab[w[i + 2]] || !lab[m] || !(i < lab[w[i + 2]] && lab[w[i + 2]] < lab[m])) continue;
        uint32_t cond = w[i + 1]; int flip = 0; for (int g = 0; g < 8 && (c = lean_def(&L, cond, 168)); g++) { cond = c[3]; flip ^= 1; }   // the translator's "not not"
        if (flip || !(c = lean_def(&L, cond, 172)) || !clip_num(&L, c[4], &r) || r != 4 || !(b = lean_def(&L, c[3], 124)) || !(l = lean_def(&L, b[3], 61)) || !(q = lean_def(&L, l[3], 65)) || *q >> 16 != 7 || !clip_num(&L, q[4], &z) || z || !clip_num(&L, q[5], &x) || !clip_num(&L, q[6], &y) || y > 3) continue;
        const uint32_t *u = lean_def(&L, q[3], 59); if (!u || u[3] != 2 || (var && (var != q[3] || at != x * 16 + y * 4))) continue;
        var = q[3]; at = x * 16 + y * 4; t[nt].a = lab[w[i + 2]]; t[nt].b = lab[m]; t[nt++].cmp = (size_t)(c - w); }
    for (size_t i = 5; i < nw && w[i] >> 16; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16, z;
        for (int k = 0; k < 4; k++) if (V[k] && op != 15 && op != 71 && op != 5 && op != 59) for (uint32_t j = 1; j < n; j++) if (w[i + j] == V[k] && ((op == 61 && j == 3) || (op == 65 && j == 3))) {
            if (k < 2) { if (nu < 64) use[nu++] = i; else bones = 0; } else if (op != 65 || n != 5 || !clip_num(&L, w[i + 4], &z) || z > 2) morph = 0; }   // an offset's fourth number would be 1, not 0
        if (op == 249 || op == 250) for (int k = 0; k < nt; k++) if (i < t[k].a || i > t[k].b) for (uint32_t j = op == 249 ? 1 : 2; j < (op == 249 ? 2u : 4u); j++) if (lab[w[i + j]] > t[k].a && lab[w[i + j]] < t[k].b) bones = 0;   // a way in past the test
        if (op == 251) bones = 0; }
    for (int u = 0; u < nu; u++) { int in = 0; for (int k = 0; k < nt; k++) in |= use[u] > t[k].a && use[u] < t[k].b; if (!in) bones = 0; }
    if (V[0] && V[1] && nu && nt && nt <= 4 && bones) { uint32_t bind = ~0u; for (size_t i = 5; i < nw && (w[i] & 0xffff) != 54; i += w[i] >> 16) if ((w[i] & 0xffff) == 71 && w[i + 1] == var && w[i + 2] == 33) bind = w[i + 3];
        for (int i = 0; i < s->e->nb; i++) if (s->b[i].binding == bind && s->b[i].kind == VKS_UBO && s->b[i].reg < 16) { s->ins |= INS_BONES; s->ins_reg = s->b[i].reg; s->ins_off = at; for (int k = 0; k < 4; k++) s->ins_cmp[k] = k < nt ? (uint32_t)t[k].cmp : 0; } }
    if (V[2] && V[3] && morph) s->ins |= INS_MORPH;
    free(L.def); free(L.val); free(L.nst); free(lab);
    static unsigned a, nb, nm; a++; nb += s->ins & 1; nm += s->ins >> 1 & 1; if (V[0] && V[1] && V[2] && V[3] && !(s->ins & INS_BONES)) RED_FEW(8, "vertex shader %016llx: its second set of bones is not understood and stays", (unsigned long long)s->key); if (V[2] && V[3] && !(s->ins & INS_MORPH)) RED_FEW(8, "vertex shader %016llx: its morph offsets are not understood and stay", (unsigned long long)s->key);
    if (!(a % 50)) VLOG("vertex inputs: of %u skinned vertex shaders %u can do without a second set of bones, %u without morph offsets", a, nb, nm);
}
static uint32_t ins_locs(int in) { return (in & INS_BONES ? 3u << 14 : 0) | (in & INS_MORPH ? 3u << 11 : 0); }
static int ins_can(shader *vs, int topo) { int on = ins_mode(); if (!on || topo != 2 || vs->e->stage != VKS_VS) return 0; if (!vs->ins) ins_find(vs); return vs->ins & on; }
static int ins_same(const uint32_t *attr) { return attr[11] == attr[12]; }   // both morph offsets read the same place: the buffer of zeros
static int ins_out(shader *vs, int topo) {   // what the draw about to be recorded can do without
    int c = ins_can(vs, topo), r = 0; if (!c) return 0;
    if (c & INS_BONES) { const p_bind_buf *u = &S.ubo[0][vs->ins_reg]; uint32_t n = 99; if (u->addr && vs->ins_off + 4u <= u->size) gpu_peek(u->addr + vs->ins_off, &n, 4); if (n <= 4) r |= INS_BONES; else { static unsigned k; if (++k == 1 || !(k % 20000)) VLOG("draw %u with %u bones a vertex", k, n); } }
    if (c & INS_MORPH && S.nattr > 12 && ins_same(S.attr)) { va_st a; memcpy(&a, &S.attr[11], 4); int z = a.stream > 15 || !a.fmt || !S.vbuf[a.stream & 15].address || !S.vbuf[a.stream & 15].size;
        if (!z && !S.stream[a.stream].stride) { uint32_t q[3] = {1, 1, 1}; gpu_peek(S.vbuf[a.stream].address + a.offset, q, 12); z = !(q[0] | q[1] | q[2]); }
        if (z) r |= INS_MORPH; else { static unsigned k; if (++k == 1 || !(k % 20000)) VLOG("draw %u with morph offsets, stride %u", k, (unsigned)S.stream[a.stream & 15].stride); } }
    return r;
}
static uint32_t *ins_patch(const shader *s, size_t *nw_, int in) {   // the inputs become zeros, the test for more than 4 bones false
    const uint32_t *w = s->code; size_t nw = *nw_, at = 5; uint32_t ids = w[3], id = ids, *nul = calloc(ids, 4), *o = malloc((nw + 64) * 4), drop = ins_locs(in); uint8_t *k = calloc(ids, 1); if (!nul || !o || !k) die("[vk] memory");
    for (size_t i = 5; i < nw && (w[i] & 0xffff) != 54; i += w[i] >> 16) if ((w[i] & 0xffff) == 71 && w[i + 2] == 30 && w[i + 3] < 32 && drop >> w[i + 3] & 1) k[w[i + 1]] = 1; else if ((w[i] & 0xffff) == 59 && k[w[i + 2]] == 1) k[w[i + 2]] = w[i + 3] == 1 ? 2 : 0;
    for (uint32_t v = 0; v < ids; v++) if (k[v] == 1) k[v] = 0; memcpy(o, w, 20);
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; if (op == 65 && k[w[i + 3]]) k[w[i + 2]] = 3; else if (op == 61 && k[w[i + 3]]) nul[w[i + 1]] = 1; }   // the types that need a zero
    int fn = 0; for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16;
        if ((op == 71 || op == 5) && k[w[i + 1]] == 2) continue;
        if ((op == 59 || op == 65) && k[w[i + 2]]) continue;
        if (op == 15) { size_t h = at; uint32_t j = 3; memcpy(o + at, w + i, 12); at += 3; for (; j < n; j++) { o[at++] = w[i + j]; if (!(w[i + j] >> 24)) { j++; break; } } for (; j < n; j++) if (k[w[i + j]] != 2) o[at++] = w[i + j]; o[h] = (uint32_t)(at - h) << 16 | 15; continue; }
        if (op == 54 && !fn) { fn = 1; for (uint32_t t = 0; t < ids; t++) if (nul[t]) { uint32_t c[3] = {3u << 16 | 46, t, id}; memcpy(o + at, c, 12); at += 3; nul[t] = id++; if (at > nw + 60) die("[vk] vertex inputs"); } }
        if (op == 61 && k[w[i + 3]]) { uint32_t c[4] = {4u << 16 | 83, w[i + 1], w[i + 2], nul[w[i + 1]]}; memcpy(o + at, c, 16); at += 4; continue; }
        memcpy(o + at, w + i, n * 4); if (in & INS_BONES && op == 172) for (int c = 0; c < 4; c++) if (s->ins_cmp[c] == i) o[at + 3] = o[at + 4], o[at + 4] = w[i + 4];   // 4 > 4
        at += n; }
    o[3] = id; *nw_ = at; free(nul); free(k); return o;
}
