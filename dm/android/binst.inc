// The translator's vertex shaders rebuild the console's instance ID as gl_InstanceIndex - gl_BaseInstance and add the draw's base instance from the driver constants (c0 + 0x644, which this host
// writes, DMSH_C0_BASE_INSTANCE). binst_patch takes the BaseInstance built-in out: each load of it reads that same constant instead (an access chain like the one the shader has for it, a float
// load, a bitcast), and the built-in, its decorations and, with no other draw parameter left, the DrawParameters capability and extension go. The same value for every draw this host makes
// directly (the first instance it gives Vulkan is the base instance it writes to c0); an indirect draw's first instance comes from the GPU and the host writes 0 (counted, see draw()).
// Test switch DM_VK_BINST=1 (2026-12-21): the Lounge lamps' prepass vertex shader, the only one with instancing in that pass, loses every output it passes to its pixel shader on the stock
// Adreno driver (a marker probe: 0 of ~1640 pixels; the same markers as constants: all). -> the patched words (malloc), or NULL with nothing to do
static unsigned g_binst_vs;   // vertex shaders patched (log)
static int binst_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_BINST"); on = e && *e == '1'; VLOG("base instance %s", on ? "from the driver constants (DM_VK_BINST=1)" : "from the built-in (DM_VK_BINST=1: from the driver constants)"); } return on; }
static uint32_t *binst_patch(const uint32_t *w, size_t *nw_) {
    size_t nw = *nw_; uint32_t ids = w[3], V = 0, B = 0, PT = 0, FT = 0, IT = 0, ix[3] = {0}, nld = 0, others = 0;
    if (nw < 6 || ids < 2) return NULL;
    uint32_t *cv = calloc(ids, 4), *pto = calloc(ids, 4); uint8_t *isc = calloc(ids, 1), *uni = calloc(ids, 1); if (!cv || !pto || !isc || !uni) die("[vk] memory");
    int bad = 0;
    for (size_t i = 5; i < nw && !bad; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, n = w[i] >> 16; if (!n || i + n > nw) { bad = 1; break; }
        if (op == 71 && n == 4 && w[i + 2] == 11) { if (w[i + 3] == 4425) V = w[i + 1]; else if (w[i + 3] == 4424 || w[i + 3] == 4426) others++; }
        else if (op == 43 && n == 4 && w[i + 2] < ids) { cv[w[i + 2]] = w[i + 3]; isc[w[i + 2]] = 1; }
        else if (op == 32 && n == 4 && w[i + 1] < ids) pto[w[i + 1]] = w[i + 3];
        else if (op == 59 && n >= 4 && w[i + 2] < ids && w[i + 3] == 2) uni[w[i + 2]] = 1;
        else if (op == 65 && n == 7 && !B && w[i + 3] < ids && uni[w[i + 3]] && isc[w[i + 4]] && isc[w[i + 5]] && isc[w[i + 6]] && cv[w[i + 4]] == 0 && cv[w[i + 5]] == 100 && cv[w[i + 6]] == 1) {
            PT = w[i + 1]; B = w[i + 3]; ix[0] = w[i + 4]; ix[1] = w[i + 5]; ix[2] = w[i + 6]; }
    }
    if (bad || !V || !B || V >= ids || !pto[PT]) goto none;
    FT = pto[PT];
    for (size_t i = 5; i < nw; i += w[i] >> 16) {   // the uses: loads only (else left alone), their result type
        uint32_t op = w[i] & 0xffff, n = w[i] >> 16;
        if (op == 61 && n >= 4 && w[i + 3] == V) { if (IT && IT != w[i + 1]) goto none; IT = w[i + 1]; nld++; continue; }
        if (op == 62 || op == 63 || op == 64 || op == 65 || op == 66 || op == 67 || op == 68 || op == 57 || op == 83 || op == 169 || op == 245 || op == 60 || (op >= 227 && op <= 242) || (op >= 401 && op <= 403))
            for (uint32_t a = 1; a < n; a++) if (w[i + a] == V) goto none;   // the pointer stored to, chained, copied or handed on: left alone (other instructions' literals may hold any number)
    }
    if (!nld) goto none;
    {
        uint32_t *o = malloc((nw + 8 * (size_t)nld + 4) * 4); if (!o) die("[vk] memory"); size_t at = 5; uint32_t next = ids;
        memcpy(o, w, 20);
        for (size_t i = 5; i < nw; i += w[i] >> 16) {
            uint32_t op = w[i] & 0xffff, n = w[i] >> 16;
            if (!others && op == 17 && w[i + 1] == 4427) continue;   // OpCapability DrawParameters
            if (!others && op == 10 && n >= 2 && !strcmp((const char *)(w + i + 1), "SPV_KHR_shader_draw_parameters")) continue;
            if ((op == 71 || op == 5) && w[i + 1] == V) continue;   // its decorations and name
            if (op == 59 && w[i + 2] == V) continue;
            if (op == 15) {   // the interface without it
                size_t s = i + 3, sl = strnlen((const char *)(w + s), (n - 3) * 4), f = s + sl / 4 + 1, h = at;
                for (size_t q = i; q < f; q++) o[at++] = w[q];
                for (size_t q = f; q < i + n; q++) if (w[q] != V) o[at++] = w[q];
                o[h] = (uint32_t)(at - h) << 16 | 15; continue;
            }
            if (op == 61 && n >= 4 && w[i + 3] == V) {
                uint32_t p = next++, f = next++, ac[7] = {7u << 16 | 65, PT, p, B, ix[0], ix[1], ix[2]}, ld[4] = {4u << 16 | 61, FT, f, p}, bc[4] = {4u << 16 | 124, IT, w[i + 2], f};
                memcpy(o + at, ac, 28); at += 7; memcpy(o + at, ld, 16); at += 4; memcpy(o + at, bc, 16); at += 4; continue;
            }
            memcpy(o + at, w + i, n * 4); at += n;
        }
        o[3] = next; free(cv); free(pto); free(isc); free(uni); *nw_ = at; g_binst_vs++; return o;
    }
none:
    free(cv); free(pto); free(isc); free(uni); return NULL;
}
