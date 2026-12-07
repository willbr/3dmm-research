/* Studio 3D text easel policy converted from esl.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_text_easel.h"
#include "mm/font_resource.h"
#include "mm/material_resource.h"
#include "mm/text_generation.h"

static const MMU32 thumbnail_types[] = {0x54465448UL, 0x54535448UL, 0x4d545448UL};

enum { NO_SELECTION = -1, KEEP_SHAPE = -1 };

int mm_studio_text_popup(MMStudioTextChoice choice, MMI32 source, const MMStudioTextPreviewServices *s)
{
    MMStudioTextStyle style;
    MMU32 material;
    MMI32 selection = NO_SELECTION;
    int status;
    if (choice < MM_STUDIO_TEXT_PICK_FONT || choice > MM_STUDIO_TEXT_PICK_MATERIAL)
        return 0;
    if (choice == MM_STUDIO_TEXT_PICK_MATERIAL)
    {
        status = s->material_number(s->context, &material);
        if (status > 0)
            selection = (MMI32)material;
    }
    else
    {
        status = s->read(s->context, &style);
        if (status <= 0)
            return status;
        if (choice == MM_STUDIO_TEXT_PICK_FONT)
        {
            source = style.font.sid;
            selection = (MMI32)style.font.number;
        }
        else
            selection = style.shape;
    }
    return status < 0 ? status : s->popup(s->context, choice, thumbnail_types[choice], source, selection);
}

static int apply_asset(MMStudioTextChoice choice, const MMTag *tag, MMI32 shape,
                       const MMStudioTextPreviewServices *s)
{
    int status = s->cache(s->context, tag);
    if (status <= 0)
        return status;
    if (choice == MM_STUDIO_TEXT_PICK_FONT)
        return s->change(s->context, NULL, shape, tag);
    return s->material(s->context, tag);
}

int mm_studio_text_choose(MMStudioTextChoice choice, MMU32 number, MMI32 source, const MMStudioTextPreviewServices *s)
{
    MMStudioTextStyle current;
    MMTag tag = {0};
    int status;
    if (choice < MM_STUDIO_TEXT_PICK_FONT || choice > MM_STUDIO_TEXT_PICK_MATERIAL)
        return 0;
    if (choice != MM_STUDIO_TEXT_PICK_MATERIAL)
    {
        status = s->read(s->context, &current);
        if (status <= 0)
            return status;
    }
    if (choice == MM_STUDIO_TEXT_PICK_SHAPE)
        return current.shape == (MMI32)number ? 1 : s->change(s->context, NULL, (MMI32)number, NULL);
    tag.sid = source;
    tag.number = number;
    tag.type = choice == MM_STUDIO_TEXT_PICK_FONT ? MM_FONT_TYPE : MM_MATERIAL_CHUNK;
    if (choice == MM_STUDIO_TEXT_PICK_FONT && mm_tag_compare(&current.font, &tag, s->tags) == 0)
        return 1;
    return apply_asset(choice, &tag, KEEP_SHAPE, s);
}

int mm_studio_text_rename(const MMStringValue *name, const MMStudioTextPreviewServices *s)
{
    return s->change(s->context, name, KEEP_SHAPE, NULL);
}

static int random_asset(MMStudioTextChoice choice, MMI32 shape, const MMStudioTextPreviewServices *s)
{
    MMTag tag;
    MMI32 count, index;
    int status = s->catalog(s->context, choice, thumbnail_types[choice], &count);
    if (status <= 0 || count <= 0)
        return status;
    status = s->draw(s->context, choice, count, &index);
    if (status > 0)
        status = s->asset(s->context, choice, index, &tag);
    return status <= 0 ? status : apply_asset(choice, &tag, shape, s);
}

int mm_studio_text_shuffle(const MMStudioTextPreviewServices *s)
{
    MMI32 shape;
    int cleanup, status = s->busy(s->context, 1);
    if (status <= 0)
        return status;
    status = s->draw(s->context, MM_STUDIO_TEXT_PICK_SHAPE, MM_TEXT_SHAPE_COUNT, &shape);
    if (status > 0)
    {
        status = random_asset(MM_STUDIO_TEXT_PICK_FONT, shape, s);
        if (status >= 0)
            status = random_asset(MM_STUDIO_TEXT_PICK_MATERIAL, KEEP_SHAPE, s);
    }
    cleanup = s->busy(s->context, 0);
    return status < 0 ? status : cleanup;
}

static unsigned name_unit(const MMStringValue *name, unsigned index)
{
    if (name->unit == 1)
        return ((const unsigned char *)name->buffer)[index];
    return ((const unsigned short *)name->buffer)[index];
}

static int blank_name(const MMStringValue *name)
{
    unsigned index, length = name_unit(name, 0);
    for (index = 1; index <= length; ++index)
        if (name_unit(name, index) != ' ')
            return 0;
    return 1;
}

static int same_style(const MMStudioTextEditRequest *request, const MMTagServices *tags)
{
    const MMStudioTextStyle *a = &request->original, *b = &request->draft;
    return a->shape == b->shape && a->name.unit == b->name.unit &&
           mm_string_value_equal(&a->name, (const unsigned char *)b->name.buffer + b->name.unit,
                                 (MMI32)name_unit(&b->name, 0)) &&
           mm_tag_compare(&a->font, &b->font, tags) == 0;
}

#define EDIT(action) s->effect(s->context, MM_STUDIO_TEXT_##action, request)

static int insert_text(MMStudioTextEditRequest *request, const MMStudioTextEditServices *s)
{
    int status = EDIT(INSERT);
    if (status > 0)
        status = EDIT(COUNT_COSTUMES);
    if (status <= 0)
        return status;
    for (request->body_set = 0; request->body_set < request->costumes; ++request->body_set)
    {
        status = EDIT(SET_COSTUME);
        if (status <= 0)
            return status;
    }
    return EDIT(PLACE);
}

int mm_studio_text_accept(void *actor, const MMStudioTextEditServices *s)
{
    MMStudioTextEditRequest edit = {0};
    MMStudioTextEditRequest *request = &edit;
    int status;
    request->actor = actor;
    status = actor ? EDIT(READ_ACTOR) : 1;
    if (status > 0)
        status = EDIT(READ_PREVIEW);
    if (status > 0)
    {
        if (!actor && blank_name(&request->draft.name))
            return EDIT(CLOSING);
        if (actor)
            status = same_style(request, s->tags) ? EDIT(COSTUMES_ONLY) : EDIT(REPLACE);
        else
            status = insert_text(request, s);
    }
    if (status == 0)
    {
        status = EDIT(EDIT_ERROR);
        return status < 0 ? status : 0;
    }
    if (status < 0)
        return status;
    request->accepted = 1;
    status = EDIT(CLOSING);
    return status > 0 ? EDIT(SELECT) : status;
}
#undef EDIT
