#ifndef MM_ENGINE_NATIVE_AVI_STREAM_H
#define MM_ENGINE_NATIVE_AVI_STREAM_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeAviStream
{
    void *file, *stream, *decoder, *drawing;
    MMI32 start, frames, width, height;
} MMNativeAviStream;

/* Open callbacks return an owned handle or null. Close callbacks release
 * only their handle. The source is borrowed for open_file; the drawing
 * factory borrows context. The decoder supplies a borrowed DIB. */
typedef struct MMNativeAviServices
{
    void *context;
    void *(*open_file)(void *source);
    void *(*open_stream)(void *file);
    void *(*open_decoder)(void *stream);
    int (*dimensions)(void *file, MMI32 *width, MMI32 *height);
    MMI32 (*length)(void *stream);
    MMI32 (*first_sample)(void *stream);
    void *(*open_drawing)(void *context);
    void (*close_drawing)(void *);
    void (*close_decoder)(void *);
    void (*close_stream)(void *);
    void (*close_file)(void *);
    MMI32 (*sample_to_time)(void *stream, MMI32 sample);
    MMI32 (*time_to_sample)(void *stream, MMI32 time);
    void *(*get_frame)(void *decoder, MMI32 sample);
} MMNativeAviServices;

/* The owner starts zeroed and is closed before replacement, even if open
 * fails. A complete set of handles and metadata is published on success. */
int mm_native_avi_open(MMNativeAviStream *, const MMNativeAviServices *, void *source);
void mm_native_avi_close(MMNativeAviStream *, const MMNativeAviServices *);
/* Timing also accepts relative indices outside the drawable range. */
MMI32 mm_native_avi_time_for_frame(const MMNativeAviStream *, const MMNativeAviServices *, MMI32 frame);
MMI32 mm_native_avi_frame_for_time(const MMNativeAviStream *, const MMNativeAviServices *, MMU32 time);
void *mm_native_avi_frame(const MMNativeAviStream *, const MMNativeAviServices *, MMI32 frame);

#ifdef __cplusplus
}
#endif
#endif
