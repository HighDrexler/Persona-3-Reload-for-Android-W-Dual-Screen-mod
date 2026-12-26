// Textures of whole numbers (2026-12-25). The translator declares every texture and image as floats and has the shader take the bits back (floatBitsToInt). An NVIDIA GPU hands the stored bits over; an Adreno converts them, and 1 comes
// out as nothing. What Unreal keeps that way: the index into a map's baked light volume, read by the materials of whatever moves (a brick size of 0, divided by, is NaN, and the character is black) and written by compute
// shaders; the light channels; the mask of decals; the stencil. Buffers of whole numbers have views of their own (DM_VK_INT32).
// Here each OpImageFetch whose result is used as whole numbers, and each OpImageWrite of such, goes through a second variable at the same binding that is declared unsigned; the result is cast back, so the rest stays.
// Which those are is told by the use (the format is only known when the texture is bound): no arithmetic on the value itself, and an integer operation on it, directly or after the variables it goes through. whole_check
// says so in the log when a texture that is bound does not agree. DM_VK_NUMS=0: off
enum { WN_READS = 64 };
static int whole_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_NUMS"); on = !(e && *e == '0'); VLOG("textures of whole numbers are %s (DM_VK_NUMS)", on ? "read and written as such" : "declared as floats"); } return on; }
static int wn_int(uint32_t op) { return op == 112 || op == 111 || (op >= 170 && op <= 179) || op == 194 || op == 195 || op == 199 || op == 196 || op == 128 || op == 130 || op == 132; }   // to a float, compared, shifted, masked, added
// binds: bit b = its set-1-or-0 binding b is read as whole numbers now (the pool's bindings are not counted). -> the patched words, or NULL with nothing to do
static uint32_t *whole_patch(const uint32_t *w, size_t *nw_, uint32_t *binds, unsigned hits[2]) {
    size_t nw = *nw_, at = 5, nsite = 0; uint32_t ids = w[3], id = ids, any = 0; if (binds) *binds = 0; if (hits) hits[0] = hits[1] = 0;
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; if (!(w[i] >> 16) || i + (w[i] >> 16) > nw) die("[vk] shader code"); if (op == 95 || op == 99) any++; } if (!any) return NULL;
    typedef struct { uint64_t t, raw, bits, comp; uint32_t def, src, st; uint8_t nst; } wn_id;   // t: the reads a value (or variable) may come from; raw, bits: is one of their components itself, as a float or as whole numbers; comp: a vector made of such;
    wn_id *D = calloc(ids, sizeof *D); uint8_t *site = calloc(nw, 1); uint32_t *o = NULL; if (!D || !site) die("[vk] memory");   // def: where it is made; src: an image's load; st, nst: what a variable gets, how often. site: a fetch or write to change
#define OPAT(x) ((x) < ids && D[x].def ? w[D[x].def] & 0xffff : 0)
    size_t rd[WN_READS]; uint64_t pool = 0; uint32_t nr = 0, u32 = 0, v4u = 0, v4f = 0, f32 = 0;
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, n = w[i] >> 16; const uint32_t *a = w + i;
        if ((op >= 19 && op <= 33)) D[a[1]].def = (uint32_t)i; else if (op == 43 || op == 44 || op == 59 || op == 12 || (op >= 61 && op <= 246 && op != 62 && op != 63 && op != 71 && op != 72 && op != 99 && !(op >= 218 && op <= 228 && op != 227) && op != 246 && n > 2)) D[a[2]].def = (uint32_t)i;
        if (op == 21 && a[2] == 32 && !a[3]) u32 = a[1]; else if (op == 22 && a[2] == 32) f32 = a[1]; else if (op == 23 && a[3] == 4) { if (u32 && a[2] == u32) v4u = a[1]; else if (f32 && a[2] == f32) v4f = a[1]; }
        if (op == 62) { wn_id *v = &D[a[1]]; v->st = a[2]; if (v->nst < 2) v->nst++; }
    }
    if (!u32 || !v4f) goto out;
    // from an image back to its load, and the variable that names
#define LOAD_OF(x) ({ uint32_t q_ = (x); while (OPAT(q_) == 100 || OPAT(q_) == 86) q_ = w[D[q_].def + 3]; OPAT(q_) == 61 ? D[q_].def : 0; })
#define VAR_OF(l) ({ uint32_t p_ = w[(l) + 3]; if (OPAT(p_) == 65) p_ = (w[D[p_].def] >> 16) == 5 ? w[D[p_].def + 3] : 0; OPAT(p_) == 59 ? p_ : 0; })
#define IMG_OF(l) ({ uint32_t t_ = w[(l) + 1]; if (OPAT(t_) == 27) t_ = w[D[t_].def + 2]; OPAT(t_) == 25 ? D[t_].def : 0; })   // the image's type: 2 what it holds, 3 its dimension, 8 its format
    for (size_t i = 5; i < nw; i += w[i] >> 16) if ((w[i] & 0xffff) == 95 && w[i + 1] == v4f) { uint32_t l = LOAD_OF(w[i + 3]), g = l ? IMG_OF(l) : 0; if (g && VAR_OF(l) && w[g + 2] == f32 && w[g + 3] != 5 && nr < WN_READS) { D[w[i + 2]].raw = D[w[i + 2]].t = 1ull << nr; if (OPAT(w[l + 3]) == 65) pool |= 1ull << nr; rd[nr++] = i; } }
    uint64_t dF = 0, dI = 0, dP = 0, behindI = 0, behindF = 0;   // of the reads: arithmetic on the value, an integer operation on it, kept in a variable of whole numbers; an integer operation, or arithmetic, behind variables; pool: through the table of all textures
    if (nr) {
        for (size_t i = 5; i < nw; i += w[i] >> 16) {
            uint32_t op = w[i] & 0xffff, n = w[i] >> 16; const uint32_t *a = w + i; if (op < 61 && op != 12 && op != 57) continue; if (op == 71 || op == 72 || op == 248 || op == 249) continue;
            if (op == 61) { wn_id *v = a[3] < ids ? &D[a[3]] : NULL; if (v && v->nst == 1 && v->st < ids && OPAT(a[3]) == 59) D[a[2]].raw = D[v->st].raw, D[a[2]].bits = D[v->st].bits; continue; }
            if (op == 62) { if (D[a[1]].nst > 1 && a[2] < ids) dP |= D[a[2]].bits; continue; }
            if (op == 79 || op == 81 || op == 83) { if (a[3] < ids) D[a[2]].raw = D[a[3]].raw, D[a[2]].bits = D[a[3]].bits; continue; }
            if (op == 124) { if (a[3] < ids) { if (OPAT(a[1]) == 21 || (OPAT(a[1]) == 23 && OPAT(w[D[a[1]].def + 2]) == 21)) D[a[2]].bits = D[a[3]].raw | D[a[3]].bits; else D[a[2]].raw = D[a[3]].raw | D[a[3]].bits; } continue; }
            if (op == 99) continue;
            if (op == 80) { for (uint32_t k = 3; k < n; k++) if (a[k] < ids) D[a[2]].comp |= D[a[k]].raw; continue; }
            for (uint32_t k = op == 12 ? 5 : op == 250 || op == 254 ? 1 : 3; k < n; k++) if (a[k] < ids) { dF |= D[a[k]].raw | D[a[k]].comp; if (wn_int(op)) dI |= D[a[k]].bits; }
        }
        for (int more = 1; more;) { more = 0;
            for (size_t i = 5; i < nw; i += w[i] >> 16) {
                uint32_t op = w[i] & 0xffff, n = w[i] >> 16, to; const uint32_t *a = w + i; uint64_t t = 0;
                if (op == 62) { to = a[1]; t = a[2] < ids ? D[a[2]].t : 0; } else if (op == 61 || op == 79 || op == 81 || op == 83 || op == 124) { to = a[2]; t = a[3] < ids ? D[a[3]].t : 0; }
                else if (op == 169) { to = a[2]; t = D[a[4]].t | D[a[5]].t; } else if (op == 245) { to = a[2]; for (uint32_t k = 3; k < n; k += 2) t |= D[a[k]].t; } else continue;
                if (t & ~D[to].t) { D[to].t |= t; more = 1; } } }
        for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, n = w[i] >> 16; int fl = op == 12 || op == 127 || op == 109 || op == 110 || op == 129 || op == 131 || op == 133 || op == 136 || (op >= 140 && op <= 148) || (op >= 180 && op <= 191); if (fl || wn_int(op)) for (uint32_t k = op == 12 ? 5 : 3; k < n; k++) if (w[i + k] < ids) *(fl ? &behindF : &behindI) |= D[w[i + k]].t; }
    }
    uint64_t whole = ~dF & (dI | (dP & behindI)) & ~(pool & behindF);   // the compute shaders of colours test for zeros by their bits, and only there is a value handed on before it is reckoned with
    for (uint32_t k = 0; k < nr; k++) if (whole >> k & 1) site[rd[k]] = 1, nsite++;
    for (size_t i = 5; i < nw; i += w[i] >> 16) if ((w[i] & 0xffff) == 99 && w[i + 3] < ids) {   // a write: one of what is written came from such a read, or was masked or shifted by a constant just before
        uint32_t l = LOAD_OF(w[i + 1]), g = l ? IMG_OF(l) : 0, x = w[i + 3]; if (!g || !VAR_OF(l) || w[g + 2] != f32 || w[g + 3] == 5 || w[g + 8] || OPAT(x) != 80) continue; const uint32_t *c = w + D[x].def; if (c[1] != v4f) continue;
        for (uint32_t k = 3; k < *c >> 16; k++) { uint32_t q = c[k]; if (q >= ids) continue; if (D[q].raw & whole) site[i] = 1; if (OPAT(q) == 124) { q = w[D[q].def + 3]; uint32_t e = OPAT(q); while (e == 124) q = w[D[q].def + 3], e = OPAT(q); if ((e == 199 || e == 194) && (OPAT(w[D[q].def + 4]) == 43 || OPAT(w[D[q].def + 3]) == 43)) site[i] = 1; } }
        nsite += site[i];
    }
    if (!nsite) goto out;
    // the second variables, one for each that has such a read or write, with the types they need
    typedef struct { uint32_t old, img, img2, smp2, arr2, ptr2, ptre2, var2, load; int isnew, snew, gone; } twin; twin T[16]; int nt = 0; size_t dec = 0, fn = 0;
    for (size_t i = 5; i < nw && !fn; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; if (op == 54) fn = i; else if (op >= 19 && op <= 33 && !dec) dec = i; }
    if (!(o = malloc((nw + 1024 + 24 * nsite) * 4))) die("[vk] memory"); int v4new = !v4u; if (v4new) v4u = id++;
    for (size_t i = fn; i < nw; i += w[i] >> 16) if (site[i]) {
        int wr = (w[i] & 0xffff) == 99; uint32_t l = LOAD_OF(w[i + (wr ? 1 : 3)]), v = VAR_OF(l), g = IMG_OF(l); int k = 0; while (k < nt && T[k].old != v) k++; if (k < nt) continue; if (nt == 16) { site[i] = 0; continue; }
        twin *t = &T[nt++]; memset(t, 0, sizeof *t); t->old = v; t->img = g; t->load = l; int cmb = OPAT(w[l + 1]) == 27;
        for (size_t j = 5; j < fn; j += w[j] >> 16) if ((w[j] & 0xffff) == 25 && w[j] == w[g] && w[j + 2] == u32 && !memcmp(w + j + 3, w + g + 3, ((w[g] >> 16) - 3) * 4)) t->img2 = w[j + 1];   // a type may be there once only
        for (int q = 0; q < nt - 1 && !t->img2; q++) if (!memcmp(w + T[q].img + 3, w + g + 3, ((w[g] >> 16) - 3) * 4) && w[T[q].img] == w[g]) t->img2 = T[q].img2, t->smp2 = T[q].smp2;
        if (!t->img2) t->img2 = id++, t->isnew = 1;
        if (cmb && !t->smp2) { for (size_t j = 5; j < fn; j += w[j] >> 16) if ((w[j] & 0xffff) == 27 && w[j + 2] == t->img2) t->smp2 = w[j + 1]; if (!t->smp2) t->smp2 = id++, t->snew = 1; } if (!cmb) t->smp2 = 0;
        if (OPAT(w[l + 3]) == 65) t->arr2 = id++; t->ptre2 = id++; t->ptr2 = t->arr2 ? id++ : t->ptre2; t->var2 = id++;
    }
    // a first variable that nothing reads any more goes, with its loads: two at one binding, one of them of floats, is what Vulkan does not want
    uint8_t *drop = calloc(ids, 1); if (!drop) die("[vk] memory");
    for (int k = 0; k < nt; k++) { if (T[k].arr2) continue; int keep = 0; drop[T[k].old] = 1;
        for (size_t i = fn; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; if ((op == 61 || op == 100) && drop[w[i + 3]] == k + 1) drop[w[i + 2]] = (uint8_t)(k + 1); else if (op == 61 && w[i + 3] == T[k].old) drop[w[i + 2]] = (uint8_t)(k + 1); }
        drop[T[k].old] = (uint8_t)(k + 1);
        for (size_t i = fn; i < nw && !keep; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff; if (site[i]) { if (op == 95) for (uint32_t j = 4; j < w[i] >> 16; j++) keep |= w[i + j] < ids && j != 5 && drop[w[i + j]] == k + 1; continue; } if (op == 61 || op == 100) continue; for (uint32_t j = 1; j < w[i] >> 16; j++) if (w[i + j] < ids && drop[w[i + j]] == k + 1) keep = 1; }   // a number that looks like one: it stays, no harm
        if (keep) { for (uint32_t x = 0; x < ids; x++) if (drop[x] == k + 1) drop[x] = 0; } else T[k].gone = 1; }
#define EMIT(n, op, ...) do { uint32_t e_[] = {(uint32_t)(n) << 16 | (op), __VA_ARGS__}; _Static_assert(sizeof e_ == 4 * (n), "length"); memcpy(o + at, e_, sizeof e_); at += (n); } while (0)
    memcpy(o, w, 20);
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, n = w[i] >> 16; const uint32_t *a = w + i;
        if (op == 15 && w[1] >= 0x10400) { memcpy(o + at, a, n * 4); size_t e0 = at, m = 3; while (m < n) { uint32_t x = a[m++]; if (!(x & 0xff) || !(x >> 8 & 0xff) || !(x >> 16 & 0xff) || !(x >> 24)) break; } at += m; for (; m < n; m++) if (a[m] >= ids || !drop[a[m]]) o[at++] = a[m]; for (int k = 0; k < nt; k++) o[at++] = T[k].var2; o[e0] = (uint32_t)(at - e0) << 16 | 15; continue; }   // from SPIR-V 1.4 on every variable is named there
        if (i == dec) for (int k = 0; k < nt; k++) for (size_t j = 5; j < dec; j += w[j] >> 16) if ((w[j] & 0xffff) == 71 && w[j + 1] == T[k].old) { memcpy(o + at, w + j, (w[j] >> 16) * 4); o[at + 1] = T[k].var2; at += w[j] >> 16; }
        if (i == fn) {
            if (v4new) EMIT(4, 23, v4u, u32, 4);
            for (int k = 0; k < nt; k++) { twin *t = &T[k]; uint32_t gl = w[t->img] >> 16, e; if (t->isnew) { memcpy(o + at, w + t->img, gl * 4); o[at + 1] = t->img2; o[at + 2] = u32; at += gl; } if (t->snew) EMIT(3, 27, t->smp2, t->img2); e = t->smp2 ? t->smp2 : t->img2;
                EMIT(4, 32, t->ptre2, 0, e);
                if (t->arr2) { const uint32_t *q = w + D[w[D[w[D[t->old].def + 1]].def + 3]].def; memcpy(o + at, q, (*q >> 16) * 4); o[at + 1] = t->arr2; o[at + 2] = e; at += *q >> 16; EMIT(4, 32, t->ptr2, 0, t->arr2); }   // the array as the old one's, with its length if it has one
                EMIT(4, 59, t->ptr2, t->var2, 0); } }
        if ((op == 5 || op == 71) && a[1] < ids && drop[a[1]]) continue; if ((op == 59 || op == 61 || op == 100) && drop[a[2]]) continue;
        if (site[i]) {
            int wr = op == 99; uint32_t l = LOAD_OF(a[wr ? 1 : 3]), p, x = id++; twin *t = T; while (t->old != VAR_OF(l)) t++; p = t->var2;
            if (t->arr2) { p = id++; EMIT(5, 65, t->ptre2, p, t->var2, w[D[w[l + 3]].def + 4]); } EMIT(4, 61, t->smp2 ? t->smp2 : t->img2, x, p); if (t->smp2) { uint32_t y = id++; EMIT(4, 100, t->img2, y, x); x = y; }
            uint32_t b = id++; if (wr) { EMIT(4, 124, v4u, b, a[3]); memcpy(o + at, a, n * 4); o[at + 1] = x; o[at + 3] = b; at += n; } else { memcpy(o + at, a, n * 4); o[at + 1] = v4u; o[at + 2] = b; o[at + 3] = x; at += n; EMIT(4, 124, a[1], a[2], b); }
            if (hits) hits[wr]++;
            if (binds && !wr && !t->arr2) for (size_t j = 5; j < dec; j += w[j] >> 16) if ((w[j] & 0xffff) == 71 && w[j + 1] == t->old && w[j + 2] == 33 && w[j + 3] < 32) *binds |= 1u << w[j + 3];
            continue; }
        memcpy(o + at, a, n * 4); at += n;
    }
#undef EMIT
    free(drop); o[3] = id; *nw_ = at;
out: free(D); free(site); return o;
#undef OPAT
#undef LOAD_OF
#undef VAR_OF
#undef IMG_OF
}
