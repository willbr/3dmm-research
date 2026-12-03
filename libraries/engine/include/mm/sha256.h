/* Licensed under the MIT License. */
#ifndef MM_SHA256_H
#define MM_SHA256_H
#include "types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_SHA256_TEXT_BYTES = 65 };
typedef struct MMSha256
{
    MMU32 state[8];
    unsigned char block[64];
    size_t used;
    MMU32 bytes_low, bytes_high;
} MMSha256;

void mm_sha256_init(MMSha256 *hash);
void mm_sha256_update(MMSha256 *hash, const void *data, size_t size);
/* Read the current digest as lowercase hex, leaving the stream state intact. */
void mm_sha256_digest(const MMSha256 *hash, char output[MM_SHA256_TEXT_BYTES]);
/* Validate a span of lowercase hex digits. Size excludes any terminator. */
int mm_sha256_text_valid(const char *text, size_t size);
/* Compare against a NUL-terminated lowercase digest. */
int mm_sha256_matches(const void *data, size_t size, const char expected[MM_SHA256_TEXT_BYTES]);

#ifdef __cplusplus
}
#endif
#endif
