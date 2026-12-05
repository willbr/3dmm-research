#include "mm/video_playback.h"
#include "mm/avi_movie.h"
#include "mm/native_avi_stream.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(int condition, int line)
{
    if (!condition)
    {
        fprintf(stderr, "video playback check failed at line %d\n", line);
        exit(EXIT_FAILURE);
    }
}
#define CHECK(condition) check((condition), __LINE__)

typedef struct StreamOpenFixture
{
    int open_status, info_status;
    unsigned opens, queries;
    void *source;
} StreamOpenFixture;

static int open_stream(void *context, void *source)
{
    StreamOpenFixture *host = (StreamOpenFixture *)context;
    CHECK(source == host->source);
    ++host->opens;
    return host->open_status;
}

static int stream_info(void *context, MMI32 *width, MMI32 *height, MMI32 *frames)
{
    StreamOpenFixture *host = (StreamOpenFixture *)context;
    CHECK(host->opens > host->queries);
    ++host->queries;
    *width = 320;
    *height = 200;
    *frames = 37;
    return host->info_status;
}

static void test_stream_open(void)
{
    StreamOpenFixture host = {0};
    MMVideoStreamOpenServices services = {NULL, NULL, stream_info};
    MMVideoStream stream = {0};
    CHECK(mm_video_representation(0, 0) == MM_VIDEO_SILENT_STREAM);
    CHECK(mm_video_representation(0, 1) == MM_VIDEO_NATIVE_WINDOW);
    CHECK(mm_video_representation(1, 0) == MM_VIDEO_SILENT_STREAM);
    CHECK(mm_video_representation(1, 1) == MM_VIDEO_AUDIO_STREAM);

    services.context = &host;
    host.source = &stream;
    stream.frame = 9;
    stream.marked = 4;
    CHECK(!mm_video_stream_open(&stream, &services, host.source) && !host.opens && !host.queries);
    services.open = open_stream;
    CHECK(!mm_video_stream_open(&stream, &services, host.source) && host.opens == 1 && !host.queries);
    host.open_status = -2;
    CHECK(mm_video_stream_open(&stream, &services, host.source) == -2 && host.opens == 2 && !host.queries);
    host.open_status = 1;
    host.info_status = -3;
    CHECK(mm_video_stream_open(&stream, &services, host.source) == -3 && host.opens == 3 && host.queries == 1);
    CHECK(stream.frame == 9 && stream.marked == 4 && !stream.frames && !stream.width && !stream.height);
    host.info_status = 1;
    CHECK(mm_video_stream_open(&stream, &services, host.source) == 1 && host.opens == 4 && host.queries == 2);
    CHECK(stream.frames == 37 && stream.width == 320 && stream.height == 200);
    CHECK(!stream.frame && stream.marked == -1 && !stream.origin && !stream.playing);
    CHECK(!stream.bounds.left && !stream.bounds.top && stream.bounds.right == 320 && stream.bounds.bottom == 200);
}

typedef struct Fixture
{
    MMU32 time, sampled;
    MMI32 position, started;
    MMPixelRect invalidated;
    int bound, stops, invalidations, controlled, playing, refuse_start, clock_error;
} Fixture;

static int bind(void *context, int add)
{
    Fixture *host = (Fixture *)context;
    host->bound = add;
    return 1;
}

static int start(void *context, MMI32 frame)
{
    Fixture *host = (Fixture *)context;
    CHECK(host->bound);
    host->started = frame;
    return !host->refuse_start;
}

static int stop(void *context)
{
    ++((Fixture *)context)->stops;
    return 1;
}

static int controls(void *context)
{
    return ((Fixture *)context)->controlled;
}

static int playing(void *context)
{
    return ((Fixture *)context)->playing;
}

static int position(void *context, MMI32 *frame)
{
    *frame = ((Fixture *)context)->position;
    return 1;
}

static int frame_for_time(void *context, MMU32 time, MMI32 *frame)
{
    Fixture *host = (Fixture *)context;
    host->sampled = time;
    *frame = ((MMI32)time - 100) / 10;
    return 1;
}

static int time_for_frame(void *context, MMI32 frame, MMI32 *time)
{
    (void)context;
    *time = 100 + 10 * frame;
    return 1;
}

static int now(void *context, MMU32 *time)
{
    Fixture *host = (Fixture *)context;
    *time = host->time;
    return host->clock_error ? -9 : 1;
}

static int invalidate(void *context, const MMPixelRect *bounds)
{
    Fixture *host = (Fixture *)context;
    host->invalidated = *bounds;
    ++host->invalidations;
    return 1;
}

static void test_stream(void)
{
    Fixture host = {0};
    MMVideoStream stream;
    MMVideoStreamServices services = {0, bind, start, stop, controls, playing, position, frame_for_time,
                                     time_for_frame, now, invalidate};
    MMPixelRect bounds = {4, 5, 11, 20}, empty = {4, 5, 4, 20};
    int stopped;
    services.context = &host;
    mm_video_stream_init(&stream, 12, 10, 4);
    CHECK(stream.frame == 0 && stream.marked == -1 && stream.bounds.right == 12 && stream.bounds.bottom == 10);
    CHECK(mm_video_stream_seek(&stream, &services, 1) > 0 && stream.frame == 1 && host.stops == 1);
    host.time = 0xfffffff0UL;
    CHECK(mm_video_stream_start(&stream, &services, &bounds) == 1);
    CHECK(host.bound && host.started == 1 && stream.origin == 0xffffff82UL);
    CHECK(mm_video_stream_tick(&stream, &services) > 0 && host.sampled == 110);
    CHECK(host.invalidations == 1 && host.invalidated.left == 4 && host.invalidated.bottom == 20);
    CHECK(mm_video_stream_tick(&stream, &services) > 0 && host.invalidations == 1);
    host.time = 16;
    CHECK(mm_video_stream_tick(&stream, &services) > 0 && host.sampled == 142);
    CHECK(stream.frame == 3 && stream.marked == 3 && !host.bound && !stream.playing && host.stops == 3);
    CHECK(host.invalidations == 2);

    CHECK(mm_video_stream_seek(&stream, &services, 1) > 0);
    host.controlled = host.playing = 1;
    host.position = 2;
    CHECK(mm_video_stream_start(&stream, &services, &empty) == 1);
    CHECK(!mm_video_stream_drawable(&stream, 1) && mm_video_stream_drawable(&stream, 0));
    CHECK(mm_video_stream_playing(&stream, &services) == 1);
    CHECK(mm_video_stream_position(&stream, &services) > 0 && stream.frame == 2);
    CHECK(mm_video_stream_tick(&stream, &services) > 0 && host.invalidations == 3);
    host.playing = 0;
    host.position = 6;
    CHECK(mm_video_stream_tick(&stream, &services) > 0);
    CHECK(!stream.playing && !host.bound && stream.marked == 3 && stream.frame == 6 && host.invalidations == 4);

    CHECK(mm_video_stream_seek(&stream, &services, 0) > 0);
    host.refuse_start = 1;
    CHECK(mm_video_stream_start(&stream, &services, NULL) == 0 && !host.bound && !stream.playing);
    host.refuse_start = 0;
    stopped = host.stops;
    host.clock_error = 1;
    CHECK(mm_video_stream_start(&stream, &services, NULL) == -9);
    CHECK(host.stops == stopped + 2 && !host.bound && !stream.playing);
    services.stop = NULL;
    CHECK(mm_video_stream_stop(&stream, &services) > 0 && host.stops == stopped + 2);
}

typedef struct WindowFixture
{
    char calls[16];
    int count, fail_open, fail_info, fail_start, stopped;
    MMI32 x, y;
    MMU32 generation;
    MMPixelRect moved;
} WindowFixture;

static void window_call(WindowFixture *host, char call)
{
    CHECK(host->count + 1 < (int)sizeof(host->calls));
    host->calls[host->count++] = call;
    host->calls[host->count] = '\0';
}

static void window_expect(WindowFixture *host, const char *calls)
{
    CHECK(strcmp(host->calls, calls) == 0);
    host->count = 0;
    host->calls[0] = '\0';
}

static int window_open(void *context, void *source)
{
    WindowFixture *host = (WindowFixture *)context;
    CHECK(source == context);
    window_call(host, 'O');
    return !host->fail_open;
}

static void window_close(void *context)
{
    window_call((WindowFixture *)context, 'C');
}

static void window_suspend(void *context, int suspend)
{
    window_call((WindowFixture *)context, suspend ? 'S' : 'U');
}

static int window_info(void *context, MMI32 *frames, MMPixelRect *source)
{
    WindowFixture *host = (WindowFixture *)context;
    MMPixelRect bounds = {2, 3, 18, 12};
    window_call(host, 'I');
    *frames = 27;
    *source = bounds;
    return !host->fail_info;
}

static void window_origin(void *context, MMI32 *x, MMI32 *y)
{
    WindowFixture *host = (WindowFixture *)context;
    *x = host->x;
    *y = host->y;
}

static void window_move(void *context, const MMPixelRect *rect)
{
    WindowFixture *host = (WindowFixture *)context;
    window_call(host, 'M');
    host->moved = *rect;
}

static void window_show(void *context)
{
    window_call((WindowFixture *)context, 'V');
}

static MMU32 window_palette(void *context)
{
    return ((WindowFixture *)context)->generation;
}

static void window_realize(void *context)
{
    WindowFixture *host = (WindowFixture *)context;
    window_call(host, 'R');
    ++host->generation;
}

static int window_start(void *context)
{
    WindowFixture *host = (WindowFixture *)context;
    window_call(host, 'B');
    return !host->fail_start;
}

static void window_pause(void *context)
{
    window_call((WindowFixture *)context, 'P');
}

static int window_stopped(void *context)
{
    WindowFixture *host = (WindowFixture *)context;
    window_call(host, 'T');
    return host->stopped;
}

static void test_window(void)
{
    WindowFixture host = {0};
    MMVideoWindow window = {0};
    MMVideoWindowServices services = {0, window_open, window_close, window_suspend, window_info,
                                      window_origin, window_move, window_show, window_palette, window_realize,
                                      window_start, window_pause, window_stopped};
    MMPixelRect custom = {3, 2, 23, 22};
    MMPixelRect empty = {1, 1, 1, 10}, other_empty = {9, 12, 20, 8};

    services.context = &host;
    host.fail_open = 1;
    CHECK(!mm_video_window_open(&window, &services, &host));
    mm_video_window_close(&window, &services);
    window_expect(&host, "O");

    host.fail_open = 0;
    host.fail_info = 1;
    CHECK(!mm_video_window_open(&window, &services, &host));
    mm_video_window_close(&window, &services);
    mm_video_window_close(&window, &services);
    window_expect(&host, "OSICU");

    host.fail_info = 0;
    host.x = 10;
    host.y = 20;
    CHECK(mm_video_window_open(&window, &services, &host));
    CHECK(window.width == 16 && window.height == 9 && window.frames == 27);
    CHECK(!mm_video_window_playing(&window, &services));
    mm_video_window_place(&window, &services);
    CHECK(host.moved.left == 12 && host.moved.top == 23 && host.moved.right == 28 && host.moved.bottom == 32);
    mm_video_window_place(&window, &services);
    window_expect(&host, "OSIRMV");

    ++host.generation;
    CHECK(mm_video_window_start(&window, &services, &custom));
    CHECK(host.moved.left == 13 && host.moved.top == 22 && host.moved.right == 33 && host.moved.bottom == 42);
    CHECK(mm_video_window_playing(&window, &services));
    window_expect(&host, "MRBT");

    host.fail_start = 1;
    CHECK(!mm_video_window_start(&window, &services, NULL));
    CHECK(!mm_video_window_playing(&window, &services));
    CHECK(host.moved.left == 10 && host.moved.top == 20 && host.moved.right == 26 && host.moved.bottom == 29);
    window_expect(&host, "PMB");

    host.fail_start = 0;
    CHECK(mm_video_window_start(&window, &services, NULL));
    host.stopped = 1;
    CHECK(!mm_video_window_playing(&window, &services));
    mm_video_window_stop(&window, &services);
    window_expect(&host, "BT");

    mm_video_window_bounds(&window, &empty);
    mm_video_window_place(&window, &services);
    mm_video_window_bounds(&window, &other_empty);
    mm_video_window_place(&window, &services);
    mm_video_window_bounds(&window, NULL);
    mm_video_window_place(&window, &services);
    host.x = 4;
    mm_video_window_place(&window, &services);
    CHECK(host.moved.left == 4 && host.moved.right == 20);
    mm_video_window_close(&window, &services);
    window_expect(&host, "MMMCU");
}

static void test_pcm(void)
{
    MMVideoPcmWindow window;
    CHECK(mm_video_pcm_window(100, 200, 1000, 2, 150, 600, &window));
    CHECK(window.bytes == 400 && window.byte_rate == 2000 && window.source_offset == 0 &&
          window.destination_offset == 100 && window.copy_bytes == 300);
    CHECK(mm_video_pcm_window(100, 200, 1000, 2, 50, 600, &window));
    CHECK(window.source_offset == 100 && window.destination_offset == 0 && window.copy_bytes == 400);
    CHECK(mm_video_pcm_window(100, 200, 1000, 2, 800, 600, &window));
    CHECK(window.destination_offset == window.bytes && window.copy_bytes == 0);
    CHECK(mm_video_pcm_window(2000, 200, 1000, 2, 50, 600, &window));
    CHECK(window.source_offset == 600 && window.copy_bytes == 0);
    CHECK(mm_video_pcm_window(0, 1, 44100, 4, 0, 119, &window));
    CHECK(window.bytes == 180 && window.copy_bytes == 116);
    CHECK(!mm_video_pcm_window(0, 0x7fffffffL, 44100, 4, 0, 119, &window) && window.bytes == 180);
    CHECK(!mm_video_pcm_window(-1, 3, 44100, 4, 0, 119, &window));
}

typedef struct PcmQueue
{
    unsigned char bytes[14000];
    const unsigned char *borrowed;
    MMU32 used, copy;
    unsigned writes, source_writes, fail_at;
} PcmQueue;

static int write_pcm(void *context, const void *bytes, MMU32 count)
{
    PcmQueue *queue = (PcmQueue *)context;
    CHECK(count && count <= sizeof(queue->bytes) - queue->used);
    if (bytes == queue->borrowed)
    {
        CHECK(count == queue->copy);
        ++queue->source_writes;
    }
    else
        CHECK(count <= 4096);
    if (++queue->writes == queue->fail_at)
        return -1;
    memcpy(queue->bytes + queue->used, bytes, count);
    queue->used += count;
    return 1;
}

static void test_pcm_queue(void)
{
    static const MMI32 starts[] = {0, 1105, 2500};
    unsigned char source_bytes[776], expected[14000];
    MMAviAudio source = {0};
    MMVideoPcmWindow window;
    PcmQueue queue;
    unsigned i, j, failure, writes;
    source.rate = 1000;
    source.start = 1100;
    source.pcm = source_bytes;
    for (i = 0; i < sizeof(source_bytes); ++i)
        source_bytes[i] = (unsigned char)(1 + i % 97);
    for (source.bits = 8; source.bits <= 16; source.bits += 8)
        for (source.channels = 1; source.channels <= 2; ++source.channels)
            for (j = 0; j < sizeof(starts) / sizeof(starts[0]); ++j)
            {
                source.pcm_bytes = sizeof(source_bytes);
                CHECK(mm_video_pcm_prepare(&source, starts[j], 3300, &window));
                CHECK(window.bytes == 3300 * source.channels * (source.bits / 8));
                memset(expected, source.bits == 8 ? 128 : 0, window.bytes);
                memcpy(expected + window.destination_offset, source.pcm + window.source_offset, window.copy_bytes);
                memset(&queue, 0, sizeof(queue));
                queue.borrowed = source.pcm + window.source_offset;
                queue.copy = window.copy_bytes;
                CHECK(mm_video_pcm_queue(&source, &window, &queue, write_pcm));
                CHECK(queue.used == window.bytes && !memcmp(queue.bytes, expected, window.bytes));
                CHECK(queue.source_writes == (window.copy_bytes ? 1u : 0u));
                if (j == 0)
                {
                    CHECK(window.destination_offset && window.copy_bytes);
                    writes = queue.writes;
                    for (failure = 1; failure <= writes; ++failure)
                    {
                        queue.used = queue.writes = queue.source_writes = 0;
                        queue.fail_at = failure;
                        CHECK(!mm_video_pcm_queue(&source, &window, &queue, write_pcm));
                        CHECK(queue.writes == failure && queue.used < window.bytes);
                    }
                }
            }

    memset(&queue, 0, sizeof(queue));
    source.bits = 8;
    source.channels = 1;
    source.pcm = NULL;
    CHECK(!mm_video_pcm_prepare(&source, 0, 10, &window));
    source.pcm_bytes = 0;
    CHECK(mm_video_pcm_prepare(&source, 0, 10, &window));
    CHECK(mm_video_pcm_queue(&source, &window, &queue, write_pcm));
    CHECK(queue.used == 10 && queue.bytes[0] == 128 && queue.bytes[9] == 128);
    window.copy_bytes = 1;
    CHECK(!mm_video_pcm_queue(&source, &window, &queue, write_pcm) && queue.writes == 1);
}

static MMI32 frame_at(void *context, MMI32 time)
{
    *(MMI32 *)context = time;
    return time / 100;
}

static MMAudioCounter ms(MMU32 milliseconds)
{
    return mm_audio_count_multiply(milliseconds, 1000000UL);
}

static void test_device(void)
{
    MMVideoDeviceClock clock = {0};
    MMU32 consumed;
    MMI32 requested = -1;
    CHECK(!mm_video_device_prepare(&clock, 12, 12, 100, 1100));
    CHECK(mm_video_device_prepare(&clock, 2, 12, 100, 1100));
    mm_video_device_begin(&clock, ms(50), 4000, 4000, 100, 1000);
    CHECK(mm_video_device_update(&clock, ms(300), 2000, &requested, frame_at, &consumed) == MM_VIDEO_ADVANCED);
    CHECK(consumed == 2000 && requested == 500 && clock.position == 5);
    CHECK(mm_video_device_update(&clock, ms(700), 0, &requested, frame_at, &consumed) == MM_VIDEO_ADVANCED);
    CHECK(consumed == 2000 && requested == 1000 && clock.position == 10 && clock.playing);
    CHECK(mm_video_device_update(&clock, ms(750), 0, &requested, frame_at, &consumed) == MM_VIDEO_ADVANCED);
    CHECK(!consumed && requested == 1050 && clock.position == 10);
    CHECK(mm_video_device_update(&clock, ms(800), 0, &requested, frame_at, &consumed) == MM_VIDEO_FINISHED);
    CHECK(!clock.playing && requested == 1100 && clock.position == 11);
    CHECK(mm_video_device_update(&clock, ms(900), 0, &requested, frame_at, &consumed) == MM_VIDEO_INACTIVE);

    CHECK(mm_video_device_prepare(&clock, 2, 12, 100, 1100));
    mm_video_device_begin(&clock, ms(5000), 0, 0, 0, 0);
    CHECK(mm_video_device_update(&clock, ms(5001), 0, &requested, frame_at, &consumed) == MM_VIDEO_ADVANCED);
    CHECK(requested == 101 && clock.position == 2);
    CHECK(mm_video_device_update(&clock, ms(6000), 0, &requested, frame_at, &consumed) == MM_VIDEO_FINISHED);
    CHECK(clock.position == 11);
    CHECK(mm_video_device_prepare(&clock, 2, 12, 100, 1100));
    mm_video_device_begin(&clock, ms(7000), 4000, 4000, 100, 1000);
    CHECK(mm_video_device_update(&clock, ms(7010), 4001, &requested, frame_at, &consumed) == MM_VIDEO_QUEUE_ERROR);
    CHECK(!clock.playing && !consumed && clock.position == 2);
}

typedef struct DeviceFixture
{
    char events[32];
    size_t count;
    char fail;
    int opened;
    MMI32 remaining, frequency;
    MMU32 now, queued;
    float gain;
} DeviceFixture;

static int record_device(DeviceFixture *host, char action)
{
    CHECK(host->count + 1 < sizeof(host->events));
    host->events[host->count++] = action;
    return host->fail != action;
}

static void expect_device(DeviceFixture *host, const char *expected)
{
    host->events[host->count] = '\0';
    CHECK(strcmp(host->events, expected) == 0);
    host->count = 0;
}

static MMAudioCounter device_now(void *context)
{
    DeviceFixture *host = (DeviceFixture *)context;
    record_device(host, 'N');
    return ms(host->now);
}

static MMI32 device_frame(void *context, MMI32 time)
{
    record_device((DeviceFixture *)context, 'P');
    return time / 100;
}

static int device_initialize(void *context)
{
    return record_device((DeviceFixture *)context, 'I');
}

static void *device_open(void *context, const MMAviAudio *source)
{
    DeviceFixture *host = (DeviceFixture *)context;
    CHECK(!host->opened && source->rate == 1000 && source->bits == 8);
    if (!record_device(host, 'O'))
        return NULL;
    host->opened = 1;
    host->queued = 0;
    return host;
}

static int device_write(void *handle, const void *data, MMU32 bytes)
{
    DeviceFixture *host = (DeviceFixture *)handle;
    CHECK(host->opened && data && bytes);
    if (!record_device(host, 'W'))
        return 0;
    host->queued += bytes;
    return 1;
}

static int device_flush(void *handle)
{
    DeviceFixture *host = (DeviceFixture *)handle;
    CHECK(host->opened && host->queued == 1000);
    return record_device(host, 'F');
}

static int device_monitor(void *handle)
{
    return record_device((DeviceFixture *)handle, 'M');
}

static int device_format(void *handle, MMI32 *frames, MMI32 *frequency)
{
    DeviceFixture *host = (DeviceFixture *)handle;
    *frames = 100;
    *frequency = host->frequency;
    return record_device(host, 'T');
}

static int device_gain(void *handle, float gain)
{
    DeviceFixture *host = (DeviceFixture *)handle;
    if (!record_device(host, 'G'))
        return 0;
    host->gain = gain;
    return 1;
}

static int device_resume(void *handle)
{
    return record_device((DeviceFixture *)handle, 'R');
}

static MMI32 device_remaining(void *handle)
{
    DeviceFixture *host = (DeviceFixture *)handle;
    record_device(host, 'Q');
    return host->remaining;
}

static void device_close(void *handle)
{
    DeviceFixture *host = (DeviceFixture *)handle;
    CHECK(host->opened);
    record_device(host, 'C');
    host->opened = 0;
}

static void test_device_playback(void)
{
    static const unsigned char pcm[100] = {129};
    static const struct
    {
        char fail;
        MMI32 frequency;
        const char *events;
    } failures[] = {
        {'I', 1000, "I"}, {'O', 1000, "IO"}, {'W', 1000, "IOWC"}, {'F', 1000, "IOWWWFC"},
        {'M', 1000, "IOWWWFMC"}, {'T', 1000, "IOWWWFMTC"}, {0, -1, "IOWWWFMTC"},
        {'G', 1000, "IOWWWFMTNGC"}, {'R', 1000, "IOWWWFMTNGRC"}
    };
    DeviceFixture host = {0};
    const MMAviAudio source = {1000, 250, 1, 8, pcm, sizeof(pcm)};
    MMVideoDeviceServices services = {NULL, device_now, device_frame, device_initialize,
                                      device_open, device_write, device_flush, device_monitor,
                                      device_format, device_gain, device_resume, device_remaining, device_close};
    MMVideoDevicePlayback player;
    MMVideoDeviceProgress progress;
    unsigned i;
    services.context = &host;
    mm_video_playback_init(&player);
    CHECK(player.gain == 1.0f && mm_video_playback_gain(&player, &services, 0.75f));
    for (i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i)
    {
        host.fail = failures[i].fail;
        host.frequency = failures[i].frequency;
        CHECK(!mm_video_playback_start(&player, &services, 2, 12, 200, 1200, &source, &progress));
        CHECK(progress.status == MM_VIDEO_INACTIVE && !progress.consumed);
        CHECK(!player.device && !host.opened && !player.clock.playing && player.clock.position == 2);
        expect_device(&host, failures[i].events);
    }

    host.fail = 0;
    host.now = 10;
    CHECK(mm_video_playback_start(&player, &services, 2, 12, 200, 1200, &source, &progress));
    expect_device(&host, "IOWWWFMTNGR");
    CHECK(player.device && player.clock.playing && player.clock.queued == 1000 && host.gain == 0.75f);
    CHECK(mm_audio_count_compare(player.clock.origin, ms(10)) == 0);
    CHECK(mm_audio_count_compare(player.clock.latency, ms(100)) == 0);
    host.fail = 'G';
    CHECK(!mm_video_playback_gain(&player, &services, 0.5f) && player.gain == 0.75f);
    expect_device(&host, "G");
    host.fail = 0;
    CHECK(mm_video_playback_gain(&player, &services, 0.75f));
    CHECK(mm_video_playback_gain(&player, &services, 0.5f) && player.gain == 0.5f && host.gain == 0.5f);
    expect_device(&host, "G");
    host.remaining = 500;
    CHECK(!mm_video_playback_start(&player, &services, 12, 12, 1200, 1200, &source, &progress));
    expect_device(&host, "NQPC");
    CHECK(progress.status == MM_VIDEO_ADVANCED && progress.consumed == 500);
    CHECK(!player.device && !host.opened && !player.clock.playing && player.clock.position == 6);

    CHECK(mm_video_playback_start(&player, &services, 2, 12, 200, 1200, &source, &progress));
    expect_device(&host, "IOWWWFMTNGR");
    host.remaining = -1;
    progress = mm_video_playback_update(&player, &services);
    expect_device(&host, "NQC");
    CHECK(progress.status == MM_VIDEO_QUEUE_ERROR && !progress.consumed && !player.device && !player.clock.playing);
    progress = mm_video_playback_stop(&player, &services);
    expect_device(&host, "");
    CHECK(progress.status == MM_VIDEO_INACTIVE);

    CHECK(mm_video_playback_start(&player, &services, 2, 12, 200, 1200, &source, &progress));
    expect_device(&host, "IOWWWFMTNGR");
    host.remaining = 0;
    host.now += 100;
    progress = mm_video_playback_update(&player, &services);
    expect_device(&host, "NQP");
    CHECK(progress.status == MM_VIDEO_ADVANCED && progress.consumed == 1000 && player.clock.playing);
    host.now += 100;
    CHECK(mm_video_playback_start(&player, &services, 2, 12, 200, 1200, NULL, &progress));
    expect_device(&host, "NQPCN");
    CHECK(progress.status == MM_VIDEO_FINISHED && !progress.consumed);
    CHECK(player.clock.playing && !player.clock.queued && !player.device && !host.opened);
    host.now += 1000;
    progress = mm_video_playback_update(&player, &services);
    expect_device(&host, "NP");
    CHECK(progress.status == MM_VIDEO_FINISHED && !progress.consumed && player.clock.position == 11);
}

enum { AVI_FILE, AVI_STREAM, AVI_DECODER, AVI_DRAWING, AVI_HANDLES };
struct NativeAviFixture;
typedef struct NativeAviHandle
{
    struct NativeAviFixture *fixture;
    int kind;
} NativeAviHandle;

typedef struct NativeAviFixture
{
    NativeAviHandle handles[AVI_HANDLES];
    char events[32], fail;
    unsigned count, live;
    MMI32 first, length, argument, sample;
    unsigned char dib;
} NativeAviFixture;

static int avi_note(NativeAviFixture *f, char event)
{
    CHECK(f->count + 1 < sizeof(f->events));
    f->events[f->count++] = event;
    return f->fail != event;
}

static void avi_expect(NativeAviFixture *f, const char *expected)
{
    f->events[f->count] = '\0';
    CHECK(strcmp(f->events, expected) == 0);
    f->count = 0;
}

static NativeAviFixture *avi_fixture(void *handle, int kind)
{
    NativeAviHandle *mock = (NativeAviHandle *)handle;
    CHECK(mock->kind == kind && (mock->fixture->live & (1u << kind)));
    return mock->fixture;
}

static void *avi_acquire(NativeAviFixture *f, int kind, char event)
{
    CHECK(!(f->live & (1u << kind)));
    if (!avi_note(f, event))
        return NULL;
    f->live |= 1u << kind;
    return &f->handles[kind];
}

static void avi_release(void *handle, int kind, char event)
{
    NativeAviFixture *f = avi_fixture(handle, kind);
    avi_note(f, event);
    f->live &= ~(1u << kind);
}

static void *avi_file(void *source) { return avi_acquire((NativeAviFixture *)source, AVI_FILE, 'F'); }
static void *avi_stream(void *file) { return avi_acquire(avi_fixture(file, AVI_FILE), AVI_STREAM, 'S'); }
static void *avi_decoder(void *stream) { return avi_acquire(avi_fixture(stream, AVI_STREAM), AVI_DECODER, 'D'); }
static void *avi_drawing(void *context) { return avi_acquire((NativeAviFixture *)context, AVI_DRAWING, 'G'); }
static void avi_close_drawing(void *drawing) { avi_release(drawing, AVI_DRAWING, 'g'); }
static void avi_close_decoder(void *decoder) { avi_release(decoder, AVI_DECODER, 'd'); }
static void avi_close_stream(void *stream) { avi_release(stream, AVI_STREAM, 's'); }
static void avi_close_file(void *file) { avi_release(file, AVI_FILE, 'f'); }

static int avi_dimensions(void *file, MMI32 *width, MMI32 *height)
{
    *width = 640;
    *height = 480;
    return avi_note(avi_fixture(file, AVI_FILE), 'I');
}

static MMI32 avi_length(void *stream)
{
    NativeAviFixture *f = avi_fixture(stream, AVI_STREAM);
    return avi_note(f, 'L') ? f->length : -1;
}

static MMI32 avi_first(void *stream)
{
    NativeAviFixture *f = avi_fixture(stream, AVI_STREAM);
    return avi_note(f, 'B') ? f->first : -1;
}

static MMI32 avi_sample_to_time(void *stream, MMI32 sample)
{
    avi_note(avi_fixture(stream, AVI_STREAM), 'T');
    return sample;
}

static MMI32 avi_time_to_sample(void *stream, MMI32 time)
{
    NativeAviFixture *f = avi_fixture(stream, AVI_STREAM);
    avi_note(f, 'R');
    f->argument = time;
    return f->sample;
}

static void *avi_frame(void *decoder, MMI32 sample)
{
    NativeAviFixture *f = avi_fixture(decoder, AVI_DECODER);
    f->argument = sample;
    return avi_note(f, 'P') ? &f->dib : NULL;
}

static void test_native_avi(void)
{
    static const struct
    {
        char fail;
        const char *events;
    } failures[] = {{'F', "F"}, {'S', "FSf"}, {'D', "FSDsf"}, {'I', "FSDIdsf"},
                    {'L', "FSDILBdsf"}, {'B', "FSDILBdsf"}, {'G', "FSDILBGdsf"}};
    NativeAviFixture f = {0};
    MMNativeAviStream avi = {0};
    MMNativeAviServices services = {NULL, avi_file, avi_stream, avi_decoder, avi_dimensions, avi_length, avi_first,
                                     avi_drawing, avi_close_drawing, avi_close_decoder, avi_close_stream, avi_close_file,
                                     avi_sample_to_time, avi_time_to_sample, avi_frame};
    unsigned i;
    services.context = &f;
    for (i = 0; i < AVI_HANDLES; ++i)
    {
        f.handles[i].fixture = &f;
        f.handles[i].kind = (int)i;
    }
    f.first = f.length = 3;
    for (i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i)
    {
        f.fail = failures[i].fail;
        CHECK(!mm_native_avi_open(&avi, &services, &f) && !f.live);
        CHECK(!avi.file && !avi.stream && !avi.decoder && !avi.drawing);
        CHECK(!avi.width && !avi.height && !avi.frames && !avi.start);
        avi_expect(&f, failures[i].events);
    }
    f.fail = 0;
    CHECK(mm_native_avi_open(&avi, &services, &f) && f.live == 15);
    avi_expect(&f, "FSDILBG");
    CHECK(avi.width == 640 && avi.height == 480 && avi.start == 3 && avi.frames == 3);
    CHECK(mm_native_avi_time_for_frame(&avi, &services, -1) == 2);
    CHECK(mm_native_avi_time_for_frame(&avi, &services, avi.frames) == 6);
    CHECK(mm_native_avi_time_for_frame(&avi, &services, 0x7fffffffL) == -1);
    f.sample = -1;
    CHECK(mm_native_avi_frame_for_time(&avi, &services, 0xffffffffUL) == -4 && f.argument == -1);
    f.sample = -2147483647L - 1L;
    CHECK(mm_native_avi_frame_for_time(&avi, &services, 0) == 0x7ffffffdL);
    CHECK(!mm_native_avi_frame(&avi, &services, -1) && !mm_native_avi_frame(&avi, &services, avi.frames));
    CHECK(mm_native_avi_frame(&avi, &services, 2) == &f.dib && f.argument == 5);
    f.fail = 'P';
    CHECK(!mm_native_avi_frame(&avi, &services, 0) && f.argument == 3);
    avi_expect(&f, "TTRRPP");
    f.fail = 'S';
    CHECK(!mm_native_avi_open(&avi, &services, &f) && !f.live);
    avi_expect(&f, "gdsfFSf");
    CHECK(mm_native_avi_time_for_frame(&avi, &services, 0) == -1);
    CHECK(mm_native_avi_frame_for_time(&avi, &services, 0) == -1 && !mm_native_avi_frame(&avi, &services, 0));
    f.fail = 0;
    f.first = 0x7fffffffL;
    CHECK(mm_native_avi_open(&avi, &services, &f));
    CHECK(mm_native_avi_frame(&avi, &services, 0) == &f.dib && f.argument == f.first);
    CHECK(!mm_native_avi_frame(&avi, &services, 1));
    CHECK(!mm_native_avi_open(&avi, &services, NULL) && !f.live);
    mm_native_avi_close(&avi, &services);
    avi_expect(&f, "FSDILBGPgdsf");
}

int main(void)
{
    test_stream_open();
    test_stream();
    test_window();
    test_pcm();
    test_pcm_queue();
    test_device();
    test_device_playback();
    test_native_avi();
    return EXIT_SUCCESS;
}
