/* Video policy converted from Kauai video.cpp, video_sdl.cpp and video_window.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/video_playback.h"
#include "mm/avi_movie.h"
#include <string.h>

enum MMVideoRepresentation mm_video_representation(int sdl, int windowed)
{
    if (!windowed)
        return MM_VIDEO_SILENT_STREAM;
    return sdl ? MM_VIDEO_AUDIO_STREAM : MM_VIDEO_NATIVE_WINDOW;
}

static MMPixelRect video_bounds(MMI32 width, MMI32 height, const MMPixelRect *bounds)
{
    MMPixelRect full;
    full.left = full.top = 0;
    full.right = width;
    full.bottom = height;
    return bounds ? *bounds : full;
}

void mm_video_stream_init(MMVideoStream *stream, MMI32 width, MMI32 height, MMI32 frames)
{
    MMVideoStream empty = {0};
    *stream = empty;
    stream->width = width;
    stream->height = height;
    stream->frames = frames;
    stream->marked = -1;
    mm_video_stream_bounds(stream, NULL);
}

int mm_video_stream_open(MMVideoStream *stream, const MMVideoStreamOpenServices *s, void *source)
{
    MMI32 width, height, frames;
    int status;
    if (!s->open)
        return 0;
    status = s->open(s->context, source);
    if (status <= 0)
        return status;
    status = s->info(s->context, &width, &height, &frames);
    if (status <= 0)
        return status;
    mm_video_stream_init(stream, width, height, frames);
    return 1;
}

void mm_video_stream_bounds(MMVideoStream *stream, const MMPixelRect *bounds)
{
    stream->bounds = video_bounds(stream->width, stream->height, bounds);
}

int mm_video_stream_position(MMVideoStream *stream, const MMVideoStreamServices *s)
{
    MMI32 frame;
    int status;
    if (!stream->playing)
        return 1;
    status = s->controls(s->context);
    if (status <= 0)
        return status < 0 ? status : 1;
    status = s->position(s->context, &frame);
    if (status >= 0)
        stream->frame = frame;
    return status;
}

int mm_video_stream_stop(MMVideoStream *stream, const MMVideoStreamServices *s)
{
    int first = 1, stopped, unbound;
    if (s->stop)
    {
        first = mm_video_stream_position(stream, s);
        stopped = s->stop(s->context);
        if (first >= 0 && stopped < 0)
            first = stopped;
    }
    unbound = s->bind(s->context, 0);
    stream->playing = 0;
    return first >= 0 && unbound < 0 ? unbound : first;
}

int mm_video_stream_start(MMVideoStream *stream, const MMVideoStreamServices *s, const MMPixelRect *bounds)
{
    MMU32 now;
    MMI32 time;
    int status, cleanup;
    status = mm_video_stream_stop(stream, s);
    if (status < 0)
        return status;
    status = s->bind(s->context, 1);
    if (status <= 0)
        return status;
    status = s->start(s->context, stream->frame);
    if (status <= 0)
    {
        cleanup = status < 0 ? mm_video_stream_stop(stream, s) : s->bind(s->context, 0);
        return status < 0 ? status : cleanup < 0 ? cleanup : 0;
    }

    mm_video_stream_bounds(stream, bounds);
    stream->playing = 1;
    status = s->now(s->context, &now);
    if (status >= 0)
        status = s->time_for_frame(s->context, stream->frame, &time);
    if (status < 0)
    {
        mm_video_stream_stop(stream, s);
        return status;
    }
    stream->origin = now - (MMU32)time;
    return 1;
}

int mm_video_stream_seek(MMVideoStream *stream, const MMVideoStreamServices *s, MMI32 frame)
{
    int status = mm_video_stream_stop(stream, s);
    if (status >= 0)
        stream->frame = frame;
    return status;
}

int mm_video_stream_playing(MMVideoStream *stream, const MMVideoStreamServices *s)
{
    int status;
    if (!stream->playing)
        return 0;
    status = s->controls(s->context);
    if (status <= 0)
        return status < 0 ? status : 1;
    status = s->playing(s->context);
    if (status)
        return status;
    status = mm_video_stream_stop(stream, s);
    return status < 0 ? status : 0;
}

int mm_video_stream_tick(MMVideoStream *stream, const MMVideoStreamServices *s)
{
    MMI32 frame;
    MMU32 now;
    int controlled, status;
    if (!stream->playing)
        return mm_video_stream_stop(stream, s);
    controlled = s->controls(s->context);
    if (controlled < 0)
        return controlled;
    if (controlled)
        status = s->position(s->context, &frame);
    else
    {
        status = s->now(s->context, &now);
        if (status >= 0)
            status = s->frame_for_time(s->context, now - stream->origin, &frame);
    }
    if (status < 0)
        return status;
    if (frame >= stream->frames)
        frame = stream->frames - 1;
    else if (frame < 0)
        frame = 0;
    stream->frame = frame;
    if (frame != stream->marked)
    {
        status = s->invalidate(s->context, &stream->bounds);
        if (status < 0)
            return status;
        stream->marked = stream->frame;
    }
    status = controlled ? s->playing(s->context) : stream->frame < stream->frames - 1;
    if (status)
        return status;
    return mm_video_stream_stop(stream, s);
}

int mm_video_stream_drawable(const MMVideoStream *stream, int controlled)
{
    return !controlled || (stream->bounds.left < stream->bounds.right && stream->bounds.top < stream->bounds.bottom);
}

static MMAudioCounter divide_by(MMAudioCounter value, MMU32 denominator)
{
    return mm_audio_count_divide(value, mm_audio_counter(denominator, 0), NULL);
}

static void video_window_realize(MMVideoWindow *window, const MMVideoWindowServices *s)
{
    s->realize_palette(s->context);
    window->palette = s->palette_generation(s->context);
}

int mm_video_window_open(MMVideoWindow *window, const MMVideoWindowServices *s, void *source)
{
    MMVideoWindow empty = {0};
    *window = empty;
    if (!s->open(s->context, source))
        return 0;
    window->opened = 1;
    s->suspend_sound(s->context, 1);
    if (!s->info(s->context, &window->frames, &window->bounds))
        return 0;
    window->width = window->bounds.right - window->bounds.left;
    window->height = window->bounds.bottom - window->bounds.top;
    video_window_realize(window, s);
    return 1;
}

void mm_video_window_close(MMVideoWindow *window, const MMVideoWindowServices *s)
{
    if (!window->opened)
        return;
    window->opened = 0;
    s->close(s->context);
    s->suspend_sound(s->context, 0);
}

void mm_video_window_bounds(MMVideoWindow *window, const MMPixelRect *bounds)
{
    window->bounds = video_bounds(window->width, window->height, bounds);
}

static int video_window_empty(const MMPixelRect *rect)
{
    return rect->right <= rect->left || rect->bottom <= rect->top;
}

static int video_window_same_placement(const MMPixelRect *a, const MMPixelRect *b)
{
    if (video_window_empty(a))
        return video_window_empty(b);
    return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}

void mm_video_window_place(MMVideoWindow *window, const MMVideoWindowServices *s)
{
    MMPixelRect target;
    MMI32 x, y;
    s->origin(s->context, &x, &y);
    target = window->bounds;
    target.left += x;
    target.right += x;
    target.top += y;
    target.bottom += y;
    if (!video_window_same_placement(&window->placement, &target) || !window->visible)
    {
        s->move(s->context, &target);
        if (!window->visible)
        {
            s->show(s->context);
            window->visible = 1;
        }
        window->placement = target;
    }
    if (window->palette != s->palette_generation(s->context))
        video_window_realize(window, s);
}

int mm_video_window_start(MMVideoWindow *window, const MMVideoWindowServices *s, const MMPixelRect *bounds)
{
    mm_video_window_stop(window, s);
    mm_video_window_bounds(window, bounds);
    mm_video_window_place(window, s);
    if (!s->start(s->context))
        return 0;
    window->playing = 1;
    return 1;
}

void mm_video_window_stop(MMVideoWindow *window, const MMVideoWindowServices *s)
{
    if (window->playing)
    {
        s->pause(s->context);
        window->playing = 0;
    }
}

int mm_video_window_playing(MMVideoWindow *window, const MMVideoWindowServices *s)
{
    if (window->playing && s->stopped(s->context))
        window->playing = 0;
    return window->playing;
}

int mm_video_pcm_window(MMI32 first_time, MMI32 duration, MMU32 rate, MMU32 alignment,
                        MMU32 source_start, MMU32 source_bytes, MMVideoPcmWindow *window)
{
    MMVideoPcmWindow next = {0};
    MMAudioCounter length, at, origin, offset;
    MMU32 source_frames, source = 0, destination = 0, count;
    if (first_time < 0 || duration <= 0 || !rate || !alignment || rate > 0xffffffffUL / alignment)
        return 0;
    length = mm_audio_count_multiply((MMU32)duration, rate);
    length = divide_by(mm_audio_count_add(length, mm_audio_counter(999, 0)), 1000);
    if (length.high || length.low > 0x7fffffffUL / alignment)
        return 0;
    next.bytes = length.low * alignment;
    next.byte_rate = rate * alignment;
    source_frames = source_bytes / alignment;
    at = divide_by(mm_audio_count_multiply((MMU32)first_time, rate), 1000);
    origin = mm_audio_counter(source_start, 0);
    if (mm_audio_count_compare(at, origin) >= 0)
    {
        offset = mm_audio_count_sub(at, origin);
        source = offset.high || offset.low > source_frames ? source_frames : offset.low;
    }
    else
    {
        offset = mm_audio_count_sub(origin, at);
        destination = offset.low > length.low ? length.low : offset.low;
    }
    count = source_frames - source;
    if (count > length.low - destination)
        count = length.low - destination;
    next.source_offset = source * alignment;
    next.destination_offset = destination * alignment;
    next.copy_bytes = count * alignment;
    *window = next;
    return 1;
}

int mm_video_pcm_prepare(const MMAviAudio *source, MMI32 first_time, MMI32 duration, MMVideoPcmWindow *window)
{
    if (!source || !window || (source->bits != 8 && source->bits != 16) ||
        (source->channels != 1 && source->channels != 2) ||
        source->pcm_bytes > 0xffffffffUL || (source->pcm_bytes && !source->pcm))
        return 0;
    return mm_video_pcm_window(first_time, duration, source->rate, source->channels * (source->bits / 8),
                               source->start, (MMU32)source->pcm_bytes, window);
}

static int queue_silence(void *context, MMVideoPcmWrite write, const unsigned char *silence, MMU32 block, MMU32 bytes)
{
    MMU32 count;
    while (bytes)
    {
        count = bytes < block ? bytes : block;
        if (write(context, silence, count) <= 0)
            return 0;
        bytes -= count;
    }
    return 1;
}

int mm_video_pcm_queue(const MMAviAudio *source, const MMVideoPcmWindow *window, void *context, MMVideoPcmWrite write)
{
    unsigned char silence[4096];
    MMU32 offset, copy;
    if (!source || !window || !write || (source->bits != 8 && source->bits != 16) ||
        window->bytes > 0x7fffffffUL || window->destination_offset > window->bytes)
        return 0;
    offset = window->destination_offset;
    copy = window->copy_bytes;
    if (copy > window->bytes - offset ||
        (copy && (!source->pcm || window->source_offset > source->pcm_bytes ||
                  copy > source->pcm_bytes - window->source_offset)))
        return 0;
    if (copy != window->bytes)
        memset(silence, source->bits == 8 ? 128 : 0, sizeof(silence));
    if (!copy)
        return queue_silence(context, write, silence, sizeof(silence), window->bytes);
    return queue_silence(context, write, silence, sizeof(silence), offset) &&
           write(context, source->pcm + window->source_offset, copy) > 0 &&
           queue_silence(context, write, silence, sizeof(silence), window->bytes - offset - copy);
}

int mm_video_device_prepare(MMVideoDeviceClock *clock, MMI32 frame, MMI32 frames,
                            MMI32 first_time, MMI32 end_time)
{
    if (frame < 0 || frame >= frames || first_time < 0 || end_time <= first_time)
        return 0;
    clock->first_frame = clock->position = frame;
    clock->first_time = first_time;
    clock->duration = end_time - first_time;
    clock->last_frame = frames - 1;
    return 1;
}

void mm_video_device_begin(MMVideoDeviceClock *clock, MMAudioCounter now, MMU32 queued, MMU32 byte_rate,
                           MMU32 device_frames, MMU32 device_frequency)
{
    clock->origin = now;
    clock->drained = mm_audio_counter(0, 0);
    clock->queued = clock->last_queued = queued;
    clock->byte_rate = byte_rate;
    clock->latency = divide_by(mm_audio_count_multiply(device_frames, 1000000000UL), device_frequency);
    clock->playing = 1;
}

void mm_video_device_stop(MMVideoDeviceClock *clock)
{
    clock->playing = 0;
}

int mm_video_device_update(MMVideoDeviceClock *clock, MMAudioCounter now, MMI32 remaining,
                           void *context, MMI32 (*frame_at)(void *, MMI32), MMU32 *consumed)
{
    MMAudioCounter elapsed, tail, limit;
    MMU32 interval;
    MMI32 frame;
    int done;
    *consumed = 0;
    if (!clock->playing)
        return MM_VIDEO_INACTIVE;
    limit = mm_audio_count_multiply((MMU32)clock->duration, 1000000UL);
    elapsed = mm_audio_count_sub(now, clock->origin);
    if (clock->byte_rate)
    {
        if (remaining < 0 || (MMU32)remaining > clock->queued)
        {
            mm_video_device_stop(clock);
            return MM_VIDEO_QUEUE_ERROR;
        }
        if ((MMU32)remaining < clock->last_queued)
            *consumed = clock->last_queued - (MMU32)remaining;
        clock->last_queued = (MMU32)remaining;
        elapsed = divide_by(mm_audio_count_multiply(clock->queued - (MMU32)remaining, 1000000000UL),
                            clock->byte_rate);
        elapsed = mm_audio_count_compare(elapsed, clock->latency) > 0 ?
            mm_audio_count_sub(elapsed, clock->latency) : mm_audio_counter(0, 0);
        if (!remaining)
        {
            if (!clock->drained.low && !clock->drained.high)
                clock->drained = now;
            tail = mm_audio_count_sub(now, clock->drained);
            elapsed = mm_audio_count_compare(tail, clock->latency) >= 0 ?
                limit : mm_audio_count_add(elapsed, tail);
        }
    }
    done = mm_audio_count_compare(elapsed, limit) >= 0;
    interval = done ? (MMU32)clock->duration : divide_by(elapsed, 1000000UL).low;
    frame = frame_at(context, clock->first_time + (MMI32)interval);
    clock->position = frame < clock->first_frame ? clock->first_frame : frame;
    if (!done)
        return MM_VIDEO_ADVANCED;
    clock->position = clock->last_frame;
    mm_video_device_stop(clock);
    return MM_VIDEO_FINISHED;
}

void mm_video_playback_init(MMVideoDevicePlayback *player)
{
    MMVideoDevicePlayback empty = {0};
    empty.gain = 1.0f;
    *player = empty;
}

static void close_device(MMVideoDevicePlayback *player, const MMVideoDeviceServices *s)
{
    if (player->device)
    {
        void *device = player->device;
        player->device = NULL;
        s->close(device);
    }
}

MMVideoDeviceProgress mm_video_playback_update(MMVideoDevicePlayback *player, const MMVideoDeviceServices *s)
{
    MMVideoDeviceProgress progress = {MM_VIDEO_INACTIVE, 0};
    MMAudioCounter now;
    MMI32 remaining;
    if (!player->clock.playing)
        return progress;
    now = s->now(s->context);
    remaining = player->device ? s->remaining(player->device) : 0;
    progress.status = mm_video_device_update(&player->clock, now, remaining, s->context, s->frame_at,
                                             &progress.consumed);
    if (progress.status == MM_VIDEO_QUEUE_ERROR || progress.status == MM_VIDEO_FINISHED)
        close_device(player, s);
    return progress;
}

MMVideoDeviceProgress mm_video_playback_stop(MMVideoDevicePlayback *player, const MMVideoDeviceServices *s)
{
    MMVideoDeviceProgress progress = mm_video_playback_update(player, s);
    mm_video_device_stop(&player->clock);
    close_device(player, s);
    return progress;
}

static int start_audio_device(MMVideoDevicePlayback *player, const MMVideoDeviceServices *s, const MMAviAudio *source)
{
    MMVideoPcmWindow window;
    MMAudioCounter now;
    MMI32 frames = 0, frequency = 0;
    void *device;
    if (s->initialize_audio(s->context) <= 0 ||
        !mm_video_pcm_prepare(source, player->clock.first_time, player->clock.duration, &window))
        return 0;
    device = s->open(s->context, source);
    if (!device)
        return 0;

    if (!mm_video_pcm_queue(source, &window, device, s->write) || s->flush(device) <= 0 ||
        s->monitor(device) <= 0 || s->format(device, &frames, &frequency) <= 0 || frames <= 0 || frequency <= 0)
        goto fail;
    now = s->now(s->context);
    if (s->set_gain(device, player->gain) <= 0 || s->resume(device) <= 0)
        goto fail;
    player->device = device;
    mm_video_device_begin(&player->clock, now, window.bytes, window.byte_rate, (MMU32)frames, (MMU32)frequency);
    return 1;

fail:
    s->close(device);
    return 0;
}

int mm_video_playback_start(MMVideoDevicePlayback *player, const MMVideoDeviceServices *s, MMI32 frame, MMI32 frames,
                            MMI32 first_time, MMI32 end_time, const MMAviAudio *source, MMVideoDeviceProgress *prior)
{
    *prior = mm_video_playback_stop(player, s);
    if (!mm_video_device_prepare(&player->clock, frame, frames, first_time, end_time))
        return 0;
    if (source && source->rate)
        return start_audio_device(player, s, source);
    mm_video_device_begin(&player->clock, s->now(s->context), 0, 0, 0, 0);
    return 1;
}

int mm_video_playback_gain(MMVideoDevicePlayback *player, const MMVideoDeviceServices *s, float gain)
{
    if (!(gain >= 0.0f && gain <= 2.0f))
        return 0;
    if (gain == player->gain)
        return 1;
    if (player->device && s->set_gain(player->device, gain) <= 0)
        return 0;
    player->gain = gain;
    return 1;
}
