// A compute shader's table of texture handles read as constants (2026-12-22). A console shader reads the handles of its textures out of uniform slot 13 through the slot's address; the translator makes that slot a storage
// buffer, whose words the driver has to load again in every invocation: as far as it knows they may be written, and storage memory is never moved into the constant registers. Unreal's temporal antialiasing reads 15 for
// each pixel, next to 16 texels. Here the buffer becomes a uniform buffer of vectors at the same binding, word i being component i & 3 of vector i >> 2; the set's layout takes the other kind of descriptor (bind_type).
// Only where every use is the load of one word. DM_VK_HANDLES=0: as written
// Uniform buffers may start at multiples of 256 bytes only on some (Adreno 840: a Galaxy Z Fold 8), and storage buffers at 64, what the library was made for (VK_SB_ALIGN). Until 2026-12-25 this and the short tables (vec.inc) were
// off there without a word. A table then starts at the multiple of 256 below it; the shader takes the low 6 bits of its address as where it begins, and what lies between is added (vec_low), or, for the handles, copied out of the way
// (set_for_; the console has uniform buffers at multiples of 256 only). DM_VK_UALIGN=256: as on such a GPU
static uint32_t ubo_al(void) { static uint32_t al; if (!al) { const char *e = getenv("DM_VK_UALIGN"); uint64_t a = e && *e ? strtoull(e, NULL, 10) : 0, m = g_props.limits.minUniformBufferOffsetAlignment; if (a < m || a & (a - 1)) a = m; al = a < VK_SB_ALIGN ? VK_SB_ALIGN : (uint32_t)a; } return al; }   // for a table read as constants: 64 or 256
static int handles_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_HANDLES"); on = (e && *e ? *e != '0' : ubo_al() <= VK_SB_ALIGN) && ubo_al() <= 256 && g_props.limits.maxUniformBufferRange >= 65536;
    VLOG("compute shaders read texture handles %s (DM_VK_HANDLES)", on ? "as constants" : "from storage buffers"); } return on; }
static int handles_at(const shader *s) { if (s->e->stage == VKS_CS) for (int i = 0; i < s->e->nb; i++) if (s->b[i].kind == VKS_UBO_PTR && s->b[i].reg == 13 && !(s->b[i].flags & VKS_WRITTEN)) return i; return -1; }
static VkDescriptorType bind_type(const shader *s, int i) { return i < 32 && s->dyn >> i & 1 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : (s->hand && i == handles_at(s)) || (i < 32 && s->fix >> i & 1) ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : dtype(s->b[i].kind); }
static uint32_t *handles_patch(const shader *s, size_t *nw_, unsigned *hits) {   // -> the shader's words with the table as a uniform buffer, or NULL: not one that can be changed
    int bi = handles_at(s); if (bi < 0) return NULL; const uint32_t *w = s->code; size_t nw = *nw_, at = 5; uint32_t ids = w[3], id = ids, var = 0, set = 0, el = 0, v4 = 0, n = 0; *hits = 0;
    uint32_t *typ = calloc(ids, 4), *bind = calloc(ids, 4), *o = NULL; uint8_t *ch = calloc(ids, 1); if (!typ || !bind || !ch) die("[vk] memory");   // typ: where a type is made; ch: pointers to a word of the table
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, l = w[i] >> 16; if (!l || i + l > nw) die("[vk] shader code");
        if (op == 71 && l == 4 && w[i + 2] == 33) bind[w[i + 1]] |= w[i + 3] + 1; else if (op == 71 && l == 4 && w[i + 2] == 34 && w[i + 3]) bind[w[i + 1]] |= 1u << 31;
        else if (op == 21 || op == 23 || op == 29 || op == 30 || op == 32) typ[w[i + 1]] = (uint32_t)i;
        if (op == 59 && (w[i + 3] == 12 || w[i + 3] == 2) && bind[w[i + 2]] == s->b[bi].binding + 1u) { if (var) goto out; var = w[i + 2];
            const uint32_t *p = typ[w[i + 1]] ? w + typ[w[i + 1]] : NULL, *t = p && (*p & 0xffff) == 32 && typ[p[3]] ? w + typ[p[3]] : NULL, *a = t && *t == (3u << 16 | 30) && typ[t[2]] ? w + typ[t[2]] : NULL, *e = a && (*a & 0xffff) == 29 && typ[a[2]] ? w + typ[a[2]] : NULL;
            if (!e || (*e & 0xffff) != 21 || e[2] != 32) goto out; el = a[2]; } }
    if (!var) goto out; (void)set;
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, l = w[i] >> 16; if (op == 23 && w[i + 2] == el && w[i + 3] == 4) v4 = w[i + 1];
        if (op == 65 && w[i + 3] == var) { if (l != 6) goto out; ch[w[i + 2]] = 1; n++; continue; }
        if (op == 61 && w[i + 3] < ids && ch[w[i + 3]]) { if (w[i + 1] != el) goto out; continue; }
        if (op == 5 || op == 6 || op == 15 || op == 71 || op == 72 || op == 43 || op == 59 || op == 12 || op == 11 || op == 3 || op == 7 || op == 10 || op == 14 || op == 16 || op == 17 || op == 8) continue;   // names, numbers and the like
        if (op == 62 && ch[w[i + 1]]) goto out;
        if (op >= 57 && op != 248 && op != 249) for (uint32_t k = 1; k < l; k++) if (w[i + k] < ids && (w[i + k] == var || (ch[w[i + k]] && k > 2))) goto out; }   // any other use (a number that looks like one: the shader stays, no harm)
    if (!n) goto out;
    if (!(o = malloc((nw + 64 + 16 * (size_t)n) * 4))) die("[vk] memory"); memcpy(o, w, 20);
    uint32_t two = id++, three = id++, len = id++, arr = id++, st = id++, ps = id++, pe = id++; int nv = !v4, deco = 0, fn = 0; if (nv) v4 = id++;
#define PUTH(...) do { uint32_t e_[] = {__VA_ARGS__}; e_[0] |= (uint32_t)(sizeof e_ / 4) << 16; memcpy(o + at, e_, sizeof e_); at += sizeof e_ / 4; } while (0)
    for (size_t i = 5; i < nw; i += w[i] >> 16) { uint32_t op = w[i] & 0xffff, l = w[i] >> 16;
        if (!deco && ((op >= 19 && op <= 39) || op == 43 || op == 59 || op == 54)) { deco = 1; PUTH(71, arr, 6, 16); PUTH(72, st, 0, 35, 0); PUTH(71, st, 2); }
        if (op == 54 && !fn) { fn = 1; if (nv) PUTH(23, v4, el, 4); PUTH(43, el, two, 2); PUTH(43, el, three, 3); PUTH(43, el, len, 4096); PUTH(28, arr, v4, len); PUTH(30, st, arr); PUTH(32, ps, 2, st); PUTH(32, pe, 2, el); PUTH(59, ps, var, 2); }
        if ((op == 59 && w[i + 2] == var) || (op == 71 && w[i + 1] == var && w[i + 2] != 33 && w[i + 2] != 34)) continue;
        if (op == 65 && w[i + 3] == var) { uint32_t x = id++, y = id++; PUTH(194, el, x, w[i + 5], two); PUTH(199, el, y, w[i + 5], three); PUTH(65, pe, w[i + 2], var, w[i + 4], x, y); ++*hits; continue; }
        memcpy(o + at, w + i, l * 4); at += l; }
#undef PUTH
    o[3] = id; *nw_ = at;
out: free(typ); free(bind); free(ch); return o;
}
