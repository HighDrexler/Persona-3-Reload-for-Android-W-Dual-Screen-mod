// The first start's work on the device: reads the player's own .nup in place (dm/host/nup.h), unpacks the code modules, applies the app's patch to them (make_patch.py) and writes the add-on content's
// small images. The game data stays in the .nup. A library of its own (libp3rsetup.so), so the first screen does not load the host. SETUP_PC: a command line program, for checks on a PC.
#include "../../host/romfs_image.h"
#include <zlib.h>
#define TITLE 0x040091C0232EE000ull
#define AOC_BASE (TITLE + 0x1000)
static char g_err[300]; static volatile int g_pct;
#define FAIL(...) do { snprintf(g_err, sizeof g_err, __VA_ARGS__); goto bad; } while (0)
static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

// ---- SHA-256
typedef struct { uint32_t h[8]; uint64_t n; uint8_t b[64]; } sha;
static void sha_block(uint32_t *h, const uint8_t *p) {
    static const uint32_t K[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define R(x, n) ((x) >> (n) | (x) << (32 - (n)))
    uint32_t w[64], s[8]; for (int i = 0; i < 16; i++) w[i] = __builtin_bswap32(u32(p + 4 * i));
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + w[i - 7] + (R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ w[i - 15] >> 3) + (R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(s, h, 32);
    for (int i = 0; i < 64; i++) {
        uint32_t a = s[7] + (R(s[4], 6) ^ R(s[4], 11) ^ R(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i], b = (R(s[0], 2) ^ R(s[0], 13) ^ R(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + a; s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = a + b;
    }
    for (int i = 0; i < 8; i++) h[i] += s[i];
}
static int sha_is(const uint8_t *p, size_t n, const uint8_t *want) {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}; uint8_t t[128] = {0}; size_t k = n / 64, r = n % 64, e = r < 56 ? 64 : 128;
    for (size_t i = 0; i < k; i++) sha_block(h, p + 64 * i);
    memcpy(t, p + 64 * k, r); t[r] = 0x80; for (int i = 0; i < 8; i++) t[e - 1 - i] = (uint8_t)((uint64_t)n * 8 >> 8 * i);
    for (size_t i = 0; i < e; i += 64) sha_block(h, t + i);
    for (int i = 0; i < 8; i++) h[i] = __builtin_bswap32(h[i]);
    return !memcmp(h, want, 32);
}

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
static uint8_t *file_get(const nup *n, const nup_file *f) {
    uint8_t *b = NULL; if (f->codec) FAIL("This .nup stores its files compressed. Only one with uncompressed files can be played in place.");
    if (f->size > 1u << 28 || !(b = malloc((size_t)f->size + 1)) || !romfs_image_read(n->fd, b, (size_t)f->size, (off_t)f->off)) FAIL("The .nup could not be read.");
    if (!sha_is(b, (size_t)f->size, f->sha)) FAIL("The .nup is damaged: %.*s does not match its checksum.", (int)f->nlen, n->pool + f->name);
    return b;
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
    struct stat st; nup *n = NULL; if (fstat(fd, &st)) FAIL("The file cannot be read.");
    if (!(n = nup_read(fd, (uint64_t)st.st_size))) FAIL(errno == EFBIG ? "The .nup is not complete. Copy it to the device again." : "This is not a .nup file this app can read.");
    uint8_t *toc = n->toc; uint64_t tsz; uint8_t h[0x18]; if (!romfs_image_read(fd, h, sizeof h, 0)) FAIL("The file cannot be read."); memcpy(&tsz, h + 16, 8); if (!sha_is(toc, (size_t)tsz, n->sha)) FAIL("The .nup is damaged. Copy it to the device again.");
    const nup_pkg *p = nup_main(n, 0), *r = nup_main(n, 1); if (!p || !r) FAIL("The .nup holds no complete game.");
    if ((p->title & ~0xfffull) != TITLE && p->kind == 0) FAIL("This .nup is another game (%016llx).", (unsigned long long)p->title);
    if (!nup_child(n, p->exefs, "main") || !nup_child(n, p->exefs, "sdk")) FAIL("The .nup holds no game code.");
    romfs_img m = {0}; if (!nup_index(n, r->romfs, &m)) FAIL(errno == ENOTSUP ? "This .nup stores its files compressed. Only one with uncompressed files can be played in place." : "The .nup's list of files is damaged."); free(m.e);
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
        romfs_img m = {0}; if (!nup_index(n, k->romfs, &m)) FAIL("The add-on content in the .nup cannot be read."); uint64_t at = 32, names = 0; for (uint64_t j = 0; j < m.n; j++) { if (m.e[j].type) at += m.e[j].b; names += m.e[j].nlen; }
        size_t total = (size_t)(at + m.n * sizeof(img_ent) + names); if (total > 64u << 20) { free(m.e); continue; }
        if (!(out = calloc(1, total))) { free(m.e); FAIL("Not enough memory."); }
        uint64_t isz = total - at, pos = 32; uint32_t np = 0; memcpy(out, "DMROMFS1", 8); memcpy(out + 8, &at, 8); memcpy(out + 16, &isz, 8); memcpy(out + 24, &m.n, 8); int ok = 1; char *pool = (char *)out + at + m.n * sizeof(img_ent);
        for (uint64_t j = 0; j < m.n; j++) { img_ent x = m.e[j]; memcpy(pool + np, m.names + x.name, x.nlen); x.name = np; np += x.nlen; if (x.type) { ok &= !x.b || romfs_image_read(fd, out + pos, (size_t)x.b, (off_t)x.a); x.a = pos; pos += x.b; } memcpy(out + at + j * sizeof x, &x, sizeof x); }
        free(m.e); char fn[24]; snprintf(fn, sizeof fn, "%u.img", (unsigned)(k->title - AOC_BASE)); if (!ok) FAIL("The add-on content in the .nup cannot be read."); if (!put_file(sub, fn, out, total)) goto bad; free(out); out = NULL;
    }
    free(raw); nup_free(n); g_pct = 100; return 1;
bad: free(raw); free(nso); free(img); free(out); nup_free(n); return 0;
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
J(void, stop) { (void)e; (void)c; g_sh[2] = 1; }
J(jint, percent) { (void)e; (void)c; return g_pct; }
#endif
