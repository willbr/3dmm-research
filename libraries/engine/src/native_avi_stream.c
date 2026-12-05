/* Native AVI stream policy converted from Kauai video_stream_win.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/native_avi_stream.h"
#include "mm/wide.h"
#include <stddef.h>

void mm_native_avi_close(MMNativeAviStream *avi, const MMNativeAviServices *s)
{
    static const MMNativeAviStream empty = {0};
    if (avi->drawing)
        s->close_drawing(avi->drawing);
    if (avi->decoder)
        s->close_decoder(avi->decoder);
    if (avi->stream)
        s->close_stream(avi->stream);
    if (avi->file)
        s->close_file(avi->file);
    *avi = empty;
}

int mm_native_avi_open(MMNativeAviStream *avi, const MMNativeAviServices *s, void *source)
{
    MMNativeAviStream next = {0};
    mm_native_avi_close(avi, s);
    if (!source || !(next.file = s->open_file(source)))
        return 0;
    next.stream = s->open_stream(next.file);
    if (!next.stream)
        goto fail;
    next.decoder = s->open_decoder(next.stream);
    if (!next.decoder || s->dimensions(next.file, &next.width, &next.height) <= 0)
        goto fail;
    next.frames = s->length(next.stream);
    next.start = s->first_sample(next.stream);
    if (next.frames < 0 || next.start < 0 || !(next.drawing = s->open_drawing(s->context)))
        goto fail;
    *avi = next;
    return 1;

fail:
    mm_native_avi_close(&next, s);
    return 0;
}

static int absolute_sample(const MMNativeAviStream *avi, MMI32 frame, MMI32 *sample)
{
    if (frame > 0x7fffffffL - avi->start)
        return 0;
    *sample = avi->start + frame;
    return 1;
}

MMI32 mm_native_avi_time_for_frame(const MMNativeAviStream *avi, const MMNativeAviServices *s, MMI32 frame)
{
    MMI32 sample;
    return avi->stream && absolute_sample(avi, frame, &sample) ? s->sample_to_time(avi->stream, sample) : -1;
}

MMI32 mm_native_avi_frame_for_time(const MMNativeAviStream *avi, const MMNativeAviServices *s, MMU32 time)
{
    MMI32 sample;
    if (!avi->stream)
        return -1;
    sample = s->time_to_sample(avi->stream, mm_signed_word(time));
    return mm_signed_word((MMU32)sample - (MMU32)avi->start);
}

void *mm_native_avi_frame(const MMNativeAviStream *avi, const MMNativeAviServices *s, MMI32 frame)
{
    MMI32 sample;
    if (!avi->decoder || frame < 0 || frame >= avi->frames || !absolute_sample(avi, frame, &sample))
        return NULL;
    return s->get_frame(avi->decoder, sample);
}
