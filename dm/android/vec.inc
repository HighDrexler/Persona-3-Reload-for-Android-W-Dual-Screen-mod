// Storage buffers read four words at a time (2026-12-22). A console shader reads a primitive's transform, light or material as vectors out of global memory; the translator makes each component a load of its own from an
// array of words, at an index it computes anew: (base + offset - (base & ~63)) >> 2. The driver cannot see that four of them lie side by side, nor that nobody writes the buffer, so a vertex of a static mesh costs 15 loads
// in every pass. Here each index is taken apart into a sum of terms and a constant. Where every term is a multiple of 16, the constant names the component, and loads with the same terms share one vector, from a second
// variable at the same binding that is marked as never written. The base is the one term that is not known: the draw looks (vec_mis), and a base that is not a multiple of 16 gets the shader as written (pipe_key.mis).
// Only in graphics shaders that write no memory. DM_VK_VEC=0: as written
// Some of these buffers are a short table read at fixed places: the sky's light, 7 vectors that the pass over the whole picture (reflections and sky, the dearest of them) reads for every pixel. Nothing in the index changes
// within a draw, so such a buffer becomes a uniform buffer just as long as what is read (fix_find), which the driver can keep in its constant registers; storage memory it loads again each time. DM_VK_FIX=0: as storage
static int vec_mode(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_VEC"); on = !(e && *e == '0'); VLOG("storage buffers read %s (DM_VK_VEC)", on ? "four words at a time" : "as written"); } return on; }
static int vec_mis(const shader *s, int st) {   // a base of the shader's buffers that is not a multiple of 16
    if (!s || !vec_mode() || !has_of(s, HAS_BASE)) return 0;
    for (int i = 0; i < s->e->nb; i++) if (s->b[i].kind == VKS_SSBO_UBO && s->b[i].reg < 16) { const p_bind_buf *u = &S.ubo[st][s->b[i].reg]; uint32_t v = 0; if (u->addr && s->b[i].off[0] + 8u <= u->size) gpu_peek(u->addr + s->b[i].off[0], &v, 4);
        if (v & 15) { static unsigned k; if (++k == 1 || !(k % 10000)) VLOG("draw %u with a storage buffer at ..%x: shader %016llx as written", k, v & 255, (unsigned long long)s->key); return 1; } }
    return 0;
}
typedef struct { uint32_t t[8], k[8], n, c; } vsum;   // the sum of t[i] * k[i], and c
static int vec_same(const lean_t *L, uint32_t a, uint32_t b) {   // lean_same, also of two masked values
    const uint32_t *x = lean_def(L, a, 199), *y = lean_def(L, b, 199); return x && y ? lean_same(L, x[3], y[3], 8) && lean_same(L, x[4], y[4], 8) : lean_same(L, a, b, 8);
}
static int vec_sum(const lean_t *L, uint32_t id, uint32_t mul, vsum *s, int deep) {
    id = lean_of(L, id); if (!mul) return 1; const uint32_t *d = id < L->ids && L->def[id] ? L->w + L->def[id] : NULL, *q; uint32_t op = d ? *d & 0xffff : 0, n;
    if (d && deep) {
        if (op == 43 && *d >> 16 == 4) { s->c += mul * d[3]; return 1; }
        if (op == 46) return 1;
        if (op == 124) return vec_sum(L, d[3], mul, s, deep - 1);
        if (op == 128) return vec_sum(L, d[3], mul, s, deep - 1) && vec_sum(L, d[4], mul, s, deep - 1);
        if (op == 130) return vec_sum(L, d[3], mul, s, deep - 1) && vec_sum(L, d[4], 0u - mul, s, deep - 1);
        if (op == 132) for (int i = 0; i < 2; i++) if ((q = lean_def(L, d[3 + i], 43)) && *q >> 16 == 4) return vec_sum(L, d[4 - i], mul * q[3], s, deep - 1);
        if (op == 196 && clip_num(L, d[4], &n) && n < 32) return vec_sum(L, d[3], mul << n, s, deep - 1);
    }
    for (uint32_t i = 0; i < s->n; i++) if (vec_same(L, s->t[i], id)) { s->k[i] += mul; return 1; }
    if (s->n == 8) return 0; s->t[s->n] = id; s->k[s->n++] = mul; return 1;
}
static uint32_t vec_step(const shader *sh, const lean_t *L, const uint32_t *ubo, uint32_t id) {   // what a term is a multiple of
    const uint32_t *d = lean_def(L, id, 199), *l, *p; uint32_t m, a, b, c;
    if (d) { for (int i = 0; i < 2; i++) if (clip_num(L, d[3 + i], &m) && m) return m & (0u - m); return 1; }
    if ((l = lean_def(L, id, 61)) && (p = lean_def(L, l[3], 65)) && *p >> 16 == 7 && p[3] < L->ids && ubo[p[3]] && clip_num(L, p[4], &a) && !a && clip_num(L, p[5], &b) && clip_num(L, p[6], &c))
        for (int i = 0; i < sh->e->nb; i++) if (sh->b[i].kind == VKS_SSBO_UBO && sh->b[i].reg < 16 && sh->b[i].reg + 1u == ubo[p[3]] && sh->b[i].off[0] == b * 16 + c * 4) return 16;   // a base: vec_mis looks
    return 1;
}
static int vec_eq(const lean_t *L, const vsum *a, const vsum *b) {   // the same terms (those times 0 are gone) and the same 16 bytes
    if (a->n != b->n || (a->c ^ b->c) & ~15u) return 0;
    for (uint32_t i = 0; i < a->n; i++) { uint32_t j = 0; for (; j < b->n; j++) if (a->k[i] == b->k[j] && vec_same(L, a->t[i], b->t[j])) break; if (j == b->n) return 0; }
    return 1;
}
// Off without DM_VK_FIX=1 since 2026-12-25: nobody has seen it work where the sky is the only light, whose table is one of them, on either device; in the first such place the party was black, and no gain had been measured
static int fix_mode(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_FIX"); on = vec_mode() && e && *e == '1' && ubo_al() <= 256; VLOG("short tables in graphics shaders %s (DM_VK_FIX)", on ? "are uniform buffers" : "stay storage buffers"); } return on; }
static uint32_t vec_low(const lean_t *L, uint32_t id, int deep) {   // base, where the index id is made of base - (base & -64), and there is a value of its own for it wherever id is
    const uint32_t *d = id < L->ids && L->def[id] ? L->w + L->def[id] : NULL; uint32_t op = d ? *d & 0xffff : 0, x; if (!d || !deep) return 0;
    if (op == 61 && *d >> 16 >= 4 && d[3] < L->ids && L->nst[d[3]] == 1 && (x = L->val[d[3]]) && x < L->ids && L->def[x] && L->def[x] < L->def[id]) {   // by way of a variable: made, stored and loaded in this order in one block
        int st = 0; for (uint32_t i = L->def[x]; i < L->def[id]; i += L->w[i] >> 16) { uint32_t o = L->w[i] & 0xffff; if (o == 248) return 0; if (o == 62 && L->w[i + 1] == d[3]) st = 1; } return st ? vec_low(L, x, deep - 1) : 0; }
    if (op == 199) { for (int i = 0; i < 2; i++) if (clip_num(L, d[3 + i], &x) && x == 0u - (uint32_t)VK_SB_ALIGN) return d[4 - i]; return 0; }
    if (op == 124 || op == 194) return vec_low(L, d[3], deep - 1);
    if (op == 128 || op == 130) return (x = vec_low(L, d[3], deep - 1)) ? x : vec_low(L, d[4], deep - 1); return 0;
}
static int vec_fixed(const shader *sh, const lean_t *L, const uint32_t *ubo, const vsum *s) {   // base + c - (base & -64) and nothing else, c small
    uint32_t b = 0, m = 0, k, x; for (uint32_t i = 0; i < s->n; i++) if (s->k[i]) { if (s->k[i] == 1 && !b) b = s->t[i]; else if (s->k[i] == ~0u && !m) m = s->t[i]; else return 0; }
    const uint32_t *d = m ? lean_def(L, m, 199) : NULL; if (!b || !d || s->c > 4096 || vec_step(sh, L, ubo, b) != 16) return 0;
    for (int i = 0; i < 2; i++) if (clip_num(L, d[3 + i], &x) && x == 0u - (uint32_t)VK_SB_ALIGN) { vsum q = {{0}}; k = d[4 - i]; return vec_sum(L, k, 1, &q, 4) && q.n == 1 && q.k[0] == 1 && !q.c && vec_same(L, q.t[0], b); } return 0;
}
// find: only look for the short tables, and note them in the shader (fix: a bit per place in its list; fixn: vectors). raw: a base is no multiple of 16, so nothing is a vector but those tables, each word picked from its own
static uint32_t *vec_patch(shader *sh, const uint32_t *w, size_t *nw_, unsigned *hits, int find, int raw) {   // hits[3]: loads made part of a vector, vectors, loads left as they are
    size_t nw = *nw_, at = 5; uint32_t ids = w[3], id = ids, *o = NULL, *ubo = calloc(ids, 4), *buf = calloc(ids, 4), *bind = calloc(ids, 4), *typ = calloc(ids, 4); lean_t L = {w, ids, calloc(ids, 4), calloc(ids, 4), calloc(ids, 1)}; hits[0] = hits[1] = hits[2] = 0;
    if (!ubo || !buf || !bind || !typ || !L.def || !L.val || !L.nst) die("[vk] memory");
    enum { MAXB = 16, MAXV = 512 }; struct { uint32_t var, cls, st, fix, at, nv; } B[MAXB]; uint32_t nb = 0, v4 = 0, el = 0, it = 0; struct { vsum s; uint32_t b, val, keep; } *V = malloc(MAXV * sizeof *V); uint32_t nv = 0; if (!V) die("[vk] memory");
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16; if (!n || i + n > nw) die("[vk] shader code");
        if (op == 71 && w[i + 2] == 33) bind[w[i + 1]] = w[i + 3] + 1; else if (op == 71 && w[i + 2] == 34 && w[i + 3] >= 2) bind[w[i + 1]] = 0;
        else if (op == 62) { uint32_t p = w[i + 1]; if (L.nst[p] < 2) L.nst[p]++; L.val[p] = w[i + 2]; } else if (op == 57) for (uint32_t k = 4; k < n; k++) L.nst[w[i + k]] = 2;
        if (op == 59) { L.def[w[i + 2]] = (uint32_t)i; if (w[i + 3] != 7 || n > 4) L.nst[w[i + 2]] = 2; }
        else if (op == 43 || op == 46 || op == 61 || op == 65 || op == 80 || op == 81 || op == 83 || op == 12 || (op >= 124 && op <= 200 && n > 3)) L.def[w[i + 2]] = (uint32_t)i;
        if (op == 21 || op == 23 || op == 29 || op == 30 || op == 32) typ[w[i + 1]] = (uint32_t)i;
        if (op == 59 && (w[i + 3] == 2 || w[i + 3] == 12) && bind[w[i + 2]]) for (int k = 0; k < sh->e->nb; k++) if (sh->b[k].binding + 1u == bind[w[i + 2]]) {
            if (sh->b[k].kind == VKS_UBO && sh->b[k].reg < 16) ubo[w[i + 2]] = sh->b[k].reg + 1;
            if (sh->b[k].kind == VKS_SSBO_UBO && nb < MAXB) {   // a structure of one array of words
                const uint32_t *p = typ[w[i + 1]] ? w + typ[w[i + 1]] : NULL, *s = p && (*p & 0xffff) == 32 && typ[p[3]] ? w + typ[p[3]] : NULL, *a = s && *s == (3u << 16 | 30) && typ[s[2]] ? w + typ[s[2]] : NULL, *e = a && (*a & 0xffff) == 29 && typ[a[2]] ? w + typ[a[2]] : NULL;
                if (e && (*e & 0xffff) == 21 && e[2] == 32 && (!el || el == a[2])) { el = a[2]; B[nb].var = w[i + 2]; B[nb].cls = w[i + 3]; B[nb].st = s[1]; B[nb].nv = 0; B[nb].at = (uint32_t)k; B[nb].fix = k < 32 && sh->fix >> k & 1; buf[w[i + 2]] = ++nb; } } } }
    if (!nb) goto out;
    if (find) { uint32_t no = 0, yes = 0, top = 0; uint8_t *ch = calloc(ids, 1); if (!ch) die("[vk] memory");   // ch: a pointer to a word of buffer ch - 1
        for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16, b, z; if (op < 57 || op == 59 || (op >= 71 && op <= 75) || op == 248 || op == 249) continue;
            if (op == 65 && (b = buf[w[i + 3]])) { const uint32_t *p = w + i, *sr; vsum s = {{0}}; ch[p[2]] = (uint8_t)b; int ok = n == 6 && clip_num(&L, p[4], &z) && !z && (sr = lean_def(&L, p[5], 194)) && clip_num(&L, sr[4], &z) && z == 2 && vec_sum(&L, sr[3], 1, &s, 24) && vec_fixed(sh, &L, ubo, &s) && (ubo_al() == VK_SB_ALIGN || vec_low(&L, p[5], 24));
                if (!ok) no |= 1u << b; else { yes |= 1u << b; if (s.c > top) top = s.c; } continue; }
            if (op == 61 && w[i + 3] < ids && ch[w[i + 3]]) { if (w[i + 1] != el) no |= 1u << ch[w[i + 3]]; continue; }
            for (uint32_t k = 1, e = op == 81 ? 4 : op == 79 || op == 82 ? 5 : n; k < e; k++) if (w[i + k] < ids && !(op == 12 && k == 4)) { if (buf[w[i + k]]) no |= 1u << buf[w[i + k]]; if (ch[w[i + k]]) no |= 1u << ch[w[i + k]]; } }   // any other use (a number that looks like one: it stays, no harm)
        for (uint32_t b = 1; b <= nb; b++) if ((yes & ~no) >> b & 1 && B[b - 1].at < 32 && B[b - 1].cls == 2) { sh->fix |= 1u << B[b - 1].at; hits[0]++; }
        sh->fixn = (uint16_t)((top + 4 + ubo_al() - 4 + 15) / 16); free(ch); goto out; }
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; if (op == 23 && w[i + 2] == el && w[i + 3] == 4) v4 = w[i + 1]; if (op == 21 && w[i + 2] == 32 && w[i + 3] == 1) it = w[i + 1]; }
    if (raw && !sh->fix) goto out; uint32_t three = id++, flen = id++, farr = id++, fst = id++, fps = id++, pw = id++, fup = id++;   // fup: the bits of an address between 64 and what a uniform buffer is aligned to
    (void)it; if (!(o = malloc((nw * 2 + 400) * 4))) die("[vk] memory"); memcpy(o, w, 20);
    uint32_t nt = 0, two = id++, stp = id++, arr = id++, pv[13] = {0}; int newv4 = !v4; if (newv4) v4 = id++;   // new IDs: a constant 2, a structure and its array, pointers by storage class
    pv[2] = id++; pv[12] = id++; uint32_t ps[13] = {0}; ps[2] = id++; ps[12] = id++; for (uint32_t b = 0; b < nb; b++) B[b].nv = id++;
    int deco = 0, fn = 0, first = 0; uint32_t cls = B[0].cls; for (uint32_t b = 1; b < nb; b++) if (B[b].cls != cls) { free(o); o = NULL; goto out; } (void)nt;
#define PUT(...) do { uint32_t e_[] = {__VA_ARGS__}; e_[0] |= (uint32_t)(sizeof e_ / 4) << 16; memcpy(o + at, e_, sizeof e_); at += sizeof e_ / 4; } while (0)
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16;
        if (!deco && ((op >= 19 && op <= 39) || op == 43 || op == 59 || op == 54)) { deco = 1;
            PUT(71, arr, 6, 16); PUT(72, stp, 0, 35, 0); PUT(72, stp, 0, 24); PUT(71, stp, cls == 2 ? 3 : 2); if (sh->fix) { PUT(71, farr, 6, 16); PUT(72, fst, 0, 35, 0); PUT(71, fst, 2); }
            for (uint32_t b = 0; b < nb; b++) { PUT(71, B[b].nv, 34, 0); at--; uint32_t set = 0; for (size_t j = 5; j < nw && (w[j] & 0xffff) != 54; j += w[j] >> 16) if (w[j] == (4u << 16 | 71) && w[j + 1] == B[b].var && w[j + 2] == 34) set = w[j + 3]; o[at++] = set; PUT(71, B[b].nv, 33, bind[B[b].var] - 1); } }
        if (op == 54) { nv = 0; first = 1; if (!fn) { fn = 1; if (newv4) PUT(23, v4, el, 4); PUT(43, el, two, 2); PUT(29, arr, v4); PUT(30, stp, arr); PUT(32, ps[cls], cls, stp); PUT(32, pv[cls], cls, v4); if (sh->fix) { PUT(43, el, three, 3); PUT(43, el, flen, sh->fixn); if (ubo_al() > VK_SB_ALIGN) PUT(43, el, fup, ubo_al() - VK_SB_ALIGN); PUT(28, farr, v4, flen); PUT(30, fst, farr); PUT(32, fps, 2, fst); PUT(32, pw, 2, el); }
            for (uint32_t b = 0; b < nb; b++) PUT(59, B[b].fix ? fps : ps[cls], B[b].nv, cls); } }
        if (op == 248) { if (first == 1) first = 2; else if (first == 2) { first = 3; for (uint32_t k = 0; k < nv; k++) V[k].keep = 1; } uint32_t m = 0; for (uint32_t k = 0; k < nv; k++) if (V[k].keep) V[m++] = V[k]; nv = m; }   // what the first block loaded holds everywhere after it; the rest in its own block
        { uint32_t v = op == 59 ? w[i + 2] : op == 65 ? w[i + 3] : op == 5 || op == 71 ? w[i + 1] : 0; if (v && v < ids && buf[v] && B[buf[v] - 1].fix) continue; }   // the storage buffer that was here, and the pointers into it
        if (op == 61 && w[i + 1] == el) { const uint32_t *p = w[i + 3] < ids && L.def[w[i + 3]] ? w + L.def[w[i + 3]] : NULL, *sr; uint32_t z, b;
            if (p && *p == (6u << 16 | 65) && (b = buf[p[3]])) { uint32_t ix = p[5]; vsum s = {{0}}, r = {{0}};
                if (B[b - 1].fix && ubo_al() > VK_SB_ALIGN) { uint32_t lo = id++, w4 = id++, base = vec_low(&L, ix, 24); if (!base) die("[vk] a short table without its address"); PUT(199, el, lo, base, fup); PUT(194, el, w4, lo, two); PUT(128, el, id, ix, w4); ix = id++; } int ok = clip_num(&L, p[4], &z) && !z && !raw && (sr = lean_def(&L, p[5], 194)) && clip_num(&L, sr[4], &z) && z == 2 && vec_sum(&L, sr[3], 1, &s, 24);
                for (uint32_t k = 0; ok && k < s.n; k++) if (s.k[k]) { if (s.k[k] * vec_step(sh, &L, ubo, s.t[k]) & 15) ok = 0; r.t[r.n] = s.t[k]; r.k[r.n++] = s.k[k]; }
                if (ok) { r.c = s.c; uint32_t k = 0; for (; k < nv; k++) if (V[k].b == b && vec_eq(&L, &V[k].s, &r)) break;
                    if (k == nv) { if (nv == MAXV) nv = 0, k = 0; uint32_t x = id++, c = id++, y = id++, zero = p[4]; PUT(194, el, x, ix, two); PUT(65, pv[cls], c, B[b - 1].nv, zero, x); PUT(61, v4, y, c); V[nv].s = r; V[nv].b = b; V[nv].val = y; V[nv++].keep = 0; hits[1]++; }
                    PUT(81, el, w[i + 2], V[k].val, s.c >> 2 & 3); hits[0]++; continue; }
                if (B[b - 1].fix) { uint32_t x = id++, y = id++, c = id++; PUT(194, el, x, ix, two); PUT(199, el, y, ix, three); PUT(65, pw, c, B[b - 1].nv, p[4], x, y); PUT(61, el, w[i + 2], c); hits[0]++; continue; }   // a word of its own
                hits[2]++; } }
        if (at + n + 60 > nw * 2 + 400) die("[vk] storage buffer loads"); memcpy(o + at, w + i, n * 4); at += n; }
    o[3] = id; *nw_ = at; if (!hits[0]) { free(o); o = NULL; }
out: free(V); free(ubo); free(buf); free(bind); free(typ); free(L.def); free(L.val); free(L.nst); return o;
}
