/* Licensed under the MIT License. */
#ifndef MM_NICK_FIXUP_FIELDS_H
#define MM_NICK_FIXUP_FIELDS_H
#include "mm/nick_fixup_json.h"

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

typedef struct MMNickFixupText
{
    const char *text;
    size_t length;
} MMNickFixupText;

typedef struct MMNickFixupFields
{
    void *context;
    /* Return 1 for a value, 0 for an invalid type, or -1 for a diagnosed
     * field error. For MODE, 0 means absent and a null span means wrong type.
     * Text spans are borrowed until the next image row. */
    int (*text)(void *, size_t index, MMNickFixupField, MMNickFixupText *);
    int (*image_count)(void *, size_t *);
    int (*image_size)(void *, size_t index, MMU32 *);
} MMNickFixupFields;

MMNickFixupResult mm_nick_fixup_plan_open(const MMNickFixupFields *, MMNickFixupPlan **);
MMNickFixupResult mm_nick_fixup_plan_read(MMNickFixupPlan *, const MMNickFixupFields *, MMNickFixupZip *);

#endif
