// The game's H.264 movies, on Android's MediaCodec in place of VideoToolbox (the interface is hle_movie_avc.h's). MediaCodec takes the same packets as the console's decoder, access units with Annex B start
// codes, and hands the pictures out in presentation order, so nothing of hle_movie_avc.c's reordering is needed. Pictures are copied out of the codec at once: it has few output buffers.
#include "hle.h"
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include "hle_movie_avc.h"
struct movie_vt_control; int movie_vt_wait(struct movie_vt_control *control);   // hle_movie.c: 0 = the player stopped it; waits while the app is out of sight
enum { QMAX = 32, WAIT_US = 10000, GIVE_UP = 300 };
typedef struct { uint8_t *p; int w, h; int64_t pts; } pic;   // NV12, rows of w rounded up to even
struct mavc {
    struct movie_vt_control *control; AMediaCodec *c; int rgba, failed, red, ended, eos, std;   // eos: 1 the end was told, 2 and the last picture came. std: the stream's colour matrix, AMEDIAFORMAT's number
    uint8_t *ps; size_t nps; int ps_due;                                                        // SPS and PPS with start codes; due before the next packet
    int w, h, stride, rows, fmt, x, y; pic q[QMAX], held, spare; int nq;
};
mavc *mavc_new(struct movie_vt_control *control) { mavc *a = calloc(1, sizeof *a); if (!a) die("movie: memory"); a->control = control; return a; }
static void drop_all(mavc *a) { for (int i = 0; i < a->nq; i++) free(a->q[i].p); a->nq = 0; }
static void stop(mavc *a) { if (a->c) { AMediaCodec_stop(a->c); AMediaCodec_delete(a->c); a->c = NULL; } }
void mavc_free(mavc *a) { if (!a) return; stop(a); drop_all(a); free(a->held.p); free(a->spare.p); free(a->ps); free(a); }
static void ps_add(mavc *a, const uint8_t *p, size_t n, int code) {
    static const uint8_t sc[4] = {0, 0, 0, 1}; uint8_t *q = realloc(a->ps, a->nps + n + 4); if (!q) die("movie: memory");
    a->ps = q; if (code) { memcpy(q + a->nps, sc, 4); a->nps += 4; } memcpy(q + a->nps, p, n); a->nps += n; a->ps_due = 1;
}
void mavc_param_sets(mavc *a, const uint8_t *p, size_t n) { if (n > 4) ps_add(a, p, n, 0); }
void mavc_avcc(mavc *a, const uint8_t *p, size_t n) {
    size_t at = 5; if (n < 7) return;
    for (int set = 0; set < 2 && at < n; set++) for (int k = p[at++] & (set ? 255 : 31); k > 0 && at + 2 <= n; k--) { size_t l = (size_t)p[at] << 8 | p[at + 1]; at += 2; if (at + l > n) return; ps_add(a, p + at, l, 1); at += l; }
}
static int start(mavc *a) {
    if (a->c) return 1; if (a->failed) return 0;
    AMediaFormat *f = AMediaFormat_new(); AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "video/avc"); AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, 1920); AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, 1080);   // the stream's SPS says the real size
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, 0x7f420888 /* COLOR_FormatYUV420Flexible */); AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, 4 << 20); AMediaFormat_setInt32(f, "low-latency", 1);
    a->c = AMediaCodec_createDecoderByType("video/avc"); media_status_t e = a->c ? AMediaCodec_configure(a->c, f, NULL, NULL, 0) : AMEDIA_ERROR_UNKNOWN; if (!e) e = AMediaCodec_start(a->c);
    AMediaFormat_delete(f); if (e) { LOG("[RED] movie: no H.264 decoder (%d): the pictures stay black", (int)e); if (a->c) AMediaCodec_delete(a->c); a->c = NULL; a->failed = 1; return 0; }
    LOG("[movie] AVC: MediaCodec started"); a->ps_due = a->nps > 0; a->eos = a->ended = 0; a->w = 0; return 1;
}
static void format_take(mavc *a) {
    AMediaFormat *f = AMediaCodec_getOutputFormat(a->c); int32_t w = 0, h = 0, l, t, r, b, v; if (!f) return;
    AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_WIDTH, &w); AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_HEIGHT, &h);
    a->stride = AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_STRIDE, &v) && v >= w ? v : w; a->rows = AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_SLICE_HEIGHT, &v) && v >= h ? v : h; a->fmt = AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, &v) ? v : 0;
    a->std = AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_COLOR_STANDARD, &v) ? v : 0; a->x = a->y = 0;
    if (AMediaFormat_getRect(f, AMEDIAFORMAT_KEY_DISPLAY_CROP, &l, &t, &r, &b) && l >= 0 && t >= 0 && r > l && b > t && r < a->stride && b < a->rows) { a->x = l & ~1; a->y = t & ~1; w = r + 1 - a->x; h = b + 1 - a->y; }
    a->w = w; a->h = h; LOG("[movie] AVC: %dx%d, rows of %d, %d of them, colour format %#x, matrix %d", w, h, a->stride, a->rows, (unsigned)a->fmt, a->std); AMediaFormat_delete(f);
}
static void picture(mavc *a, const uint8_t *s, size_t n, int64_t pts) {
    size_t ys = (size_t)a->stride, w2 = (size_t)(a->w + 1) & ~(size_t)1, hh = (size_t)(a->h + 1) / 2, rows = (size_t)a->rows; int planar = a->fmt == 19;   // else NV12 (21 and the flexible layout)
    if (!a->w || n < ys * rows + (planar ? ys / 2 * rows : ys * (hh - 1) + w2)) { if (a->red++ < 4) LOG("[RED] movie: a picture of %zu bytes does not fit %dx%d", n, a->stride, a->rows); return; }
    if (a->nq == QMAX) { if (a->red++ < 4) LOG("[RED] movie: AVC picture queue full, the oldest is dropped"); free(a->q[0].p); memmove(a->q, a->q + 1, --a->nq * sizeof a->q[0]); }
    pic o = {.w = a->w, .h = a->h, .pts = pts}; if (a->spare.p && a->spare.w == a->w && a->spare.h == a->h) { o.p = a->spare.p; a->spare.p = NULL; } else if (!(o.p = malloc(w2 * ((size_t)a->h + hh)))) die("movie: memory");
    const uint8_t *y = s + (size_t)a->y * ys + (size_t)a->x; uint8_t *d = o.p; for (int r = 0; r < a->h; r++) memcpy(d + (size_t)r * w2, y + (size_t)r * ys, (size_t)a->w);
    d += w2 * (size_t)a->h;
    if (!planar) { const uint8_t *c = s + ys * rows + (size_t)a->y / 2 * ys + (size_t)a->x; for (size_t r = 0; r < hh; r++) memcpy(d + r * w2, c + r * ys, w2); }
    else { const uint8_t *u = s + ys * rows + (size_t)a->y / 2 * (ys / 2) + (size_t)a->x / 2, *v = u + ys / 2 * (rows / 2); for (size_t r = 0; r < hh; r++) for (size_t x = 0; x < w2 / 2; x++) { d[r * w2 + 2 * x] = u[r * (ys / 2) + x]; d[r * w2 + 2 * x + 1] = v[r * (ys / 2) + x]; } }
    a->q[a->nq++] = o;
}
// What the codec has ready, into the queue; waits up to us for the first. 0 = nothing came
static int drain(mavc *a, int64_t us) {
    int got = 0; if (!a->c) return 0;
    while (a->eos != 2) {
        AMediaCodecBufferInfo i; ssize_t k = AMediaCodec_dequeueOutputBuffer(a->c, &i, got ? 0 : us);
        if (k == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) { format_take(a); continue; }
        if (k == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
        if (k < 0) { if (k != AMEDIACODEC_INFO_TRY_AGAIN_LATER && a->red++ < 4) LOG("[RED] movie: the H.264 decoder reports %zd", k); break; }
        size_t n = 0; const uint8_t *p = AMediaCodec_getOutputBuffer(a->c, (size_t)k, &n); if (!a->w) format_take(a);
        if (p && i.size > 0) { picture(a, p + i.offset, (size_t)i.size, i.presentationTimeUs); got = 1; }
        AMediaCodec_releaseOutputBuffer(a->c, (size_t)k, false); if (i.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) { a->eos = 2; got = 1; }
    }
    return got;
}
static int put(mavc *a, const uint8_t *p, size_t n, int64_t pts, uint32_t flags) {
    for (int t = 0; t < GIVE_UP; t++) {
        if (!movie_vt_wait(a->control)) return 0;
        ssize_t k = AMediaCodec_dequeueInputBuffer(a->c, WAIT_US); if (k == AMEDIACODEC_INFO_TRY_AGAIN_LATER) { drain(a, 0); continue; } if (k < 0) break;
        size_t cap = 0; uint8_t *b = AMediaCodec_getInputBuffer(a->c, (size_t)k, &cap); int fits = b && n <= cap; if (fits && n) memcpy(b, p, n); if (!fits && a->red++ < 4) LOG("[RED] movie: an H.264 packet of %zu bytes, the decoder takes %zu", n, cap);
        return !AMediaCodec_queueInputBuffer(a->c, (size_t)k, 0, fits ? n : 0, (uint64_t)pts, flags) && fits ? 1 : -1;
    }
    if (a->red++ < 4) LOG("[RED] movie: the H.264 decoder takes no more packets"); return -1;
}
void mavc_drop(mavc *a) { drop_all(a); if (a->c) AMediaCodec_flush(a->c); a->eos = 0; a->ps_due = a->nps > 0; }
int mavc_decode(mavc *a, const uint8_t *p, int n, int64_t pts_us) {
    if (n <= 0) return 0;
    int code = 0; for (int i = 0; i + 3 <= n && i < 64 && !code; i++) code = !p[i] && !p[i + 1] && p[i + 2] == 1; if (!code) { if (a->red++ < 4) LOG("[RED] movie: AVC packet without an Annex B start code (%d bytes), not decoded", n); return -1; }
    if (!start(a)) return -1;
    if (a->eos) { drain(a, 0); AMediaCodec_flush(a->c); a->eos = 0; a->ps_due = a->nps > 0; }   // packets after the end: the movie begins again
    if (a->ps_due) { a->ps_due = 0; if (put(a, a->ps, a->nps, 0, AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG) < 0) return -1; }
    int r = put(a, p, (size_t)n, pts_us, 0); drain(a, 0); return r < 0 ? -1 : 0;
}
int mavc_queued(const mavc *a) { return a->nq; }
int mavc_ready(const mavc *a) { if (!a->nq) drain((mavc *)a, 0); return a->nq > 0; }   // the movie player's own thread
static int next(mavc *a, int flush) {
    if (!a->nq) drain(a, 0);
    if (!a->nq && flush && a->c && a->eos != 2) {
        if (!a->eos) { if (put(a, NULL, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 1) return 0; a->eos = 1; }
        for (int t = 0; t < GIVE_UP && !a->nq && a->eos != 2; t++) { if (!movie_vt_wait(a->control)) return 0; drain(a, WAIT_US); }
    }
    return a->nq > 0;
}
static void hold(mavc *a) { if (a->held.p) { free(a->spare.p); a->spare = a->held; } a->held = a->q[0]; memmove(a->q, a->q + 1, --a->nq * sizeof a->q[0]); }
int mavc_bt709(const mavc *a, int h) { return a->std == 1 || (a->std != 2 && a->std != 4 && h >= 720); }
void mavc_set_rgba(mavc *a) { a->rgba = 1; }
int mavc_take_picture(mavc *a, int flush, mavc_picture *out) {
    if (a->rgba || !next(a, flush)) return 0;
    hold(a); const pic *p = &a->held; size_t w2 = (size_t)(p->w + 1) & ~(size_t)1; *out = (mavc_picture){p->p, p->p + w2 * (size_t)p->h, w2, w2, p->w, p->h, a->std == 6 ? 5 : mavc_bt709(a, p->h) ? 2 : 1, p->pts}; return 1;
}
static uint8_t clip(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
int mavc_take(mavc *a, int flush, uint8_t *dst, int w, int h, int64_t *pts_us) {
    if (!next(a, flush)) return 0;
    hold(a); const pic *p = &a->held; size_t w2 = (size_t)(p->w + 1) & ~(size_t)1; const uint8_t *uv = p->p + w2 * (size_t)p->h; int cw = p->w < w ? p->w : w, ch = p->h < h ? p->h : h; if (pts_us) *pts_us = p->pts;
    if (a->rgba) {   // video range to full, 8.8 fixed point
        int b7 = mavc_bt709(a, p->h), rv = b7 ? 459 : 409, gu = b7 ? 55 : 100, gv = b7 ? 136 : 208, bu = b7 ? 541 : 516; if (cw < w || ch < h) for (size_t i = 0; i < (size_t)w * (size_t)h; i++) ((uint32_t *)dst)[i] = 0xff000000u;
        for (int r = 0; r < ch; r++) { const uint8_t *y = p->p + (size_t)r * w2, *c = uv + (size_t)(r / 2) * w2; uint8_t *o = dst + (size_t)r * (size_t)w * 4;
            for (int x = 0; x < cw; x++) { int l = 298 * (y[x] - 16) + 128, u = c[x & ~1] - 128, v = c[x | 1] - 128; o[4 * x] = clip((l + rv * v) >> 8); o[4 * x + 1] = clip((l - gu * u - gv * v) >> 8); o[4 * x + 2] = clip((l + bu * u) >> 8); o[4 * x + 3] = 255; } }
        return 1; }
    if (cw < w || ch < h) { memset(dst, 16, (size_t)w * (size_t)h); memset(dst + (size_t)w * (size_t)h, 128, (size_t)w * (size_t)h / 2); }
    for (int r = 0; r < ch; r++) memcpy(dst + (size_t)r * (size_t)w, p->p + (size_t)r * w2, (size_t)cw);
    size_t n = (size_t)(cw + 1) & ~(size_t)1; if (n > (size_t)w) n = (size_t)w; for (int r = 0; r < (ch + 1) / 2 && r < h / 2; r++) memcpy(dst + (size_t)w * (size_t)h + (size_t)r * (size_t)w, uv + (size_t)r * w2, n);
    return 1;
}
