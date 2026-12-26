// Apple's compression library, as far as nvn_capture.c names it: captures (DM_NVN_CAPTURE) are stored uncompressed here, and a compressed one from a Mac cannot be read
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int compression_algorithm;
#define COMPRESSION_LZFSE 0x801
static inline size_t compression_encode_buffer(uint8_t *d, size_t dn, const uint8_t *s, size_t sn, void *scratch, compression_algorithm a) { (void)d; (void)dn; (void)s; (void)sn; (void)scratch; (void)a; return 0; }
static inline size_t compression_decode_buffer(uint8_t *d, size_t dn, const uint8_t *s, size_t sn, void *scratch, compression_algorithm a) { (void)d; (void)dn; (void)s; (void)sn; (void)scratch; (void)a; return 0; }
