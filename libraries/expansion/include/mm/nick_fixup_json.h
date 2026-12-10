/* Licensed under the MIT License. */
#ifndef MM_NICK_FIXUP_JSON_H
#define MM_NICK_FIXUP_JSON_H
#include "nick_fixup_manifest.h"
#include "nick_fixup_zip.h"
#include "nick_sources.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define MM_NICK_FIXUP_MAX_MANIFEST_BYTES (8UL * 1024 * 1024)

    typedef enum MMNickFixupResult
    {
        MM_NICK_FIXUP_OK,
        MM_NICK_FIXUP_MEMORY,
        MM_NICK_FIXUP_JSON_ERROR,
        MM_NICK_FIXUP_FIELD_ERROR,
        MM_NICK_FIXUP_HEADER_ERROR,
        MM_NICK_FIXUP_SOURCES_ERROR,
        MM_NICK_FIXUP_IMAGE_ERROR,
        MM_NICK_FIXUP_RESIDUAL_ERROR,
        MM_NICK_FIXUP_MEMBERS_ERROR
    } MMNickFixupResult;

    typedef struct MMNickFixupFieldError
    {
        const char *missing_key;
        const char *object_type;
        const char *name_type;
    } MMNickFixupFieldError;

    /* Checks the header, verifies the disc inputs, then admits image rows and
     * their ZIP members. Only a complete plan is returned. Field diagnostics
     * refer to static strings. */
    MMNickFixupResult mm_nick_fixup_read_json(const void *bytes, size_t length, const MMNickSourceBytes *,
                                              MMNickFixupZip *, MMNickFixupPlan **, MMNickFixupFieldError *);

#ifdef __cplusplus
}
#endif
#endif
