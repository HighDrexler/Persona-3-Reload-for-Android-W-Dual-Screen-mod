// The buttons the game shows, for the controller in use (included by nvn_vk.c). The game has only Nintendo's: four textures, one place for each button (pads/make_pads.py). While an Xbox or a PlayStation
// pad is used, that pad's buttons, drawn by the tool and kept in DM_PADS=<pads.bin>, are copied over those places; the game's own come back with a pad that has them. A sheet is known by its size and
// a hash of its bytes as they are copied into the texture. Only the replay thread copies; the texture may be dropped by another.
typedef struct { uint32_t w, h, nr, nb; uint64_t hash; const uint16_t *r; const uint8_t *st; uint8_t *own; } pad_sheet;   // r: x, y, w, h in blocks; st: nb blocks for each style; own: the game's in the same places
#define PAD_IM 32
static struct { int n, nst, shown, nim; pad_sheet s[8]; struct { img *i; int s; } im[PAD_IM]; } PD;
static pthread_mutex_t g_pad_mu = PTHREAD_MUTEX_INITIALIZER; static _Atomic int g_pad_style;
void vk_pad_style(int s) { atomic_store(&g_pad_style, s); }   // any thread: 0 the game's own, else the style of pads.bin
static int pads_open(void) {
    static int on = -1; if (on >= 0) return on; on = 0; const char *e = getenv("DM_PADS"); FILE *f = e && *e ? fopen(e, "rb") : NULL; if (!f) { if (e && *e) RED_FEW(1, "no pictures of other controllers' buttons: %s", e); return 0; }
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); uint8_t *d = n > 16 && n < 64 << 20 ? malloc((size_t)n) : NULL; int ok = d && fread(d, 1, (size_t)n, f) == (size_t)n; fclose(f); uint32_t v[2]; if (ok) memcpy(v, d + 8, 8);
    if (!ok || memcmp(d, "P3RPADS1", 8) || v[0] > 8 || v[1] > 16) { RED_FEW(1, "%s is not a list of buttons", e); free(d); return 0; }
    uint64_t at = 16 + 24ull * v[0], nr = 0, nb = 0; if (at > (uint64_t)n) { free(d); return 0; }
    for (uint32_t k = 0; k < v[0]; k++) { pad_sheet *s = &PD.s[k]; memcpy(s, d + 16 + 24 * k, 16); memcpy(&s->hash, d + 32 + 24 * k, 8); s->r = (const uint16_t *)(d + at + 8 * nr); nr += s->nr; nb += s->nb; if (s->nr > 4096 || s->nb > 1 << 18) ok = 0; }
    at += 8 * nr; if (!ok || at + nb * 16 * v[1] != (uint64_t)n) { RED_FEW(1, "%s has the wrong size", e); free(d); return 0; }
    for (uint32_t k = 0; k < v[0]; k++) { pad_sheet *s = &PD.s[k]; uint64_t b = 0; s->st = d + at; at += 16ull * s->nb * v[1]; for (uint32_t i = 0; i < s->nr; i++) { const uint16_t *r = s->r + 4 * i; b += (uint64_t)r[2] * r[3]; if ((uint32_t)(r[0] + r[2]) * 4 > s->w || (uint32_t)(r[1] + r[3]) * 4 > s->h) ok = 0; } if (b != s->nb) ok = 0; }
    if (!ok) { RED_FEW(1, "%s names places outside a sheet", e); free(d); return 0; }
    PD.n = (int)v[0]; PD.nst = (int)v[1]; return on = 1;
}
static void pads_put(img *i, const pad_sheet *s, int style) {   // the places of one texture, in one copy
    const uint8_t *b = style ? s->st + 16ull * s->nb * (unsigned)(style - 1) : s->own; if (!b || !s->nr) return;
    VkBuffer sb; uint64_t so; int f = i->k.d.format; uint64_t of = i->bcx ? bcx_size(f, 4, 4) : 16; uint8_t *p = stage_take(of * s->nb, &sb, &so); if (!i->bcx) memcpy(p, b, 16ull * s->nb);   // of: bytes a block takes in the image
    VkBufferImageCopy *c = calloc(s->nr, sizeof *c); if (!c) die("[vk] memory"); uint64_t at = so;
    for (uint32_t k = 0; k < s->nr; k++) { const uint16_t *r = s->r + 4 * k; c[k] = (VkBufferImageCopy){.bufferOffset = at, .imageSubresource = {i->asp, 0, 0, 1}, .imageOffset = {r[0] * 4, r[1] * 4, 0}, .imageExtent = {r[2] * 4u, r[3] * 4u, 1}}; if (i->bcx) { bcx_rows(f, b, 16u * r[2], r[2] * 4u, r[3] * 4u, 0, r[3], p + (at - so)); b += 16u * r[2] * r[3]; } at += of * r[2] * r[3]; }
    vkCmdCopyBufferToImage(xfer(), sb, i->h, VK_IMAGE_LAYOUT_GENERAL, s->nr, c); free(c);
}
static int pads_now(void) { int s = atomic_load(&g_pad_style); return s > 0 && s <= PD.nst ? s : 0; }
static void pads_forget(const img *i) { pthread_mutex_lock(&g_pad_mu); int n = 0; for (int k = 0; k < PD.nim; k++) if (PD.im[k].i != i) PD.im[n++] = PD.im[k]; PD.nim = n; pthread_mutex_unlock(&g_pad_mu); }
static int pads_size(const img *i) {   // could it be a sheet: before anything is read
    if ((i->k.d.format != 0x4D && i->k.d.format != 0x4E) || i->levels != 1 || i->layers != 1 || i->is3d || !pads_open()) return 0;
    for (int k = 0; k < PD.n; k++) if (PD.s[k].w == i->w && PD.s[k].h == i->h_) return 1; return 0;
}
static pad_sheet *pads_find(img *i, const uint8_t *d, uint64_t row) {   // all of a texture is written just now, from these rows of blocks: which sheet, or none
    uint64_t wb = i->w * 4ull, h = 0x9e3779b97f4a7c15ull; for (uint32_t y = 0; y < i->h_ / 4; y++) for (uint64_t x = 0; x < wb; x += 8) { uint64_t v; memcpy(&v, d + y * row + x, 8); h = (h ^ v) * 0xff51afd7ed558ccdull; h ^= h >> 32; }
    int k = 0; while (k < PD.n && (PD.s[k].w != i->w || PD.s[k].h != i->h_ || PD.s[k].hash != h)) k++;
    pads_forget(i); if (k == PD.n) return NULL; pad_sheet *s = &PD.s[k];
    if (!s->own) { uint8_t *o = s->own = malloc(16ull * s->nb + 1); if (!o) die("[vk] memory"); for (uint32_t n = 0; n < s->nr; n++) for (int y = 0; y < s->r[4 * n + 3]; y++) { size_t m = 16u * s->r[4 * n + 2]; memcpy(o, d + (uint64_t)(s->r[4 * n + 1] + y) * row + 16u * s->r[4 * n], m); o += m; } }
    pthread_mutex_lock(&g_pad_mu); if (PD.nim == PAD_IM) memmove(PD.im, PD.im + 1, (PAD_IM - 1) * sizeof PD.im[0]), PD.nim--;   // the one written longest ago
    PD.im[PD.nim].i = i; PD.im[PD.nim++].s = k; pthread_mutex_unlock(&g_pad_mu); static int told; if (told++ < 12) LOG("[vk] buttons: sheet %d of %d, shown in style %d", k + 1, PD.n, PD.shown);
    return s;
}
// Both use the style on the screen, not the newest: pads_turn brings that one to every sheet
static void pads_seen(img *i, const uint8_t *d, uint64_t row) { pad_sheet *s = pads_find(i, d, row); if (s && PD.shown) pads_put(i, s, PD.shown); }   // after the copy was recorded
static void pads_lay(img *i, uint8_t *d, uint64_t row) {   // before it: into the bytes themselves
    pad_sheet *s = pads_find(i, d, row); if (!s || !PD.shown) return; const uint8_t *b = s->st + 16ull * s->nb * (unsigned)(PD.shown - 1);
    for (uint32_t n = 0; n < s->nr; n++) for (int y = 0; y < s->r[4 * n + 3]; y++) { size_t m = 16u * s->r[4 * n + 2]; memcpy(d + (uint64_t)(s->r[4 * n + 1] + y) * row + 16u * s->r[4 * n], b, m); b += m; }
}
static void pads_turn(void) {   // a submission begins: another controller since the last one?
    int s = pads_now(); if (s == PD.shown) return; PD.shown = s; pthread_mutex_lock(&g_pad_mu);
    for (int k = 0; k < PD.nim; k++) pads_put(PD.im[k].i, &PD.s[PD.im[k].s], s);
    int n = PD.nim; pthread_mutex_unlock(&g_pad_mu); static int told; if (told++ < 40) LOG("[vk] buttons: style %d, %d sheets", s, n);
}
