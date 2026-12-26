#pragma once
#include <stdint.h>
typedef uint32_t CC_LONG;
#define CC_SHA256_DIGEST_LENGTH 32
typedef struct { uint32_t h[8]; uint64_t n; uint8_t b[64]; } CC_SHA256_CTX;
int CC_SHA256_Init(CC_SHA256_CTX *c); int CC_SHA256_Update(CC_SHA256_CTX *c, const void *d, CC_LONG n); int CC_SHA256_Final(unsigned char *out, CC_SHA256_CTX *c); unsigned char *CC_SHA256(const void *d, CC_LONG n, unsigned char *out);
