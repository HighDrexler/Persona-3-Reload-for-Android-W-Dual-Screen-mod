// BC textures for a GPU that cannot read them (Mali, PowerVR): BC1, 2, 3 and 7 as ASTC 4x4, or as RGBA8 where there is no ASTC either; BC4 as R8, BC5 as RG8, BC6H as RGBA16F. f: NVN's format, 0x41 to 0x50
#pragma once
#include <stddef.h>
#include <stdint.h>
extern int bcx_astc;
int bcx_bc(int f);                                    // is it one of them
uint64_t bcx_size(int f, uint32_t w, uint32_t h);     // one slice of w x h texels, converted
void bcx_rows(int f, const uint8_t *src, size_t pitch, uint32_t w, uint32_t h, uint32_t y0, uint32_t y1, uint8_t *out);   // rows of blocks y0 to y1, src: the first of them, out: the slice
