#include "mm/preview_timeline.h"
#include "mm/preview_frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct TimelineText
{
    MMU32 offset, name_bytes;
} TimelineText;

typedef struct TimelineMarker
{
    TimelineText text;
    MMI32 frame, kind;
} TimelineMarker;

typedef struct TimelineSpan
{
    TimelineText text;
    MMPreviewSpan span;
} TimelineSpan;

typedef struct TimelineTrack
{
    MMCollectionStorage storage;
    MMArray rows;
    MMU32 text_bytes;
} TimelineTrack;

struct MMPreviewFrameTimeline
{
    TimelineTrack markers, spans;
};

typedef struct TimelineRead
{
    MMPreviewFrameTimeline *result;
    const struct MMPreviewSession *session;
    MMI32 object, last_action;
    unsigned text_unit;
    int has_name;
    char action_name[MM_STRING_UTF8_MAX];
    size_t action_bytes;
} TimelineRead;

static void init_track(TimelineTrack *track, MMU32 width)
{
    mm_storage_init(&track->storage, NULL);
    track->rows.storage = &track->storage;
    track->rows.width = width;
    track->rows.free_count = -1;
}

static void reset_track(TimelineTrack *track)
{
    track->rows.count = 0;
    track->text_bytes = 0;
}

static int save_row(TimelineTrack *track, void *row, TimelineText *text,
                    const char *name, size_t name_bytes, const char *detail, size_t detail_bytes)
{
    MMU32 end;
    unsigned char *destination;
    const size_t bytes = name_bytes + detail_bytes;
    if (bytes >= MM_STORAGE_LIMIT - track->text_bytes)
        return MM_PREVIEW_FRAME_TIMELINE_MEMORY;
    end = track->text_bytes + (MMU32)bytes;
    track->storage.min_grow[0] = track->storage.buffers[0].capacity / 2;
    track->storage.min_grow[1] = track->storage.buffers[1].capacity / 2;
    text->offset = track->text_bytes;
    text->name_bytes = (MMU32)name_bytes;
    if (mm_storage_ensure(&track->storage, 0, end, 0) != MM_STORAGE_OK ||
        mm_array_add(&track->rows, row, NULL) != MM_STORAGE_OK)
        return MM_PREVIEW_FRAME_TIMELINE_MEMORY;
    destination = track->storage.buffers[1].data + track->text_bytes;
    memcpy(destination, name, name_bytes);
    memcpy(destination + name_bytes, detail, detail_bytes);
    track->text_bytes = end;
    return 1;
}

static int name_action(TimelineRead *read, MMI32 action)
{
    int status;
    if (read->has_name && read->last_action == action)
        return 1;
    status = mm_preview_frame_actor_action_name(read->session, read->object, action, read->text_unit,
                                               read->action_name, &read->action_bytes);
    if (status < 0)
        return MM_PREVIEW_FRAME_TIMELINE_TEXT;
    if (!status)
        read->action_bytes = 0;
    read->has_name = 1;
    read->last_action = action;
    return 1;
}

static double scalar(MMI32 value)
{
    /* Display the same float-rounded 16.16 value as the BRender host. */
    const float native = (float)value / 65536.0f;
    return native;
}

static const char *marker_text(const MMPreviewMarker *marker, char detail[256])
{
    const MMI32 *v = marker->values;
    switch (marker->kind)
    {
    case MM_PREVIEW_MARK_ENTRANCE: return "Enter stage";
    case MM_PREVIEW_MARK_EXIT: return "Leave stage";
    case MM_PREVIEW_MARK_ROTATION: return v[0] ? "Rotate this frame" : "Rotate";
    case MM_PREVIEW_MARK_SCALE:
        sprintf(detail, "%.4gx", scalar(v[0]));
        return "Size";
    case MM_PREVIEW_MARK_STRETCH:
        sprintf(detail, "X %.4g, Y %.4g, Z %.4g", scalar(v[0]), scalar(v[1]), scalar(v[2]));
        return "Stretch";
    case MM_PREVIEW_MARK_MOVE:
    case MM_PREVIEW_MARK_PATH:
        sprintf(detail, "X %.4g, Y %.4g, Z %.4g", scalar(v[0]), scalar(v[1]), scalar(v[2]));
        return marker->kind == MM_PREVIEW_MARK_MOVE ? "Move path" : "Adjust path";
    case MM_PREVIEW_MARK_COSTUME:
        if (v[1])
            sprintf(detail, "Part set %ld, costume %ld", (long)v[0], (long)v[2]);
        else
            sprintf(detail, "Part set %ld, material %lu, source %ld", (long)v[0], (unsigned long)marker->number,
                    (long)v[3]);
        return "Costume";
    case MM_PREVIEW_MARK_STEP:
        if (v[0] == -65536L)
            return "Action speed";
        sprintf(detail, "%.4g units per frame (before size scaling)", scalar(v[0]));
        return v[0] ? "Movement speed" : "Stop movement";
    case MM_PREVIEW_MARK_FREEZE: return v[0] ? "Freeze animation" : "Unfreeze animation";
    default: return "";
    }
}

static int save_marker(void *context, const MMPreviewMarker *marker)
{
    TimelineRead *read = context;
    TimelineMarker row = {{0, 0}, 0, 0};
    char detail[256] = "";
    const char *name;
    size_t bytes;
    int result;
    row.frame = marker->frame;
    row.kind = marker->kind;
    if (marker->kind == MM_PREVIEW_MARK_ACTION)
    {
        result = name_action(read, marker->values[0]);
        if (result < 0)
            return result;
        name = read->action_name;
        bytes = read->action_bytes;
        sprintf(detail, "Action %ld, starting cel %ld", (long)marker->values[0], (long)marker->values[1]);
    }
    else
    {
        name = marker_text(marker, detail);
        bytes = strlen(name);
    }
    return save_row(&read->result->markers, &row, &row.text, name, bytes, detail, strlen(detail) + 1);
}

static int save_span(void *context, const MMPreviewSpan *span)
{
    TimelineRead *read = context;
    TimelineSpan row;
    const int result = name_action(read, span->action);
    if (result < 0)
        return result;
    row.span = *span;
    return save_row(&read->result->spans, &row, &row.text, read->action_name, read->action_bytes, "", 1);
}

static void extend_span(void *context, MMWide end)
{
    TimelineTrack *track = &((TimelineRead *)context)->result->spans;
    TimelineSpan *row = mm_array_at(&track->rows, track->rows.count - 1);
    row->span.end = end;
}

static void reset(void *context)
{
    TimelineRead *read = context;
    reset_track(&read->result->markers);
    reset_track(&read->result->spans);
    read->has_name = 0;
}

static int fault(void *context)
{
    (void)context;
    return 0;
}

int mm_preview_frame_timeline_read(struct MMPreviewSession *session, MMI32 object, unsigned unit,
                                   MMPreviewFrameTimeline **out, void (*diagnostic)(void *, int))
{
    MMPreviewFrameTimelineOutput output = {NULL, reset, save_marker, save_span, extend_span, fault};
    TimelineRead read = {0};
    int status;
    if (!out || (unit != 1 && unit != 2))
        return 0;
    read.result = calloc(1, sizeof(*read.result));
    if (!read.result)
        return MM_PREVIEW_FRAME_TIMELINE_MEMORY;
    init_track(&read.result->markers, sizeof(TimelineMarker));
    init_track(&read.result->spans, sizeof(TimelineSpan));
    read.session = session;
    read.object = object;
    read.text_unit = unit;
    output.context = &read;
    status = mm_preview_frame_actor_timeline(session, object, &output, diagnostic);
    if (status == 1 || status == MM_PREVIEW_FRAME_TIMELINE_TEXT)
        *out = read.result;
    else
        mm_preview_frame_timeline_dispose(read.result);
    return status;
}

void mm_preview_frame_timeline_dispose(MMPreviewFrameTimeline *timeline)
{
    if (timeline)
    {
        mm_storage_dispose(&timeline->markers.storage);
        mm_storage_dispose(&timeline->spans.storage);
        free(timeline);
    }
}

MMU32 mm_preview_frame_timeline_markers(const MMPreviewFrameTimeline *timeline) { return timeline->markers.rows.count; }
MMU32 mm_preview_frame_timeline_spans(const MMPreviewFrameTimeline *timeline) { return timeline->spans.rows.count; }

int mm_preview_frame_timeline_marker(const MMPreviewFrameTimeline *timeline, MMU32 index, MMPreviewFrameMarkerRow *out)
{
    const TimelineTrack *track = &timeline->markers;
    const TimelineMarker *row = mm_array_at(&track->rows, index);
    if (!out || !row)
        return 0;
    out->frame = row->frame;
    out->kind = row->kind;
    out->name = (const char *)track->storage.buffers[1].data + row->text.offset;
    out->name_bytes = row->text.name_bytes;
    out->detail = out->name + out->name_bytes;
    return 1;
}

int mm_preview_frame_timeline_span(const MMPreviewFrameTimeline *timeline, MMU32 index, MMPreviewFrameSpanRow *out)
{
    const TimelineTrack *track = &timeline->spans;
    const TimelineSpan *row = mm_array_at(&track->rows, index);
    if (!out || !row)
        return 0;
    out->span = row->span;
    out->name = (const char *)track->storage.buffers[1].data + row->text.offset;
    out->name_bytes = row->text.name_bytes;
    return 1;
}
