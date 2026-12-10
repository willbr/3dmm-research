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

    typedef enum MMNickFixupMode
    {
        MM_NICK_FIXUP_NO_RESIDUAL,
        MM_NICK_FIXUP_XOR,
        MM_NICK_FIXUP_ADD
    } MMNickFixupMode;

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
