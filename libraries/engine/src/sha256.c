/* Licensed under the MIT License. */
#include "mm/sha256.h"
#include <string.h>

static const MMU32 round_constants[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};

static MMU32 rotate_right(MMU32 word, unsigned bits)
{
    return (word >> bits) | (word << (32 - bits));
}

static void compress(MMSha256 *hash)
{
    MMU32 words[64];
    MMU32 a = hash->state[0], b = hash->state[1], c = hash->state[2], d = hash->state[3];
    MMU32 e = hash->state[4], f = hash->state[5], g = hash->state[6], h = hash->state[7];
    unsigned i;

    for (i = 0; i < 16; ++i)
    {
        const unsigned char *bytes = hash->block + 4 * i;
        words[i] = ((MMU32)bytes[0] << 24) | ((MMU32)bytes[1] << 16) | ((MMU32)bytes[2] << 8) | bytes[3];
    }
    for (i = 16; i < 64; ++i)
    {
        MMU32 x = words[i - 15], y = words[i - 2];
        MMU32 sigma0 = rotate_right(x, 7) ^ rotate_right(x, 18) ^ (x >> 3);
        MMU32 sigma1 = rotate_right(y, 17) ^ rotate_right(y, 19) ^ (y >> 10);
        words[i] = words[i - 16] + sigma0 + words[i - 7] + sigma1;
    }
    for (i = 0; i < 64; ++i)
    {
        MMU32 sigma0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        MMU32 sigma1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        MMU32 choose = (e & f) ^ (~e & g);
        MMU32 majority = (a & b) ^ (a & c) ^ (b & c);
        MMU32 t1 = h + sigma1 + choose + round_constants[i] + words[i];
        MMU32 t2 = sigma0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    hash->state[0] += a;
    hash->state[1] += b;
    hash->state[2] += c;
    hash->state[3] += d;
    hash->state[4] += e;
    hash->state[5] += f;
    hash->state[6] += g;
    hash->state[7] += h;
}

void mm_sha256_init(MMSha256 *hash)
{
    static const MMU32 initial_state[8] = {0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
                                         0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};

    memset(hash, 0, sizeof(*hash));
    memcpy(hash->state, initial_state, sizeof(initial_state));
}

void mm_sha256_update(MMSha256 *hash, const void *data, size_t size)
{
    const unsigned char *bytes = (const unsigned char *)data;

    while (size != 0)
    {
        size_t available = sizeof(hash->block) - hash->used;
        size_t take = size < available ? size : available;
        memcpy(hash->block + hash->used, bytes, take);
        hash->used += take;
        hash->bytes_low += (MMU32)take;
        hash->bytes_high += hash->bytes_low < (MMU32)take;
        if (hash->used == sizeof(hash->block))
        {
            compress(hash);
            hash->used = 0;
        }
        bytes += take;
        size -= take;
    }
}

void mm_sha256_digest(const MMSha256 *hash, char output[MM_SHA256_TEXT_BYTES])
{
    static const char hex[] = "0123456789abcdef";
    MMSha256 final = *hash;
    unsigned char tail[128] = {0x80};
    size_t padding = final.used < 56 ? 56 - final.used : 120 - final.used;
    MMU32 bits_high = (final.bytes_high << 3) | (final.bytes_low >> 29);
    MMU32 bits_low = final.bytes_low << 3;
    unsigned i, j;

    /* The final eight bytes encode the original bit count in big-endian order. */
    for (i = 0; i < 4; ++i)
    {
        tail[padding + i] = (unsigned char)(bits_high >> (24 - 8 * i));
        tail[padding + 4 + i] = (unsigned char)(bits_low >> (24 - 8 * i));
    }
    mm_sha256_update(&final, tail, padding + 8);

    for (i = 0; i < 8; ++i)
        for (j = 0; j < 8; ++j)
            output[8 * i + j] = hex[(final.state[i] >> (28 - 4 * j)) & 0xfU];
    output[MM_SHA256_TEXT_BYTES - 1] = '\0';
}

int mm_sha256_text_valid(const char *text, size_t size)
{
    size_t i;

    if (!text || size != MM_SHA256_TEXT_BYTES - 1)
        return 0;
    for (i = 0; i < size; ++i)
    {
        char digit = text[i];
        if ((digit < '0' || digit > '9') && (digit < 'a' || digit > 'f'))
            return 0;
    }
    return 1;
}

int mm_sha256_matches(const void *data, size_t size, const char expected[MM_SHA256_TEXT_BYTES])
{
    MMSha256 hash;
    char digest[MM_SHA256_TEXT_BYTES];

    if (!expected)
        return 0;
    mm_sha256_init(&hash);
    mm_sha256_update(&hash, data, size);
    mm_sha256_digest(&hash, digest);
    return strncmp(digest, expected, sizeof(digest)) == 0;
}
