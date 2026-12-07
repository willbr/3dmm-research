/* Studio label layout converted from tgob.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_text_control.h"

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
