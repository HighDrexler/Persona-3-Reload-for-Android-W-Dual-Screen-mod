// The first start's work on the device: reads the player's own .nup in place (dm/host/nup.h), unpacks the code modules, applies the app's patch to them (make_patch.py) and writes the add-on content's
// small images. The game data stays in the .nup. A library of its own (libp3rsetup.so), so the first screen does not load the host. SETUP_PC: a command line program, for checks on a PC.
#include "../../host/romfs_image.h"
#include <sys/statvfs.h>
#include <zlib.h>
#include <pthread.h>
#include <stdatomic.h>
#include "../../third_party/zstd/zstddeclib.c"
#define TITLE 0x040091C0232EE000ull
#define AOC_BASE (TITLE + 0x1000)
static _Thread_local char g_err[300]; static volatile int g_pct;   // g_err: of the thread that failed
#define FAIL(...) do { snprintf(g_err, sizeof g_err, __VA_ARGS__); goto bad; } while (0)
static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

// ---- SHA-256
static const uint32_t SHA_K[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
static void sha_block(uint32_t *h, const uint8_t *p) {
#define R(x, n) ((x) >> (n) | (x) << (32 - (n)))
    uint32_t w[64], s[8]; for (int i = 0; i < 16; i++) w[i] = __builtin_bswap32(u32(p + 4 * i));
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + w[i - 7] + (R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ w[i - 15] >> 3) + (R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(s, h, 32);
    for (int i = 0; i < 64; i++) {
        uint32_t a = s[7] + (R(s[4], 6) ^ R(s[4], 11) ^ R(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + SHA_K[i] + w[i], b = (R(s[0], 2) ^ R(s[0], 13) ^ R(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + a; s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = a + b;
    }
    for (int i = 0; i < 8; i++) h[i] += s[i];
}
typedef struct { uint32_t h[8]; uint8_t t[64]; uint64_t n; } sha_st;
#if defined(__aarch64__) && !defined(SETUP_PC)
#include <arm_neon.h>
#include <sys/auxv.h>
// The processor's own SHA-256: a compressed game is 23 GB to check
__attribute__((target("sha2"))) static void sha_hw(uint32_t *h, const uint8_t *p, size_t k) {
    uint32x4_t a = vld1q_u32(h), b = vld1q_u32(h + 4);
    for (; k; k--, p += 64) {
        uint32x4_t a0 = a, b0 = b, m[4]; for (int i = 0; i < 4; i++) m[i] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16 * i)));
        for (int i = 0; i < 16; i++) {
            uint32x4_t w = vaddq_u32(m[i & 3], vld1q_u32(SHA_K + 4 * i)), t = a; if (i < 12) m[i & 3] = vsha256su1q_u32(vsha256su0q_u32(m[i & 3], m[(i + 1) & 3]), m[(i + 2) & 3], m[(i + 3) & 3]);
            a = vsha256hq_u32(a, b, w); b = vsha256h2q_u32(b, t, w);
        }
        a = vaddq_u32(a, a0); b = vaddq_u32(b, b0);
    }
    vst1q_u32(h, a); vst1q_u32(h + 4, b);
}
static void sha_blocks(uint32_t *h, const uint8_t *p, size_t k) { static int hw = -1; if (hw < 0) { hw = 0; if (getauxval(AT_HWCAP) & 1 << 6) { uint32_t x[8] = {1, 2, 3, 4, 5, 6, 7, 8}, y[8]; memcpy(y, x, 32); sha_hw(x, (const uint8_t *)SHA_K, 4); for (int i = 0; i < 4; i++) sha_block(y, (const uint8_t *)SHA_K + 64 * i); hw = !memcmp(x, y, 32); } } if (hw) sha_hw(h, p, k); else for (; k; k--, p += 64) sha_block(h, p); }   // HWCAP_SHA2
#else
static void sha_blocks(uint32_t *h, const uint8_t *p, size_t k) { for (; k; k--, p += 64) sha_block(h, p); }
#endif
static void sha_new(sha_st *s) { *s = (sha_st){{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}}; }
static void sha_add(sha_st *s, const uint8_t *p, size_t n) {
    size_t at = s->n % 64; s->n += n; if (at) { size_t l = n < 64 - at ? n : 64 - at; memcpy(s->t + at, p, l); p += l; n -= l; if (at + l < 64) return; sha_blocks(s->h, s->t, 1); }
    sha_blocks(s->h, p, n / 64); memcpy(s->t, p + n / 64 * 64, n % 64);
}
static int sha_end(sha_st *s, const uint8_t *want) {
    uint8_t t[128] = {0}; size_t r = s->n % 64, e = r < 56 ? 64 : 128; memcpy(t, s->t, r); t[r] = 0x80; for (int i = 0; i < 8; i++) t[e - 1 - i] = (uint8_t)(s->n * 8 >> 8 * i);
    sha_blocks(s->h, t, e / 64); for (int i = 0; i < 8; i++) s->h[i] = __builtin_bswap32(s->h[i]); return !memcmp(s->h, want, 32);
}
static int sha_is(const uint8_t *p, size_t n, const uint8_t *want) { sha_st s; sha_new(&s); sha_add(&s, p, n); return sha_end(&s, want); }

// ---- the container and its modules
static int lz4(const uint8_t *s, size_t sn, uint8_t *d, size_t dn) {
    const uint8_t *e = s + sn; size_t o = 0;
    while (s < e) {
        uint8_t t = *s++; size_t l = t >> 4, m = t & 15; if (l == 15) { uint8_t c; do { if (s >= e) return 0; l += c = *s++; } while (c == 255); }
        if (l > (size_t)(e - s) || l > dn - o) return 0;
        memcpy(d + o, s, l); o += l; s += l; if (s == e) break;
        if (e - s < 2) return 0;
        size_t f = s[0] | s[1] << 8; s += 2; if (m == 15) { uint8_t c; do { if (s >= e) return 0; m += c = *s++; } while (c == 255); }
        m += 4; if (!f || f > o || m > dn - o) return 0;
        for (size_t i = 0; i < m; i++, o++) d[o] = d[o - f];
    }
    return o == dn;
}
// One file of the container, whatever it is packed with, to memory (mem) or to a place in a file (out); its size and checksum are checked. moved: counts the bytes. 1 = done
// A large one takes two threads: this one reads and unpacks into q's buffers, the other checks and writes them
enum { STEP = 4 << 20, NBUF = 4, SETTLE = 32 << 20 }; static volatile int g_stop;
typedef struct { uint8_t *mem; int out; uint64_t at, size, n, given; sha_st s; volatile uint64_t *moved; struct queue *q; uint8_t *one; } sink;
typedef struct queue { pthread_t t; pthread_mutex_t mu; pthread_cond_t cv; uint8_t *b[NBUF]; size_t l[NBUF]; unsigned in, out; int end, bad; sink *k; char err[300]; } queue;
// Written pages go to the storage as they come and leave the memory again: 23 GB of them would push everything else out, and the fsync at a file's end would take them all at once
static void settle(const sink *k, uint64_t was, uint64_t now) {
#ifndef SETUP_PC
    if (was / SETTLE == now / SETTLE) return; uint64_t w = now / SETTLE * SETTLE; off_t a = (off_t)(k->at + w - SETTLE);
    sync_file_range(k->out, a, SETTLE, SYNC_FILE_RANGE_WRITE); if (w < 2ull * SETTLE) return; a -= SETTLE; sync_file_range(k->out, a, SETTLE, SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER); posix_fadvise(k->out, a, SETTLE, POSIX_FADV_DONTNEED);
#endif
}
static int take(sink *k, const uint8_t *p, size_t l) {
    sha_add(&k->s, p, l); if (k->mem) memcpy(k->mem + k->n, p, l);
    else for (size_t d = 0; d < l;) { ssize_t w = pwrite(k->out, p + d, l - d, (off_t)(k->at + k->n + d)); if (w < 0 && errno == EINTR) continue; if (w <= 0) FAIL(w < 0 && errno != ENOSPC ? "The game could not be unpacked (%s)." : "The storage is full.", strerror(errno)); d += (size_t)w; }
    if (!k->mem) settle(k, k->n, k->n + l); k->n += l; if (k->moved) __atomic_fetch_add(k->moved, l, __ATOMIC_RELAXED); return 1;
bad: return 0;
}
static void *queue_run(void *a) {
    queue *q = a; pthread_mutex_lock(&q->mu);
    for (;;) {
        while (q->in == q->out && !q->end) pthread_cond_wait(&q->cv, &q->mu); if (q->in == q->out) break;
        unsigned i = q->out % NBUF; int ok = !q->bad; pthread_mutex_unlock(&q->mu); if (ok) ok = take(q->k, q->b[i], q->l[i]); pthread_mutex_lock(&q->mu);   // after a failure the rest is only let through
        if (!ok && !q->bad) { q->bad = 1; memcpy(q->err, g_err, sizeof q->err); } q->out++; pthread_cond_broadcast(&q->cv);
    }
    pthread_mutex_unlock(&q->mu); return NULL;
}
static uint8_t *room(sink *k) { queue *q = k->q; if (!q) return k->one; pthread_mutex_lock(&q->mu); while (q->in - q->out == NBUF) pthread_cond_wait(&q->cv, &q->mu); pthread_mutex_unlock(&q->mu); return q->b[q->in % NBUF]; }   // STEP bytes for the next put
static int put(sink *k, size_t l) {   // l bytes of what room gave
    if (l > k->size - k->given) FAIL("The .nup is damaged: a file in it is longer than it should be."); k->given += l; if (!l) return 1; queue *q = k->q; if (!q) return take(k, k->one, l);
    pthread_mutex_lock(&q->mu); int bad = q->bad; q->l[q->in % NBUF] = l; q->in++; pthread_cond_broadcast(&q->cv); pthread_mutex_unlock(&q->mu); if (bad) FAIL("stopped"); return 1;
bad: return 0;
}
static int sink_open(sink *k) {
    if (!k->mem && k->size > 2 * STEP) {
        queue *q = calloc(1, sizeof *q); int ok = q != NULL; for (int i = 0; ok && i < NBUF; i++) ok = (q->b[i] = malloc(STEP)) != NULL; if (ok) { q->k = k; pthread_mutex_init(&q->mu, NULL); pthread_cond_init(&q->cv, NULL); ok = !pthread_create(&q->t, NULL, queue_run, q); }
        if (ok) { k->q = q; return 1; } if (q) for (int i = 0; i < NBUF; i++) free(q->b[i]); free(q);
    }
    return (k->one = malloc(STEP)) != NULL;   // little memory, or a small file: one after the other
}
static int sink_close(sink *k) {   // 0: g_err
    int ok = 1; queue *q = k->q; if (q) { pthread_mutex_lock(&q->mu); q->end = 1; pthread_cond_broadcast(&q->cv); pthread_mutex_unlock(&q->mu); pthread_join(q->t, NULL); if (q->bad) { ok = 0; memcpy(g_err, q->err, sizeof q->err); } pthread_cond_destroy(&q->cv); pthread_mutex_destroy(&q->mu); for (int i = 0; i < NBUF; i++) free(q->b[i]); free(q); k->q = NULL; }
    free(k->one); k->one = NULL; return ok;
}
// Several files are read at once through one descriptor, whose own reading ahead follows only one place: what comes next is asked for
static int part_read(const nup *n, uint8_t *b, size_t l, uint64_t at, uint64_t left) {
#ifndef SETUP_PC
    if (left > l) posix_fadvise(n->fd, (off_t)(at + l), (off_t)(left - l < 2 * STEP ? left - l : 2 * STEP), POSIX_FADV_WILLNEED);
#endif
    if (!romfs_image_read(n->fd, b, l, (off_t)at)) return 0;
#ifndef SETUP_PC
    if (l == STEP) posix_fadvise(n->fd, (off_t)at, (off_t)l, POSIX_FADV_DONTNEED);
#endif
    return 1;
}
static int file_copy(const nup *n, const nup_file *f, sink *k) {
    uint8_t *in = f->codec ? malloc(STEP) : NULL, *o; uint64_t *t = NULL; ZSTD_DStream *z = NULL; uint64_t at = f->off, left = f->stored; k->size = f->size; k->n = k->given = 0; k->q = NULL; k->one = NULL; sha_new(&k->s); int ok = 0;
    if (!sink_open(k) || (f->codec && !in)) FAIL("Not enough memory.");
    if (f->codec > 2 || f->flags) FAIL("This .nup is packed in a way this app does not know (%u).", f->codec);
    if (f->codec == 2) {   // blocks of LZ4 behind a table of their places (nxnative's scripts/pack_nup.py)
        uint32_t h[4]; if (left < 16 || !romfs_image_read(n->fd, h, 16, (off_t)at)) FAIL("The .nup could not be read."); uint64_t bs = 1ull << (h[1] & 31), tab = 16 + 8 * ((uint64_t)h[2] + 1);
        if (h[0] != 0x42345a4c || h[1] < 12 || h[1] > 16 || h[3] || h[2] != (f->size + bs - 1) / bs || tab > left) FAIL("The .nup is damaged."); t = malloc((size_t)(tab - 16)); if (!t) FAIL("Not enough memory.");
        if (!romfs_image_read(n->fd, t, (size_t)(tab - 16), (off_t)at + 16) || t[0] != tab || t[h[2]] != left) FAIL("The .nup is damaged. Copy it to the device again.");
        for (uint32_t i = 0; i < h[2]; i++) if (t[i + 1] <= t[i] || t[i + 1] > left || t[i + 1] - t[i] > (f->size - i * bs < bs ? f->size - i * bs : bs)) FAIL("The .nup is damaged. Copy it to the device again.");
        for (uint32_t i = 0; i < h[2] && !g_stop;) {   // as many blocks as fill a buffer
            uint32_t e = i; while (e < h[2] && (e - i + 1) * bs <= STEP) e++; if (!part_read(n, in, (size_t)(t[e] - t[i]), at + t[i], left - t[i])) FAIL("The .nup could not be read to its end."); o = room(k); size_t at_ = 0; uint64_t first = t[i];
            for (; i < e; i++) { size_t raw = (size_t)(f->size - i * bs < bs ? f->size - i * bs : bs), l = (size_t)(t[i + 1] - t[i]); const uint8_t *q = in + (t[i] - first); if (l == raw) memcpy(o + at_, q, l); else if (!lz4(q, l, o + at_, raw)) FAIL("The .nup is damaged. Copy it to the device again."); at_ += raw; }
            if (!put(k, at_)) goto bad;
        }
    } else if (!f->codec) for (; left && !g_stop;) { size_t l = left < STEP ? (size_t)left : STEP; if (!part_read(n, o = room(k), l, at, left)) FAIL("The .nup could not be read to its end."); at += l; left -= l; if (!put(k, l)) goto bad; }
    else {
        if (!(z = ZSTD_createDStream())) FAIL("Not enough memory."); ZSTD_DCtx_setParameter(z, ZSTD_d_windowLogMax, 31); size_t more = 1; ZSTD_outBuffer d = {room(k), STEP, 0};
        while (left && !g_stop) {
            size_t l = left < STEP ? (size_t)left : STEP; if (!part_read(n, in, l, at, left)) FAIL("The .nup could not be read to its end."); at += l; left -= l;
            for (ZSTD_inBuffer i = {in, l, 0};;) {
                more = ZSTD_decompressStream(z, &d, &i); if (ZSTD_isError(more)) FAIL("The .nup is damaged (%s). Copy it to the device again.", ZSTD_getErrorName(more)); if (!more && (i.pos < i.size || left)) FAIL("The .nup is damaged. Copy it to the device again.");
                int full = d.pos == d.size; if (full) { if (!put(k, d.pos)) goto bad; d = (ZSTD_outBuffer){room(k), STEP, 0}; } if (!full && i.pos == i.size) break;
                if (!more) break; }
        }
        if (more && f->size && !g_stop) FAIL("The .nup is damaged. Copy it to the device again."); if (!g_stop && !put(k, d.pos)) goto bad;
    }
    if (g_stop) FAIL("stopped"); ok = 1;
bad: if (!ok) { char e[300]; memcpy(e, g_err, sizeof e); if (sink_close(k)) memcpy(g_err, e, sizeof e); } else ok = sink_close(k);   // what the other thread met comes first: this one only heard of it
    ZSTD_freeDStream(z); free(in); free(t); if (ok && (k->n != f->size || !sha_end(&k->s, f->sha))) { ok = 0; snprintf(g_err, sizeof g_err, "The .nup is damaged: %.*s does not match its checksum.", (int)f->nlen, n->pool + f->name); }
    return ok;
}
static uint8_t *file_get(const nup *n, const nup_file *f) {
    uint8_t *b = NULL; if (f->size > 1u << 28 || !(b = malloc((size_t)f->size + 1))) FAIL("Not enough memory."); sink k = {.mem = b, .out = -1}; if (!file_copy(n, f, &k)) goto bad; return b;
bad: free(b); return NULL;
}
static uint8_t *nso_image(const uint8_t *d, size_t n, size_t *len) {   // text + ro + data at their places; dm/tools/nso.py
    uint8_t *m = NULL; if (n < 0x100 || memcmp(d, "NSO0", 4)) FAIL("A code module in the .nup is not one.");
    uint32_t fl = u32(d + 12), end = 0; if (fl & 128) FAIL("The code modules are packed in a way this app does not read.");
    for (int i = 0; i < 3; i++) { uint32_t o = u32(d + 0x14 + 16 * i), s = u32(d + 0x18 + 16 * i); if (o > 1u << 28 || s > 1u << 28 || o < end) FAIL("A code module is damaged."); end = o + s; }
    if (!(m = calloc(1, end ? end : 1))) FAIL("Not enough memory.");
    for (int i = 0; i < 3; i++) {
        uint32_t f = u32(d + 0x10 + 16 * i), o = u32(d + 0x14 + 16 * i), s = u32(d + 0x18 + 16 * i), c = fl >> i & 1 ? u32(d + 0x60 + 4 * i) : s; if (f > n || c > n - f) FAIL("A code module is cut short.");
        if (fl >> i & 1) { if (!lz4(d + f, c, m + o, s)) FAIL("A code module does not unpack."); } else memcpy(m + o, d + f, s);
        if (fl >> (3 + i) & 1 && !sha_is(m + o, s, d + 0xa0 + 32 * i)) FAIL("A code module does not match its checksum.");
    }
    *len = end; return m;
bad: free(m); return NULL;
}
static int put_file(const char *dir, const char *name, const void *p, size_t n) {   // whole or not at all
    char t[1200], f[1200]; snprintf(f, sizeof f, "%s/%s", dir, name); snprintf(t, sizeof t, "%s.part", f); FILE *o = fopen(t, "wb"); if (!o) FAIL("%s cannot be written (%s).", name, strerror(errno));
    int ok = fwrite(p, 1, n, o) == n; ok &= !fflush(o); ok &= !fsync(fileno(o)); ok &= !fclose(o);
#ifdef SETUP_PC
    remove(f);
#endif
    if (!ok || rename(t, f)) { remove(t); FAIL("%s cannot be written: is the storage full?", name); }
    return 1;
bad: return 0;
}
static nup *nup_game(int fd, uint32_t *version) {   // the container, checked to be this game
    struct stat st; nup *n = NULL; if (fstat(fd, &st)) FAIL("The file cannot be read."); uint8_t h[0x18];
    if (!S_ISREG(st.st_mode) || !st.st_size) FAIL("The file is not on this device, or it is empty. Copy the .nup to the device's own storage and choose it there.");
    if (!romfs_image_read(fd, h, sizeof h, 0)) FAIL("The file cannot be read.");
    if (!memcmp(h, "PFS0", 4) || (st.st_size > 0x200 && romfs_image_read(fd, h + 4, 4, 0x100) && !memcmp(h + 4, "HEAD", 4))) FAIL("This is an NSP or XCI, not a .nup. The app needs your dump as a .nup.");
    if (!memcmp(h, "PK\3\4", 4) || !memcmp(h, "7z\xbc\xaf", 4) || !memcmp(h, "Rar!", 4)) FAIL("This is an archive. Unpack it and choose the .nup inside.");
    if (!(n = nup_read(fd, (uint64_t)st.st_size))) FAIL(errno == EFBIG ? "The .nup is not complete. Copy it to the device again." : "This is not a .nup file this app can read.");
    uint8_t *toc = n->toc; uint64_t tsz; if (!romfs_image_read(fd, h, sizeof h, 0)) FAIL("The file cannot be read."); memcpy(&tsz, h + 16, 8); if (!sha_is(toc, (size_t)tsz, n->sha)) FAIL("The .nup is damaged. Copy it to the device again.");
    const nup_pkg *p = nup_main(n, 0), *r = nup_main(n, 1); if (!p || !r) FAIL("The .nup holds no complete game.");
    if ((p->title & ~0xfffull) != TITLE && p->kind == 0) FAIL("This .nup is another game (%016llx).", (unsigned long long)p->title);
    if (!nup_child(n, p->exefs, "main") || !nup_child(n, p->exefs, "sdk")) FAIL("The .nup holds no game code.");
    romfs_img m = {0}; if (!nup_index(n, r->romfs, &m) && errno != ENOTSUP) FAIL("The .nup's list of files is damaged."); free(m.e);
    *version = p->version; return n;
bad: nup_free(n); return NULL;
}

// The modules and add-on content from the container into <dir>/mod and <dir>/aoc. 1 = done, 0 = g_err says why not
static int setup(int fd, const uint8_t *patch, size_t pn, const char *dir) {
    uint32_t ver; uint8_t *raw = NULL, *nso = NULL, *img = NULL, *out = NULL; char sub[1100]; g_pct = 0; nup *n = nup_game(fd, &ver); if (!n) return 0;
    if (pn < 28 || memcmp(patch, "P3RPATCH", 8) || u32(patch + 8) != 1) FAIL("The app's code patch is missing.");
    uint64_t rn; memcpy(&rn, patch + 20, 8); uLongf got = (uLongf)rn; if (rn > 1u << 28 || !(raw = malloc((size_t)rn)) || uncompress(raw, &got, patch + 28, (uLong)(pn - 28)) != Z_OK || got != rn) FAIL("The app's code patch is damaged.");
    const uint8_t *q = raw, *e = raw + rn; const nup_pkg *p = nup_main(n, 0); snprintf(sub, sizeof sub, "%s/mod", dir);
    for (uint32_t i = 0, nm = u32(patch + 12); i < nm; i++) {
        if (e - q < 92) FAIL("The app's code patch is damaged.");
        char name[17] = {0}; memcpy(name, q, 16); const uint8_t *was = q + 16, *is = q + 48; uint32_t bl = u32(q + 80), ol = u32(q + 84), nr = u32(q + 88); const uint8_t *run = q + 92, *d = run + 8ull * nr; if (nr > (size_t)(e - run) / 8) FAIL("The app's code patch is damaged.");
        const nup_file *f = nup_child(n, p->exefs, name); size_t len; if (!f) FAIL("The .nup has no module %s.", name);
        if (!(nso = file_get(n, f)) || !(img = nso_image(nso, (size_t)f->size, &len))) goto bad;
        if (len != bl || !sha_is(img, len, was)) FAIL("This .nup holds version %u of the game. The app needs update 262144.", ver);
        if (!(out = calloc(1, ol))) FAIL("Not enough memory."); memcpy(out, img, len < ol ? len : ol);
        for (uint32_t k = 0; k < nr; k++) { uint32_t o = u32(run + 8 * k), l = u32(run + 8 * k + 4); if (l > (size_t)(e - d) || o > ol || l > ol - o) FAIL("The app's code patch is damaged."); memcpy(out + o, d, l); d += l; }
        if (!sha_is(out, ol, is)) FAIL("The patched module %s is not what it should be.", name);
        char fn[40]; snprintf(fn, sizeof fn, "%s.patched.bin", name); if (!put_file(sub, fn, out, ol)) goto bad;
        free(nso); free(img); free(out); nso = img = out = NULL; q = d; g_pct = (int)((i + 1) * 90 / nm);
    }
    for (uint32_t i = 0, nf = u32(patch + 16); i < nf; i++) {
        if (e - q < 8) FAIL("The app's code patch is damaged."); uint32_t a = u32(q), l = u32(q + 4); char name[64] = {0}; q += 8; if (a >= sizeof name || a > (size_t)(e - q) || l > (size_t)(e - q) - a || memchr(q, '/', a)) FAIL("The app's code patch is damaged.");
        memcpy(name, q, a); if (!put_file(sub, name, q + a, l)) goto bad; q += a + l;
    }
    snprintf(sub, sizeof sub, "%s/aoc", dir);
    for (uint32_t i = 0; i < n->npkg; i++) {   // each add-on's files as an image of dm/tools/romfs_image.py's layout: they are a few bytes
        const nup_pkg *k = &n->pkg[i]; if (k->kind != 2 || k->romfs == NUP_NONE || k->title <= AOC_BASE || k->title - AOC_BASE > 2000) continue;
        romfs_img m = {0}; uint32_t *of = malloc(((size_t)n->ndir + n->nfile + 1) * 4); if (!of || !nup_tree(n, k->romfs, &m, of)) { free(of); FAIL("The add-on content in the .nup cannot be read."); } uint64_t at = 32, names = 0; for (uint64_t j = 0; j < m.n; j++) { if (m.e[j].type) at += m.e[j].b; names += m.e[j].nlen; }
        size_t total = (size_t)(at + m.n * sizeof(img_ent) + names); if (total > 64u << 20) { free(m.e); free(of); continue; }
        if (!(out = calloc(1, total))) { free(m.e); free(of); FAIL("Not enough memory."); }
        uint64_t isz = total - at, pos = 32; uint32_t np = 0; memcpy(out, "DMROMFS1", 8); memcpy(out + 8, &at, 8); memcpy(out + 16, &isz, 8); memcpy(out + 24, &m.n, 8); int ok = 1; char *pool = (char *)out + at + m.n * sizeof(img_ent);
        for (uint64_t j = 0; j < m.n; j++) { img_ent x = m.e[j]; memcpy(pool + np, m.names + x.name, x.nlen); x.name = np; np += x.nlen; if (x.type) { sink w = {.mem = out + pos, .out = -1}; ok &= !x.b || file_copy(n, &n->file[of[j]], &w); x.a = pos; pos += x.b; } memcpy(out + at + j * sizeof x, &x, sizeof x); }
        free(m.e); free(of); char fn[24]; snprintf(fn, sizeof fn, "%u.img", (unsigned)(k->title - AOC_BASE)); if (!ok) FAIL("The add-on content in the .nup cannot be read."); if (!put_file(sub, fn, out, total)) goto bad; free(out); out = NULL;
    }
    free(raw); nup_free(n); g_pct = 100; return 1;
bad: free(raw); free(nso); free(img); free(out); nup_free(n); return 0;
}

// ---- a compressed game: nothing can be read out of the middle of it, so it is unpacked to <dir>/RomFS.img, romfs_image.py's layout, which everything takes in the .nup's place
static uint64_t img_size(const romfs_img *m) { uint64_t at = 4096; for (uint64_t j = 0; j < m->n; j++) if (m->e[j].type) at += (m->e[j].b + 4095) & ~4095ull; return at; }
static int64_t packed_size(int fd) {   // what unpacking takes; 0: the files are stored as they are and read in place; -1: g_err
    uint32_t v; nup *n = nup_game(fd, &v); if (!n) return -1; romfs_img m = {0}; int64_t r = 0; uint32_t root = nup_main(n, 1)->romfs; if (nup_index(n, root, &m)) goto out; uint32_t *of = malloc(((size_t)n->ndir + n->nfile + 1) * 4);
    if (of && nup_tree(n, root, &m, of)) r = (int64_t)(img_size(&m) + m.n * sizeof(img_ent) + n->npool); else { r = -1; snprintf(g_err, sizeof g_err, "Not enough memory."); } free(of);
out: free(m.e); nup_free(n); return r;
}
// <dir>/RomFS.img.part is written by several threads, a file each, the largest first; .at beside it says which are whole, for this very container: a setup that was cut off goes on there. done, of: bytes
enum { UNPACKERS = 4, HEAD = 40 }; static const char AT_MAGIC[8] = "P3RUNPK2";   // .at: this, the container's checksum, then a byte for each entry of the image, 1 = whole
typedef struct { uint64_t b; uint32_t j; } todo;
typedef struct { const nup *n; const romfs_img *m; const uint32_t *of; todo *l; uint32_t nl; _Atomic uint32_t next; int o, a; volatile uint64_t *done; pthread_mutex_t mu; int bad; char err[300]; } unpacker;
static int todo_cmp(const void *a, const void *b) { const todo *x = a, *y = b; return x->b < y->b ? 1 : x->b > y->b ? -1 : x->j < y->j ? -1 : x->j > y->j; }
static void *unpack_run(void *a) {
    unpacker *u = a; uint32_t i;
    while (!g_stop && (i = atomic_fetch_add(&u->next, 1)) < u->nl) {
        const img_ent *x = &u->m->e[u->l[i].j]; sink w = {.out = u->o, .at = x->a, .moved = u->done}; if (x->b && !file_copy(u->n, &u->n->file[u->of[u->l[i].j]], &w)) goto bad; if (fsync(u->o)) FAIL("The storage is full or cannot be written.");
        static const uint8_t one = 1; pthread_mutex_lock(&u->mu); int ok = pwrite(u->a, &one, 1, (off_t)HEAD + u->l[i].j) == 1 && !fsync(u->a); pthread_mutex_unlock(&u->mu); if (!ok) FAIL("The storage is full or cannot be written.");
    }
    return NULL;
bad: pthread_mutex_lock(&u->mu); if (!u->bad) { u->bad = 1; memcpy(u->err, g_err, sizeof u->err); } g_stop = 1; pthread_mutex_unlock(&u->mu); return NULL;   // the first one's words; the others only stop
}
static int unpack(int fd, const char *dir, volatile uint64_t *done, volatile uint64_t *of_all) {
    uint32_t v, *of = NULL; romfs_img m = {0}; char part[1200], at[1200], img[1200]; int o = -1, a = -1; uint8_t *mark = NULL; todo *l = NULL; g_stop = 0; nup *n = nup_game(fd, &v); if (!n) return 0;
    snprintf(img, sizeof img, "%s/RomFS.img", dir); snprintf(part, sizeof part, "%s.part", img); snprintf(at, sizeof at, "%s.at", img);
    if (!(of = malloc(((size_t)n->ndir + n->nfile + 1) * 4)) || !nup_tree(n, nup_main(n, 1)->romfs, &m, of)) FAIL("The .nup's list of files is damaged."); size_t ml = HEAD + (size_t)m.n; if (!(mark = calloc(1, ml)) || !(l = malloc((size_t)m.n * sizeof *l))) FAIL("Not enough memory.");
#ifdef SETUP_PC
    enum { BIN = _O_BINARY };
#else
    enum { BIN = O_CLOEXEC };
#endif
    if ((o = open(part, O_RDWR | O_CREAT | BIN, 0660)) < 0 || (a = open(at, O_RDWR | O_CREAT | BIN, 0660)) < 0) FAIL("The game cannot be unpacked here (%s).", strerror(errno));
    struct stat st; uint64_t ioff = img_size(&m), whole = ioff + m.n * sizeof(img_ent) + n->npool, pos = 4096, have = 0, end = 0, all = 0; if (fstat(o, &st)) FAIL("The game cannot be unpacked here (%s).", strerror(errno));
    int go = romfs_image_read(a, mark, ml, 0) && !memcmp(mark, AT_MAGIC, 8) && !memcmp(mark + 8, n->sha, 32); uint32_t nl = 0;
    for (uint64_t j = 0; j < m.n; j++) { img_ent *x = &m.e[j]; if (!x->type) continue; x->a = pos; pos += (x->b + 4095) & ~4095ull; if (go && mark[HEAD + j] == 1 && x->b) end = x->a + x->b; }
    if (!go || (uint64_t)st.st_size < end) {   // another container's, or the half-made file is not what the list says
        memset(mark, 0, ml); memcpy(mark, AT_MAGIC, 8); memcpy(mark + 8, n->sha, 32); st.st_size = 0; if (ftruncate(o, 0) || ftruncate(a, 0) || pwrite(a, mark, ml, 0) != (ssize_t)ml || fsync(a) || fstat(o, &st)) FAIL("The game cannot be unpacked here (%s).", strerror(errno)); }
    for (uint64_t j = 0; j < m.n; j++) if (m.e[j].type) { all += m.e[j].b; if (mark[HEAD + j] == 1) have += m.e[j].b; else l[nl++] = (todo){m.e[j].b, (uint32_t)j}; } *done = have; *of_all = all; qsort(l, nl, sizeof *l, todo_cmp);
#ifndef SETUP_PC
    // What the half-made file already takes, files in the middle too, is written over and not needed again
    struct statvfs fs; uint64_t got = (uint64_t)st.st_blocks * 512, rest = (whole > got ? whole - got : 0) + (900ull << 20); if (!statvfs(dir, &fs) && (uint64_t)fs.f_bavail * fs.f_frsize < rest) FAIL("This .nup is compressed, so the game has to be unpacked first. That takes %.1f GB of free storage; there are %.1f GB.", rest / 1e9, (double)fs.f_bavail * fs.f_frsize / 1e9);
#endif
    unpacker u = {.n = n, .m = &m, .of = of, .l = l, .nl = nl, .o = o, .a = a, .done = done, .mu = PTHREAD_MUTEX_INITIALIZER}; pthread_t th[UNPACKERS - 1]; int nt = 0;
    while (nt < UNPACKERS - 1 && !pthread_create(&th[nt], NULL, unpack_run, &u)) nt++; unpack_run(&u); for (int i = 0; i < nt; i++) pthread_join(th[i], NULL);
    if (u.bad) FAIL("%s", u.err); if (g_stop) FAIL("stopped");
    uint8_t h[32]; uint64_t isz = whole - ioff; memcpy(h, "DMROMFS1", 8); memcpy(h + 8, &ioff, 8); memcpy(h + 16, &isz, 8); memcpy(h + 24, &m.n, 8);
    if (pwrite(o, m.e, (size_t)isz, (off_t)ioff) != (ssize_t)isz || pwrite(o, h, 32, 0) != 32 || ftruncate(o, (off_t)whole) || fsync(o)) FAIL("The storage is full or cannot be written.");
    close(o); close(a); o = a = -1; romfs_img *t = romfs_image_open(part); if (!t) { remove(at); FAIL("The unpacked game cannot be read."); } romfs_image_close(t);
#ifdef SETUP_PC
    remove(img);
#endif
    if (rename(part, img)) FAIL("The unpacked game cannot be put in its place (%s).", strerror(errno)); remove(at); free(of); free(l); free(mark); free(m.e); nup_free(n); return 1;
bad: g_stop = 0; if (o >= 0) close(o); if (a >= 0) close(a); free(of); free(l); free(mark); free(m.e); nup_free(n); return 0;   // g_stop: the modules of the next try are read by file_copy too
}

// ---- shaders and the second screen's art: an index (shader_index.py, companion/art_index.py) and libp3rshaders.so (shaders/) make <dir>/gpu/shaders.vks and <dir>/companion.pack from the containers in the player's file
__attribute__((unused)) static int32_t g_sh[3];   // done, of, stop
typedef int (*shaders_fn)(int fd, const uint8_t *index, int size, const int64_t *files, int nfiles, const uint8_t *key, const char *out, int threads, int32_t *progress, char *err, int err_size);
static int64_t img_find(const romfs_img *m, const char *p, size_t n) {   // a file's place from its path, /a/b/c; 0: not there
    uint64_t at = 0;
    while (n) {
        if (*p == '/') { p++; n--; continue; } size_t l = 0; while (l < n && p[l] != '/') l++; uint64_t k = m->e[at].a, e = k + m->e[at].b; if (m->e[at].type) return 0;
        for (; k < e; k++) if (m->e[k].nlen == l && !memcmp(m->names + m->e[k].name, p, l)) break; if (k == e) return 0; at = k; p += l; n -= l;
    }
    return m->e[at].type ? (int64_t)m->e[at].a : 0;
}
static int shader_places(const romfs_img *m, const uint8_t *x, size_t n, const char *dir, int64_t *files, int *nf, uint8_t *key) {
    char f[1200]; FILE *o = NULL; if (n < 32 || memcmp(x, "P3RSHIDX", 8) || (*nf = (int)u32(x + 8)) > 8) FAIL("The app's index is missing.");
    size_t q = 32; for (int i = 0; i < *nf; i++) { size_t l = q + 2 <= n ? x[q] | (size_t)x[q + 1] << 8 : n; if (l > n - q - 2) FAIL("The app's index is damaged."); if (!(files[i] = img_find(m, (const char *)x + q + 2, l))) FAIL("The game data has no %.*s.", (int)l, x + q + 2); q += 2 + l; }
    snprintf(f, sizeof f, "%s/mod/main.patched.bin", dir); if (!(o = fopen(f, "rb"))) FAIL("The game's code is not set up yet.");
    for (int i = 0; i < 2; i++) if (fseek(o, (long)u32(x + 24 + 4 * i), SEEK_SET) || fread(key + 16 * i, 1, 16, o) != 16) FAIL("The game's code is damaged.");
    fclose(o); return 1;
bad: if (o) fclose(o); return 0;
}

#ifdef SETUP_PC
int main(int c, char **v) {   // setup <game.nup> <code.patch> <out>
    int fd = open(v[1], O_RDONLY); FILE *f = fopen(v[2], "rb"); if (c < 4 || fd < 0 || !f) return 2;
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); uint8_t *p = malloc((size_t)n); if (fread(p, 1, (size_t)n, f) != (size_t)n) return 2;
    if (!setup(fd, p, (size_t)n, v[3])) { printf("refused: %s\n", g_err); return 1; }
    if (c > 5) { static volatile uint64_t dn, all; int64_t z = packed_size(fd); printf("packed %lld\n", (long long)z); if (z < 0 || (z > 0 && !unpack(fd, v[3], &dn, &all))) { printf("refused: %s\n", g_err); return 1; } if (z > 0) { printf("unpacked %llu of %llu\n", (unsigned long long)dn, (unsigned long long)all); snprintf(g_err, sizeof g_err, "%s/RomFS.img", v[3]); v[1] = g_err; } }
    romfs_img *m = romfs_image_open(v[1]); if (!m) { printf("no index: %d\n", errno); return 1; }
    char pf[4096]; snprintf(pf, sizeof pf, "%s/index.txt", v[3]); FILE *o = fopen(pf, "wb"); for (uint64_t i = 0; i < m->n; i++) fprintf(o, "%d %llu %llu %.*s\n", m->e[i].type, (unsigned long long)m->e[i].a, (unsigned long long)m->e[i].b, m->e[i].nlen, m->names + m->e[i].name);
    fclose(o); if (c > 4) { FILE *s = fopen(v[4], "rb"); static uint8_t x[4 << 20]; size_t xn = s ? fread(x, 1, sizeof x, s) : 0; int64_t at[8]; int nf; uint8_t key[32]; if (!shader_places(m, x, xn, v[3], at, &nf, key)) { printf("refused: %s\n", g_err); return 1; } printf("places"); for (int i = 0; i < nf; i++) printf(" %lld", (long long)at[i]); puts(""); }
    printf("done, %llu entries\n", (unsigned long long)m->n); return 0;
}
#else
#include <dlfcn.h>
#include <jni.h>
#define J(ret, name, ...) JNIEXPORT ret JNICALL Java_com_nxnative_p3r_Setup_##name(JNIEnv *e, jclass c, ##__VA_ARGS__)
// null = fine, else what to tell the player
J(jstring, check, jint fd) { (void)c; uint32_t v; nup *n = nup_game(fd, &v); if (!n) return (*e)->NewStringUTF(e, g_err); nup_free(n); return NULL; }
J(jstring, code, jint fd, jbyteArray patch, jstring dir) {
    (void)c; jsize n = (*e)->GetArrayLength(e, patch); uint8_t *p = malloc((size_t)n + 1); if (!p) return (*e)->NewStringUTF(e, "Not enough memory."); (*e)->GetByteArrayRegion(e, patch, 0, n, (jbyte *)p);
    const char *d = (*e)->GetStringUTFChars(e, dir, NULL); int ok = setup(fd, p, (size_t)n, d); (*e)->ReleaseStringUTFChars(e, dir, d); free(p); return ok ? NULL : (*e)->NewStringUTF(e, g_err);
}
// rom: the game data's file, or NULL for the .nup in fd. art: the second screen's pack, else the shaders, which take minutes; what is done of them stays done when it is cut off
J(jstring, shaders, jint fd, jstring rom, jbyteArray index, jstring dir, jint threads, jboolean art) {
    (void)c; jsize n = (*e)->GetArrayLength(e, index); uint8_t *x = malloc((size_t)n + 1), key[32]; int64_t at[8]; int nf = 0, ok = 0; char path[1200]; romfs_img *m = NULL; const char *d = (*e)->GetStringUTFChars(e, dir, NULL), *r = rom ? (*e)->GetStringUTFChars(e, rom, NULL) : NULL;
    if (!x) FAIL("Not enough memory."); (*e)->GetByteArrayRegion(e, index, 0, n, (jbyte *)x); snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
    if (!(m = romfs_image_open(r ? r : path))) FAIL("The game data cannot be read."); if (!shader_places(m, x, (size_t)n, d, at, &nf, key)) goto bad;
    void *l = dlopen("libp3rshaders.so", RTLD_NOW); shaders_fn f = l ? (shaders_fn)dlsym(l, art ? "p3r_art" : "p3r_shaders") : NULL; if (!f) FAIL("The converter does not load: %s", dlerror());
    memset(g_sh, 0, sizeof g_sh); snprintf(path, sizeof path, art ? "%s/companion.pack" : "%s/gpu/shaders.vks", d); ok = !f(m->fd, x, n, at, nf, key, path, threads, g_sh, g_err, sizeof g_err);
bad: memset(key, 0, sizeof key); romfs_image_close(m); free(x); (*e)->ReleaseStringUTFChars(e, dir, d); if (r) (*e)->ReleaseStringUTFChars(e, rom, r); g_sh[1] = 0; return ok ? NULL : (*e)->NewStringUTF(e, g_err);
}
J(jint, shadersDone) { (void)e; (void)c; return g_sh[1] ? (jint)(g_sh[0] * 1000ll / g_sh[1]) : -1; }   // per mille; -1: not at work
static volatile uint64_t g_un[2];
J(jlong, packed, jint fd) { (void)e; (void)c; return packed_size(fd); }
J(jstring, unpack, jint fd, jstring dir) { (void)c; const char *d = (*e)->GetStringUTFChars(e, dir, NULL); int ok = unpack(fd, d, &g_un[0], &g_un[1]); (*e)->ReleaseStringUTFChars(e, dir, d); g_un[1] = 0; return ok ? NULL : (*e)->NewStringUTF(e, g_err); }
J(jint, unpacked) { (void)e; (void)c; uint64_t of = g_un[1]; return of ? (jint)(g_un[0] * 1000 / of) : 0; }
J(jstring, error) { (void)c; return (*e)->NewStringUTF(e, g_err); }
J(void, stop) { (void)e; (void)c; g_sh[2] = 1; g_stop = 1; }
#include "gpu_check.h"
J(jstring, gpu) { (void)c; char t[600]; gpu_check(t, sizeof t); return (*e)->NewStringUTF(e, t); }
J(jint, percent) { (void)e; (void)c; return g_pct; }
#endif
