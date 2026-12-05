/* Video timing policy converted from Kauai video.cpp and video_sdl.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_VIDEO_PLAYBACK_H
#define MM_ENGINE_VIDEO_PLAYBACK_H
#include "audio_clock.h"
#include "pixel_raster.h"
#ifdef __cplusplus
extern "C" {
#endif

enum MMVideoRepresentation { MM_VIDEO_NATIVE_WINDOW, MM_VIDEO_SILENT_STREAM, MM_VIDEO_AUDIO_STREAM };
enum MMVideoRepresentation mm_video_representation(int sdl, int windowed);

typedef struct MMVideoStream
{
    MMI32 width, height, frames, frame, marked;
    MMU32 origin;
    MMPixelRect bounds;
    int playing;
} MMVideoStream;

/* Open and describe the source synchronously. A missing open callback denotes
 * an unavailable host. Positive status is success, zero is refusal, and a
 * negative value is a host error. Publish initial playback state on success. */
typedef struct MMVideoStreamOpenServices
{
    void *context;
    int (*open)(void *, void *source);
    int (*info)(void *, MMI32 *width, MMI32 *height, MMI32 *frames);
} MMVideoStreamOpenServices;

int mm_video_stream_open(MMVideoStream *, const MMVideoStreamOpenServices *, void *source);

/* UI-thread callbacks. A negative result is a host error. Bind/start return
 * positive on success. Controls/playing return positive for true. A missing
 * stop callback denotes a stream with no device, for partial construction. */
typedef struct MMVideoStreamServices
{
    void *context;
    int (*bind)(void *, int add);
    int (*start)(void *, MMI32 frame);
    int (*stop)(void *);
    int (*controls)(void *);
    int (*playing)(void *);
    int (*position)(void *, MMI32 *frame);
    int (*frame_for_time)(void *, MMU32 milliseconds, MMI32 *frame);
    int (*time_for_frame)(void *, MMI32 frame, MMI32 *milliseconds);
    int (*now)(void *, MMU32 *milliseconds);
    int (*invalidate)(void *, const MMPixelRect *);
} MMVideoStreamServices;

void mm_video_stream_init(MMVideoStream *, MMI32 width, MMI32 height, MMI32 frames);
void mm_video_stream_bounds(MMVideoStream *, const MMPixelRect *);
int mm_video_stream_start(MMVideoStream *, const MMVideoStreamServices *, const MMPixelRect *);
int mm_video_stream_stop(MMVideoStream *, const MMVideoStreamServices *);
int mm_video_stream_seek(MMVideoStream *, const MMVideoStreamServices *, MMI32 frame);
int mm_video_stream_position(MMVideoStream *, const MMVideoStreamServices *);
int mm_video_stream_playing(MMVideoStream *, const MMVideoStreamServices *);
int mm_video_stream_tick(MMVideoStream *, const MMVideoStreamServices *);
int mm_video_stream_drawable(const MMVideoStream *, int device_controlled);

typedef struct MMVideoWindow
{
    MMPixelRect bounds, placement;
    MMI32 width, height, frames;
    MMU32 palette;
    int opened, playing, visible;
} MMVideoWindow;

/* Native child-window services. The device provides its own playback clock.
 * open/info/start return true on success. stopped returns true only if the
 * device reported a terminal mode. A failed info query still leaves an open
 * device for mm_video_window_close to close and release its audio suspension. */
typedef struct MMVideoWindowServices
{
    void *context;
    int (*open)(void *, void *source);
    void (*close)(void *);
    void (*suspend_sound)(void *, int suspend);
    int (*info)(void *, MMI32 *frames, MMPixelRect *source);
    void (*origin)(void *, MMI32 *x, MMI32 *y);
    void (*move)(void *, const MMPixelRect *);
    void (*show)(void *);
    MMU32 (*palette_generation)(void *);
    void (*realize_palette)(void *);
    int (*start)(void *);
    void (*pause)(void *);
    int (*stopped)(void *);
} MMVideoWindowServices;

int mm_video_window_open(MMVideoWindow *, const MMVideoWindowServices *, void *source);
void mm_video_window_close(MMVideoWindow *, const MMVideoWindowServices *);
void mm_video_window_bounds(MMVideoWindow *, const MMPixelRect *);
void mm_video_window_place(MMVideoWindow *, const MMVideoWindowServices *);
int mm_video_window_start(MMVideoWindow *, const MMVideoWindowServices *, const MMPixelRect *);
void mm_video_window_stop(MMVideoWindow *, const MMVideoWindowServices *);
int mm_video_window_playing(MMVideoWindow *, const MMVideoWindowServices *);

typedef struct MMVideoPcmWindow
{
    MMU32 bytes, byte_rate, source_offset, destination_offset, copy_bytes;
} MMVideoPcmWindow;

/* Plan the fixed-format queue and its copy from source PCM. Source start is
 * measured in sample frames. Queue size fits a signed 32-bit device count. */
int mm_video_pcm_window(MMI32 first_time, MMI32 duration, MMU32 rate, MMU32 alignment,
                        MMU32 source_start, MMU32 source_bytes, MMVideoPcmWindow *);

struct MMAviAudio;
int mm_video_pcm_prepare(const struct MMAviAudio *, MMI32 first_time, MMI32 duration, MMVideoPcmWindow *);

/* Queue the prepared window in playback order, borrowing the source PCM and
 * using bounded blocks of silence. Each write consumes the bytes synchronously
 * and returns positive on success. On failure the device must discard any
 * bytes already queued. The device is flushed only after a successful queue. */
typedef int (*MMVideoPcmWrite)(void *, const void *, MMU32);
int mm_video_pcm_queue(const struct MMAviAudio *, const MMVideoPcmWindow *, void *, MMVideoPcmWrite);

typedef struct MMVideoDeviceClock
{
    MMI32 position, first_frame, first_time, duration, last_frame;
    MMAudioCounter origin, drained, latency;
    MMU32 byte_rate, queued, last_queued;
    int playing;
} MMVideoDeviceClock;

enum { MM_VIDEO_INACTIVE, MM_VIDEO_ADVANCED, MM_VIDEO_FINISHED, MM_VIDEO_QUEUE_ERROR };

/* Use prepare before the device opens, then begin after supplying its format.
 * A zero byte rate selects silent monotonic playback. Times are nanoseconds
 * from one monotonic source. Remaining is the count of unconsumed input bytes.
 * On finished/queue error the host closes any device. Stop retains position. */
int mm_video_device_prepare(MMVideoDeviceClock *, MMI32 frame, MMI32 frames, MMI32 first_time, MMI32 end_time);
void mm_video_device_begin(MMVideoDeviceClock *, MMAudioCounter now, MMU32 queued, MMU32 byte_rate,
                           MMU32 device_frames, MMU32 device_frequency);
void mm_video_device_stop(MMVideoDeviceClock *);
int mm_video_device_update(MMVideoDeviceClock *, MMAudioCounter now, MMI32 remaining,
                           void *context, MMI32 (*frame_at)(void *, MMI32), MMU32 *consumed);

typedef struct MMVideoDevicePlayback
{
    MMVideoDeviceClock clock;
    void *device;
    float gain;
} MMVideoDevicePlayback;

/* The runtime and timeline callbacks borrow context. Open returns a paused
 * device or null. Device callbacks take that handle and consume borrowed PCM
 * synchronously. Boolean callbacks return positive on success. Callbacks
 * must not re-enter the same player. Silent playback uses now and frame_at. */
typedef struct MMVideoDeviceServices
{
    void *context;
    MMAudioCounter (*now)(void *);
    MMI32 (*frame_at)(void *, MMI32);
    int (*initialize_audio)(void *);
    void *(*open)(void *, const struct MMAviAudio *);
    MMVideoPcmWrite write;
    int (*flush)(void *);
    int (*monitor)(void *);
    int (*format)(void *, MMI32 *device_frames, MMI32 *device_frequency);
    int (*set_gain)(void *, float);
    int (*resume)(void *);
    MMI32 (*remaining)(void *);
    void (*close)(void *);
} MMVideoDeviceServices;

typedef struct MMVideoDeviceProgress
{
    int status;
    MMU32 consumed;
} MMVideoDeviceProgress;

void mm_video_playback_init(MMVideoDevicePlayback *);
/* Stop any prior run and report its final update, even if the new start
 * fails. A null source or zero sample rate uses the monotonic clock. */
int mm_video_playback_start(MMVideoDevicePlayback *, const MMVideoDeviceServices *, MMI32 frame, MMI32 frames,
                            MMI32 first_time, MMI32 end_time, const struct MMAviAudio *, MMVideoDeviceProgress *prior);
MMVideoDeviceProgress mm_video_playback_update(MMVideoDevicePlayback *, const MMVideoDeviceServices *);
MMVideoDeviceProgress mm_video_playback_stop(MMVideoDevicePlayback *, const MMVideoDeviceServices *);
int mm_video_playback_gain(MMVideoDevicePlayback *, const MMVideoDeviceServices *, float);

#ifdef __cplusplus
}
#endif
#endif
