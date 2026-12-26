// The shader library vk_shaders.py writes and nvn_vk.c reads (little endian): vks_head, then the entries by key, then per shader its bindings, its c1 segment and its SPIR-V (zlib).
#pragma once
#include <stdint.h>
#define VKS_MAGIC 0x31534b56u   // "VKS1"
enum { VKS_VS, VKS_PS, VKS_GS, VKS_CS };
enum { VKS_UBO = 1, VKS_C0, VKS_C1, VKS_C2, VKS_PUSH,       // uniform slot reg; the driver's segments and the push constants, which the host fills
       VKS_SSBO, VKS_UBO_PTR, VKS_SSBO_UBO, VKS_SSBO_PUSH,  // storage buffer slot reg; uniform slot reg read as a storage buffer; a buffer whose address lies in uniform slot reg / the push constants at off[0]
       VKS_GMAP, VKS_GLOG,                                  // the table of memory blocks for raw addresses, and its write log (dmsh_abi.h DMSH_GMEM_MAP_*)
       VKS_TEX, VKS_TBUF, VKS_IMG, VKS_IBUF,                // sampled image with its sampler, uniform texel buffer, storage image, storage texel buffer
       VKS_SUPPORT,                                         // the translator's own constants (Ryujinx.Graphics.Shader/SupportBuffer.cs), the same for every draw
       VKS_TEXQ };                                          // the sizes of all registered textures (dmsh_abi.h DMSH_TEX_QUERY_*)
enum { VKS_2D, VKS_2DA, VKS_3D, VKS_CUBE, VKS_CUBEA, VKS_BUF, VKS_2DMS, VKS_1D, VKS_1DA };
enum { VKS_WRITTEN = 1, VKS_SHADOW = 2 }; enum { VKS_BUF_SLOTS = 8 };   // a VKS_TBUF with pad = 1 + n: its first element, counted from its view's, is word n of the push constants (VKS_BUF_SLOTS + n for the pixel shader)
// A texture's handle is the word at byte off[0] of constant bank bank[0] (2 = the driver's handle table, 3 + n = uniform slot n), with, by its type ty: 0 nothing more, 1 ORed with the second
// word, 2 the second word << 20, 3 the constant off[1] << 20
typedef struct { uint16_t binding; uint8_t kind, flags, dim, ty, bank[2], reg, pad; uint16_t off[2]; uint16_t pad2; } vks_bind;
_Static_assert(sizeof(vks_bind) == 16, "vks_bind");
// pool: the dynamically indexed arrays it reads, a bit per binding of set 2 (VKS_P_*). attrs / outs: vertex inputs and colour outputs it declares, by location, all of them floats
typedef struct { uint64_t key; uint32_t refl, code, code_z, code_n; uint8_t stage, nb; uint16_t c1; uint32_t pool, attrs, outs, pad; } vks_ent;
_Static_assert(sizeof(vks_ent) == 44 || sizeof(vks_ent) == 48, "vks_ent");
typedef struct { uint32_t magic, n, sb_align, pad; } vks_head;
enum { VKS_P_SAMP = 7, VKS_P_IMG = 8, VKS_P_IBUF = 11, VKS_P_LEAD = 12, VKS_P_BIAS = 13, VKS_P_WHOLE = 14, VKS_P_N = 15 };   // 14: as 11, of integers (atomics), where 11's views are floats (vk_shaders.py images).   // set 2: bindings 0-6 sampled images by dim, 7 samplers, 8-11 storage images 2D, 2D array, 3D, buffer (5 and 11 are texel buffers), 12 texel buffers whose view starts up to 63 bytes early, 13 a storage buffer: by ID, the elements between
