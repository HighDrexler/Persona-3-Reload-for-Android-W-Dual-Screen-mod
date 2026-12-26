// OpUMulExtended (a 32 x 32 -> 64-bit multiply; the translator writes it for every division by a constant) rebuilt from 16-bit halves with plain multiplies, shifts and adds.
// 4,605 of the game's shaders have one, nearly all pixel shaders: the dithered fades of lamps, plants and the title menu's bush take their cell number modulo 5 or 9 with it.
// On the Thor's stock driver those surfaces came and went from frame to frame (Turnip drew them whole), and a probe of the same draw without the multiply drew whole on stock too.
// The result keeps its id; only the struct of low and high word is put together from the parts. Shaders whose halves are not one 32-bit type are left alone. DM_VK_UMUL=1: on.
// Measured 2026-12-20 on the Thor (Lounge, 50 %, 3 frames each): the lamp drew as little with it as without (stock ~30-240 px vs Turnip 1046), so the multiply is NOT the flicker; off by default.
static uint32_t *umul_patch(const uint32_t *w, size_t *nw_) {
    size_t nw = *nw_, fn = 0, nk = 0; uint32_t ids = w[3], T = 0;
    for (size_t i = 5; i < nw; i += w[i] >> 16) { if (!(w[i] >> 16) || i + (w[i] >> 16) > nw) return NULL; uint32_t op = w[i] & 0xffff; if (op == 151) nk++; if (op == 54 && !fn) fn = i; }
    if (!nk || !fn) return NULL;
    uint32_t *mem = calloc(ids, 4); uint8_t *i32 = calloc(ids, 1); if (!mem || !i32) die("[vk] memory");
    for (size_t i = 5; i < fn; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, l = w[i] >> 16;
        if (op == 21 && l == 4 && w[i + 1] < ids && w[i + 2] == 32) i32[w[i + 1]] = 1;
        if (op == 30 && l == 4 && w[i + 1] < ids && w[i + 2] < ids && w[i + 2] == w[i + 3] && i32[w[i + 2]]) mem[w[i + 1]] = w[i + 2];
    }
    for (size_t i = fn; i < nw; i += w[i] >> 16) if ((w[i] & 0xffff) == 151) { uint32_t t = w[i + 1] < ids ? mem[w[i + 1]] : 0; if ((w[i] >> 16) != 5 || !t || (T && t != T)) { free(mem); free(i32); return NULL; } T = t; }
    free(mem); free(i32);
    uint32_t *o = malloc((nw + 8 + nk * 110) * 4); if (!o) die("[vk] memory"); size_t n = 0; uint32_t id = ids, c16 = id++, cm = id++;
    memcpy(o, w, fn * 4); n = fn;
    o[n++] = 4u << 16 | 43; o[n++] = T; o[n++] = c16; o[n++] = 16; o[n++] = 4u << 16 | 43; o[n++] = T; o[n++] = cm; o[n++] = 0xffff;
#define UM_OP(op, x, y) (o[n++] = 5u << 16 | (op), o[n++] = T, o[n++] = id, o[n++] = (x), o[n++] = (y), id++)
    for (size_t i = fn; i < nw; i += w[i] >> 16) {
        if ((w[i] & 0xffff) != 151) { memcpy(o + n, w + i, (w[i] >> 16) * 4); n += w[i] >> 16; continue; }
        uint32_t st = w[i + 1], res = w[i + 2], a = w[i + 3], b = w[i + 4];
        uint32_t a0 = UM_OP(199, a, cm), a1 = UM_OP(194, a, c16), b0 = UM_OP(199, b, cm), b1 = UM_OP(194, b, c16);
        uint32_t t = UM_OP(132, a0, b0), m1 = UM_OP(132, a1, b0), m2 = UM_OP(132, a0, b1), h = UM_OP(132, a1, b1);
        uint32_t th = UM_OP(194, t, c16), m1l = UM_OP(199, m1, cm), m2l = UM_OP(199, m2, cm), m1h = UM_OP(194, m1, c16), m2h = UM_OP(194, m2, c16);   // never nested: each UM_OP writes its words at once
        uint32_t s = UM_OP(128, th, m1l); s = UM_OP(128, s, m2l); uint32_t c = UM_OP(194, s, c16);
        uint32_t hi = UM_OP(128, h, m1h); hi = UM_OP(128, hi, m2h); hi = UM_OP(128, hi, c); uint32_t lo = UM_OP(132, a, b);
        o[n++] = 5u << 16 | 80; o[n++] = st; o[n++] = res; o[n++] = lo; o[n++] = hi;
    }
#undef UM_OP
    o[3] = id; *nw_ = n; return o;
}
