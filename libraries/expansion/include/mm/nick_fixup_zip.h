/* Licensed under the MIT License. */
#ifndef MM_NICK_FIXUP_ZIP_H
#define MM_NICK_FIXUP_ZIP_H
#include "mm/types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define MM_NICK_FIXUP_MAX_ARCHIVE_BYTES (128UL * 1024 * 1024)

    typedef struct MMNickFixupZip MMNickFixupZip;

    typedef enum MMNickFixupZipResult
    {
        MM_NICK_ZIP_OK,
        MM_NICK_ZIP_MEMORY,
        MM_NICK_ZIP_INPUT_LIMIT,
        MM_NICK_ZIP_INVALID,
        MM_NICK_ZIP_ENTRY_LIMIT,
        MM_NICK_ZIP_BAD_ENTRY,
        MM_NICK_ZIP_MISSING,
        MM_NICK_ZIP_MEMBER_LIMIT,
        MM_NICK_ZIP_BUFFER,
        MM_NICK_ZIP_DAMAGED
    } MMNickFixupZipResult;

    /* The immutable archive bytes outlive the reader. The output is only
     * assigned on success. Names are indexed exactly as stored. */
    MMNickFixupZipResult mm_nick_fixup_zip_open(const void *bytes, size_t count, MMNickFixupZip **);
    void mm_nick_fixup_zip_close(MMNickFixupZip *);
    size_t mm_nick_fixup_zip_count(const MMNickFixupZip *);
    int mm_nick_fixup_zip_contains(const MMNickFixupZip *, const char *name);

    /* Only call the buffer provider for an admitted member within the limit.
     * It makes size writable bytes available through extraction, which may
     * partially fill them on failure. Only use the bytes on success. */
    typedef int (*MMNickZipBuffer)(void *, size_t size, void **bytes);
    MMNickFixupZipResult mm_nick_fixup_zip_read(MMNickFixupZip *, const char *name, MMU32 limit, MMNickZipBuffer,
                                                void *);

#ifdef __cplusplus
}
#endif
#endif
