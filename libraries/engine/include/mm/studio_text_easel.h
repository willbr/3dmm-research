#ifndef MM_ENGINE_STUDIO_TEXT_EASEL_H
#define MM_ENGINE_STUDIO_TEXT_EASEL_H

#include "string_value.h"
#include "tag.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_STUDIO_TEXT_FONT_THUMBNAIL = 0x54465448 };

typedef enum MMStudioTextChoice
{
    MM_STUDIO_TEXT_PICK_NO_CHOICE = -1, MM_STUDIO_TEXT_PICK_FONT, MM_STUDIO_TEXT_PICK_SHAPE, MM_STUDIO_TEXT_PICK_MATERIAL
} MMStudioTextChoice;

typedef struct MMStudioTextStyle
{
    MMStringValue name;
    MMTag font;
    MMI32 shape;
} MMStudioTextStyle;

typedef struct MMStudioTextPreviewServices
{
    void *context;
    const MMTagServices *tags;
    int (*read)(void *, MMStudioTextStyle *);
    int (*material_number)(void *, MMU32 *);
    int (*popup)(void *, MMStudioTextChoice, MMU32 thumbnail_type, MMI32 source, MMI32 selection);
    int (*cache)(void *, const MMTag *);
    int (*change)(void *, const MMStringValue *, MMI32 shape, const MMTag *font);
    int (*material)(void *, const MMTag *);
    int (*busy)(void *, int);
    int (*catalog)(void *, MMStudioTextChoice, MMU32 thumbnail_type, MMI32 *count);
    int (*draw)(void *, MMStudioTextChoice, MMI32 count, MMI32 *index);
    int (*asset)(void *, MMStudioTextChoice, MMI32 index, MMTag *);
} MMStudioTextPreviewServices;

typedef enum MMStudioTextEditEffect
{
    MM_STUDIO_TEXT_READ_ACTOR, MM_STUDIO_TEXT_READ_PREVIEW, MM_STUDIO_TEXT_INSERT,
    MM_STUDIO_TEXT_COUNT_COSTUMES, MM_STUDIO_TEXT_SET_COSTUME, MM_STUDIO_TEXT_PLACE,
    MM_STUDIO_TEXT_COSTUMES_ONLY, MM_STUDIO_TEXT_REPLACE, MM_STUDIO_TEXT_CLOSING,
    MM_STUDIO_TEXT_SELECT, MM_STUDIO_TEXT_EDIT_ERROR
} MMStudioTextEditEffect;

typedef struct MMStudioTextEditRequest
{
    void *actor;
    MMStudioTextStyle draft, original;
    MMI32 costumes, body_set;
    int accepted;
} MMStudioTextEditRequest;

typedef struct MMStudioTextEditServices
{
    void *context;
    const MMTagServices *tags;
    int (*effect)(void *, MMStudioTextEditEffect, MMStudioTextEditRequest *);
} MMStudioTextEditServices;

/* Callbacks return positive on success, zero on ordinary refusal, and
 * negative on fatal error. Text, tags, and actors are borrowed synchronously.
 * INSERT publishes the new actor, and SELECT checks it is still in the scene.
 * A missing preview material or empty random catalog is an ordinary result. */
int mm_studio_text_popup(MMStudioTextChoice, MMI32 product_source, const MMStudioTextPreviewServices *);
int mm_studio_text_choose(MMStudioTextChoice, MMU32 number, MMI32 source, const MMStudioTextPreviewServices *);
int mm_studio_text_rename(const MMStringValue *, const MMStudioTextPreviewServices *);
int mm_studio_text_shuffle(const MMStudioTextPreviewServices *);
int mm_studio_text_accept(void *actor, const MMStudioTextEditServices *);

#ifdef __cplusplus
}
#endif
#endif
