/* Licensed under the MIT License. */
#ifndef MM_NICK_SOURCES_H
#define MM_NICK_SOURCES_H
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

    enum
    {
        MM_NICK_ARCHIVE_COUNT = 10,
        MM_NICK_PALETTE_INPUT = MM_NICK_ARCHIVE_COUNT,
        MM_NICK_BASE_INPUT,
        MM_NICK_INPUT_COUNT
    };

    typedef struct MMNickInput
    {
        const char *directory, *leaf, *key;
    } MMNickInput;

    typedef struct MMNickSourceBytes
    {
        const void *data;
        size_t size;
    } MMNickSourceBytes;

    typedef struct MMNickSourceDigest
    {
        const char *key, *digest;
        size_t key_length, digest_length;
    } MMNickSourceDigest;

    /* Static names for an index below MM_NICK_INPUT_COUNT. Disc inputs precede
     * the base game input. key is the name stored in the fixup manifest. */
    MMNickInput mm_nick_input(size_t index);
    /* Static output name for an index below MM_NICK_ARCHIVE_COUNT. */
    const char *mm_nick_output_name(size_t index);

    /* Borrowed source bytes in catalogue order and manifest rows in any order.
     * Requires one exact key and one lowercase SHA-256 digest for every source. */
    int mm_nick_verify_sources(const MMNickSourceBytes sources[MM_NICK_INPUT_COUNT], const MMNickSourceDigest *manifest,
                               size_t count);

#ifdef __cplusplus
}
#endif
#endif
