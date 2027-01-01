// A game in a NUP container (https://github.com/a55uka/nup, SPEC.md v1), read in place: its RomFS and add-on content become the index romfs_image.h uses, over the container's own bytes, so nothing is
// unpacked. Only files stored raw (codec 0) can be read in place. The PC side's reader with every check the format has is scripts/pack_nup.py; the app's setup (dm/android/setup.c) checks the contents it converts.
#pragma once
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t title; uint32_t root, exefs, romfs, version; uint8_t kind, flags; uint16_t r1; uint32_t r2; uint64_t meta; uint32_t meta_size; uint8_t pad[20]; } __attribute__((packed)) nup_pkg;   // kind: 0 base, 1 update, 2 add-on
typedef struct { uint32_t name, nlen, first, count; uint64_t r; } __attribute__((packed)) nup_dir;
typedef struct { uint32_t name, nlen; uint64_t size, off, stored; uint8_t sha[32], codec, flags; uint16_t r; uint8_t pad[12]; } __attribute__((packed)) nup_file;
_Static_assert(sizeof(nup_pkg) == 0x40 && sizeof(nup_dir) == 0x18 && sizeof(nup_file) == 0x50, "NUP record layout");
#define NUP_NONE 0xffffffffu
typedef struct { int fd; uint64_t size; uint8_t *toc; uint32_t npkg, ndir, nfile, nslot, npool; const nup_pkg *pkg; const nup_dir *dir; const nup_file *file; const uint32_t *slot; const char *pool; uint8_t sha[32]; } nup;

static void nup_free(nup *n) { if (n) { free(n->toc); free(n); } }
// The descriptor stays the caller's. NULL with errno: EINVAL not a NUP or damaged, EFBIG cut short (size differs from its header)
static nup *nup_read(int fd, uint64_t size) {
    uint8_t h[0x80]; uint16_t hs; uint64_t toff, tsz, blob, fsz, poff, psz; uint32_t np, fl, tp; nup *n = NULL; int e = EINVAL;
    if (size < sizeof h || !romfs_image_read(fd, h, sizeof h, 0)) goto bad;
    memcpy(&hs, h + 4, 2); memcpy(&toff, h + 8, 8); memcpy(&tsz, h + 16, 8); memcpy(&blob, h + 56, 8); memcpy(&fsz, h + 64, 8); memcpy(&np, h + 72, 4); memcpy(&fl, h + 76, 4);
    if (memcmp(h, "NUP\1", 4) || hs < sizeof h || toff != hs || fl || tsz < 0x30 || tsz > 1u << 30) goto bad;
    if (fsz != size) { e = EFBIG; goto bad; }
    if (toff + tsz > blob || blob > fsz || !(n = calloc(1, sizeof *n)) || !(n->toc = malloc((size_t)tsz)) || !romfs_image_read(fd, n->toc, (size_t)tsz, (off_t)toff)) goto bad;
    uint64_t nd, nf; memcpy(&tp, n->toc + 4, 4); memcpy(&nd, n->toc + 8, 8); memcpy(&nf, n->toc + 16, 8); memcpy(&poff, n->toc + 24, 8); memcpy(&psz, n->toc + 32, 8);
    if (memcmp(n->toc, "TOC\1", 4) || tp != np || !np || np > 4096 || nd > 1u << 26 || nf > 1u << 26) goto bad;
    uint64_t need = 0x30 + np * sizeof(nup_pkg) + nd * sizeof(nup_dir) + nf * sizeof(nup_file); if (poff < need || poff > tsz || psz > tsz - poff || (poff - need) % 4) goto bad;
    n->fd = fd; n->size = size; n->npkg = np; n->ndir = (uint32_t)nd; n->nfile = (uint32_t)nf; n->nslot = (uint32_t)((poff - need) / 4); n->npool = (uint32_t)psz; memcpy(n->sha, h + 24, 32);
    n->pkg = (void *)(n->toc + 0x30); n->dir = (void *)(n->pkg + np); n->file = (void *)(n->dir + nd); n->slot = (void *)(n->file + nf); n->pool = (void *)(n->toc + poff);
    for (uint64_t i = 0; i < nd; i++) if ((uint64_t)n->dir[i].name + n->dir[i].nlen > psz || (uint64_t)n->dir[i].first + n->dir[i].count > n->nslot) goto bad;
    for (uint64_t i = 0; i < nf; i++) { const nup_file *f = &n->file[i]; if ((uint64_t)f->name + f->nlen > psz || (f->size && (f->off < blob || f->off > fsz || f->stored > fsz - f->off || (!f->codec && f->stored != f->size)))) goto bad; }
    for (uint32_t i = 0; i < n->nslot; i++) if (n->slot[i] >= nd + nf) goto bad;
    for (uint32_t i = 0; i < np; i++) if (n->pkg[i].root >= nd || (n->pkg[i].exefs != NUP_NONE && n->pkg[i].exefs >= nd) || (n->pkg[i].romfs != NUP_NONE && n->pkg[i].romfs >= nd)) goto bad;
    return n;
bad:
    nup_free(n); errno = e; return NULL;
}
// The newest update that has code, else the base; with_romfs: the newest with a RomFS (an update without one uses the base's)
static const nup_pkg *nup_main(const nup *n, int with_romfs) {
    const nup_pkg *b = NULL;
    for (uint32_t i = 0; i < n->npkg; i++) { const nup_pkg *p = &n->pkg[i]; if (p->kind > 1 || (with_romfs ? p->romfs : p->exefs) == NUP_NONE) continue; if (!b || p->kind > b->kind || (p->kind == b->kind && p->version > b->version)) b = p; }
    return b;
}
static const nup_file *nup_child(const nup *n, uint32_t dir, const char *name) {
    size_t l = strlen(name); const nup_dir *d = &n->dir[dir];
    for (uint32_t i = 0; i < d->count; i++) { uint32_t s = n->slot[d->first + i]; if (s < n->ndir) continue; const nup_file *f = &n->file[s - n->ndir]; if (f->nlen == l && !memcmp(n->pool + f->name, name, l)) return f; }
    return NULL;
}
typedef struct { const char *name; uint32_t nlen, slot; } nup_kid;
static int nup_by_name(const void *a, const void *b) { const nup_kid *x = a, *y = b; int c = memcmp(x->name, y->name, x->nlen < y->nlen ? x->nlen : y->nlen); return c ? c : (x->nlen > y->nlen) - (x->nlen < y->nlen); }
// The tree under a folder as an image's entries: breadth-first, each folder's children together and sorted by name. ENOTSUP: a file there is compressed.
// of (room for ndir + nfile + 1): each entry's file in the container instead, compressed ones too; their places are then not to be read from
static int nup_tree(const nup *n, uint32_t root, romfs_img *m, uint32_t *of) {
    uint64_t cap = (uint64_t)n->ndir + n->nfile + 1, cnt = 1; img_ent *e = calloc(cap, sizeof *e); uint32_t *at = malloc(cap * 4); char *pool = malloc(n->npool + 1); nup_kid *k = malloc((n->nslot + 1) * sizeof *k); int err = ENOMEM;
    if (!e || !at || !pool || !k) goto bad;
    memcpy(pool, n->pool, n->npool); at[0] = root;
    for (uint64_t i = 0; i < cnt; i++) {
        if (e[i].type) continue;
        const nup_dir *d = &n->dir[at[i]]; uint32_t c = 0;
        for (uint32_t j = 0; j < d->count; j++) {
            uint32_t s = n->slot[d->first + j]; nup_kid x = s < n->ndir ? (nup_kid){pool + n->dir[s].name, n->dir[s].nlen, s} : (nup_kid){pool + n->file[s - n->ndir].name, n->file[s - n->ndir].nlen, s};
            err = EINVAL; if (!x.nlen || x.nlen > 0x300 || memchr(x.name, 0, x.nlen) || memchr(x.name, '/', x.nlen) || (x.nlen == 1 && *x.name == '.') || (x.nlen == 2 && !memcmp(x.name, "..", 2))) goto bad;
            k[c++] = x;
        }
        qsort(k, c, sizeof *k, nup_by_name); e[i].a = cnt; e[i].b = c; if (cnt + c > cap) goto bad;   // a folder reached twice
        for (uint32_t j = 0; j < c; j++, cnt++) {
            if (j && !nup_by_name(&k[j - 1], &k[j])) goto bad;
            img_ent *x = &e[cnt]; x->name = (uint32_t)(k[j].name - pool); x->nlen = (uint16_t)k[j].nlen; at[cnt] = k[j].slot;
            if (k[j].slot >= n->ndir) { const nup_file *f = &n->file[k[j].slot - n->ndir]; if (of) of[cnt] = k[j].slot - n->ndir; else if (f->codec) { err = ENOTSUP; goto bad; } x->type = 1; x->a = f->size ? f->off : 0; x->b = f->size; }
        }
    }
    free(at); free(k); m->n = cnt; m->e = realloc(e, cnt * sizeof *e + n->npool + 1); if (!m->e) { free(e); free(pool); errno = ENOMEM; return 0; }
    memcpy(m->e + cnt, pool, n->npool); m->names = (const char *)(m->e + cnt); free(pool); return 1;
bad:
    free(e); free(at); free(pool); free(k); errno = err; return 0;
}
static int nup_index(const nup *n, uint32_t root, romfs_img *m) { return nup_tree(n, root, m, NULL); }
