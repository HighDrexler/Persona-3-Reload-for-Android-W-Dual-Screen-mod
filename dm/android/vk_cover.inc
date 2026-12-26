// Whole-target draws. A pass that opens with a draw over every pixel of a colour target, with nothing of the target's own kept (no blending, every channel, nothing discarded,
// no depth or stencil test), need not load that target: on a tiled GPU the load reads all of it from memory first. Most of the game's post-processing passes are one such triangle.
// Where the vertices land is known by running the vertex shader here, on its 3 to 6 vertices: straight-line code and calls only, anything else and the target is loaded as before.
// DM_VK_COVER=0: off. Under the self-test (DM_VK_TEST) such a target is cleared to magenta instead, so a draw that missed a pixel shows. Part of nvn_vk_draw.inc.
#ifndef CV_EVAL_ONLY
static int cover_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_COVER"); on = !(e && *e == '0') && !whole_passes(); } return on; }
// g_reads_rt tells of the pass opened last. With none open that is the one before, which most post-processing steps read, and they were loaded for it: what counts is whether the draw reads the very target (g_rds). DM_VK_COVER=1: as before
static int cover_reads(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_COVER"); on = !(e && *e == '1'); } return on; }
static int cover_test(void) { static int on = -1; if (on < 0) on = getenv("DM_VK_TEST") != NULL; return on; }
#endif

enum { CV_IDS = 4096, CV_MEM = 8192 };
static struct {
    const uint32_t *w; uint32_t n, bound, ext450, steps, top; int bad, rowmajor;
    uint32_t def[CV_IDS], lab[CV_IDS];                       // where an id is made; where a label is
    uint8_t tk[CV_IDS]; uint32_t te[CV_IDS], tl[CV_IDS];     // types: 1 bool 2 int 3 float 4 vector 5 matrix 6 array 7 struct 8 pointer 9 other; element (pointer: pointee), length (pointer: storage class)
    uint32_t tw[CV_IDS];                                      // words in the plain layout
    int16_t loc[CV_IDS], bind[CV_IDS]; int8_t bi[CV_IDS]; uint16_t astr[CV_IDS], mstr[CV_IDS];
    struct { uint32_t id, m, off; int bi; } mo[512]; int nmo;   // member offsets (bytes) and built-ins
    uint32_t v[CV_IDS][16]; uint8_t vn[CV_IDS], known[CV_IDS];  // values (a matrix: its columns one after the other); a pointer: v[0] its variable, v[1] the offset (bytes for uniform blocks, else words)
    uint32_t base[CV_IDS]; uint32_t mem[CV_MEM]; uint8_t memk[CV_MEM];
    uint32_t vtx, inst; const shader *sh;
} X;

static int cv_member(uint32_t id, uint32_t m, int bi) { for (int i = 0; i < X.nmo; i++) if (X.mo[i].id == id && X.mo[i].m == m) return bi ? X.mo[i].bi : (int)X.mo[i].off; return -1; }
static uint32_t cv_words(uint32_t t, int depth) {   // the plain layout's size
    if (t >= X.bound || depth > 8) return 0;
    switch (X.tk[t]) { case 1: case 2: case 3: return 1; case 4: case 5: case 6: { uint32_t e = cv_words(X.te[t], depth + 1); return e * X.tl[t]; }
        case 7: { const uint32_t *in = X.w + X.def[t]; uint32_t n = (in[0] >> 16) - 2, s = 0; for (uint32_t m = 0; m < n; m++) s += cv_words(in[2 + m], depth + 1); return s; }
        default: return 0; }
}
static int cv_parse(const shader *sh) {
    const uint32_t *w = sh->code; uint32_t n = (uint32_t)(sh->e->code_n / 4);
    if (n < 5 || w[0] != 0x07230203 || w[3] > CV_IDS) return 0;
    memset(&X, 0, offsetof(typeof(X), v)); X.w = w; X.n = n; X.bound = w[3]; X.sh = sh;
    memset(X.loc, 0xff, sizeof X.loc); memset(X.bind, 0xff, sizeof X.bind); memset(X.bi, 0xff, sizeof X.bi);
    for (uint32_t i = 5; i < n;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; if (!len || i + len > n) return 0; const uint32_t *a = w + i + 1;
        uint32_t rid = 0;
        switch (op) {
            case 11: if (!strcmp((const char *)(a + 1), "GLSL.std.450")) X.ext450 = a[0]; break;
            case 20: X.tk[a[0]] = 1; break; case 21: X.tk[a[0]] = 2; break; case 22: X.tk[a[0]] = 3; break;
            case 23: X.tk[a[0]] = 4; X.te[a[0]] = a[1]; X.tl[a[0]] = a[2]; break; case 24: X.tk[a[0]] = 5; X.te[a[0]] = a[1]; X.tl[a[0]] = a[2]; break;
            case 28: X.tk[a[0]] = 6; X.te[a[0]] = a[1]; X.tl[a[0]] = 0; if (a[2] < X.bound && X.def[a[2]]) X.tl[a[0]] = w[X.def[a[2]] + 3]; break;
            case 30: X.tk[a[0]] = 7; break; case 32: X.tk[a[0]] = 8; X.tl[a[0]] = a[1]; X.te[a[0]] = a[2]; break;
            case 19: case 25: case 26: case 27: case 29: case 33: X.tk[a[0]] = 9; break;
            case 71: if (a[1] == 30) X.loc[a[0]] = (int16_t)a[2]; else if (a[1] == 33) X.bind[a[0]] = (int16_t)a[2]; else if (a[1] == 11) X.bi[a[0]] = (int8_t)(a[2] < 100 ? a[2] : a[2] == 4424 ? 100 : a[2] == 4425 ? 101 : 127);
                     else if (a[1] == 6) X.astr[a[0]] = (uint16_t)a[2]; break;
            case 72: if (a[2] == 4) X.rowmajor = 1;
                     if ((a[2] == 35 || a[2] == 11 || a[2] == 7) && X.nmo < 512) { int k = -1; for (int j = 0; j < X.nmo; j++) if (X.mo[j].id == a[0] && X.mo[j].m == a[1]) k = j; if (k < 0) { k = X.nmo++; X.mo[k] = (typeof(X.mo[0])){a[0], a[1], 0, -1}; }
                         if (a[2] == 35) X.mo[k].off = a[3]; else if (a[2] == 11) X.mo[k].bi = (int)a[3]; else X.mstr[a[0]] = (uint16_t)a[3]; } break;
            case 248: if (a[0] < X.bound) X.lab[a[0]] = i; break;
        }
        // the result id: instructions with a result type have it second, the types and a few others first
        if ((op >= 19 && op <= 39) || op == 248 || op == 11) rid = a[0];
        else if (op == 41 || op == 42 || op == 43 || op == 44 || op == 46 || op == 54 || op == 55 || op == 57 || op == 59 || op == 61 || (op >= 65 && op <= 66) || (op >= 79 && op <= 83) || (op >= 109 && op <= 205) || op == 12 || op == 245) rid = len > 2 ? a[1] : 0;
        if (rid && rid < X.bound && !X.def[rid]) X.def[rid] = i;
        i += len;
    }
    for (uint32_t t = 1; t < X.bound; t++) if (X.tk[t] && X.tk[t] != 8 && X.tk[t] != 9) X.tw[t] = cv_words(t, 0);
    return 1;
}
static int cv_ncomp(uint32_t t) { return t < X.bound ? X.tk[t] == 4 ? (int)X.tl[t] : X.tk[t] >= 1 && X.tk[t] <= 3 ? 1 : 0 : 0; }
static int cv_is_float(uint32_t t) { return t < X.bound && (X.tk[t] == 3 || (X.tk[t] == 4 && cv_is_float(X.te[t]))); }
static inline float cv_f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline uint32_t cv_u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

static int cv_alloc(uint32_t var, uint32_t t) {   // memory of a variable, unknown at first
    uint32_t n = X.tw[t]; if (!n || X.top + n > CV_MEM) return 0; X.base[var] = X.top; memset(X.memk + X.top, 0, n); X.top += n; return 1; }
static int cv_vars(void) {   // the module's variables: inputs from the vertex, outputs and privates as memory, uniform blocks as the game's buffers
    for (uint32_t i = 5; i < X.n;) {
        uint32_t op = X.w[i] & 0xffff, len = X.w[i] >> 16; const uint32_t *a = X.w + i + 1;
        if (op == 54) break;
        if (op == 59) { uint32_t pt = a[0], id = a[1], sc = a[2], t = X.te[pt]; X.v[id][0] = id; X.v[id][1] = 0; X.vn[id] = 2; X.known[id] = 1;
            if (sc == 1) {   // input
                if (!cv_alloc(id, t)) X.known[id] = 0; else if (X.loc[id] >= 0 && X.tw[t] <= 4) { float q[4]; if (cv_is_float(t) && vtx_read(X.loc[id], X.vtx, q)) for (uint32_t k = 0; k < X.tw[t]; k++) { X.mem[X.base[id] + k] = cv_u(q[k]); X.memk[X.base[id] + k] = 1; } }
                else if (X.bi[id] == 42 || X.bi[id] == 5) { X.mem[X.base[id]] = X.vtx; X.memk[X.base[id]] = 1; } else if (X.bi[id] == 43 || X.bi[id] == 6) { X.mem[X.base[id]] = X.inst; X.memk[X.base[id]] = 1; } }
            else if (sc == 3 || sc == 6) { if (!cv_alloc(id, t)) X.known[id] = 0; }
            else if (sc != 2) X.known[id] = 0;   // uniform blocks are read where they are (cv_load); push constants, images and the rest: unknown
            if (len > 4) X.known[id] = 0; }   // an initializer: not looked at
        i += len;
    }
    return 1;
}
static uint64_t cv_ubo(uint32_t var, uint32_t *size) {   // a uniform block's buffer
    for (int i = 0; i < X.sh->e->nb; i++) { const vks_bind *b = &X.sh->b[i]; if (b->binding == (uint32_t)X.bind[var] && b->kind == VKS_UBO && b->reg < 16) { *size = (uint32_t)S.ubo[0][b->reg].size; return S.ubo[0][b->reg].addr; } }
    return 0;
}
static int cv_load(uint32_t ptr, uint32_t t, uint32_t *o, int *known) {   // up to 16 words: from a uniform block, a matrix only of 4 rows, by columns
    uint32_t var = X.v[ptr][0], off = X.v[ptr][1], n = X.tw[t]; *known = 0; if (!n || n > 16 || !X.known[ptr]) return n && n <= 16;
    uint32_t pt = X.w[X.def[var] + 1], sc = X.tl[pt];
    if (sc == 2 && n > 4 && (X.tk[t] != 5 || cv_ncomp(X.te[t]) != 4 || X.rowmajor)) return 1;
    if (sc == 2) { uint32_t size; uint64_t a = cv_ubo(var, &size); if (!a || off + 4 * n > size) return 1; gpu_peek(a + off, o, 4 * n); *known = 1; return 1; }
    if (off + n > X.tw[X.te[pt]]) return 1; uint32_t b = X.base[var] + off; *known = 1; for (uint32_t k = 0; k < n; k++) { o[k] = X.mem[b + k]; if (!X.memk[b + k]) *known = 0; } return 1;
}
static void cv_store(uint32_t ptr, uint32_t val) {   // a store that cannot be followed may have gone anywhere: nothing is known then (X.bad)
    uint32_t var = X.v[ptr][0], off = X.v[ptr][1]; if (!X.known[ptr] || !X.known[var] || !X.def[var]) { X.bad = 1; return; } uint32_t pt = X.w[X.def[var] + 1], sc = X.tl[pt]; if (sc != 1 && sc != 3 && sc != 6 && sc != 7) { X.bad = 1; return; }
    uint32_t n = X.vn[val]; if (!n || off + n > X.tw[X.te[pt]]) { X.bad = 1; return; } for (uint32_t k = 0; k < n; k++) { X.mem[X.base[var] + off + k] = X.v[val][k]; X.memk[X.base[var] + off + k] = X.known[val]; }
}
static int cv_chain(const uint32_t *a, uint32_t nidx) {   // OpAccessChain: result type a[0], id a[1], base a[2], indices
    uint32_t id = a[1], b = a[2]; X.vn[id] = 2; X.known[id] = 0; if (!X.known[b]) return 1;
    uint32_t var = X.v[b][0], off = X.v[b][1], pt = X.w[X.def[var] + 1], uni = X.tl[pt] == 2;
    uint32_t t = X.te[X.w[X.def[b] + 1]];   // the base pointer's pointee
    for (uint32_t k = 0; k < nidx; k++) { uint32_t x = a[3 + k]; if (!X.known[x]) return 1; uint32_t i = X.v[x][0];
        switch (X.tk[t]) {
            case 7: { if (uni) { int o = cv_member(t, i, 0); if (o < 0) return 1; off += (uint32_t)o; } else { const uint32_t *in = X.w + X.def[t]; for (uint32_t m = 0; m < i; m++) off += X.tw[in[2 + m]]; } t = X.w[X.def[t] + 2 + i]; break; }
            case 6: { uint32_t e = X.te[t]; if (X.tl[t] && i >= X.tl[t]) return 1; off += uni ? i * (X.astr[t] ? X.astr[t] : 16) : i * X.tw[e]; t = e; break; }
            case 5: { uint32_t e = X.te[t]; if (i >= X.tl[t]) return 1; off += uni ? i * (X.mstr[t] ? X.mstr[t] : 16) : i * X.tw[e]; t = e; break; }
            case 4: { if (i >= X.tl[t]) return 1; off += uni ? 4 * i : i; t = X.te[t]; break; }
            default: return 1; } }
    X.v[id][0] = var; X.v[id][1] = off; X.known[id] = 1; return 1;
}
static uint32_t cv_ext(uint32_t f, const uint32_t *x, int fl) {   // GLSL.std.450, on one component
    float a = cv_f(x[0]), b = cv_f(x[1]), c = cv_f(x[2]); int32_t ia = (int32_t)x[0], ib = (int32_t)x[1];
    switch (f) { case 4: return cv_u(fabsf(a)); case 5: return (uint32_t)(ia < 0 ? -ia : ia); case 8: return cv_u(floorf(a)); case 9: return cv_u(ceilf(a)); case 10: return cv_u(a - floorf(a));
        case 31: return cv_u(sqrtf(a)); case 32: return cv_u(1 / sqrtf(a)); case 37: return cv_u(fminf(a, b)); case 38: return x[0] < x[1] ? x[0] : x[1]; case 39: return (uint32_t)(ia < ib ? ia : ib);
        case 40: return cv_u(fmaxf(a, b)); case 41: return x[0] > x[1] ? x[0] : x[1]; case 42: return (uint32_t)(ia > ib ? ia : ib); case 43: return cv_u(fminf(fmaxf(a, b), c)); case 50: return cv_u(fmaf(a, b, c)); }
    (void)fl; return 0;
}
static int cv_exec(uint32_t fn, const uint32_t *args, uint32_t nargs, uint32_t *ret, int depth);
static int cv_op(uint32_t i, uint32_t *ret, int *done, uint32_t *jump, uint32_t prev, int depth) {   // one instruction; 0: cannot go on
    uint32_t op = X.w[i] & 0xffff, len = X.w[i] >> 16; const uint32_t *a = X.w + i + 1; *done = 0; *jump = 0;
    uint32_t rt = len > 1 ? a[0] : 0, id = len > 2 ? a[1] : 0; if (++X.steps > 200000) return 0;
    if (id >= X.bound) id = 0;
    switch (op) {
        case 248: case 247: case 246: case 8: case 7: case 1: return 1;   // labels, merges, lines, nop
        case 253: *done = 1; return 1;
        case 254: *ret = a[0]; *done = 1; return 1;
        case 249: *jump = a[0]; return 1;
        case 250: if (!X.known[a[0]]) return 0; *jump = X.v[a[0]][0] ? a[1] : a[2]; return 1;
        case 245: { X.known[id] = 0; X.vn[id] = 0; for (uint32_t k = 2; k + 1 < len - 1; k += 2) if (a[k + 1] == prev) { memcpy(X.v[id], X.v[a[k]], sizeof X.v[0]); X.vn[id] = X.vn[a[k]]; X.known[id] = X.known[a[k]]; } return 1; }
        case 59: { uint32_t t = X.te[a[0]]; X.v[id][0] = id; X.v[id][1] = 0; X.vn[id] = 2; X.known[id] = cv_alloc(id, t) && len <= 4; return 1; }
        case 61: { int k; if (X.tk[rt] == 8) { X.known[id] = 0; X.vn[id] = 2; return 1; } X.vn[id] = (uint8_t)X.tw[rt]; if (!cv_load(a[2], rt, X.v[id], &k)) { X.vn[id] = 0; k = 0; } X.known[id] = (uint8_t)k; return 1; }
        case 62: cv_store(a[0], a[1]); return 1;
        case 65: case 66: return cv_chain(a, len - 4);
        case 57: { uint32_t r = 0; if (depth > 8 || !cv_exec(a[2], a + 3, len - 4, &r, depth + 1)) return 0; if (r) { memcpy(X.v[id], X.v[r], sizeof X.v[0]); X.vn[id] = X.vn[r]; X.known[id] = X.known[r]; } else X.known[id] = 0; return 1; }
        case 252: case 4416: case 5380: case 251: case 255: return 0;
        case 12: case 41: case 42: case 43: case 44: case 46: case 54: case 55:
        default: break;
    }
    if (!id || !X.def[id] || X.def[id] != i) return 1;   // nothing made here
    int n = cv_ncomp(rt); uint32_t *o = X.v[id]; X.known[id] = 0; X.vn[id] = (uint8_t)n; if (!n) return 1;
    #define K(x) (X.known[x])
    #define C(x, k) (X.v[x][X.vn[x] == 1 ? 0 : (k)])
    int fl = cv_is_float(rt);
    switch (op) {
        case 83: case 124: if (!K(a[2]) || X.vn[a[2]] != n) return 1; memcpy(o, X.v[a[2]], 4 * (size_t)n); break;
        case 81: { uint32_t c = a[2]; if (!K(c) || len != 5 || a[3] >= X.vn[c] || n != 1) return 1; o[0] = X.v[c][a[3]]; break; }
        case 82: { uint32_t c = a[3]; if (!K(c) || !K(a[2]) || len != 6 || a[4] >= (uint32_t)n) return 1; memcpy(o, X.v[c], 4 * (size_t)n); o[a[4]] = X.v[a[2]][0]; break; }
        case 80: { int m = 0; for (uint32_t k = 2; k < len - 1; k++) { uint32_t x = a[k]; if (!K(x)) return 1; for (int j = 0; j < X.vn[x] && m < 4; j++) o[m++] = X.v[x][j]; } if (m != n) return 1; break; }
        case 79: { uint32_t p = a[2], q = a[3]; if (!K(p) || !K(q)) return 1; for (int k = 0; k < n; k++) { uint32_t s = a[4 + k]; if (s == 0xffffffff) o[k] = 0; else if (s < X.vn[p]) o[k] = X.v[p][s]; else if (s - X.vn[p] < X.vn[q]) o[k] = X.v[q][s - X.vn[p]]; else return 1; } break; }
        case 169: { uint32_t c = a[2]; if (!K(c) || !K(a[3]) || !K(a[4])) return 1; for (int k = 0; k < n; k++) o[k] = C(c, k) ? C(a[3], k) : C(a[4], k); break; }
        case 12: { if (a[2] != X.ext450) return 1; uint32_t f = a[3], x[3] = {0}; for (uint32_t j = 4; j < len - 1; j++) if (!K(a[j])) return 1;
            for (int k = 0; k < n; k++) { for (uint32_t j = 4; j < len - 1 && j < 7; j++) x[j - 4] = C(a[j], k); if (!(f == 4 || f == 5 || f == 8 || f == 9 || f == 10 || f == 31 || f == 32 || (f >= 37 && f <= 43) || f == 50)) return 1; o[k] = cv_ext(f, x, fl); } break; }
        case 43: if (len != 4) return 1; o[0] = a[2]; break;
        case 41: o[0] = 1; break; case 42: case 46: memset(o, 0, 4 * (size_t)n); break;
        case 44: { int m = 0; for (uint32_t k = 2; k < len - 1 && m < 4; k++) { uint32_t x = a[k]; if (!K(x) || X.vn[x] != 1) return 1; o[m++] = X.v[x][0]; } if (m != n) return 1; break; }
        case 145: { uint32_t m = a[2], v = a[3]; int cols = X.vn[v]; if (!K(m) || !K(v) || X.vn[m] != cols * n) return 1; for (int k = 0; k < n; k++) { float t = 0; for (int c = 0; c < cols; c++) t += cv_f(X.v[m][c * n + k]) * cv_f(X.v[v][c]); o[k] = cv_u(t); } break; }
        case 148: { if (!K(a[2]) || !K(a[3])) return 1; float s = 0; for (int k = 0; k < X.vn[a[2]]; k++) s += cv_f(X.v[a[2]][k]) * cv_f(X.v[a[3]][k]); o[0] = cv_u(s); break; }
        case 142: { if (!K(a[2]) || !K(a[3])) return 1; for (int k = 0; k < n; k++) o[k] = cv_u(cv_f(X.v[a[2]][k]) * cv_f(X.v[a[3]][0])); break; }
        default: {
            uint32_t x = len > 3 ? a[2] : 0, y = len > 4 ? a[3] : 0; if (!x || !K(x) || (len > 4 && !K(y))) return 1;
            for (int k = 0; k < n; k++) { uint32_t u = C(x, k), v = len > 4 ? C(y, k) : 0; float f = cv_f(u), g = cv_f(v); int32_t s = (int32_t)u, t = (int32_t)v;
                switch (op) {
                    case 109: o[k] = f <= 0 ? 0 : (uint32_t)f; break; case 110: o[k] = (uint32_t)(int32_t)f; break; case 111: o[k] = cv_u((float)s); break; case 112: o[k] = cv_u((float)u); break;
                    case 126: o[k] = (uint32_t)-s; break; case 127: o[k] = cv_u(-f); break; case 128: o[k] = u + v; break; case 129: o[k] = cv_u(f + g); break; case 130: o[k] = u - v; break;
                    case 131: o[k] = cv_u(f - g); break; case 132: o[k] = u * v; break; case 133: o[k] = cv_u(f * g); break; case 134: if (!v) return 1; o[k] = u / v; break;
                    case 135: if (!t) return 1; o[k] = (uint32_t)(s / t); break; case 136: o[k] = cv_u(f / g); break;
                    case 166: o[k] = u || v; break; case 167: o[k] = u && v; break; case 168: o[k] = !u; break;
                    case 170: o[k] = u == v; break; case 171: o[k] = u != v; break; case 172: o[k] = u > v; break; case 173: o[k] = s > t; break; case 174: o[k] = u >= v; break; case 175: o[k] = s >= t; break;
                    case 176: o[k] = u < v; break; case 177: o[k] = s < t; break; case 178: o[k] = u <= v; break; case 179: o[k] = s <= t; break;
                    case 180: o[k] = f == g; break; case 181: o[k] = !(f != g); break; case 182: o[k] = f != g && f == f && g == g; break; case 183: o[k] = f != g; break;
                    case 184: o[k] = f < g; break; case 185: o[k] = !(f >= g); break; case 186: o[k] = f > g; break; case 187: o[k] = !(f <= g); break;
                    case 188: o[k] = f <= g; break; case 189: o[k] = !(f > g); break; case 190: o[k] = f >= g; break; case 191: o[k] = !(f < g); break;
                    case 156: o[k] = f != f; break; case 157: o[k] = isinf(f) != 0; break;
                    case 194: o[k] = v < 32 ? u >> v : 0; break; case 195: o[k] = (uint32_t)(s >> (v < 32 ? v : 31)); break; case 196: o[k] = v < 32 ? u << v : 0; break;
                    case 197: o[k] = u | v; break; case 198: o[k] = u ^ v; break; case 199: o[k] = u & v; break; case 200: o[k] = ~u; break;
                    default: return 1; } }
        }
    }
    #undef K
    #undef C
    X.known[id] = 1; return 1;
}
static int cv_exec(uint32_t fn, const uint32_t *args, uint32_t nargs, uint32_t *ret, int depth) {   // a function, from its OpFunction
    if (fn >= X.bound || !X.def[fn] || (X.w[X.def[fn]] & 0xffff) != 54) return 0;
    uint32_t i = X.def[fn] + (X.w[X.def[fn]] >> 16), np = 0, prev = 0, cur = 0; *ret = 0;
    while (i < X.n) {
        uint32_t op = X.w[i] & 0xffff, len = X.w[i] >> 16; const uint32_t *a = X.w + i + 1;
        if (op == 56) return 1;
        if (op == 55) { if (np >= nargs) return 0; uint32_t id = a[1], s = args[np++]; memcpy(X.v[id], X.v[s], sizeof X.v[0]); X.vn[id] = X.vn[s]; X.known[id] = X.known[s]; i += len; continue; }
        if (op == 248) { prev = cur; cur = a[0]; }
        int done; uint32_t jump; if (!cv_op(i, ret, &done, &jump, prev, depth)) { if (plog()) LOG("[vk pass]    vertex shader %016llx: op %u at word %u is not followed", (unsigned long long)X.sh->key, op, i); return 0; }
        if (done) return 1;
        if (jump) { if (jump >= X.bound || !X.lab[jump]) return 0; i = X.lab[jump]; continue; }
        i += len;
    }
    return 0;
}
static int cv_position(uint32_t vtx, float p[4]) {   // the vertex shader's gl_Position for one vertex
    X.vtx = vtx; X.top = 0; X.steps = 0; X.bad = 0; memset(X.known, 0, sizeof X.known); memset(X.vn, 0, sizeof X.vn);
    uint32_t entry = 0, pos_var = 0, pos_off = 0;
    for (uint32_t i = 5; i < X.n;) { uint32_t op = X.w[i] & 0xffff, len = X.w[i] >> 16; const uint32_t *a = X.w + i + 1; if (op == 15 && a[0] == 0) entry = a[1]; if (op == 54) break;
        // the constants first: they are values like any other
        if (op == 43 || op == 41 || op == 42 || op == 44 || op == 46) { int d; uint32_t r, j; cv_op(i, &r, &d, &j, 0, 0); }
        i += len; }
    if (!entry || !cv_vars()) return 0;
    for (uint32_t v = 1; v < X.bound; v++) {   // gl_Position: a variable of its own, or the first member of a block
        if (!X.def[v] || (X.w[X.def[v]] & 0xffff) != 59 || X.w[X.def[v] + 3] != 3) continue; uint32_t t = X.te[X.w[X.def[v] + 1]];
        if (X.bi[v] == 0) { pos_var = v; pos_off = 0; }
        else if (X.tk[t] == 7) { const uint32_t *in = X.w + X.def[t]; uint32_t nm = (in[0] >> 16) - 2, off = 0; for (uint32_t m = 0; m < nm; m++) { if (cv_member(t, m, 1) == 0) { pos_var = v; pos_off = off; } off += X.tw[in[2 + m]]; } } }
    if (!pos_var || !X.known[pos_var]) { if (plog()) LOG("[vk pass]    vertex shader %016llx: no gl_Position (%u)", (unsigned long long)X.sh->key, pos_var); return 0; }
    uint32_t r; if (!cv_exec(entry, NULL, 0, &r, 0) || X.bad) { if (plog()) LOG("[vk pass]    vertex shader %016llx: not run through (%d)", (unsigned long long)X.sh->key, X.bad); return 0; }
    uint32_t b = X.base[pos_var] + pos_off; for (int k = 0; k < 4; k++) { if (!X.memk[b + k]) { if (plog()) LOG("[vk pass]    vertex shader %016llx: gl_Position.%c unknown", (unsigned long long)X.sh->key, "xyzw"[k]); return 0; } p[k] = cv_f(X.mem[b + k]); if (!isfinite(p[k])) return 0; }
    return 1;
}

#ifndef CV_EVAL_ONLY   // the harness takes only the evaluator
static int ps_plain(const shader *ps, uint32_t need) {   // the pixel shader discards nothing and writes the colours of the targets in need (bit per location)
    const uint32_t *w = ps->code; uint32_t n = (uint32_t)(ps->e->code_n / 4), have = 0; if (n < 5 || w[0] != 0x07230203) return 0;
    static uint32_t locs[CV_IDS]; uint32_t bound = w[3] < CV_IDS ? w[3] : CV_IDS; memset(locs, 0xff, bound * 4);
    for (uint32_t i = 5; i < n;) { uint32_t op = w[i] & 0xffff, len = w[i] >> 16; if (!len) return 0; const uint32_t *a = w + i + 1;
        if (op == 252 || op == 4416 || op == 5380) return 0;
        if (op == 71 && a[0] < bound && a[1] == 30) locs[a[0]] = a[2];
        if (op == 71 && a[1] == 11 && a[2] == 20) return 0;   // writes the sample mask
        if (op == 59 && len >= 4 && a[2] == 3 && a[1] < bound && locs[a[1]] < 8) have |= 1u << locs[a[1]];
        i += len; }
    return (have & need) == need;
}

static uint32_t cover_targets(const drawcall *d, const shader *vs, const shader *ps, const shader *gs) {   // the colour targets this pass's first draw covers whole
    g_cvp = 0; if (!cover_on() || g_rp || !ps || gs || d->ind || d->inst != 1 || d->count < 3 || d->count > 6) return 0;
    int why = 0;
#define NO(n) do { why = n; goto no; } while (0)
    int list = d->prim == 4, strip = d->prim == 5, fan = d->prim == 6, quad = d->prim == 7;
    if (!(list && (d->count == 3 || d->count == 6)) && !((strip || fan || quad) && d->count == 4) && !((strip || fan) && d->count == 3)) NO(1);
    if (S.rast_discard || S.poly.cull != NVN_FACE_NONE || S.poly.mode != NVN_POLYGON_MODE_FILL || S.ms.a2c || S.cst.logic_op != NVN_LOGIC_OP_COPY || (S.cst.alpha_func && S.cst.alpha_func != NVN_ALPHA_FUNC_ALWAYS)) NO(2);
    if (S.has_depth && (S.ds.dt || S.ds.st)) NO(3);
    if (g_reads_rt && !cover_reads()) NO(4);
    uint32_t want = 0, layers; int any, own = 0; VkExtent2D e = rt_ext(&layers, &any); if (!any || layers != 1 || !S.has_vp) NO(5);
    for (int k = 0; k < S.nrt; k++) { if (!S.has_color[k] || g_pend.color >> k & 1) continue; img *im = img_of(&S.color[k], 0);
        if (im && im->ms <= VK_SAMPLE_COUNT_1_BIT && (S.chmask.mask >> 4 * k & 15) == 15 && !(S.cst.blend_en >> k & 1)) { int rd = g_nrds > 48; for (int r = 0; r < g_nrds && r < 48; r++) rd |= g_rds[r] == im; if (!rd) want |= 1u << k; else own = 1; } }
    if (!want) NO(own ? 4 : 6);
    float vx0 = S.vp[0][0], vy0 = S.vp[0][1], vx1 = vx0 + S.vp[0][2], vy1 = vy0 + S.vp[0][3]; if (vy1 < vy0) { float t = vy0; vy0 = vy1; vy1 = t; }
    float ax0 = 0, ay0 = 0, ax1 = (float)e.width, ay1 = (float)e.height; int part = fabsf(vx0) > 0.01f || fabsf(vy0) > 0.01f || fabsf(vx1 - ax1) > 0.01f || fabsf(vy1 - ay1) > 0.01f;   // the pixels to cover: all, or those of a smaller viewport (g_cvp)
    if (part) { ax0 = roundf(vx0); ay0 = roundf(vy0); ax1 = roundf(vx1); ay1 = roundf(vy1); if (!vp_area() || S.nrt != 1 || g_pend.color || g_pend.ds || fabsf(vx0 - ax0) > 0.01f || fabsf(vy0 - ay0) > 0.01f || fabsf(vx1 - ax1) > 0.01f || fabsf(vy1 - ay1) > 0.01f || ax0 < 0 || ay0 < 0 || ax1 > (float)e.width || ay1 > (float)e.height || ax1 - ax0 < 1 || ay1 - ay0 < 1) NO(7); }
    if (S.has_sc && (S.sc.x > ax0 || S.sc.y > ay0 || (float)((int64_t)S.sc.x + S.sc.w) < ax1 || (float)((int64_t)S.sc.y + S.sc.h) < ay1)) NO(8);
    if (!ps_plain(ps, want)) NO(9);
    if (!cv_parse(vs)) NO(10);
    X.inst = d->binst; float q[6][2];
    for (uint32_t i = 0; i < d->count; i++) {
        uint32_t x = d->first + i; if (d->indexed) { if (d->itype < 1 || d->itype > 2) NO(11); x = 0; gpu_peek(d->ibuf + ((uint64_t)(d->first + i) << d->itype), &x, 1u << d->itype); x += (uint32_t)d->bvert; }
        float p[4]; if (!cv_position(x, p)) NO(12);
        if (!(p[3] > 0) || (!S.depth_clamp && (p[2] < 0 || p[2] > p[3]))) NO(13);
        q[i][0] = vx0 + (p[0] / p[3] + 1) * 0.5f * (vx1 - vx0); q[i][1] = vy0 + (p[1] / p[3] + 1) * 0.5f * (vy1 - vy0); }
    {   // every pixel's middle in a triangle: the corners' middles in one convex shape over them
        const float cx[4] = {ax0 + 0.5f, ax1 - 0.5f, ax0 + 0.5f, ax1 - 0.5f}, cy[4] = {ay0 + 0.5f, ay0 + 0.5f, ay1 - 0.5f, ay1 - 0.5f};
        int tri[2][3], nt = 0;
        if (list) { tri[0][0] = 0; tri[0][1] = 1; tri[0][2] = 2; nt = 1; if (d->count == 6) { tri[1][0] = 3; tri[1][1] = 4; tri[1][2] = 5; nt = 2; } }
        else if (d->count == 3) { tri[0][0] = 0; tri[0][1] = 1; tri[0][2] = 2; nt = 1; }
        else if (strip) { int t0[3] = {0, 1, 2}, t1[3] = {2, 1, 3}; memcpy(tri[0], t0, 12); memcpy(tri[1], t1, 12); nt = 2; }
        else { int t0[3] = {0, 1, 2}, t1[3] = {0, 2, 3}; memcpy(tri[0], t0, 12); memcpy(tri[1], t1, 12); nt = 2; }
        float poly[4][2]; int np = 0;
        if (nt == 1) { for (int k = 0; k < 3; k++) memcpy(poly[np++], q[tri[0][k]], 8); }
        else {   // two triangles over one shared edge: the four corners, in order around
            float (*A)[2] = q; int sh[2], ns = 0, oa = -1, ob = -1;
            for (int i = 0; i < 3; i++) { int m = 0; for (int j = 0; j < 3; j++) if (A[tri[0][i]][0] == A[tri[1][j]][0] && A[tri[0][i]][1] == A[tri[1][j]][1]) m = 1; if (m) { if (ns < 2) sh[ns] = tri[0][i]; ns++; } else oa = tri[0][i]; }
            for (int j = 0; j < 3; j++) { int m = 0; for (int i = 0; i < 3; i++) if (A[tri[0][i]][0] == A[tri[1][j]][0] && A[tri[0][i]][1] == A[tri[1][j]][1]) m = 1; if (!m) ob = tri[1][j]; }
            if (ns != 2 || oa < 0 || ob < 0) NO(14);
            memcpy(poly[0], A[oa], 8); memcpy(poly[1], A[sh[0]], 8); memcpy(poly[2], A[ob], 8); memcpy(poly[3], A[sh[1]], 8); np = 4; }
        float sgn = 0;
        for (int k = 0; k < np; k++) { const float *p0 = poly[k], *p1 = poly[(k + 1) % np], *p2 = poly[(k + 2) % np]; float c = (p1[0] - p0[0]) * (p2[1] - p1[1]) - (p1[1] - p0[1]) * (p2[0] - p1[0]);
            if (fabsf(c) < 1e-6f) NO(15); if (!sgn) sgn = c > 0 ? 1 : -1; else if ((c > 0 ? 1 : -1) != sgn) NO(15); }   // convex
        for (int c = 0; c < 4; c++) for (int k = 0; k < np; k++) { const float *p0 = poly[k], *p1 = poly[(k + 1) % np];
            float s = ((p1[0] - p0[0]) * (cy[c] - p0[1]) - (p1[1] - p0[1]) * (cx[c] - p0[0])) * sgn; float l = hypotf(p1[0] - p0[0], p1[1] - p0[1]);
            if (s < 1e-3f * l) NO(16); }
    }
    if (g_reads_rt) N.chain++;
    if (part) { g_cvp = 1; g_cva = (VkRect2D){{(int32_t)ax0, (int32_t)ay0}, {(uint32_t)(ax1 - ax0), (uint32_t)(ay1 - ay0)}}; }
    if (plog()) LOG("[vk pass]    the first draw covers targets %#x%s: they are not loaded", want, part ? " in its viewport" : "");
    return want;
no: if (plog()) LOG("[vk pass]    the first draw may not cover its targets (%d)", why);
    return 0;
#undef NO
}
#endif
