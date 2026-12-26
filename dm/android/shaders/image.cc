// What Art.cs leaves to C: block compressed textures (bcdec) and JPEG (stb_image_write), both from dm/third_party. On a PC a library of its own, on Android part of libp3rshaders.so.
#include <stdint.h>
#include <stdio.h>
#include <cmath>
#include <string.h>
#define BCDEC_STATIC
#define BCDEC_IMPLEMENTATION
#include "../../third_party/bcdec/bcdec.h"
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "../../third_party/flip/tool/stb_image_write.h"
#ifdef _WIN32
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("hidden")))
#endif
// kind 1, 3, 4, 7 = BC1, BC3, BC4, BC7; the blocks in rows; out: w x h RGBA
API void p3rimage_blocks(int kind, const uint8_t *in, int w, int h, uint8_t *out) {
    int size = kind == 1 || kind == 4 ? 8 : 16; uint8_t b[64], g[16];
    for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 4, in += size) {
        if (kind == 1) bcdec_bc1(in, b, 16); else if (kind == 3) bcdec_bc3(in, b, 16); else if (kind == 7) bcdec_bc7(in, b, 16);
        else { bcdec_bc4(in, g, 4); for (int i = 0; i < 16; i++) b[4 * i] = b[4 * i + 1] = b[4 * i + 2] = g[i], b[4 * i + 3] = 255; }
        int n = w - x < 4 ? w - x : 4; for (int j = 0; j < 4 && y + j < h; j++) memcpy(out + 4 * ((size_t)(y + j) * w + x), b + 16 * j, 4 * (size_t)n);
    }
}
typedef struct { uint8_t *p; int n, cap; } sink;
static void put(void *c, void *d, int n) { sink *s = (sink *)c; if (n <= s->cap - s->n) memcpy(s->p + s->n, d, (size_t)n); s->n += n; }
API int p3rimage_jpeg(const uint8_t *rgba, int w, int h, int quality, uint8_t *out, int cap) { sink s = {out, 0, cap}; return stbi_write_jpg_to_func(put, &s, w, h, 4, rgba, quality) && s.n <= cap ? s.n : -1; }   // the size, -1: no room
