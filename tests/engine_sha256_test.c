/* Licensed under the MIT License. */
#include "mm/sha256.h"
#include <assert.h>
#include <string.h>

int main(void)
{
    static const char input[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    static const char prefix[] = "aa353e009edbaebfc6e494c8d847696896cb8b398e0173a4b5c1b636292d87c7";
    static const char expected[] = "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1";
    static const char empty[] = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
    char digest[MM_SHA256_TEXT_BYTES];
    MMSha256 hash;

    mm_sha256_init(&hash);
    mm_sha256_update(&hash, input, 55);
    mm_sha256_digest(&hash, digest);
    assert(strcmp(digest, prefix) == 0);
    mm_sha256_update(&hash, NULL, 0);
    mm_sha256_update(&hash, input + 55, 1);
    mm_sha256_digest(&hash, digest);
    assert(strcmp(digest, expected) == 0);
    assert(mm_sha256_matches(input, sizeof(input) - 1, expected));
    assert(!mm_sha256_matches(input, sizeof(input) - 1, prefix));
    assert(mm_sha256_matches(NULL, 0, empty));

    assert(mm_sha256_text_valid(digest, strlen(digest)));
    assert(!mm_sha256_text_valid(digest, sizeof(digest)));
    digest[63] = 'A';
    assert(!mm_sha256_text_valid(digest, 64));
    digest[63] = '\0';
    assert(!mm_sha256_text_valid(digest, 64));
    assert(!mm_sha256_matches(input, sizeof(input) - 1, digest));
    return 0;
}
