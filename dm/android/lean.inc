// What the translator adds to be exact to the bit, at a cost in every shader, and what nobody sees on this GPU: taken out as the shaders load (lean_patch). Each is found by its whole pattern, else it stays.
//  1: the order of -0 and +0 in minimum and maximum (InstEmitAluHelper.cs FPMinMax: six operations for one)
//  2: a denormal compared as zero (FlushDenormal); Adreno flushes 32-bit denormals itself
//  4: a NaN texture coordinate read as 0 (Instructions.cs pCoords)
//  8: the render scale of the translator's support buffer, which is 1 in this host: a load and a division with every use of the pixel's position, a call with every texel fetch
typedef struct { const uint32_t *w; uint32_t ids, *def, *val; uint8_t *nst; } lean_t;   // def: where an ID is made, val: what a variable written once holds, nst: how often it is written
static uint32_t lean_of(const lean_t *L, uint32_t id) {   // through copies and variables written once
    for (int k = 0; k < 64 && id < L->ids && L->def[id]; k++) { const uint32_t *d = L->w + L->def[id]; uint32_t op = *d & 0xffff; if (op == 83) id = d[3]; else if (op == 61 && d[3] < L->ids && L->nst[d[3]] == 1 && L->val[d[3]]) id = L->val[d[3]]; else break; }
    return id;
}
static const uint32_t *lean_def(const lean_t *L, uint32_t id, uint32_t op) { id = lean_of(L, id); if (id >= L->ids || !L->def[id]) return NULL; const uint32_t *d = L->w + L->def[id]; return (*d & 0xffff) == op ? d : NULL; }
static int lean_const(const lean_t *L, uint32_t id, uint32_t v) { const uint32_t *d = lean_def(L, id, 43); if (d) return (*d >> 16) == 4 && d[3] == v; return !v && lean_def(L, id, 46) != NULL; }
static int lean_zero(const lean_t *L, uint32_t id) { const uint32_t *d = lean_def(L, id, 44); if (!d) return lean_const(L, id, 0); for (uint32_t i = 3; i < *d >> 16; i++) if (!lean_const(L, d[i], 0)) return 0; return 1; }
static int lean_same(const lean_t *L, uint32_t a, uint32_t b, int deep) {   // the same value: the same ID, or made the same way from the same constants (a uniform buffer does not change in a draw)
    a = lean_of(L, a); b = lean_of(L, b); if (a == b) return 1; if (!deep || a >= L->ids || b >= L->ids || !L->def[a] || !L->def[b]) return 0;
    const uint32_t *x = L->w + L->def[a], *y = L->w + L->def[b]; uint32_t op = *x & 0xffff, n = *x >> 16; if (*x != *y || x[1] != y[1]) return 0;
    if (op == 43) return n == 4 && x[3] == y[3];
    if (op == 61) { const uint32_t *p = lean_def(L, x[3], 65), *q = lean_def(L, y[3], 65); if (!p || !q || *p != *q || p[1] != q[1] || p[3] != q[3]) return 0;   // loads: through equal chains into a uniform block or an input
        const uint32_t *v = lean_def(L, p[3], 59); if (!v || (v[3] != 2 && v[3] != 1)) return 0; for (uint32_t i = 4; i < *p >> 16; i++) if (!lean_same(L, p[i], q[i], deep - 1)) return 0; return 1; }
    if (op == 124 || op == 127 || op == 12 || op == 81 || op == 80 || (op >= 128 && op <= 136)) { uint32_t i = 3; if (op == 12) { if (x[3] != y[3] || x[4] != y[4]) return 0; i = 5; } for (; i < n; i++) if (op == 81 && i > 3 ? x[i] != y[i] : !lean_same(L, x[i], y[i], deep - 1)) return 0; return 1; }
    return 0;
}
static uint32_t *lean_patch(const uint32_t *w, size_t *nw_, unsigned want, uint32_t sup, unsigned *hits) {   // sup: sup_find; -> the patched words, or NULL with nothing to do; hits[4]: how many of each
    size_t nw = *nw_, at = 5, fn = 0; uint32_t ids = w[3], f32 = 0, one = 0, made = 0; lean_t L = {w, ids, calloc(ids, 4), calloc(ids, 4), calloc(ids, 1)}; uint32_t *o = malloc((nw + 4) * 4); if (!L.def || !L.val || !L.nst || !o) die("[vk] memory");
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, n = w[i] >> 16; if (!n || i + n > nw) die("[vk] shader code"); if (op == 54 && !fn) fn = i;
        if (op == 22 && w[i + 2] == 32) f32 = w[i + 1]; if (op == 43 && w[i + 1] == f32 && w[i + 3] == 0x3f800000) one = w[i + 2];
        if (op == 62) { uint32_t p = w[i + 1]; if (L.nst[p] < 2) L.nst[p]++; L.val[p] = w[i + 2]; }
        else if (op == 59) { L.def[w[i + 2]] = (uint32_t)i; if (w[i + 3] != 7 || n > 4) L.nst[w[i + 2]] = 2; }   // only a function's own variables count, without a first value
        else if (op == 57) for (uint32_t k = 4; k < n; k++) L.nst[w[i + k]] = 2;   // handed to a function
        else if ((op >= 61 && op != 62 && op != 63 && op != 99 && !(op >= 218 && op <= 225) && op != 228 && op != 71 && op != 72 && op != 246 && op != 247 && op != 248 && op != 249 && op != 250 && op != 251 && op != 253 && op != 254 && op != 255 && op != 56 && n > 2) || op == 43 || op == 44 || op == 46 || op == 12 || op == 55) L.def[w[i + 2]] = (uint32_t)i;
        if (op == 248) L.def[w[i + 1]] = 0;
    }
    unsigned h[4] = {0}; memcpy(o, w, 20); if (!one && f32 && sup && want & 8) { one = ids; made = 1; }
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, n = w[i] >> 16, c = 0; const uint32_t *a = w + i, *d, *e, *q;
        if (i == fn && made) { uint32_t k[4] = {4u << 16 | 43, f32, one, 0x3f800000}; memcpy(o + at, k, 16); at += 4; }
        if (op == 169 && i > fn) {
            if (want & 2 && (d = lean_def(&L, a[3], 184)) && lean_const(&L, d[4], 0x00800000) && (e = lean_def(&L, d[3], 12)) && e[4] == 4 && lean_zero(&L, a[4]) && lean_same(&L, e[5], a[5], 6)) c = a[5], h[1]++;
            else if (want & 1 && (d = lean_def(&L, a[3], 170)) && lean_const(&L, d[4], 0) && (e = lean_def(&L, d[3], 196)) && lean_const(&L, e[4], 1)) {   // both zeros (or the one that is not a constant 0): their bits, else the minimum or maximum
                const uint32_t *b = lean_def(&L, a[5], 124), *m = lean_def(&L, b ? b[3] : a[5], 12); int f = m && (m[4] == 37 || m[4] == 40 || m[4] == 79 || m[4] == 80);   // FMin, FMax, NMin, NMax
                if (f && !(q = lean_def(&L, e[3], 197))) { q = lean_def(&L, e[3], 124); f = q && ((lean_const(&L, m[5], 0) && lean_same(&L, q[3], m[6], 6)) || (lean_const(&L, m[6], 0) && lean_same(&L, q[3], m[5], 6))); }
                if (f) c = a[5], h[0]++; }
            else if (want & 4 && (d = lean_def(&L, a[3], 156)) && lean_zero(&L, a[4]) && lean_same(&L, d[3], a[5], 6)) c = a[5], h[2]++;
        } else if (op == 61 && sup && one && want & 8 && a[1] == f32 && (d = lean_def(&L, a[3], 65)) && d[3] == sup) { const uint32_t *k = lean_def(&L, d[4], 43); if (k && k[3] == 5) c = one, h[3]++; }
        if (c) { uint32_t k[4] = {4u << 16 | 83, a[1], a[2], c}; memcpy(o + at, k, 16); at += 4; continue; }
        memcpy(o + at, a, n * 4); at += n;
    }
    if (hits) for (int k = 0; k < 4; k++) hits[k] = h[k];
    free(L.def); free(L.val); free(L.nst); if (!(h[0] | h[1] | h[2] | h[3])) { free(o); return NULL; } o[3] = ids + made; *nw_ = at; return o;
}
// The translator's support buffer (SupportBuffer.cs): its variable, by the binding the library names. Until 2026-12-22 it was looked for by its name, which the library's shaders have not: nothing of 8 was ever taken out
static uint32_t sup_find(const shader *s) {
    int bind = -1; for (int i = 0; i < s->e->nb; i++) if (s->b[i].kind == VKS_SUPPORT) bind = s->b[i].binding; if (bind < 0) return 0;
    const uint32_t *w = s->code; size_t nw = s->e->code_n / 4; uint32_t c[8], n = 0, own = s->e->stage == VKS_GS ? 3 : 2;   // set 2 is the texture pool but for a geometry shader
    for (size_t i = 5; i < nw && w[i] >> 16 && (w[i] & 0xffff) != 54; i += w[i] >> 16) if (w[i] == (4u << 16 | 71) && w[i + 2] == 33 && w[i + 3] == (uint32_t)bind && n < 8) c[n++] = w[i + 1];
    for (size_t i = 5; i < nw && w[i] >> 16 && (w[i] & 0xffff) != 54; i += w[i] >> 16) if (w[i] == (4u << 16 | 71) && w[i + 2] == 34 && w[i + 3] >= own) for (uint32_t k = 0; k < n; k++) if (c[k] == w[i + 1]) c[k] = 0;
    for (size_t i = 5; i < nw && w[i] >> 16 && (w[i] & 0xffff) != 54; i += w[i] >> 16) if ((w[i] & 0xffff) == 59 && w[i + 3] == 2) for (uint32_t k = 0; k < n; k++) if (c[k] == w[i + 2]) return c[k];
    return 0;
}
// 16: a texel fetch as the translator writes it. It takes the index apart into 14 bits and the rest, sends each half through a function that multiplies it with the render scale, and puts them together: 24 calls, each with a test and two conversions, for the 12 rows of four bones, at every vertex of every character in every pass. The scale is 1 in this host, so
// the function returns its first argument and the halves make the index they came from. -> the patched words, or NULL; hits[2]: calls, indices
static int fetch_helper(const uint32_t *w, size_t a, size_t b, uint32_t sup, const uint32_t *def, uint32_t ids) {   // a function that returns what its first argument points to when a scale is 1
    if (w[a] >> 16 != 5) return 0; size_t i = a + 5; if ((w[i] & 0xffff) != 55) return 0; uint32_t par = w[i + 2], scale = 0, var = 0, ok = 0, yes = 0, seen = 0; if (w[i + 1] >= ids) return 0;
    for (i = a; i < b; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16;
        if (op == 62 && w[i + 1] == par) return 0; if (op == 57 || op == 99 || op == 246 || op == 249 || (op >= 227 && op <= 242) || op == 224 || op == 225 || op == 252 || op == 253) return 0;   // only reads, no loops
        if (op == 62 && scale && w[i + 2] == scale && !var) var = w[i + 1]; else if (op == 62 && var && w[i + 1] == var) return 0;
        if (op == 61 && !scale) { uint32_t p = w[i + 3]; const uint32_t *c = p < ids && def[p] ? w + def[p] : NULL; if (c && *c == (6u << 16 | 65) && c[3] == sup) { const uint32_t *k = c[4] < ids && def[c[4]] ? w + def[c[4]] : NULL; if (k && *k == (4u << 16 | 43) && k[3] == 5) scale = w[i + 2]; } }
        if (op == 180 && !ok && n == 5) { const uint32_t *l = w[i + 3] < ids && def[w[i + 3]] ? w + def[w[i + 3]] : NULL, *k = w[i + 4] < ids && def[w[i + 4]] ? w + def[w[i + 4]] : NULL; if (scale && var && l && (*l & 0xffff) == 61 && l[3] == var && k && *k == (4u << 16 | 43) && k[3] == 0x3f800000) ok = w[i + 2]; }
        if (op == 250 && !seen) { seen = 1; if (!ok || w[i + 1] != ok) return 0; yes = w[i + 2]; }   // the first branch of all
        if (op == 248 && yes && w[i + 1] == yes) { size_t j = i + 2; return w[j] == (4u << 16 | 61) && w[j + 3] == par && w[j + 4] == (2u << 16 | 254) && w[j + 5] == w[j + 2]; } }
    return 0;
}
static const uint32_t *fetch_of(const lean_t *L, uint32_t *id) {   // as lean_of, also through casts and a vector's parts
    for (int k = 0; k < 16; k++) { *id = lean_of(L, *id); if (*id >= L->ids || !L->def[*id]) return NULL; const uint32_t *d = L->w + L->def[*id], *v; uint32_t op = *d & 0xffff;
        if (op == 124) *id = d[3]; else if (op == 81 && *d >> 16 == 5 && (v = lean_def(L, d[3], 80)) && d[4] + 3 < *v >> 16) *id = v[3 + d[4]]; else return d; }
    return NULL;
}
static uint32_t *fetch_patch(const uint32_t *w, size_t *nw_, uint32_t sup, unsigned *hits) {
    size_t nw = *nw_, at = 5, fa = 0; uint32_t ids = w[3], *help = NULL, nh = 0, *ty = calloc(ids, 4); lean_t L = {w, ids, calloc(ids, 4), calloc(ids, 4), calloc(ids, 1)}; uint32_t *o = malloc(nw * 4); if (!sup) goto none; if (!L.def || !L.val || !L.nst || !o || !ty) die("[vk] memory");
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16; if (!n || i + n > nw) die("[vk] shader code"); if (op == 21 && w[i + 2] == 32) ty[w[i + 1]] = 1;   // 32-bit integers
        if (op == 43 || op == 59 || op == 61 || op == 65 || op == 80 || op == 81 || op == 83 || (op >= 124 && op <= 200 && n > 3)) L.def[w[i + 2]] = (uint32_t)i; }
    if (!(help = calloc(ids, 4))) die("[vk] memory");
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; if (op == 54) fa = i; else if (op == 56 && fa) { if (fetch_helper(w, fa, i, sup, L.def, ids)) help[w[fa + 2]] = 1, nh++; fa = 0; } }
    if (!nh) goto none;
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16; if (op == 62) { uint32_t p = w[i + 1]; if (L.nst[p] < 2) L.nst[p]++; L.val[p] = w[i + 2]; } else if (op == 59 && (w[i + 3] != 7 || n > 4)) L.nst[w[i + 2]] = 2; else if (op == 57 && !help[w[i + 3]]) for (uint32_t k = 4; k < n; k++) L.nst[w[i + k]] = 2; }
    unsigned h[2] = {0}; memcpy(o, w, 20);
    // the calls as loads: written over a copy, so that the indices are looked through them
    uint32_t *v = malloc(nw * 4); if (!v) die("[vk] memory"); memcpy(v, w, nw * 4); L.w = v;
    for (size_t i = 5; i < nw; i += v[i] >> 16) if ((v[i] & 0xffff) == 57 && help[v[i + 3]] && v[i] >> 16 >= 5) { L.def[v[i + 2]] = (uint32_t)i; uint32_t n = v[i] >> 16; v[i + 3] = v[i + 4]; v[i] = 4u << 16 | 61; for (uint32_t k = 4; k < n; k++) v[i + k] = 1u << 16; h[0]++; }   // OpNop behind it
    for (size_t i = 5; i < nw; i += v[i] >> 16) { const uint32_t *a = v + i, *lo = NULL, *hi = NULL, *k, *r; uint32_t op = *a & 0xffff, n = *a >> 16; if (op == 0) continue;
        if (op == 197 && ty[a[1]]) { uint32_t p[2] = {a[3], a[4]}, x, y; const uint32_t *d[2] = {fetch_of(&L, &p[0]), fetch_of(&L, &p[1])};
            for (int s = 0; s < 2 && !hi; s++) if (d[s] && d[!s] && (*d[s] & 0xffff) == 199 && (*d[!s] & 0xffff) == 196) lo = d[s], hi = d[!s];
            if (hi && (k = lean_def(&L, hi[4], 43)) && k[3] == 14 && (y = hi[3], r = fetch_of(&L, &y)) && (*r & 0xffff) == 194 && (k = lean_def(&L, r[4], 43)) && k[3] == 14 && (((k = lean_def(&L, lo[4], 43)) && k[3] == 16383 && (x = lo[3], 1)) || ((k = lean_def(&L, lo[3], 43)) && k[3] == 16383 && (x = lo[4], 1)))) {
                const uint32_t *m = fetch_of(&L, &x); y = r[3]; if (fetch_of(&L, &y) && m && x == y && ty[m[1]]) { uint32_t c[4] = {4u << 16 | (m[1] == a[1] ? 83 : 124), a[1], a[2], x}; memcpy(o + at, c, 16); at += 4; h[1]++; continue; } } }
        memcpy(o + at, a, n * 4); at += n; }
    free(v); free(help); free(ty); free(L.def); free(L.val); free(L.nst); hits[0] = h[0]; hits[1] = h[1]; if (!h[0]) { free(o); return NULL; } *nw_ = at; return o;
none: free(help); free(ty); free(L.def); free(L.val); free(L.nst); free(o); return NULL;
}
