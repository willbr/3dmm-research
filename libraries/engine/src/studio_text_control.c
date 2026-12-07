/* Studio label layout converted from tgob.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_text_control.h"
#include "mm/graphics_tree.h"

int mm_studio_text_control_draw(const MMStringValue *source, const MMStringValue *scratch,
                               MMI32 width, MMI32 height, int horizontal, int vertical,
                               const MMStudioTextControlServices *s)
{
    static const unsigned char narrow_dots[] = {'.', '.'};
    static const unsigned short wide_dots[] = {'.', '.'};
    const void *dots = source->unit == 1 ? (const void *)narrow_dots : (const void *)wide_dots;
    MMStudioTextControlPlacement placement;
    MMI32 prefix, measured;
    int status;

    mm_string_value_copy(scratch, source->buffer);
    status = s->measure(s->context, scratch, &measured);
    if (status <= 0)
        return status;

    placement.y = vertical == MM_FONT_ALIGN_MIDDLE ? height / 2 : 0;
    placement.vertical = vertical;
    if (measured < width)
    {
        placement.x = horizontal == MM_FONT_ALIGN_CENTER ? width / 2 : 0;
        placement.horizontal = horizontal;
        return s->draw(s->context, scratch, &placement);
    }

    placement.x = 0;
    placement.horizontal = MM_FONT_ALIGN_LEFT;
    for (prefix = mm_string_value_count(scratch) - 1; prefix >= 0; --prefix)
    {
        mm_string_value_delete(scratch, prefix, 255);
        mm_string_value_append(scratch, dots, 2);
        status = s->measure(s->context, scratch, &measured);
        if (status <= 0)
            return status;
        if (measured < width)
            return s->draw(s->context, scratch, &placement);
    }
    return 0;
}

#define CREATE_CALL(operation) s->effect(s->context, MM_STUDIO_TEXT_CONTROL_##operation, &request)

int mm_studio_text_control_create(MMI32 parent, MMI32 control, MMI32 font_resource, int vertical,
                                 const MMStudioTextControlCreateServices *s)
{
    MMStudioTextControlCreateRequest request = {0};
    int status;

    request.parent = parent;
    request.control = control;
    request.font_resource = font_resource;
    request.font = MM_STUDIO_TEXT_NO_FONT;
    request.horizontal = MM_FONT_ALIGN_CENTER;
    request.vertical = vertical;
    request.relative.right = request.relative.bottom = MM_GRAPHICS_RELATIVE_ONE;
    status = CREATE_CALL(FIND_PARENT);
    if (status > 0 && control == MM_STUDIO_TEXT_AUTO_CONTROL_ID)
        status = CREATE_CALL(ASSIGN_ID);
    if (status > 0)
        status = CREATE_CALL(ALLOCATE);
    if (status <= 0)
        return status;

    status = CREATE_CALL(DEFAULT_FONT);
    if (status > 0 && font_resource != MM_STUDIO_TEXT_NO_FONT_RESOURCE)
    {
        MMI32 default_font = request.font;
        request.font = MM_STUDIO_TEXT_NO_FONT;
        status = CREATE_CALL(NAMED_FONT);
        if (status == 0 || request.font == MM_STUDIO_TEXT_NO_FONT)
            request.font = default_font;
        if (status == 0)
            status = 1;
    }
    if (status > 0)
        status = CREATE_CALL(APPLY_STYLE);
    if (status <= 0)
    {
        int discarded = CREATE_CALL(DISCARD);
        if (status == 0 && discarded < 0)
            return discarded;
    }
    return status;
}

#undef CREATE_CALL

int mm_studio_text_resolve_font(int report_missing, MMI32 *font, const MMStudioTextFontServices *s)
{
    int status;
    *font = MM_STUDIO_TEXT_NO_FONT;
    status = s->effect(s->context, MM_STUDIO_TEXT_FONT_FIND, font);
    if (status != 0)
        return status;
    *font = MM_STUDIO_TEXT_NO_FONT;
    if (report_missing)
    {
        status = s->effect(s->context, MM_STUDIO_TEXT_FONT_REPORT_MISSING, font);
        if (status < 0)
            return status;
    }
    status = s->effect(s->context, MM_STUDIO_TEXT_FONT_MAP, font);
    return status < 0 ? status : 0;
}
