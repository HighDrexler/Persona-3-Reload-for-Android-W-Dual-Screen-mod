// See bcconv.h. The decoder and the ASTC layouts are the shared ones (gfx/tex); what is new here is how a block's two end colours are found: from its extent and one refit, about ten times faster than along the
// principal axis, as a phone converts hundreds of megabytes while the game loads. Blocks whose alpha changes keep the careful way.
#define BCDEC_STATIC   // these files are built on their own too
#define nvn_bc_unpacked bcx_unpacked
#define nvn_bc_decode bcx_decode
#define nvn_bc7_astc_on bcx_astc_on
#include "../gfx/tex/nvn_bcdec.c"
static void ends_fast(const int px[16][4], int nw, const int *wt, int *e0, int *e1, int *idx);
#define NVN_BC7ASTC_BLOCK_ONLY
#define NVN_BC7ASTC_FIT(px, wt, nw, e0, e1, idx) ends_fast(px, nw, wt, e0, e1, idx)
#include "../gfx/tex/nvn_bc7astc.c"
#include "bcconv.h"
int bcx_astc;

static void ends_fast(const int px[16][4], int nw, const int *wt, int *e0, int *e1, int *idx) {
    int lo[3] = {255, 255, 255}, hi[3] = {0}, sum[3] = {0}; for (int i = 0; i < 16; i++) for (int c = 0; c < 3; c++) { int v = px[i][c]; if (v < lo[c]) lo[c] = v; if (v > hi[c]) hi[c] = v; sum[c] += v; }
    int m = 0; for (int c = 1; c < 3; c++) if (hi[c] - lo[c] > hi[m] - lo[m]) m = c;
    for (int c = 0; c < 3; c++) { int cov = 0; if (c != m) for (int i = 0; i < 16; i++) cov += (16 * px[i][c] - sum[c]) * (px[i][m] * 16 - sum[m]) / 64; int back = cov < 0; e0[c] = back ? hi[c] : lo[c]; e1[c] = back ? lo[c] : hi[c]; }
    for (int turn = 0;; turn++) {
        int d[3], dd = 0; for (int c = 0; c < 3; c++) { d[c] = e1[c] - e0[c]; dd += d[c] * d[c]; } float k = dd ? (float)(nw - 1) / (float)dd : 0;
        for (int i = 0; i < 16; i++) { int t = 0; for (int c = 0; c < 3; c++) t += (px[i][c] - e0[c]) * d[c]; int j = (int)((float)t * k + 0.5f); idx[i] = j < 0 ? 0 : j >= nw ? nw - 1 : j; }
        if (turn) return;
        float aa = 0, ab = 0, bb = 0, sa[3] = {0}, sb[3] = {0}; for (int i = 0; i < 16; i++) { float b = (float)wt[idx[i]] / 64, a = 1 - b; aa += a * a; ab += a * b; bb += b * b; for (int c = 0; c < 3; c++) { sa[c] += a * (float)px[i][c]; sb[c] += b * (float)px[i][c]; } }
        float det = aa * bb - ab * ab; if (det < 1e-3f && det > -1e-3f) return;
        for (int c = 0; c < 3; c++) { float a = (sa[c] * bb - sb[c] * ab) / det, b = (aa * sb[c] - ab * sa[c]) / det; e0[c] = a < 0 ? 0 : a > 255 ? 255 : (int)(a + 0.5f); e1[c] = b < 0 ? 0 : b > 255 ? 255 : (int)(b + 0.5f); }
    }
}
int bcx_bc(int f) { return f >= 0x41 && f <= 0x50; }
static int coloured(int f) { return f <= 0x48 || f == 0x4d || f == 0x4e; }
static int bpp(int f) { uint32_t pf; int n = 0; nvn_bc_unpacked((uint32_t)f, &pf, &n); return n; }
uint64_t bcx_size(int f, uint32_t w, uint32_t h) { return bcx_astc && coloured(f) ? (uint64_t)((w + 3) / 4) * ((h + 3) / 4) * 16 : (uint64_t)w * h * (unsigned)bpp(f); }
void bcx_rows(int f, const uint8_t *src, size_t pitch, uint32_t w, uint32_t h, uint32_t y0, uint32_t y1, uint8_t *out) {
    int solid = f == 0x41 || f == 0x45; uint32_t bw = (w + 3) / 4, end = y1 * 4 < h ? y1 * 4 : h;   // BC1 without alpha: its third colour is black, not clear
    if (!(bcx_astc && coloured(f))) { size_t row = (size_t)w * (unsigned)bpp(f); uint8_t *o = out + y0 * 4 * row; nvn_bc_decode((uint32_t)f, src, pitch, w, end - y0 * 4, o, row); if (solid) for (size_t i = 3; i < (end - y0 * 4) * row; i += 4) o[i] = 255; return; }
    size_t bb = f == 0x41 || f == 0x42 || f == 0x45 || f == 0x46 ? 8 : 16;
    for (uint32_t y = y0; y < y1; y++) for (uint32_t x = 0; x < bw; x++) { uint8_t px[64]; uint32_t a[4]; block((uint32_t)f, src + (y - y0) * pitch + x * bb, px, 16); if (solid) for (int i = 3; i < 64; i += 4) px[i] = 255; enc_rgba(px, a); memcpy(out + ((size_t)y * bw + x) * 16, a, 16); }
}
