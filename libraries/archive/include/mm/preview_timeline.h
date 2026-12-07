#ifndef MM_PREVIEW_TIMELINE_H
#define MM_PREVIEW_TIMELINE_H

#include "mm/preview_metadata.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewSession;
typedef struct MMPreviewFrameTimeline MMPreviewFrameTimeline;
typedef struct MMPreviewFrameSpanRow
{
    MMPreviewSpan span;
    const char *name;
    size_t name_bytes;
} MMPreviewFrameSpanRow;
typedef struct MMPreviewFrameMarkerRow
{
    MMI32 frame, kind;
    const char *name, *detail;
    size_t name_bytes;
} MMPreviewFrameMarkerRow;

enum { MM_PREVIEW_FRAME_TIMELINE_MEMORY = -4, MM_PREVIEW_FRAME_TIMELINE_TEXT = -5 };
/* Build a read-only snapshot of the live actor's timeline. On success or a
 * text error, the caller owns the completed rows. Other failures leave the
 * output untouched. */
int mm_preview_frame_timeline_read(struct MMPreviewSession *, MMI32 object, unsigned text_unit,
                                   MMPreviewFrameTimeline **, void (*diagnostic)(void *, int issue));
void mm_preview_frame_timeline_dispose(MMPreviewFrameTimeline *);
MMU32 mm_preview_frame_timeline_markers(const MMPreviewFrameTimeline *);
MMU32 mm_preview_frame_timeline_spans(const MMPreviewFrameTimeline *);
/* Borrow the UTF-8 label and zero-terminated detail while the snapshot lives. */
int mm_preview_frame_timeline_marker(const MMPreviewFrameTimeline *, MMU32 index, MMPreviewFrameMarkerRow *);
int mm_preview_frame_timeline_span(const MMPreviewFrameTimeline *, MMU32 index, MMPreviewFrameSpanRow *);

#ifdef __cplusplus
}
#endif
#endif
