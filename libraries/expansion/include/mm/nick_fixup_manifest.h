/* Licensed under the MIT License. */
#ifndef MM_NICK_FIXUP_MANIFEST_H
#define MM_NICK_FIXUP_MANIFEST_H
#include "mm/sha256.h"

#ifdef __cplusplus
extern "C"
{
#endif

    enum
    {
        MM_NICK_IMAGE_NAME_BYTES = 24,
        MM_NICK_ZIP_NAME_BYTES = 31,
        MM_NICK_FIXUP_MAX_IMAGES = 20000
    };

    typedef enum MMNickFixupField
    {
        MM_NICK_FIXUP_SCHEMA,
        MM_NICK_FIXUP_RULES,
        MM_NICK_FIXUP_STATE_DIGEST,
        MM_NICK_FIXUP_NAME,
        MM_NICK_FIXUP_IMAGE_DIGEST,
        MM_NICK_FIXUP_MODE,
        MM_NICK_FIXUP_SOURCE_DIGEST,
        MM_NICK_FIXUP_DELTA_DIGEST
    } MMNickFixupField;

    typedef enum MMNickFixupResult
    {
        MM_NICK_FIXUP_OK,
        MM_NICK_FIXUP_HOST_ERROR,
        MM_NICK_FIXUP_MEMORY,
        MM_NICK_FIXUP_HEADER_ERROR,
        MM_NICK_FIXUP_IMAGE_ERROR,
        MM_NICK_FIXUP_RESIDUAL_ERROR,
        MM_NICK_FIXUP_MEMBERS_ERROR
    } MMNickFixupResult;

    typedef enum MMNickFixupMode
    {
        MM_NICK_FIXUP_NO_RESIDUAL,
        MM_NICK_FIXUP_XOR,
        MM_NICK_FIXUP_ADD
    } MMNickFixupMode;

    typedef struct MMNickFixupText
    {
        const char *text;
        size_t length;
    } MMNickFixupText;

    typedef struct MMNickFixupImage
    {
        char name[MM_NICK_IMAGE_NAME_BYTES];
        MMU32 size;
        MMNickFixupMode mode;
        char digest[MM_SHA256_TEXT_BYTES];
        char source_digest[MM_SHA256_TEXT_BYTES];
        char delta_digest[MM_SHA256_TEXT_BYTES];
    } MMNickFixupImage;

    typedef struct MMNickFixupPlan MMNickFixupPlan;

    typedef struct MMNickFixupFields
    {
        void *context;
        /* Return 1 for a value, 0 for an invalid type, or -1 for a host error.
         * For MODE, return 0 only if absent, or 1 with a null span for an
         * invalid type. Text spans remain valid through the current phase. */
        int (*text)(void *, size_t index, MMNickFixupField, MMNickFixupText *);
        int (*image_count)(void *, size_t *);
        /* Report unsigned lengths above MMU32 range as the maximum MMU32. */
        int (*image_size)(void *, size_t index, MMU32 *);
    } MMNickFixupFields;

    /* Open validates the header before source verification. Read once after
     * verifying the sources. ZIP member names must already be unique. Discard
     * the plan on failure. */
    MMNickFixupResult mm_nick_fixup_plan_open(const MMNickFixupFields *, MMNickFixupPlan **);
    MMNickFixupResult mm_nick_fixup_plan_read(MMNickFixupPlan *, const MMNickFixupFields *, size_t zip_count,
                                              int (*has_member)(void *, const char *), void *zip);
    void mm_nick_fixup_plan_destroy(MMNickFixupPlan *);

    const char *mm_nick_fixup_state_digest(const MMNickFixupPlan *);
    size_t mm_nick_fixup_image_count(const MMNickFixupPlan *);
    const MMNickFixupImage *mm_nick_fixup_image_at(const MMNickFixupPlan *, size_t index);
    int mm_nick_fixup_has_image(const MMNickFixupPlan *, const char *name);
    void mm_nick_fixup_member_name(const MMNickFixupImage *, char name[MM_NICK_ZIP_NAME_BYTES]);

#ifdef __cplusplus
}
#endif
#endif
