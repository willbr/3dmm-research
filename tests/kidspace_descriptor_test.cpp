/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <utility>
#include <vector>
#include "kidspace_descriptor.h"
#include "mbmp.h"
#include "mm/help_text.h"
#include "mm/kidspace_animation.h"
#include "mm/kidspace_bitmap.h"
#include "mm/kidspace_fill.h"
#include "mm/kidspace_filter.h"
#include "mm/kidspace_modal.h"
#include "mm/kidspace_mouse.h"
#include "mm/kidspace_object.h"
#include "mm/kidspace_placement.h"
#include "mm/kidspace_routing.h"
#include "mm/kidspace_sound.h"
#include "mm/sound_resource.h"
#include "mm/kidspace_tile.h"
#include "mm/kidspace_video.h"
#include "mm/kidspace_world.h"
#include "mm/script_kidspace.h"
#include "mm/script_resource.h"
#include "mm/string_wire.h"
#if defined(_WINDOWS_) || defined(_INC_WINDOWS) || defined(FRAME_H) || defined(GOB_H)
#error Kidspace descriptor readers must not import the SDK or GUI
#endif
ASSERTNAME
void WarnProc(schar *, LegacyLong, schar *)
{
}
bool FAssertProc(schar *file, LegacyLong line, schar *message, void *, LegacyLong)
{
    std::fprintf(stderr, "%s:%d %s\n", file, static_cast<int>(line), message ? message : "");
    std::_Exit(2);
}
#define CHECK(value)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(value))                                                                                                  \
        {                                                                                                              \
            std::fprintf(stderr, "Descriptor check failed at %d\n", __LINE__);                                         \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (false)
static void Word(std::vector<byte> &bytes, LegacyUlong value, bool big, unsigned count = 4)
{
    for (unsigned i = 0; i < count; ++i)
        bytes.push_back(static_cast<byte>(value >> (8 * (big ? count - i - 1 : i))));
}

static void ReadCursorRows(MMKidspaceDescriptor *descriptor, std::initializer_list<MMKidspaceCursor> rows)
{
    std::vector<byte> bytes;
    Word(bytes, 1, false, 2);
    Word(bytes, 0x0303, false, 2);
    for (int i = 0; i < 5; ++i)
        Word(bytes, 0, false);
    for (const auto &row : rows)
        for (MMU32 field : {row.grfcustMask, row.grfcust, row.grfbitSno, row.cnoCurs, row.chidScript,
                            static_cast<MMU32>(row.cidDefault), row.cnoTopic})
            Word(bytes, field, false);
    MMMemoryStream stream;
    CHECK(mm_memory_stream_init(&stream, bytes.data(), (bytes.size)()));
    CHECK(mm_kidspace_read(descriptor, &stream.stream, nullptr));
}

static void TestVideoResource()
{
    auto file = ChunkyFile::PcflCreateTemp();
    CHECK(file);
    auto resources = ChunkyResourceFile::PcrfNew(file, 4096);
    CHECK(resources);
    const auto cache = resources->CoreCache();
    const auto add = [&](const std::vector<byte> &bytes) {
        ChunkNumber number;
        CHECK(file->FAddPv(const_cast<byte *>(bytes.data()), static_cast<LegacyLong>((bytes.size)()), 'VIDE', &number));
        return number;
    };
    const auto wire = [](const std::string &name, LegacyUlong encoding, bool big, unsigned width, byte window) {
        std::vector<byte> bytes{window};
        Word(bytes, encoding, big, 2);
        Word(bytes, static_cast<LegacyUlong>((name.size)()), big, width);
        for (unsigned char ch : name)
            Word(bytes, ch, big, width);
        Word(bytes, 0, big, width);
        return bytes;
    };
    struct Host
    {
        String name;
        std::string expected = "test.avi";
        std::string events;
        char fail = 0;
        int windowed = -1;
    } host;
    const auto name = host.name.CoreWire();
    const MMKidspaceVideoServices services{
        &host,
        [](void *context) -> int {
            auto &host = *static_cast<Host *>(context);
            SZS text;
            host.name.GetSzs(text);
            CHECK(host.expected == text);
            host.events += 'F';
            return host.fail != 'F';
        },
        [](void *context, int windowed) -> void * {
            auto &host = *static_cast<Host *>(context);
            host.events += 'O';
            host.windowed = windowed;
            return host.fail == 'O' ? nullptr : &host;
        },
        [](void *context, void *player, MMI32 *width, MMI32 *height) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(player == context);
            host.events += 'S';
            *width = 320;
            *height = 196;
            return host.fail != 'S';
        },
        [](void *context, void *player) {
            CHECK(player == context);
            static_cast<Host *>(context)->events += 'R';
        }};
    const auto checkLoad = [&](ChunkNumber number, MMKidspaceVideoStatus status, const char *events, int windowed) {
        host.events.clear();
        host.windowed = -1;
        MMKidspaceVideo output{nullptr, 25, 40, -1, -2, 1};
        CHECK(mm_kidspace_video_load(cache, 'VIDE', number, &name, &services, &output) == status);
        CHECK(host.events == events && host.windowed == windowed);
        if (status == MM_KIDSPACE_VIDEO_READY)
            CHECK(output.player == &host && output.width == 320 && output.height == 196 && output.windowed == windowed &&
                  !output.suspend_depth && !output.play_on_resume);
        else
            CHECK(!output.player && output.width == 25 && output.height == 40 && output.windowed == -1 &&
                  output.suspend_depth == -2 && output.play_on_resume == 1);
    };
    const auto ansi = wire(host.expected, koskSbWin, false, 1, 0);
    const auto video = add(ansi);
    checkLoad(video, MM_KIDSPACE_VIDEO_READY, "FOS", 0);
    checkLoad(add(wire(host.expected, koskSbMac, true, 1, 0)), MM_KIDSPACE_VIDEO_READY, "FOS", 0);
    checkLoad(add(wire(host.expected, koskUniWin, false, 2, 1)), MM_KIDSPACE_VIDEO_READY, "FOS", 1);
    checkLoad(add(wire(host.expected, koskUniMac, true, 2, 0x80)), MM_KIDSPACE_VIDEO_READY, "FOS", 1);
    host.fail = 'F';
    checkLoad(video, MM_KIDSPACE_VIDEO_UNAVAILABLE, "F", -1);
    host.fail = 'O';
    checkLoad(video, MM_KIDSPACE_VIDEO_UNAVAILABLE, "FO", 0);
    host.fail = 'S';
    checkLoad(video, MM_KIDSPACE_VIDEO_UNAVAILABLE, "FOSR", 0);
    host.fail = 0;

    auto damaged = ansi;
    damaged.pop_back();
    checkLoad(add(damaged), MM_KIDSPACE_VIDEO_BAD_NAME, "", -1);
    damaged = ansi;
    damaged[4] = 0;
    checkLoad(add(damaged), MM_KIDSPACE_VIDEO_BAD_NAME, "", -1);
    damaged = ansi;
    damaged.push_back(0);
    checkLoad(add(damaged), MM_KIDSPACE_VIDEO_BAD_NAME, "", -1);
    checkLoad(add({1}), MM_KIDSPACE_VIDEO_UNAVAILABLE, "", -1);
    checkLoad(add(std::vector<byte>(518)), MM_KIDSPACE_VIDEO_UNAVAILABLE, "", -1);
    checkLoad(0xffffff00UL, MM_KIDSPACE_VIDEO_UNAVAILABLE, "", -1);

    host.expected = std::string(251, 'A') + ".avi";
    const auto packed = add(wire(host.expected, koskUniMac, true, 2, 2));
    CHECK(file->FPackData('VIDE', packed) && file->FPacked('VIDE', packed));
    checkLoad(packed, MM_KIDSPACE_VIDEO_READY, "FOS", 1);
    ReleasePpo(&resources);
    ReleasePpo(&file);
}

static void TestModalHelp()
{
    struct Host
    {
        std::string events;
        char decline, fail, cleanupFail;
        bool suspended = false, pushed = false, paused = false, world = false, routed = false;
        int selection = -1;

        int Step(char event)
        {
            events += event;
            if (event == fail)
                return -13;
            if (event == cleanupFail)
                return -17;
            return decline != event;
        }
    };
    const MMKidspaceModalServices services{
        [](void *context, int suspend) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.suspended != (suspend != 0));
            CHECK(!host.pushed && !host.paused && !host.world && !host.routed);
            host.suspended = suspend != 0;
            return host.Step(suspend ? 'V' : 'v');
        },
        [](void *context) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.suspended && !host.pushed);
            const int status = host.Step('P');
            host.pushed = status > 0;
            return status;
        },
        [](void *context, void **world) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.pushed && !host.paused && !*world);
            const int status = host.Step('C');
            if (status)
            {
                *world = &host;
                host.world = true;
            }
            return status;
        },
        [](void *context, int pause) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.world && !host.routed && host.paused != (pause != 0));
            host.paused = pause != 0;
            return host.Step(pause ? 'A' : 'a');
        },
        [](void *context, void *world) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.paused && host.world && (world == &host || !world));
            host.routed = world != nullptr;
            return host.Step(world ? 'M' : 'm');
        },
        [](void *context, void *world, MMU32 topic) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.routed && world == context && topic == 0xffeedd98U);
            return host.Step('T');
        },
        [](void *context) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.routed && host.paused && host.selection == -1);
            host.selection = 3;
            return host.Step('L');
        },
        [](void *context, void *world) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.world && world == &host && !host.routed && !host.paused);
            host.world = false;
            return host.Step('D');
        },
        [](void *context) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.pushed && host.suspended && !host.world && !host.routed);
            host.pushed = false;
            return host.Step('p');
        }};
    const auto run = [&](char decline, char fail, char cleanupFail, int result, int selection, const char *events) {
        Host host{{}, decline, fail, cleanupFail};
        CHECK(mm_kidspace_modal_topic(0xffeedd98U, &services, &host) == result);
        CHECK(host.events == events && host.selection == selection && !host.suspended);
    };
    run(0, 0, 0, 1, 3, "VPCAMTLmaDpv");
    run('P', 0, 0, 0, -1, "VPv");
    run('C', 0, 0, 0, -1, "VPCpv");
    run('T', 0, 0, 0, -1, "VPCAMTmaDpv");
    run('L', 0, 0, 0, 3, "VPCAMTLmaDpv");
    run(0, 'V', 0, -13, -1, "Vv");
    run(0, 'C', 0, -13, -1, "VPCDpv");
    run(0, 'A', 0, -13, -1, "VPCAaDpv");
    run(0, 'M', 0, -13, -1, "VPCAMmaDpv");
    run(0, 'L', 'a', -13, 3, "VPCAMTLmaDpv");
    run(0, 0, 'p', -17, 3, "VPCAMTLmaDpv");
}

static void TestVideoPlayback()
{
    struct Host
    {
        std::string events;
        MMPixelRect played{};
        bool playing = false, failSize = false;
        int playResult = 1;
    } host;
    const MMKidspaceVideoPlaybackServices playback{
        [](void *context, void *player, MMI32 *width, MMI32 *height) {
            auto &host = *static_cast<Host *>(context);
            CHECK(player == context);
            host.events += 'S';
            *width = 320;
            *height = 196;
            return host.failSize ? -1 : 1;
        },
        [](void *context, void *player) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(player == context);
            host.events += 'Q';
            return host.playing;
        },
        [](void *context, void *player, const MMPixelRect *bounds) {
            auto &host = *static_cast<Host *>(context);
            CHECK(player == context);
            host.events += 'P';
            host.played = *bounds;
            host.playing = host.playResult > 0;
            return host.playResult;
        },
        [](void *context, void *player) {
            auto &host = *static_cast<Host *>(context);
            CHECK(player == context);
            host.events += 'T';
            host.playing = false;
            return 1;
        },
        [](void *context, void *player, const MMPixelRect *bounds) {
            CHECK(player == context && !bounds->left && !bounds->top && !bounds->right && !bounds->bottom);
            static_cast<Host *>(context)->events += 'W';
            return 1;
        },
        [](void *context, void *player) {
            CHECK(player == context);
            static_cast<Host *>(context)->events += 'R';
        }};
    for (int windowed : {0, 1})
    {
        host = {};
        MMKidspaceVideo video{&host, 320, 196, windowed, 0, 0};
        const auto play = [&] { return mm_kidspace_video_play(&video, &playback, &host); };
        const auto playing = [&] { return mm_kidspace_video_playing(&video, &playback, &host); };
        const auto suspend = [&] { return mm_kidspace_video_suspend(&video, &playback, &host); };
        const auto resume = [&] { return mm_kidspace_video_resume(&video, &playback, &host); };
        const auto resize = [&](MMI32 w, MMI32 h) { return mm_kidspace_video_resize(&video, w, h, &playback, &host); };
        CHECK(resize(200, 0) == 1 && resize(0, 154) == 1);
        CHECK(video.width == 320 && video.height == 154 && host.events == "SS");
        host.failSize = true;
        CHECK(resize(512, 400) == -1 && video.width == 320 && video.height == 154);
        MMPixelRect bounds;
        mm_kidspace_video_bounds(&video, &bounds);
        CHECK(!bounds.left && !bounds.top && bounds.right == 320 && bounds.bottom == 154);
        CHECK(mm_kidspace_video_hit(&video, 319, 153));
        CHECK(!mm_kidspace_video_hit(&video, 320, 153) && !mm_kidspace_video_hit(&video, 0, -1));

        CHECK(play() == 1 && host.played.right == 320 && host.played.bottom == 154);
        host.events.clear();
        CHECK(suspend() == 1 && suspend() == 1 && video.suspend_depth == 2 && video.play_on_resume);
        CHECK(playing() == 1 && !host.playing && host.events == (windowed ? "QTW" : "QT"));
        host.events.clear();
        CHECK(play() == 1 && host.events == "P");
        CHECK(host.played.right == (windowed ? 0 : 320) && host.played.bottom == (windowed ? 0 : 154));
        CHECK(resume() == 1 && video.suspend_depth == 1 && host.events == "P");
        CHECK(resume() == 1 && !video.suspend_depth && !video.play_on_resume && host.events == "PP");
        CHECK(host.played.right == 320 && host.played.bottom == 154);

        host.playing = false;
        host.events.clear();
        CHECK(suspend() == 1 && playing() == 0 && resume() == 1);
        CHECK(!video.play_on_resume && host.events == (windowed ? "QTWQ" : "QTQ"));
        host.events.clear();
        CHECK(resume() == 1 && video.suspend_depth == -1);
        CHECK(suspend() == 1 && video.suspend_depth == 0 && host.events.empty());

        host.playing = true;
        CHECK(suspend() == 1);
        host.playResult = 0;
        CHECK(resume() == 1 && !video.play_on_resume && host.events.back() == 'P' && !host.playing);
        host.events.clear();
        mm_kidspace_video_dispose(&video, &playback, &host);
        mm_kidspace_video_dispose(&video, &playback, &host);
        CHECK(!video.player && host.events == "R");
    }
}

static void TestFillLayout()
{
    MMKidspaceFill fill{{-2, -7, 5, 2}, -1, 0x0100ff00, {0xaa, 0x55}};
    MMKidspaceFillLayout layout;
    mm_kidspace_fill_init(&layout, &fill);
    MMPixelRect rect;
    const auto checkRect = [&](MMI32 left, MMI32 top, MMI32 right, MMI32 bottom) {
        CHECK(rect.left == left && rect.top == top && rect.right == right && rect.bottom == bottom);
    };
    mm_kidspace_fill_bounds(&layout, &rect);
    checkRect(-2, -7, 5, 2);
    mm_kidspace_fill_resize(&layout, 8, 2);
    mm_kidspace_fill_bounds(&layout, &rect);
    checkRect(-2, -3, 6, -1);
    mm_kidspace_fill_content_bounds(&layout, &rect);
    checkRect(0, 0, 8, 2);
    CHECK(mm_kidspace_fill_contains(&layout, 0, 0) && mm_kidspace_fill_contains(&layout, 7, 1));
    CHECK(!mm_kidspace_fill_contains(&layout, -1, 0) && !mm_kidspace_fill_contains(&layout, 8, 1));
    CHECK(!mm_kidspace_fill_contains(&layout, 0, -1) && !mm_kidspace_fill_contains(&layout, 7, 2));

    const MMPixelRect partial{-1, 1, 3, 8}, touching{8, 0, 10, 2}, empty{1, 1, 1, 2};
    CHECK(mm_kidspace_fill_draw_rect(&layout, &partial, &rect));
    checkRect(0, 1, 3, 2);
    CHECK(!mm_kidspace_fill_draw_rect(&layout, &touching, &rect));
    CHECK(!mm_kidspace_fill_draw_rect(&layout, &empty, &rect));
    checkRect(0, 1, 3, 2);
    mm_kidspace_fill_resize(&layout, 0, 2);
    mm_kidspace_fill_bounds(&layout, &rect);
    checkRect(-2, -3, 5, -1);
    mm_kidspace_fill_resize(&layout, 8, 0);
    mm_kidspace_fill_bounds(&layout, &rect);
    checkRect(-2, -7, 6, 2);

    fill.background = -1;
    mm_kidspace_fill_init(&layout, &fill);
    CHECK(mm_kidspace_fill_contains(&layout, 1, 1));
    CHECK(!mm_kidspace_fill_draw_rect(&layout, &partial, &rect));
    checkRect(-2, -7, 6, 2);
    fill.foreground = -16777216; // Invert is a drawable ink.
    mm_kidspace_fill_init(&layout, &fill);
    CHECK(mm_kidspace_fill_draw_rect(&layout, &partial, &rect));
    checkRect(0, 1, 3, 8);
    fill.rect.left = fill.rect.right;
    mm_kidspace_fill_init(&layout, &fill);
    CHECK(!mm_kidspace_fill_contains(&layout, 0, 0) && !mm_kidspace_fill_draw_rect(&layout, &partial, &rect));
    checkRect(0, 1, 3, 8);
}

static void TestBitmapRepresentation()
{
    const byte source[] = {1, 2, 0, 4, 5, 0, 7, 8, 9, 10, 11, 12};
    const RC image(0, 0, 4, 3);
    auto file = ChunkyFile::PcflCreateTemp();
    CHECK(file);
    const auto add = [&](ChunkTagOrType type, bool mask) {
        auto owner = NewMaskedBitmap(source, 4, 3, &image, 4, -2, 0, mask ? fmbmpMask : fmbmpNil, 31);
        DataBlock block;
        ChunkNumber number;
        CHECK(owner && file->FAdd(MaskedBitmapSize(owner), type, &number, &block));
        CHECK(WriteMaskedBitmap(owner, &block));
        ReleaseMaskedBitmap(&owner);
        return number;
    };
    const auto colour = add(kctgMbmp, false), mask = add(kctgMask, true);
    auto resources = ChunkyResourceFile::PcrfNew(file, 4096);
    CHECK(resources);
    auto cache = resources->CoreCache();
    MMKidspaceBitmap sprite, stencil, missing;
    mm_kidspace_bitmap_init(&sprite, cache, kctgMbmp, colour, ReadCachedMaskedBitmap);
    mm_kidspace_bitmap_init(&stencil, cache, kctgMask, mask, ReadCachedMaskedBitmap);
    mm_kidspace_bitmap_init(&missing, cache, kctgMbmp, 0xffffff01U, ReadCachedMaskedBitmap);
    ReleasePpo(&resources);
    const auto cached = [&](MMU32 type, MMU32 number) {
        return static_cast<PMaskedBitmapMBMP>(mm_resource_cache_find(cache, type, number, ReadCachedMaskedBitmap, 0));
    };

    int drawn = 0;
    const MMKidspaceBitmapDraw draw = [](void *context, MMMaskedOwner *owner, const MMPixelRect *rect) {
        CHECK(owner && rect->left == 0 && rect->top == 0 && rect->right == 4 && rect->bottom == 3);
        ++*static_cast<int *>(context);
    };
    CHECK(!cached(kctgMbmp, colour) && !cached(kctgMask, mask));
    CHECK(mm_kidspace_bitmap_draw(&stencil, draw, &drawn) == 0 && !cached(kctgMask, mask));
    CHECK(mm_kidspace_bitmap_draw(&sprite, draw, &drawn) == 1 && drawn == 1);
    for (const auto *bitmap : {&sprite, &stencil})
    {
        MMPixelRect bounds;
        CHECK(mm_kidspace_bitmap_bounds(bitmap, 0, &bounds) == 1);
        CHECK(bounds.left == -4 && bounds.top == 2 && bounds.right == 0 && bounds.bottom == 5);
        CHECK(mm_kidspace_bitmap_bounds(bitmap, 1, &bounds) == 1);
        CHECK(bounds.left == 0 && bounds.top == 0 && bounds.right == 4 && bounds.bottom == 3);
        CHECK(mm_kidspace_bitmap_hit(bitmap, 0, 0) == 1 && mm_kidspace_bitmap_hit(bitmap, 3, 2) == 1);
        CHECK(mm_kidspace_bitmap_hit(bitmap, 2, 0) == 0 && mm_kidspace_bitmap_hit(bitmap, 1, 1) == 0);
        CHECK(mm_kidspace_bitmap_hit(bitmap, -1, 0) == 0 && mm_kidspace_bitmap_hit(bitmap, 4, 0) == 0);
    }
    MMPixelRect bounds{1, 2, 3, 4};
    CHECK(mm_kidspace_bitmap_draw(&missing, draw, &drawn) == MM_KIDSPACE_BITMAP_MISSING && drawn == 1);
    CHECK(mm_kidspace_bitmap_hit(&missing, 2, 1) == MM_KIDSPACE_BITMAP_MISSING);
    CHECK(mm_kidspace_bitmap_bounds(&missing, 0, &bounds) == MM_KIDSPACE_BITMAP_MISSING);
    CHECK(bounds.left == 0 && bounds.top == 0 && bounds.right == 0 && bounds.bottom == 0);

    auto held = cached(kctgMbmp, colour);
    CHECK(held && mm_masked_owner_binding(held)->priority == MM_RESOURCE_NORMAL_PRIORITY);
    sprite.streaming = 1;
    mm_kidspace_bitmap_dispose(&sprite);
    CHECK(mm_masked_owner_binding(held)->priority == MM_RESOURCE_TOSS_PRIORITY);
    ReleaseMaskedBitmap(&held);
    CHECK(!cached(kctgMbmp, colour));
    mm_kidspace_bitmap_dispose(&stencil);
    held = cached(kctgMask, mask);
    CHECK(held && mm_masked_owner_binding(held)->priority == MM_RESOURCE_NORMAL_PRIORITY);
    ReleaseMaskedBitmap(&held);

    MMKidspaceTile record{{0, 0, 1, 1, 1, 1, 1, 1, 0}, {0, 0, 1, 1, 1, 0, 1, 1, 0}, 4, 3, colour};
    MMKidspaceTiledBitmap tile;
    mm_kidspace_tiled_bitmap_init(&tile, &record, cache, ReadCachedMaskedBitmap);
    mm_kidspace_tile_resize(&tile.layout, 6, 5);
    CHECK(mm_kidspace_tiled_bitmap_hit(&tile, 6, 0) == 0 && !cached(kctgMbmp, colour));
    CHECK(mm_kidspace_tiled_bitmap_hit(&tile, 2, 0) == 1 && mm_kidspace_tiled_bitmap_hit(&tile, 3, 0) == 0);
    CHECK(mm_kidspace_tiled_bitmap_hit(&tile, 2, 2) == 0 && mm_kidspace_tiled_bitmap_hit(&tile, 2, 3) == 1);
    CHECK(mm_kidspace_tiled_bitmap_bounds(&tile, &bounds) == 1);
    CHECK(bounds.left == -6 && bounds.top == 2 && bounds.right == 0 && bounds.bottom == 7);

    struct TileDraw
    {
        MMMaskedOwner *owner;
        MMPixelRect clips[6], destinations[6];
        int count, stop;
    } trace{};
    held = cached(kctgMbmp, colour);
    CHECK(held);
    trace.owner = held;
    const MMKidspaceTiledBitmapDraw drawCell = [](void *context, MMMaskedOwner *owner, const MMPixelRect *clip,
                                                  const MMPixelRect *destination) -> int {
        auto &trace = *static_cast<TileDraw *>(context);
        CHECK(owner == trace.owner && trace.count < 6);
        trace.clips[trace.count] = *clip;
        trace.destinations[trace.count] = *destination;
        return ++trace.count != trace.stop;
    };
    const MMPixelRect clip{1, 0, 5, 3}, empty{6, 0, 7, 4};
    CHECK(mm_kidspace_tiled_bitmap_draw(&tile, &clip, drawCell, &trace) == 1 && trace.count == 6);
    const auto &first = trace.clips[0], &last = trace.clips[5], &destination = trace.destinations[5];
    CHECK(first.left == 1 && first.top == 0 && first.right == 2 && first.bottom == 2);
    CHECK(last.left == 3 && last.top == 2 && last.right == 5 && last.bottom == 3);
    CHECK(destination.left == 1 && destination.top == 1 && destination.right == 5 && destination.bottom == 4);
    trace.count = 0;
    trace.stop = 1;
    CHECK(mm_kidspace_tiled_bitmap_draw(&tile, &clip, drawCell, &trace) == 1 && trace.count == 1);
    CHECK(mm_kidspace_tiled_bitmap_draw(&tile, &empty, drawCell, &trace) == 1 && trace.count == 1);
    tile.bitmap.streaming = 1;
    mm_kidspace_bitmap_dispose(&tile.bitmap);
    CHECK(mm_masked_owner_binding(held)->priority == MM_RESOURCE_TOSS_PRIORITY);
    ReleaseMaskedBitmap(&held);
    CHECK(!cached(kctgMbmp, colour));

    record.bitmap = 0xffffff01U;
    mm_kidspace_tiled_bitmap_init(&tile, &record, cache, ReadCachedMaskedBitmap);
    CHECK(mm_kidspace_tiled_bitmap_hit(&tile, 4, 0) == 0);
    CHECK(mm_kidspace_tiled_bitmap_hit(&tile, 0, 0) == MM_KIDSPACE_BITMAP_MISSING);
    CHECK(mm_kidspace_tiled_bitmap_draw(&tile, &empty, drawCell, &trace) == MM_KIDSPACE_BITMAP_MISSING);
    CHECK(mm_kidspace_tiled_bitmap_bounds(&tile, &bounds) == MM_KIDSPACE_BITMAP_MISSING);
    CHECK(bounds.left == 0 && bounds.top == 0 && bounds.right == 4 && bounds.bottom == 3);
    mm_kidspace_bitmap_dispose(&tile.bitmap);
    mm_kidspace_bitmap_dispose(&missing);
    ReleasePpo(&file);
}

static void TestFillAndTileResources()
{
    auto file = ChunkyFile::PcflCreateTemp();
    CHECK(file);
    auto resources = ChunkyResourceFile::PcrfNew(file, 4096);
    CHECK(resources);
    const auto cache = resources->CoreCache();
    const auto add = [&](ChunkTagOrType type, std::vector<byte> bytes) {
        ChunkNumber number;
        CHECK(file->FAddPv(bytes.data(), static_cast<LegacyLong>((bytes.size)()), type, &number));
        return number;
    };
    const auto bitmap = add('MBMP', {0});
    const auto otherBitmap = add('MBMP', {1});
    const auto otherType = add('MZ  ', {0});
    for (bool big : {false, true})
    {
        std::vector<byte> fillBytes;
        const byte pattern[] = {0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01};
        Word(fillBytes, 1, big, 2);
        Word(fillBytes, 0xcdef, big, 2); // The platform marker is opaque.
        for (MMI32 field : {-7, -3, 29, 15, -16711681, 0x123456})
            Word(fillBytes, static_cast<MMU32>(field), big);
        fillBytes.insert(fillBytes.end(), std::begin(pattern), std::end(pattern));
        MMKidspaceFill fill{};
        const auto fillNumber = add('FILL', fillBytes);
        CHECK(mm_kidspace_fill_load(cache, 'FILL', fillNumber, &fill) == MM_KIDSPACE_REP_READY);
        CHECK(fill.rect.left == -7 && fill.rect.top == -3 && fill.rect.right == 29 && fill.rect.bottom == 15);
        CHECK(fill.foreground == -16711681 && fill.background == 0x123456);
        CHECK(!std::memcmp(fill.pattern, pattern, sizeof(pattern)));
        fillBytes[0] = fillBytes[1] = 0;
        fill.foreground = 70;
        CHECK(mm_kidspace_fill_load(cache, 'FILL', add('FILL', fillBytes), &fill) == MM_KIDSPACE_REP_BAD_RECORD);
        CHECK(fill.foreground == 70 && !std::memcmp(fill.pattern, pattern, sizeof(pattern)));
        fillBytes.pop_back();
        CHECK(mm_kidspace_fill_load(cache, 'FILL', add('FILL', fillBytes), &fill) == MM_KIDSPACE_REP_UNAVAILABLE);

        const short parts[][9] = {{2, 3, 7, 9, 1, -8, 0, 0, 5}, {4, 2, 6, 0, 0, 8, 10, 3, 7}};
        std::vector<byte> tileBytes;
        Word(tileBytes, 1, big, 2);
        Word(tileBytes, 0x1234, big, 2);
        for (const auto &axis : parts)
            for (short thickness : axis)
                Word(tileBytes, static_cast<MMU32>(thickness), big, 2);
        const auto tileNumber = add('TILE', tileBytes);
        MMKidspaceTile tile{};
        tile.width = 70;
        tile.bitmap = 99;
        tile.columns[0] = 55;
        CHECK(file->FAdoptChild('TILE', tileNumber, 'MZ  ', otherType, 0, false));
        CHECK(file->FAdoptChild('TILE', tileNumber, 'MBMP', bitmap, 1, false));
        CHECK(mm_kidspace_tile_load(cache, 'TILE', tileNumber, &tile) == MM_KIDSPACE_REP_MISSING_BITMAP);
        CHECK(tile.width == 70 && tile.bitmap == 99 && tile.columns[0] == 55);
        CHECK(file->FAdoptChild('TILE', tileNumber, 'MBMP', otherBitmap, 0, false));
        CHECK(file->FAdoptChild('TILE', tileNumber, 'MBMP', bitmap, 0, false));
        CHECK(mm_kidspace_tile_load(cache, 'TILE', tileNumber, &tile) == MM_KIDSPACE_REP_READY);
        CHECK(tile.width == 4 && tile.height == 21 && tile.bitmap == bitmap);
        CHECK(!std::memcmp(tile.columns, parts[0], sizeof(tile.columns)) &&
              !std::memcmp(tile.rows, parts[1], sizeof(tile.rows)));

        const auto checkBadAxis = [&](int axis, MMKidspaceTilePart part, short value) {
            auto bad = tileBytes;
            std::vector<byte> field;
            Word(field, static_cast<MMU32>(value), big, 2);
            const auto offset = 4 + (axis * 9 + part) * 2;
            bad[offset] = field[0];
            bad[offset + 1] = field[1];
            CHECK(mm_kidspace_tile_load(cache, 'TILE', add('TILE', bad), &tile) == MM_KIDSPACE_REP_BAD_RECORD);
            CHECK(tile.width == 4 && tile.height == 21 && tile.bitmap == bitmap && tile.columns[0] == 2);
        };
        checkBadAxis(0, MM_KIDSPACE_TILE_LEFT_BORDER, -1);
        checkBadAxis(1, MM_KIDSPACE_TILE_RIGHT_BORDER, -1);
        checkBadAxis(0, MM_KIDSPACE_TILE_LEFT, -1);
        checkBadAxis(1, MM_KIDSPACE_TILE_RIGHT, -1);
        checkBadAxis(0, MM_KIDSPACE_TILE_RIGHT_FLEX, -1);
        checkBadAxis(1, MM_KIDSPACE_TILE_LEFT_FLEX, -1);
        checkBadAxis(0, MM_KIDSPACE_TILE_LEFT_FLEX, 0);
        checkBadAxis(0, MM_KIDSPACE_TILE_LEFT_INCREMENT, 0);
        checkBadAxis(0, MM_KIDSPACE_TILE_RIGHT_INCREMENT, 1);
        checkBadAxis(1, MM_KIDSPACE_TILE_LEFT_INCREMENT, -1);
        checkBadAxis(1, MM_KIDSPACE_TILE_RIGHT_INCREMENT, 11);
        auto badTile = tileBytes;
        badTile.push_back(1);
        CHECK(mm_kidspace_tile_load(cache, 'TILE', add('TILE', badTile), &tile) == MM_KIDSPACE_REP_UNAVAILABLE);
        badTile = tileBytes;
        badTile[0] = badTile[1] = 0;
        CHECK(mm_kidspace_tile_load(cache, 'TILE', add('TILE', badTile), &tile) == MM_KIDSPACE_REP_BAD_RECORD);
    }

    std::vector<byte> compressible(36);
    compressible[0] = 1;
    const auto packed = add('FILL', compressible);
    CHECK(file->FPackData('FILL', packed) && file->FPacked('FILL', packed));
    MMKidspaceFill fill{};
    CHECK(mm_kidspace_fill_load(cache, 'FILL', packed, &fill) == MM_KIDSPACE_REP_READY);
    CHECK(!fill.rect.left && !fill.rect.bottom && !fill.foreground && !fill.background);
    ReleasePpo(&resources);
    ReleasePpo(&file);
}

static void TestTileLayout()
{
    const MMKidspaceTile tile{{2, 3, 4, 5, 2, 6, 7, 3, 8}, {1, 2, 3, 0, 0, 4, 5, 2, 7}, 18, 14, 0};
    MMKidspaceTileLayout layout;
    mm_kidspace_tile_init(&layout, &tile);

    MMPixelRect bounds;
    mm_kidspace_tile_bounds(&layout, nullptr, &bounds);
    CHECK(bounds.left == 0 && bounds.top == 0 && bounds.right == 18 && bounds.bottom == 14);
    CHECK(layout.horizontal.left_flex == 0 && layout.horizontal.right_flex == 0 && layout.vertical.left_flex == 0 &&
          layout.vertical.right_flex == 0);

    mm_kidspace_tile_resize(&layout, 40, 24);
    CHECK(layout.horizontal.left_flex == 12 && layout.horizontal.right_flex == 17 && layout.vertical.left_flex == 0 &&
          layout.vertical.right_flex == 14);
    mm_kidspace_tile_content_bounds(&layout, &bounds);
    CHECK(bounds.left == 2 && bounds.top == 1 && bounds.right == 44 && bounds.bottom == 26);
    const MMPixelRect bitmap{-6, -9, 24, 15};
    mm_kidspace_tile_bounds(&layout, &bitmap, &bounds);
    CHECK(bounds.left == -8 && bounds.top == -12 && bounds.right == 39 && bounds.bottom == 16);

    MMI32 x, y;
    CHECK(mm_kidspace_tile_sample(&layout, 9, 14, &x, &y) && x == 4 && y == 9);
    CHECK(mm_kidspace_tile_sample(&layout, 46, 27, &x, &y) && x == 29 && y == 18);
    CHECK(!mm_kidspace_tile_sample(&layout, 47, 27, &x, &y) && x == 29 && y == 18);
    CHECK(!mm_kidspace_tile_sample(&layout, -1, 0, &x, &y));
    CHECK(!mm_kidspace_tile_sample(&layout, 0, 28, &x, &y));

    mm_kidspace_tile_resize(&layout, 0, 0);
    CHECK(layout.horizontal.extent == 18 && layout.vertical.extent == 14);
    CHECK(mm_kidspace_tile_sample(&layout, 17, 13, &x, &y) && x == 29 && y == 18);
}

static void TestTileDrawing()
{
    struct Cell
    {
        MMPixelRect clip, destination;
    };
    struct Trace
    {
        std::vector<Cell> cells;
        bool stop;
    } trace{{}, false};
    const auto record = [](void *context, const MMPixelRect *clip, const MMPixelRect *destination) -> int {
        auto &trace = *static_cast<Trace *>(context);
        trace.cells.push_back({*clip, *destination});
        return !trace.stop;
    };
    const auto matches = [](const MMPixelRect &a, const MMPixelRect &b) {
        return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
    };

    const MMKidspaceTile tile{{2, 3, 4, 5, 2, 6, 7, 3, 8}, {1, 2, 3, 0, 0, 4, 5, 2, 7}, 18, 14, 0};
    MMKidspaceTileLayout layout;
    mm_kidspace_tile_init(&layout, &tile);
    mm_kidspace_tile_resize(&layout, 40, 24);
    const MMPixelRect bitmap{-6, -9, 24, 15};
    const MMPixelRect clip{8, 6, 19, 13};
    mm_kidspace_tile_draw(&layout, &bitmap, &clip, record, &trace);
    const Cell expected[] = {
        {{8, 6, 9, 12}, {0, 0, 30, 24}},    {{9, 6, 14, 12}, {5, 0, 35, 24}},
        {{14, 6, 16, 12}, {10, 0, 40, 24}}, {{16, 6, 19, 12}, {7, 0, 37, 24}},
        {{8, 12, 9, 13}, {0, 5, 30, 29}},   {{9, 12, 14, 13}, {5, 5, 35, 29}},
        {{14, 12, 16, 13}, {10, 5, 40, 29}}, {{16, 12, 19, 13}, {7, 5, 37, 29}},
    };
    CHECK((trace.cells.size)() == (std::size)(expected));
    for (size_t i = 0; i < (std::size)(expected); ++i)
    {
        const auto &actual = trace.cells[i];
        CHECK(matches(actual.clip, expected[i].clip) && matches(actual.destination, expected[i].destination));
    }

    trace.cells.clear();
    trace.stop = true;
    mm_kidspace_tile_draw(&layout, &bitmap, &clip, record, &trace);
    CHECK((trace.cells.size)() == 1 && matches(trace.cells.front().clip, expected[0].clip));

    const MMKidspaceTile overlapping{{0, 0, 5, 2, 1, -4, 0, 0, 2}, {1, 2, 3, 0, 0, 4, 5, 2, 7}, 3, 14, 0};
    mm_kidspace_tile_init(&layout, &overlapping);
    trace.cells.clear();
    trace.stop = false;
    const MMPixelRect overlapClip{1, 0, 6, 1};
    mm_kidspace_tile_draw(&layout, &bitmap, &overlapClip, record, &trace);
    CHECK((trace.cells.size)() == 2);
    CHECK(matches(trace.cells[0].clip, {1, 0, 5, 1}) && matches(trace.cells[0].destination, {0, 0, 30, 24}));
    CHECK(matches(trace.cells[1].clip, {1, 0, 3, 1}) && matches(trace.cells[1].destination, {-2, 0, 28, 24}));
    trace.cells.clear();
    const MMPixelRect missedRow{3, 0, 6, 1};
    mm_kidspace_tile_draw(&layout, &bitmap, &missedRow, record, &trace);
    CHECK(trace.cells.empty());
}

static void TestRepresentationPlacement()
{
    struct Representation
    {
        int references;
        MMPixelRect bounds;
    } first{1, {}}, second{1, {-8, 5, 42, 35}}, third{1, {6, -9, 71, 29}};
    struct Host
    {
        MMKidspacePlacement placement;
        MMPixelRect bounds;
        void *before, *next;
        std::string calls;
        bool failMeasure;
    } host{{&first, 4, -6, 71, 29, 0, 0, 0}, {100, 50, 140, 70}, &first, &second, {}, false};
    const MMKidspacePlacementServices services{
        [](void *context, void *rep) {
            auto &host = *static_cast<Host *>(context);
            CHECK(rep == host.next && host.placement.representation == host.before);
            ++static_cast<Representation *>(rep)->references;
            host.calls += '+';
        },
        [](void *context, void *rep) {
            auto &host = *static_cast<Host *>(context);
            CHECK((rep == host.before || rep == host.next) && host.placement.representation == host.before);
            --static_cast<Representation *>(rep)->references;
            host.calls += '-';
        },
        [](void *context, void *rep, int streaming) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(rep == host.next && streaming == host.placement.streaming);
            host.calls += streaming ? 'S' : 's';
            return 1;
        },
        [](void *context, void *rep, MMI32 width, MMI32 height, MMPixelRect *bounds) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(rep == host.next && host.placement.representation == host.before);
            CHECK(width == 71 && height == 29);
            host.calls += 'm';
            *bounds = static_cast<Representation *>(rep)->bounds;
            return !host.failMeasure;
        },
        [](void *context, MMPixelRect *bounds) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.placement.representation == host.next);
            host.calls += 'b';
            *bounds = host.bounds;
            return 1;
        },
        [](void *context, const MMPixelRect *bounds) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.placement.representation == host.next);
            host.calls += 'p';
            host.bounds = *bounds;
            return 1;
        },
        [](void *context, void *rep) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(rep == host.next && rep == host.placement.representation);
            host.calls += 'r';
            return 1;
        },
        [](void *context, void *rep) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(rep == host.next && rep == host.placement.representation);
            host.calls += 'v';
            return 1;
        }};
    auto &state = host.placement;
    const auto checkBounds = [&](MMI32 left, MMI32 top, MMI32 right, MMI32 bottom) {
        CHECK(host.bounds.left == left && host.bounds.top == top && host.bounds.right == right &&
              host.bounds.bottom == bottom);
    };
    const auto checkRegistration = [&](MMI32 x, MMI32 y) {
        MMI32 actualX, actualY;
        mm_kidspace_placement_registration(&state, host.bounds.left, host.bounds.top, &actualX, &actualY);
        CHECK(actualX == x && actualY == y);
    };

    CHECK(mm_kidspace_placement_set(&state, &second, 3, -2, &services, &host));
    CHECK(host.calls == "+sm-bprv" && first.references == 0 && second.references == 2 && !state.dirty);
    checkBounds(99, 47, 149, 77);
    checkRegistration(107, 42);

    host.before = &second;
    host.calls.clear();
    CHECK(mm_kidspace_placement_stream(&state, 1, &services, &host) && host.calls == "S");
    CHECK(mm_kidspace_placement_defer(&state, 1) == MM_KIDSPACE_PLACEMENT_KEEP);
    CHECK(mm_kidspace_placement_defer(&state, 1) == MM_KIDSPACE_PLACEMENT_KEEP);
    host.next = &third;
    host.calls.clear();
    CHECK(mm_kidspace_placement_set(&state, &third, -2, 5, &services, &host));
    CHECK(host.calls == "+S-bp" && second.references == 1 && third.references == 2 && state.dirty);
    checkBounds(105, 47, 105, 47);
    CHECK(!state.registration_x && !state.registration_y);
    CHECK(mm_kidspace_placement_defer(&state, 0) == MM_KIDSPACE_PLACEMENT_KEEP && state.dirty);
    CHECK(mm_kidspace_placement_defer(&state, 0) == MM_KIDSPACE_PLACEMENT_REFRESH && state.dirty);

    host.before = &third;
    host.calls.clear();
    CHECK(mm_kidspace_placement_set(&state, &third, 0, 0, &services, &host));
    CHECK(host.calls == "+Sm-bprv" && third.references == 2 && !state.dirty);
    checkBounds(111, 38, 176, 76);
    checkRegistration(105, 47);
    CHECK(mm_kidspace_placement_defer(&state, 0) == MM_KIDSPACE_PLACEMENT_UNBALANCED);

    host.failMeasure = true;
    host.next = &second;
    host.calls.clear();
    CHECK(!mm_kidspace_placement_set(&state, &second, 90, 90, &services, &host));
    CHECK(host.calls == "+Sm-" && state.representation == &third && third.references == 2 && second.references == 1);
    checkBounds(111, 38, 176, 76);
    checkRegistration(105, 47);

    host.next = nullptr;
    host.calls.clear();
    CHECK(mm_kidspace_placement_set(&state, nullptr, 7, -1, &services, &host));
    CHECK(host.calls == "-bp" && !state.representation && third.references == 1);
    checkBounds(112, 46, 112, 46);
    checkRegistration(112, 46);
    mm_kidspace_placement_release(&state, &services, &host);
    CHECK(host.calls == "-bp");
}

static void TestRepresentationSelection()
{
    auto file = ChunkyFile::PcflCreateTemp();
    CHECK(file);
    const auto add = [&](ChunkTagOrType type) {
        byte payload = 0;
        ChunkNumber number;
        CHECK(file->FAddPv(&payload, sizeof(payload), type, &number));
        return number;
    };
    const auto descriptor = add('GOKD');
    using Key = std::pair<MMU32, MMU32>;
    const Key fill{'FILL', add('FILL')}, animation{'GLSC', add('GLSC')}, first{'MBMP', add('MBMP')},
        second{'MBMP', add('MBMP')}, tile{'TILE', add('TILE')}, other{'UNKN', add('UNKN')};
    for (const auto &key : {tile, second, other, animation, first, fill})
        CHECK(file->FAdoptChild('GOKD', descriptor, key.first, key.second, 19, false));
    CHECK(file->FAdoptChild('GOKD', descriptor, first.first, first.second, 20, false));
    auto resources = ChunkyResourceFile::PcrfNew(file, 4096);
    CHECK(resources);
    const auto chunks = mm_resource_cache_chunks(resources->CoreCache());

    struct Host
    {
        Key live{}, available{}, activateAfterMiss{}, stop{};
        std::vector<Key> attempts;
        int currentReads = 0;
        int representation = 0;
    } host;
    const MMKidspaceSelectionServices services{
        [](void *context, MMU32 *type, MMU32 *number) -> int {
            auto &host = *static_cast<Host *>(context);
            ++host.currentReads;
            *type = host.live.first;
            *number = host.live.second;
            return *type != 0;
        },
        [](void *context, MMU32 type, MMU32 number, void **out) -> int {
            auto &host = *static_cast<Host *>(context);
            const Key key{type, number};
            host.attempts.push_back(key);
            if (key == host.stop)
                return -1;
            if (key != host.available)
            {
                if (host.activateAfterMiss.first)
                    host.live = host.activateAfterMiss;
                return 0;
            }
            *out = &host.representation;
            return 1;
        }};
    MMKidspaceRepresentationChoice choice;
    int untouched;
    auto select = [&](MMU32 slot, MMU32 type, int reset, MMU32 parent) {
        host.attempts.clear();
        host.currentReads = 0;
        choice = {123, 456, &untouched};
        return mm_kidspace_rep_select(&chunks, 'GOKD', parent, slot, type, reset, &services, &host, &choice);
    };
    const auto outputUntouched = [&] {
        return choice.type == 123 && choice.number == 456 && choice.representation == &untouched;
    };

    host.available = second;
    CHECK(select(19, 0, 0, descriptor) == MM_KIDSPACE_SELECT_LOADED);
    CHECK((host.attempts == std::vector<Key>{fill, first, second}) && host.currentReads == 3);
    CHECK(choice.type == second.first && choice.number == second.second && choice.representation == &host.representation);

    host.activateAfterMiss = second;
    CHECK(select(19, 0, 0, descriptor) == MM_KIDSPACE_SELECT_REUSED && outputUntouched());
    CHECK((host.attempts == std::vector<Key>{fill, first}) && host.currentReads == 3);
    CHECK(select(19, 'MBMP', 1, descriptor) == MM_KIDSPACE_SELECT_LOADED);
    CHECK((host.attempts == std::vector<Key>{first, second}) && host.currentReads == 0);

    host.stop = first;
    CHECK(select(19, 0, 0, descriptor) == MM_KIDSPACE_SELECT_STOPPED && outputUntouched());
    CHECK((host.attempts == std::vector<Key>{fill, first}) && host.currentReads == 2);

    host.stop = {};
    host.live = {};
    host.activateAfterMiss = {};
    CHECK(select(19, 0, 0, descriptor) == MM_KIDSPACE_SELECT_LOADED);
    host.available = {};
    CHECK(select(19, 0, 0, descriptor) == MM_KIDSPACE_SELECT_UNAVAILABLE && outputUntouched());
    CHECK((host.attempts == std::vector<Key>{fill, first, second, tile, other}));
    CHECK(select(19, 'GLSC', 0, descriptor) == MM_KIDSPACE_SELECT_UNAVAILABLE && outputUntouched());
    CHECK(host.attempts.empty() && host.currentReads == 0);
    CHECK(select(18, 0, 0, descriptor) == MM_KIDSPACE_SELECT_UNAVAILABLE && host.attempts.empty());
    CHECK(select(0xffffffff, 0, 0, descriptor) == MM_KIDSPACE_SELECT_UNAVAILABLE && host.attempts.empty());
    CHECK(select(19, 0, 0, descriptor + 1) == MM_KIDSPACE_SELECT_UNAVAILABLE && host.attempts.empty());
    ReleasePpo(&resources);
    ReleasePpo(&file);
}

static void TestAnimationSelection()
{
    auto file = ChunkyFile::PcflCreateTemp();
    CHECK(file);
    const auto add = [&](ChunkTagOrType type) {
        byte payload = 0;
        ChunkNumber number;
        CHECK(file->FAddPv(&payload, sizeof(payload), type, &number));
        return number;
    };
    const auto descriptor = add('GOKD'), first = add('GLSC'), second = add('GLSC');
    const auto still = add('FILL'), alternate = add('FILL');
    CHECK(file->FAdoptChild('GOKD', descriptor, 'GLSC', second, 42, false));
    CHECK(file->FAdoptChild('GOKD', descriptor, 'GLSC', first, 42, false));
    CHECK(file->FAdoptChild('GOKD', descriptor, 'FILL', still, 42, false));
    CHECK(file->FAdoptChild('GOKD', descriptor, 'FILL', alternate, 43, false));
    auto resources = ChunkyResourceFile::PcrfNew(file, 4096);
    CHECK(resources);
    const auto cache = resources->CoreCache();

    struct Host
    {
        MMKidspaceAnimation *state;
        const MMKidspaceAnimationServices *services = nullptr;
        MMU32 number;
        int old = 1, candidate = 0;
        int fetch = 1, create = 1, attach = 1;
        MMKidspacePlacement *placement = nullptr;
        MMU32 graphic = 0, sound = 0;
        int loaded = 0, install = 1;
        MMI32 installX = 0, installY = 0;
        MMPixelRect moved{};
        bool destroy = false;
        MMScriptHost script{};
        std::string events;
    } host{nullptr, nullptr, first};
    const MMStorageAllocator allocator{
        &host,
        [](void *, void *p, MMU32, MMU32 bytes, int) { return std::realloc(p, bytes); },
        [](void *context, void *p, MMU32) {
            static_cast<Host *>(context)->events += 's';
            std::free(p);
        }};
    host.script.objects = &allocator;
    host.script.unit_bytes = 1;
    const MMKidspaceAnimationServices services{
        [](void *context, MMU32 type, MMU32 number, MMCompiledScript **script) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(type == 'GLSC' && number == host.number);
            host.events += 'f';
            if (host.fetch > 0)
            {
                *script = mm_script_create(&host.script);
                CHECK(*script);
            }
            return host.fetch;
        },
        [](void *context, void **interpreter) -> int {
            auto &host = *static_cast<Host *>(context);
            host.events += 'c';
            if (host.create > 0)
            {
                CHECK(host.candidate == 0);
                ++host.candidate;
                *interpreter = &host.candidate;
            }
            return host.create;
        },
        [](void *context, void *interpreter, MMCompiledScript *script) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(interpreter == &host.candidate && script);
            host.events += 'a';
            return host.attach;
        },
        [](void *context, void *interpreter) {
            auto &host = *static_cast<Host *>(context);
            auto references = static_cast<int *>(interpreter);
            CHECK((*references)-- == 1);
            host.events += 'r';
        },
        [](void *context) {
            auto &host = *static_cast<Host *>(context);
            CHECK(!host.state->interpreter);
            host.events += 'k';
        },
        [](void *context) { static_cast<Host *>(context)->events += '!'; },
        [](void *context) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.state->slot == 42 && host.state->interpreter == &host.candidate);
            host.events += '>';
            if (!host.destroy)
                return 1;
            mm_kidspace_animation_release(host.state, host.services, &host);
            delete host.state;
            host.state = nullptr;
            delete host.placement;
            host.placement = nullptr;
            return 0;
        }};
    MMKidspaceAnimation animation{&host.old, 42, 0, 0};
    host.state = &animation;
    host.services = &services;
    const auto select = [&](MMU32 slot, MMU32 type, MMU32 flags) {
        host.events.clear();
        return mm_kidspace_animation_select(host.state, cache, 'GOKD', descriptor, slot, type, flags, &services, &host);
    };
    CHECK(select(42, 'MBMP', 0) == MM_KIDSPACE_ANIMATION_UNAVAILABLE);
    CHECK(select(42, 0, MM_KIDSPACE_REP_SKIP_ANIMATION) == MM_KIDSPACE_ANIMATION_UNAVAILABLE);
    CHECK(select(43, 0, 0) == MM_KIDSPACE_ANIMATION_UNAVAILABLE);
    CHECK(select(MM_KIDSPACE_ANIMATION_NO_SLOT, 0, 0) == MM_KIDSPACE_ANIMATION_UNAVAILABLE);
    CHECK(select(42, 0, 0) == MM_KIDSPACE_ANIMATION_SELECTED && host.events.empty());

    const auto reset = MM_KIDSPACE_REP_FORCE_RESET;
    host.fetch = 0;
    CHECK(select(42, 0, reset) == MM_KIDSPACE_ANIMATION_UNAVAILABLE && host.events == "f!");
    host.fetch = 1;
    host.create = 0;
    CHECK(select(42, 0, reset) == MM_KIDSPACE_ANIMATION_UNAVAILABLE && host.events == "fc!s");
    host.create = 1;
    host.attach = 0;
    CHECK(select(42, 0, reset) == MM_KIDSPACE_ANIMATION_UNAVAILABLE && host.events == "fca!rs");
    host.attach = -1;
    CHECK(select(42, 0, reset) == MM_KIDSPACE_ANIMATION_ERROR && host.events == "fcars");
    CHECK(animation.interpreter == &host.old && animation.slot == 42 && host.old == 1 && host.candidate == 0);

    host.attach = 1;
    CHECK(select(42, 'GLSC', reset) == MM_KIDSPACE_ANIMATION_SELECTED && host.events == "fcasrk>");
    CHECK(animation.interpreter == &host.candidate && host.old == 0 && host.candidate == 1);
    mm_kidspace_animation_end(&animation, 0, &services, &host);
    CHECK(!animation.interpreter && animation.slot == 42 && host.events == "fcasrk>rk");
    CHECK(select(42, 0, 0) == MM_KIDSPACE_ANIMATION_SELECTED && host.events.empty());
    mm_kidspace_animation_end(&animation, 1, &services, &host);
    CHECK(animation.slot == MM_KIDSPACE_ANIMATION_NO_SLOT && host.events == "k");

    host.state = new MMKidspaceAnimation{nullptr, MM_KIDSPACE_ANIMATION_NO_SLOT, 0, 0};
    host.destroy = true;
    CHECK(select(42, 0, 0) == MM_KIDSPACE_ANIMATION_OBJECT_GONE && host.events == "fcas>r");
    CHECK(!host.state && host.candidate == 0);

    const MMKidspaceRepresentationServices representations{
        {[](void *context, MMU32 *type, MMU32 *number) -> int {
             auto &host = *static_cast<Host *>(context);
             host.events += 'q';
             *type = host.placement->resource_type;
             *number = host.placement->resource_number;
             return host.placement->representation != nullptr;
         },
         [](void *context, MMU32 type, MMU32 number, void **out) {
             auto &host = *static_cast<Host *>(context);
             CHECK(type == 'FILL' && number == host.graphic && host.loaded++ == 0);
             host.events += 'g';
             *out = &host.graphic;
             return 1;
         }},
        [](void *context, void *representation, MMI32 dx, MMI32 dy) {
            auto &host = *static_cast<Host *>(context);
            CHECK(representation == &host.graphic && host.loaded == 1);
            host.events += 'i';
            host.installX = dx;
            host.installY = dy;
            if (host.install > 0)
                host.placement->representation = representation;
            return host.install;
        },
        [](void *context, void *representation) {
            auto &host = *static_cast<Host *>(context);
            CHECK(representation == &host.graphic && host.loaded-- == 1);
            host.events += 'u';
        },
        [](void *context, MMPixelRect *bounds) {
            static_cast<Host *>(context)->events += 'b';
            *bounds = {10, 20, 30, 40};
            return 1;
        },
        [](void *context, const MMPixelRect *bounds) {
            auto &host = *static_cast<Host *>(context);
            host.events += 'p';
            host.moved = *bounds;
            return 1;
        },
        [](void *context, MMU32 slot) {
            auto &host = *static_cast<Host *>(context);
            host.events += 'm';
            host.sound = slot;
            return 1;
        }};
    const MMResourceObject binding{cache, 'GOKD', descriptor, 0, 1};
    const auto nil = MM_KIDSPACE_ANIMATION_NO_SLOT;
    const auto killSound = MM_KIDSPACE_REP_KILL_ANIMATION | MM_KIDSPACE_REP_MOUSE_SOUND;
    const auto change = [&](MMU32 slot, MMU32 flags, int result, int selected, const char *events) {
        const MMKidspaceRepresentationRequest request{slot, 0, flags, 2, -3};
        int output = 99;
        host.events.clear();
        CHECK(mm_kidspace_rep_change(host.placement, host.state, cache, slot == nil ? nullptr : &binding, &request,
                                    &services, &representations, &host, &output) == result);
        CHECK(output == selected && host.events == events && host.loaded == 0);
    };
    MMKidspacePlacement placement{};
    host.state = &animation;
    host.placement = &placement;
    host.destroy = false;
    host.graphic = still;
    host.old = 1;
    animation = {&host.old, 42, 0, 0};
    change(nil, killSound, 1, 0, "bpm");
    CHECK(host.sound == nil && animation.interpreter == &host.old && animation.slot == 42);
    CHECK(host.moved.left == 12 && host.moved.top == 17 && host.moved.right == 32 && host.moved.bottom == 37);
    change(42, killSound, 1, 1, "bpm");
    CHECK(host.sound == 42 && animation.interpreter == &host.old && !placement.representation);
    change(40, killSound, 1, 0, "bpm");
    CHECK(host.sound == 40 && animation.interpreter == &host.old);

    host.attach = 0;
    change(42, killSound | reset, 1, 1, "fca!rsgiurkm");
    CHECK(host.installX == 2 && host.installY == -3 && !animation.interpreter && animation.slot == nil);
    CHECK(placement.representation == &host.graphic && placement.resource_type == 'FILL' && placement.resource_number == still);
    change(42, killSound | MM_KIDSPACE_REP_SKIP_ANIMATION, 1, 1, "qbpkm");
    host.graphic = alternate;
    host.install = -1;
    change(43, killSound | reset, -1, 99, "giu");
    CHECK(placement.resource_type == 'FILL' && placement.resource_number == still);

    host.attach = -1;
    change(42, killSound | reset, -1, 99, "fcars");
    host.attach = 1;
    change(42, killSound, 1, 1, "fcas>bpm");
    CHECK(animation.interpreter == &host.candidate && animation.slot == 42);
    mm_kidspace_animation_end(&animation, 1, &services, &host);
    host.destroy = true;
    host.state = new MMKidspaceAnimation{nullptr, nil, 0, 0};
    host.placement = new MMKidspacePlacement{};
    change(42, killSound, 0, 99, "fcas>r");
    CHECK(!host.state && !host.placement);
    ReleasePpo(&resources);
    ReleasePpo(&file);
}

static void TestAnimationFrames()
{
    enum Change { same, replace, remove, destroy };
    struct Step
    {
        int result;
        Change change = same;
        int noSlip = -1;
        MMU32 delay = 0;
    };
    struct Host
    {
        MMKidspaceAnimation *state = nullptr;
        std::vector<Step> steps;
        std::string events;
        size_t next = 0;
        MMU32 lateness = 0;
        MMI32 scheduleDelay = 0;
        int clock = -1, first = 1, second = 0, deferred = 0, settled = 1;
    };
    MMKidspaceAnimationServices services{};
    services.release = [](void *context, void *interpreter) {
        auto &host = *static_cast<Host *>(context);
        auto references = static_cast<int *>(interpreter);
        CHECK(*references > 0);
        --*references;
        host.events += '-';
    };
    services.clear_alarms = [](void *context) {
        auto &host = *static_cast<Host *>(context);
        CHECK(!host.state->interpreter);
        host.events += 'k';
    };
    const MMKidspaceAnimationFrameServices frames{
        [](void *context, void *interpreter) {
            auto &host = *static_cast<Host *>(context);
            CHECK(interpreter == &host.first);
            ++host.first;
            host.events += '+';
        },
        [](void *context, int defer) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.state && host.deferred != defer);
            host.deferred = defer;
            host.events += defer ? '[' : ']';
            return 1;
        },
        [](void *context, void *interpreter) {
            auto &host = *static_cast<Host *>(context);
            CHECK(interpreter == &host.first && host.first > 0 && host.deferred);
            CHECK(host.next < (host.steps.size)());
            const auto step = host.steps[host.next++];
            host.events += 'r';
            mm_kidspace_animation_delay(host.state, step.delay);
            if (step.noSlip >= 0)
                host.state->no_slip = step.noSlip;
            if (step.change != same)
            {
                CHECK(host.state->interpreter == &host.first && host.first == 2);
                --host.first;
                host.state->interpreter = nullptr;
                if (step.change == replace)
                {
                    host.state->interpreter = &host.second;
                    host.state->slot = 21;
                    ++host.second;
                }
                if (step.change == destroy)
                {
                    delete host.state;
                    host.state = nullptr;
                }
            }
            return step.result;
        },
        [](void *context) -> int {
            auto &host = *static_cast<Host *>(context);
            host.events += '?';
            return host.state != nullptr;
        },
        [](void *context) {
            auto &host = *static_cast<Host *>(context);
            CHECK(!host.state->interpreter && host.first == 0 && host.state->slot == 20);
            host.events += 'e';
            if (!host.settled)
            {
                delete host.state;
                host.state = nullptr;
            }
            return host.settled;
        },
        [](void *context) {
            auto &host = *static_cast<Host *>(context);
            host.events += 'l';
            return host.lateness;
        },
        [](void *context, int clock, MMI32 delay) -> int {
            auto &host = *static_cast<Host *>(context);
            host.events += 'a';
            host.clock = clock;
            host.scheduleDelay = delay;
            return 1;
        }};
    const auto check = [&](std::vector<Step> steps, MMI32 delay, int noSlip, MMU32 late, int settled,
                           int result, const char *events, int clock, MMI32 scheduled, int active, MMU32 slot) {
        Host host;
        host.steps = std::move(steps);
        host.lateness = late;
        host.settled = settled;
        host.state = new MMKidspaceAnimation{&host.first, 20, delay, noSlip};
        CHECK(mm_kidspace_animation_advance(host.state, &services, &frames, &host) == result);
        CHECK(host.events == events && host.next == (host.steps.size)() && host.clock == clock &&
              host.scheduleDelay == scheduled);
        CHECK(host.first == (active == 1) && host.second == (active == 2));
        if (host.state)
        {
            void *expected = active == 1 ? &host.first : active == 2 ? &host.second : nullptr;
            CHECK(host.state->interpreter == expected && host.state->slot == slot && !host.deferred);
            delete host.state;
        }
        else
            CHECK(!result && host.deferred);
    };
    check({{1}}, 8, 0, 30, 1, 1, "+[r?a-]", 0, 8, 1, 20);
    check({{1}, {1, same, -1, 4}, {1}}, 0, 1, 5, 1, 1, "+[r?lr?lr?la-]", 1, 9, 1, 20);
    check({{1}, {1, same, 0, 7}}, 2, 1, 30, 1, 1, "+[r?lr?a-]", 0, 7, 1, 20);
    check({{1, replace}, {0}}, 2, 1, 30, 1, 1, "+[r?lr?-]", -1, 0, 2, 21);
    check({{1, remove}}, 8, 0, 30, 1, 1, "+[r?-]", -1, 0, 0, 20);
    check({{1, destroy}}, 8, 0, 30, 1, 0, "+[r?-", -1, 0, 0, 20);
    check({{0}}, 8, 0, 30, 1, 1, "+[r?-k-e]", -1, 0, 0, 20);
    check({{0}}, 8, 0, 30, 0, 0, "+[r?-k-e", -1, 0, 0, 20);
    check({{-1}}, 8, 0, 30, 1, -1, "+[r?-]", -1, 0, 1, 20);
}

static void TestAnimationAlarms()
{
    struct Host
    {
        MMKidspaceAnimation *animation = nullptr;
        MMU32 child = 0;
        const MMI32 *arguments = nullptr;
        int advanced = 0, ran = 0, result = 1;
        int Finish()
        {
            if (!result)
            {
                delete animation;
                animation = nullptr;
            }
            return result;
        }
    } host;
    const MMKidspaceAlarmServices services{
        [](void *context) {
            auto &host = *static_cast<Host *>(context);
            ++host.advanced;
            return host.Finish();
        },
        [](void *context, MMU32 child, const MMI32 *arguments) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.arguments == arguments);
            ++host.ran;
            host.child = child;
            return host.Finish();
        }};
    const MMI32 animationClock = 2101, noSlipClock = -2102, scriptClock = 2103;
    const auto send = [&](MMI32 clock, short state, MMI32 value, MMKidspaceAlarmResult expected,
                          int advanced, int ran, MMU32 child) {
        const MMI32 arguments[] = {clock, -156, value};
        host.advanced = host.ran = 0;
        host.child = 0;
        host.arguments = arguments;
        CHECK(mm_kidspace_animation_alarm(host.animation, animationClock, noSlipClock, state, arguments,
                                          &services, &host) == expected);
        CHECK(host.advanced == advanced && host.ran == ran && host.child == child);
    };
    host.animation = new MMKidspaceAnimation{&host, 20, 7, 1};
    send(animationClock, 9, 0, MM_KIDSPACE_ALARM_HANDLED, 1, 0, 0);
    host.animation->no_slip = 0;
    send(noSlipClock, 9, 501, MM_KIDSPACE_ALARM_HANDLED, 1, 0, 0);
    send(scriptClock, 9, -2, MM_KIDSPACE_ALARM_HANDLED, 0, 1, 0xfffffffeU);
    send(scriptClock, 9, 0, MM_KIDSPACE_ALARM_HANDLED, 0, 1, 0x00090102U);
    send(scriptClock, -2, -1, MM_KIDSPACE_ALARM_HANDLED, 0, 1, 0xfffe0102U);
    host.animation->interpreter = nullptr;
    send(noSlipClock, 9, 501, MM_KIDSPACE_ALARM_NO_ANIMATION, 0, 0, 0);
    send(animationClock, 9, 0, MM_KIDSPACE_ALARM_NO_ANIMATION, 0, 0, 0);
    send(scriptClock, 0, -1, MM_KIDSPACE_ALARM_HANDLED, 0, 1, 0x0102U);

    host.result = -1;
    send(scriptClock, 0, 501, MM_KIDSPACE_ALARM_ERROR, 0, 1, 501);
    host.animation->interpreter = &host;
    send(animationClock, 0, 501, MM_KIDSPACE_ALARM_ERROR, 1, 0, 0);
    host.result = 0;
    send(noSlipClock, 0, 501, MM_KIDSPACE_ALARM_HANDLED, 1, 0, 0);
    CHECK(!host.animation);
    host.animation = new MMKidspaceAnimation{nullptr, MM_KIDSPACE_ANIMATION_NO_SLOT, 0, 0};
    send(scriptClock, 0, 501, MM_KIDSPACE_ALARM_HANDLED, 0, 1, 501);
    CHECK(!host.animation);
}

static void TestMouseTransitions()
{
    using Choice = std::pair<MMU32, MMU32>;
    struct Host
    {
        MMKidspaceMouse *mouse;
        std::string events;
        std::vector<Choice> choices;
        MMKidspaceMouseCapture capture = MM_KIDSPACE_MOUSE_CAPTURE_FREE;
        MMKidspaceMousePhase selected = MM_KIDSPACE_MOUSE_NONE;
        bool jump = false, destroy = false;
    };
    MMKidspaceMouse mouse{};
    Host host{&mouse};
    const MMKidspaceMouseServices services{
        [](void *context, int defer) -> int {
            static_cast<Host *>(context)->events += defer ? '[' : ']';
            return 1;
        },
        [](void *context) { return static_cast<Host *>(context)->capture; },
        [](void *context, int track) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(mm_kidspace_mouse_tracks(host.mouse->phase) == track);
            host.events += track ? '+' : '-';
            host.capture = track ? MM_KIDSPACE_MOUSE_CAPTURE_SELF : MM_KIDSPACE_MOUSE_CAPTURE_FREE;
            return 1;
        },
        [](void *context) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.mouse->phase == MM_KIDSPACE_MOUSE_WAIT);
            host.events += 'c';
            return 1;
        },
        [](void *context, MMU32 child, MMU32 type, int *selected) -> int {
            auto &host = *static_cast<Host *>(context);
            host.events += 'r';
            host.choices.emplace_back(child, type);
            const auto phase = host.mouse->phase;
            if (host.destroy)
            {
                delete host.mouse;
                host.mouse = nullptr;
                return 0;
            }
            if (host.jump && phase == MM_KIDSPACE_MOUSE_ROLL_ON)
                host.mouse->phase = MM_KIDSPACE_MOUSE_ON;
            *selected = phase == host.selected;
            return 1;
        },
        [](void *context, MMKidspaceMouseEvent event, MMKidspaceMousePhase phase) {
            CHECK(event == MM_KIDSPACE_MOUSE_MOVE && phase == MM_KIDSPACE_MOUSE_WAIT);
            static_cast<Host *>(context)->events += '!';
        }};
    const auto reset = [&] {
        host.events.clear();
        host.choices.clear();
    };
    const auto dispatch = [&](MMKidspaceMouseEvent event, MMKidspaceMousePhase phase, const char *events) {
        reset();
        CHECK(mm_kidspace_mouse_dispatch(&mouse, event, &services, &host) == 1);
        CHECK(mouse.phase == phase && host.events == events);
    };

    CHECK(mm_kidspace_mouse_enter(&mouse, 3, &services, &host) == 1);
    CHECK(mouse.phase == MM_KIDSPACE_MOUSE_IDLE && mouse.number == 3 && host.events == "[[rr]]");
    CHECK((host.choices == std::vector<Choice>{{0x00030010, 'GLSC'}, {0x00030000, 0}}));
    dispatch(MM_KIDSPACE_MOUSE_MOVE, MM_KIDSPACE_MOUSE_ON, "[rr]");
    CHECK((host.choices == std::vector<Choice>{{0x00030011, 'GLSC'}, {0x00030001, 0}}));
    host.selected = MM_KIDSPACE_MOUSE_PRESS_ON;
    dispatch(MM_KIDSPACE_MOUSE_PRESS, MM_KIDSPACE_MOUSE_PRESS_ON, "[+r]");
    CHECK((host.choices == std::vector<Choice>{{0x00030017, 'GLSC'}}));
    dispatch(MM_KIDSPACE_MOUSE_FINISH, MM_KIDSPACE_MOUSE_DOWN_ON, "[r]");
    dispatch(MM_KIDSPACE_MOUSE_HELD_OUTSIDE, MM_KIDSPACE_MOUSE_DOWN_OFF, "[rr]");
    dispatch(MM_KIDSPACE_MOUSE_HELD_INSIDE, MM_KIDSPACE_MOUSE_DOWN_ON, "[rr]");
    dispatch(MM_KIDSPACE_MOUSE_UP_INSIDE, MM_KIDSPACE_MOUSE_WAIT, "[rc]");
    CHECK((host.choices == std::vector<Choice>{{0x0003001d, 'GLSC'}}));
    dispatch(MM_KIDSPACE_MOUSE_MOVE, MM_KIDSPACE_MOUSE_WAIT, "[!]");
    reset();
    CHECK(mm_kidspace_mouse_set(&mouse, MM_KIDSPACE_MOUSE_ON, &services, &host) == 1);
    CHECK(host.events == "[-r]" && host.capture == MM_KIDSPACE_MOUSE_CAPTURE_FREE);

    mouse.phase = MM_KIDSPACE_MOUSE_DOWN_ON;
    host.capture = MM_KIDSPACE_MOUSE_CAPTURE_SELF;
    host.jump = true;
    reset();
    CHECK(mm_kidspace_mouse_enter(&mouse, 4, &services, &host) == 1);
    CHECK(host.events == "[-rrr+rr]" && mouse.phase == MM_KIDSPACE_MOUSE_DOWN_ON && mouse.number == 4);
    CHECK((host.choices == std::vector<Choice>{{0x00040010, 'GLSC'}, {0x00040000, 0}, {0x00040011, 'GLSC'},
                                               {0x00040017, 'GLSC'}, {0x00040003, 0}}));
    host.mouse = new MMKidspaceMouse{MM_KIDSPACE_MOUSE_ON, 4};
    host.capture = MM_KIDSPACE_MOUSE_CAPTURE_OTHER;
    host.destroy = true;
    reset();
    CHECK(mm_kidspace_mouse_dispatch(host.mouse, MM_KIDSPACE_MOUSE_PRESS, &services, &host) == 0);
    CHECK(!host.mouse && host.events == "[r" && host.capture == MM_KIDSPACE_MOUSE_CAPTURE_OTHER);
}

static void TestMouseRouting()
{
    struct Node
    {
        Node *parent;
        bool kidspace;
        MMKidspaceDescriptor descriptor{};
    } parent{nullptr, true}, bridge{&parent, false}, origin{&bridge, true};
    ReadCursorRows(&origin.descriptor, {{0x130, 0x10, 1 << 3, 0xffffffff, 4, -9, 0}});
    ReadCursorRows(&parent.descriptor,
                   {{0x130, 0x110, 1 << 3, 0, 6, 11, 0}, {0x130, 0x20, 1 << 3, 91, 7, 12, 0}});
    const MMKidspaceHierarchy hierarchy{
        [](void *, void *node) -> void * { return static_cast<Node *>(node)->parent; },
        [](void *, void *node) -> int { return static_cast<Node *>(node)->kidspace; },
        [](void *, void *node) -> const MMKidspaceDescriptor * {
            auto object = static_cast<Node *>(node);
            CHECK(object->kidspace);
            return &object->descriptor;
        }};
    MMKidspaceMouse mouse{MM_KIDSPACE_MOUSE_ON, 3};
    MMU32 cursor = 77;
    CHECK(mm_kidspace_route_cursor(&mouse, &origin, 0x10, &hierarchy, nullptr, &cursor) == &parent && cursor == 0);
    cursor = 77;
    CHECK(!mm_kidspace_route_cursor(&mouse, &origin, 0x20, &hierarchy, nullptr, &cursor) && cursor == 77);
    mouse.number = 2;
    CHECK(!mm_kidspace_route_cursor(&mouse, &origin, 0x10, &hierarchy, nullptr, &cursor) && cursor == 77);

    struct Host
    {
        MMKidspaceMouse *mouse;
        std::string calls;
        Node *owner = nullptr;
        MMU32 modifiers = 0, script = 0;
        MMI32 command = 0, value = 0;
        int succeeded = 0, leaveWait = 1, ownerAlive = 1, originAlive = 1;
    } host{&mouse};
    const MMKidspaceClickServices clicks{
        [](void *context, int defer) -> int {
            static_cast<Host *>(context)->calls += defer ? '[' : ']';
            return 1;
        },
        [](void *context) {
            auto &host = *static_cast<Host *>(context);
            host.calls += 'w';
            CHECK(host.mouse->phase == MM_KIDSPACE_MOUSE_WAIT);
            host.mouse->phase = MM_KIDSPACE_MOUSE_ON;
            host.mouse->number = 3;
            return host.leaveWait;
        },
        [](void *context, void *owner, MMU32 script, const MMI32 *arguments, int *succeeded, MMI32 *value) {
            auto &host = *static_cast<Host *>(context);
            CHECK(static_cast<MMU32>(arguments[0]) == host.modifiers && arguments[1] == 38 && arguments[2] == 2);
            host.calls += 'r';
            host.owner = static_cast<Node *>(owner);
            host.script = script;
            *succeeded = host.succeeded;
            if (*succeeded)
                *value = host.value;
            return host.ownerAlive;
        },
        [](void *context, void *owner, MMI32 command, MMI32 source) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.owner == owner && source == 38);
            host.command = command;
            host.calls += 'p';
            return 1;
        },
        [](void *context, void *owner) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.owner == owner);
            host.calls += '?';
            return host.originAlive;
        }};
    const auto click = [&](MMU32 modifiers) {
        host.calls.clear();
        host.modifiers = modifiers;
        host.owner = nullptr;
        host.script = host.command = 0;
        return mm_kidspace_route_click(&mouse, &origin, modifiers, 38, 2, &hierarchy, &clicks, &host);
    };
    mouse.phase = MM_KIDSPACE_MOUSE_WAIT;
    CHECK(click(0x80000010) == 1 && host.calls == "[wrp]" && host.owner == &origin && host.script == 4 &&
          host.command == -9);
    CHECK(click(0x20) == 1 && host.calls == "[]" && !host.owner);
    origin.parent = &parent;
    host.succeeded = 1;
    CHECK(click(0x20) == 1 && host.calls == "[r?]" && host.owner == &parent && host.script == 7);
    host.value = -1;
    host.originAlive = 0;
    CHECK(click(0x20) == 0 && host.calls == "[rp?" && host.command == 12);
    host.ownerAlive = 0;
    CHECK(click(0x20) == 0 && host.calls == "[r");
    mouse.phase = MM_KIDSPACE_MOUSE_WAIT;
    host.leaveWait = 0;
    CHECK(click(0x20) == 0 && host.calls == "[w");
    mm_kidspace_dispose(&origin.descriptor);
    mm_kidspace_dispose(&parent.descriptor);
}

static void TestTooltipRouting()
{
    struct Node
    {
        MMI32 id, source;
        MMU32 modifiers, state;
        int kidspace;
        MMKidspaceDescriptor descriptor{};
    } origin{67, 67, 0x10, 3, 1}, redirected{72, 72, 0x40, 7, 1}, other{73, 73, 0, 0, 0};
    ReadCursorRows(&origin.descriptor, {{0x10, 0x10, 1 << 3, 0xffffffff, 0xffffffff, 0, 35},
                                       {0x10, 0, 1 << 3, 0, 0xffffffff, 0, 0xffffffff}});
    ReadCursorRows(&redirected.descriptor, {{0x60, 0x40, 1 << 7, 0xffffffff, 0xffffffff, 0, 82},
                                           {0x60, 0x20, 1 << 7, 0, 0, 0, MM_KIDSPACE_TOOLTIP_SUPPRESS}});
    struct Host
    {
        Node *origin, *redirected, *other;
        std::string calls;
        MMI32 redirectOnClear = 0;
        MMU32 opened = 0;
        int present = 1, open = 1;
    } host{&origin, &redirected, &other};
    const MMKidspaceHierarchy hierarchy{
        nullptr,
        [](void *context, void *object) {
            static_cast<Host *>(context)->calls += 'k';
            return static_cast<Node *>(object)->kidspace;
        },
        [](void *context, void *object) -> const MMKidspaceDescriptor * {
            static_cast<Host *>(context)->calls += 'd';
            auto node = static_cast<Node *>(object);
            CHECK(node->kidspace);
            return &node->descriptor;
        }};
    const MMKidspaceTooltipServices tooltips{
        [](void *context) {
            auto &host = *static_cast<Host *>(context);
            host.calls += 'c';
            host.present = 0;
            if (host.redirectOnClear)
                host.origin->source = host.redirectOnClear;
        },
        [](void *context, void *object, MMI32 *target, MMI32 *source) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.origin == object && !host.present);
            host.calls += 'i';
            *target = host.origin->id;
            *source = host.origin->source;
        },
        [](void *context, void *object, MMI32 id) -> void * {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.origin == object);
            host.calls += 'f';
            return id == host.redirected->id ? host.redirected : id == host.other->id ? host.other : nullptr;
        },
        [](void *context, void *object, MMU32 *modifiers, MMU32 *state) {
            static_cast<Host *>(context)->calls += 's';
            auto source = static_cast<Node *>(object);
            *modifiers = source->modifiers;
            *state = source->state;
        },
        [](void *context, void *object, MMU32 number, const MMHelpTopic *topic) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.origin == object && !host.present && topic->hid == 17 && topic->target == host.origin->id);
            CHECK(topic->balloon == 0xffffffff && topic->script == 0xffffffff && topic->sound_number == 0xffffffff &&
                  !topic->sound_type && !topic->width && !topic->height);
            host.calls += 'o';
            host.opened = number;
            host.present = host.open > 0;
            return host.open;
        }};
    const auto test = [&](int result, const char *order, MMU32 requested) {
        host.opened = 0xffffffff;
        host.calls.clear();
        CHECK(mm_kidspace_route_tooltip(&origin, &hierarchy, &tooltips, &host) == result);
        CHECK(host.calls == order && host.opened == requested);
    };
    test(1, "cisdo", 35);
    CHECK(host.present);
    origin.modifiers = 0;
    test(0, "cisd", 0xffffffff);
    origin.source = 99;
    test(0, "cif", 0xffffffff);
    origin.source = other.id;
    test(0, "cifk", 0xffffffff);
    host.redirectOnClear = redirected.id;
    test(1, "cifksdo", 82);
    host.redirectOnClear = 0;
    host.open = 0;
    test(1, "cifksdo", 82);
    CHECK(!host.present);
    host.open = -1;
    test(-1, "cifksdo", 82);
    redirected.modifiers = 0x20;
    test(1, "cifksd", 0xffffffff);
    redirected.state = 3;
    test(0, "cifksd", 0xffffffff);
    mm_kidspace_dispose(&origin.descriptor);
    mm_kidspace_dispose(&redirected.descriptor);
}

static void TestCommandFilters()
{
    enum Change { keep, dropTarget, retarget, replaceRule, destroy };
    struct Host
    {
        MMKidspaceFilters *filters;
        const MMKidspaceFilterUpdateServices *updates = nullptr;
        MMKidspaceFilterCommand command{42, 88, {-1, 2, -3, 4}, 1};
        std::vector<MMU32> scripts;
        int registered = 0, unregistered = 0, missing = 0, badKey = 0;
        bool failRegistration = false, failAllocation = true;
        MMU32 consume = 0, fail = 0, changeScript = 0;
        Change change = keep;
    } host{};
    const MMStorageAllocator allocator{
        &host,
        [](void *context, void *p, MMU32, MMU32 bytes, int) -> void * {
            return static_cast<Host *>(context)->failAllocation ? nullptr : std::realloc(p, bytes);
        },
        [](void *, void *p, MMU32) { std::free(p); }};
    const MMKidspaceFilterUpdateServices updates{
        [](void *, MMU32 script) -> int { return script != 900; },
        [](void *context, MMKidspaceFilterNotice notice) {
            auto &host = *static_cast<Host *>(context);
            if (notice == MM_KIDSPACE_FILTER_MISSING_SCRIPT)
                ++host.missing;
            else
                ++host.badKey;
        },
        [](void *context, int active) -> int {
            auto &host = *static_cast<Host *>(context);
            if (active)
            {
                ++host.registered;
                return !host.failRegistration;
            }
            ++host.unregistered;
            return 1;
        }};
    const MMKidspaceFilterDispatchServices dispatch{
        [](void *context, MMKidspaceFilterCommand *out) { *out = static_cast<Host *>(context)->command; },
        [](void *context, MMU32 script, const MMI32 *args, int *succeeded, MMI32 *value) {
            auto &host = *static_cast<Host *>(context);
            CHECK(args[0] == (host.command.has_handler ? host.command.handler : 0) && args[1] == host.command.command);
            CHECK(!std::memcmp(args + 2, host.command.arguments, sizeof(host.command.arguments)));
            host.scripts.push_back(script);
            *succeeded = script != host.fail;
            *value = script == host.consume || script == host.fail ? -7 : 0;
            if (script == host.changeScript)
            {
                switch (host.change)
                {
                case dropTarget: host.command.has_handler = 0; break;
                case retarget: host.command.handler = 99; break;
                case replaceRule:
                    CHECK(mm_kidspace_filters_set(host.filters, 0, 88, 112, host.updates, &host));
                    break;
                case destroy:
                    mm_kidspace_filters_dispose(host.filters);
                    delete host.filters;
                    host.filters = nullptr;
                    return 0;
                case keep: break;
                }
            }
            return 1;
        }};
    MMKidspaceFilters filters;
    CHECK(mm_kidspace_filters_init(&filters, &allocator, 1));
    host.filters = &filters;
    host.updates = &updates;
    const auto set = [&](MMI32 command, MMI32 handler, MMU32 script) {
        return mm_kidspace_filters_set(host.filters, command, handler, script, &updates, &host);
    };
    const auto send = [&](int expected, std::initializer_list<MMU32> scripts) {
        host.scripts.clear();
        CHECK(mm_kidspace_filters_dispatch(host.filters, &dispatch, &host) == expected);
        CHECK(host.scripts == std::vector<MMU32>(scripts));
    };
    CHECK(!set(42, 88, 101) && !filters.rows.count && !host.registered);
    host.failAllocation = false;
    host.failRegistration = true;
    CHECK(!set(42, 88, 101) && filters.rows.count == 1 && !filters.registered);
    host.failRegistration = false;
    CHECK(set(42, 88, 101) && host.registered == 2 && filters.registered);
    CHECK(set(42, 0, 103) && set(0, 99, 104) && set(0, 88, 102) && set(-3, 0, 105));
    CHECK(set(42, 88, 101) && filters.rows.count == 5 && host.registered == 6);
    CHECK(!set(0, 0, 199) && host.badKey == 1 && host.registered == 6);

    host.consume = 101;
    send(1, {101});
    host.fail = 101;
    host.consume = 102;
    send(1, {101, 102});
    host.consume = 103;
    send(1, {101, 102, 103});
    host.changeScript = 101;
    host.change = dropTarget;
    send(1, {101, 103});
    host.command.has_handler = 1;
    host.change = retarget;
    host.consume = 104;
    send(1, {101, 104});
    host.command.handler = 88;
    host.change = replaceRule;
    host.consume = 112;
    send(1, {101, 112});
    CHECK(host.registered == 6);

    CHECK(set(42, 88, 900) && host.missing == 1 && filters.rows.count == 4 && !host.unregistered);
    send(1, {112});
    host.command.command = -3;
    host.command.has_handler = 0;
    host.consume = 0;
    send(0, {105});
    const auto nil = MM_KIDSPACE_FILTER_NO_SCRIPT;
    CHECK(set(0, 0, nil) && !filters.rows.count && !filters.storage.buffers[0].data && host.unregistered == 1);
    send(0, {});
    CHECK(set(42, 0, 103) && set(42, 0, nil) && !filters.rows.count && host.unregistered == 2);
    mm_kidspace_filters_dispose(&filters);

    host.command = {42, 88, {1, 2, 3, 4}, 1};
    host.change = destroy;
    host.changeScript = 101;
    for (MMU32 script : {0, 101})
    {
        host.filters = new MMKidspaceFilters;
        CHECK(mm_kidspace_filters_init(host.filters, &allocator, 1));
        CHECK(set(42, 88, 101) && set(42, 0, 103));
        host.fail = 0;
        host.consume = script;
        send(script != 0, {101});
        CHECK(!host.filters);
    }
}

static void TestObjectSounds()
{
    auto file = ChunkyFile::PcflCreateTemp();
    CHECK(file);
    const auto add = [&](ChunkTagOrType type) {
        byte payload = 0;
        ChunkNumber number;
        CHECK(file->FAddPv(&payload, sizeof(payload), type, &number));
        return number;
    };
    const auto descriptor = add('GOKD'), wave = add(MM_SOUND_WAVE), midi = add(MM_SOUND_MIDI);
    CHECK(file->FAdoptChild('GOKD', descriptor, MM_SOUND_MIDI, midi, 10, false));
    CHECK(file->FAdoptChild('GOKD', descriptor, MM_SOUND_WAVE, wave, 10, false));
    CHECK(file->FAdoptChild('GOKD', descriptor, MM_SOUND_MIDI, midi, 11, false));
    auto resources = ChunkyResourceFile::PcrfNew(file, 4096);
    CHECK(resources);
    const MMResourceObject binding{resources->CoreCache(), 'GOKD', descriptor, 0, 1};

    using Key = std::pair<MMU32, MMU32>;
    struct Host
    {
        MMKidspaceObjectSound sound{};
        const MMKidspaceObjectSoundServices *services = nullptr;
        bool available = true, failStop = false;
        std::vector<Key> dispatched;
        std::vector<MMI32> stopped;
    } host;
    const MMKidspaceObjectSoundServices services{
        [](void *context) -> int { return static_cast<Host *>(context)->available; },
        [](void *context, MMI32 instance) {
            auto &host = *static_cast<Host *>(context);
            host.stopped.push_back(instance);
            return host.failStop ? -1 : 1;
        },
        [](void *context, MMU32 type, MMU32 number) {
            auto &host = *static_cast<Host *>(context);
            host.dispatched.emplace_back(type, number);
            return mm_kidspace_sound_request(&host.sound, 1, number, host.services, &host);
        }};
    host.services = &services;
    const auto select = [&](MMU32 slot) {
        return mm_kidspace_sound_slot(&host.sound, binding.cache, &binding, slot, &services, &host);
    };
    const auto defer = [&](bool enter) { return mm_kidspace_sound_defer(&host.sound, enter, &services, &host); };
    const auto request = [&](bool mouse, MMU32 number) {
        return mm_kidspace_sound_request(&host.sound, mouse, number, &services, &host);
    };
    const Key waveKey{MM_SOUND_WAVE, wave}, midiKey{MM_SOUND_MIDI, midi};
    CHECK(defer(false) == 0);
    CHECK(select(10) == 1 && (host.dispatched == std::vector<Key>{waveKey}) && !host.sound.mouse);
    CHECK(defer(true) == 1 && defer(true) == 1);
    CHECK(select(10) == 1 && select(11) == 1 && select(99) == 1);
    CHECK(host.sound.pending && host.sound.pending_type == MM_SOUND_MIDI && host.sound.pending_number == midi);
    CHECK(defer(false) == 1 && (host.dispatched.size)() == 1);
    CHECK(defer(false) == 1 && (host.dispatched == std::vector<Key>{waveKey, midiKey}));
    CHECK(!host.sound.pending && !host.sound.defer_depth && host.stopped.empty());

    host.sound.attached = 41;
    host.sound.mouse = 42;
    CHECK(defer(true) == 1 && select(10) == 1);
    CHECK(request(false, wave) == 1 && host.sound.attached == 41 && host.sound.pending);
    CHECK(request(true, wave) == 1 && host.sound.mouse == 42 && !host.sound.pending);
    CHECK(defer(false) == 1 && (host.dispatched.size)() == 2);
    CHECK((host.stopped == std::vector<MMI32>{41, 42}));

    CHECK(defer(true) == 1 && select(11) == 1);
    host.available = false;
    CHECK(mm_kidspace_sound_slot(&host.sound, nullptr, nullptr, 10, &services, &host) == 1);
    CHECK(defer(false) == 1 && !host.sound.pending && host.dispatched.back() == midiKey);
    CHECK((host.dispatched.size)() == 3 && (host.stopped.size)() == 2 && host.sound.mouse == 42);
    const auto nil = MM_KIDSPACE_SOUND_NO_CHUNK;
    CHECK(request(false, nil) == 1 && host.sound.attached == 41);
    mm_kidspace_sound_dispose(&host.sound, &services, &host);
    CHECK((host.stopped.size)() == 2);
    host.available = true;
    mm_kidspace_sound_dispose(&host.sound, &services, &host);
    CHECK((host.stopped == std::vector<MMI32>{41, 42, 41, 42}));
    host.failStop = true;
    CHECK(request(true, nil) == -1 && host.sound.mouse == 42);
    host.failStop = false;
    CHECK(request(true, nil) == 1 && request(false, nil) == 1);
    CHECK(!host.sound.attached && !host.sound.mouse);
    ReleasePpo(&resources);
    ReleasePpo(&file);
}

static void TestWorldCreation(MMKidspaceOwner *owner, MMU32 number)
{
    struct Host
    {
        MMKidspaceOwner *owner;
        MMU32 number;
        int world = 0, child = 0, outside = 0, object = 0;
        void *parent = nullptr;
        long id = 0;
        std::string calls;
        char stop = 0;
    } host{owner, number};
    const MMKidspaceWorldServices services{
        [](void *context, void *parent) -> int {
            auto &host = *static_cast<Host *>(context);
            host.calls += 'P';
            return parent == &host.world || parent == &host.child;
        },
        [](void *context, long *id) {
            auto &host = *static_cast<Host *>(context);
            host.calls += 'U';
            *id = -13;
            return 1;
        },
        [](void *context, long id) -> int {
            auto &host = *static_cast<Host *>(context);
            host.calls += 'H';
            return id == 17;
        },
        [](void *context, MMU32 number, MMKidspaceOwner **out) {
            auto &host = *static_cast<Host *>(context);
            host.calls += 'F';
            CHECK(host.number == number && !*out);
            if (host.stop == 'F')
                return 0;
            mm_kidspace_owner_retain(host.owner);
            *out = host.owner;
            return 1;
        },
        [](void *context, void *parent, long id, MMKidspaceOwner *descriptor, void **out) {
            auto &host = *static_cast<Host *>(context);
            host.calls += 'C';
            CHECK(descriptor == host.owner && !*out);
            host.parent = parent;
            host.id = id;
            if (host.stop == 'E')
                return static_cast<int>(MM_KIDSPACE_WORLD_HOST_ERROR);
            if (host.stop == 'C')
                return 0;
            *out = &host.object;
            return 1;
        },
        [](void *context, MMKidspaceOwner *descriptor) {
            auto &host = *static_cast<Host *>(context);
            host.calls += 'R';
            CHECK(descriptor == host.owner);
            mm_kidspace_owner_release(descriptor);
            return 1;
        }};
    const auto refs = mm_kidspace_owner_services()->references(owner);
    const auto baseline = refs->count;
    const auto check = [&](void *parent, long handler, char stop, int expected, const char *calls) {
        host.stop = stop;
        host.calls.clear();
        void *object = &host.outside;
        CHECK(mm_kidspace_world_create(&host.world, parent, handler, number, &services, &host, &object) == expected);
        CHECK(object == (expected > 0 ? &host.object : &host.outside));
        CHECK(host.calls == calls && refs->count == baseline);
    };
    check(nullptr, 0, 0, MM_KIDSPACE_WORLD_READY, "UFCR");
    CHECK(host.parent == &host.world && host.id == -13);
    check(&host.child, 31, 0, MM_KIDSPACE_WORLD_READY, "PHFCR");
    CHECK(host.parent == &host.child && host.id == 31);
    check(&host.outside, 0, 0, MM_KIDSPACE_WORLD_BAD_PARENT, "P");
    check(&host.child, 17, 0, MM_KIDSPACE_WORLD_DUPLICATE_ID, "PH");
    check(nullptr, 31, 'F', MM_KIDSPACE_WORLD_UNAVAILABLE, "HF");
    check(nullptr, 31, 'C', MM_KIDSPACE_WORLD_UNAVAILABLE, "HFCR");
    check(nullptr, 31, 'E', MM_KIDSPACE_WORLD_HOST_ERROR, "HFCR");
}

static void TestObjectStartup(MMKidspaceOwner *owner)
{
    auto cache = mm_kidspace_owner_binding(owner)->cache;
    const auto refs = mm_kidspace_owner_services()->references(owner);
    const auto ownerRefs = refs->count, cacheRefs = cache->references->count;
    MMKidspaceObjectBinding binding{};
    CHECK(mm_kidspace_object_bind(owner, 0x1234, &binding));
    CHECK(binding.owner == owner && binding.cache == cache);
    CHECK(binding.location.xp == -7 && binding.location.yp == 23 && binding.location.zp == -11);
    CHECK(!binding.rectangular && !binding.no_hit && !binding.no_child_hit && binding.no_slip);
    CHECK(refs->count == ownerRefs + 1 && cache->references->count == cacheRefs + 1);
    mm_resource_cache_release(binding.cache);
    mm_kidspace_owner_release(binding.owner);
    CHECK(refs->count == ownerRefs && cache->references->count == cacheRefs);

    struct Host
    {
        MMKidspaceOwner *owner;
        int parent = 0, object = 0;
        bool live = false;
        char stop = 0;
        std::string calls;
    } host{owner};
    const MMKidspaceObjectStartupServices services{
        [](void *context, void *parent, long id, void **out) {
            auto &host = *static_cast<Host *>(context);
            CHECK(parent == &host.parent && id == 23 && !*out);
            host.calls += 'A';
            if (host.stop == 'A')
                return 0;
            host.live = true;
            *out = &host.object;
            return 1;
        },
        [](void *context, void *object, MMKidspaceOwner *descriptor) -> int {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.live && object == &host.object && descriptor == host.owner);
            host.calls += 'I';
            return host.stop != 'I';
        },
        [](void *context, void *object, short state) {
            auto &host = *static_cast<Host *>(context);
            CHECK(host.live && object == &host.object && state == 1);
            host.calls += 'E';
            if (host.stop == 'R' || host.stop == 'X')
                host.live = false;
            if (host.stop == 'E' || host.stop == 'X')
                return -7;
            return host.live ? 1 : 0;
        },
        [](void *context, void *object) {
            auto &host = *static_cast<Host *>(context);
            CHECK(object == &host.object);
            host.calls += host.live ? 'D' : 'd';
            host.live = false;
            return 1;
        }};
    const auto check = [&](long id, char stop, int expected, const char *calls) {
        host.stop = stop;
        host.calls.clear();
        host.live = false;
        void *object = &host.parent;
        CHECK(mm_kidspace_object_create(&host.parent, id, owner, &services, &host, &object) == expected);
        CHECK(object == (expected > 0 ? &host.object : &host.parent));
        CHECK(host.live == (expected > 0) && host.calls == calls);
    };
    check(23, 0, MM_KIDSPACE_OBJECT_READY, "AIE");
    check(0, 0, MM_KIDSPACE_OBJECT_BAD_ID, "");
    check(23, 'A', MM_KIDSPACE_OBJECT_UNAVAILABLE, "A");
    check(23, 'I', MM_KIDSPACE_OBJECT_UNAVAILABLE, "AID");
    check(23, 'R', MM_KIDSPACE_OBJECT_REMOVED, "AIE");
    check(23, 'E', -7, "AIED");
    check(23, 'X', -7, "AIEd");
}

static void TestZPlaneOrder()
{
    struct Node { long plane; bool kidspace = true; };
    struct Host
    {
        std::vector<Node *> siblings;
        std::string events;
        long old_plane = 0;
        int error = 0;
    } host;
    Node object{0}, high{30}, low{2}, equal{8}, plain{0, false};
    const MMKidspaceZPlaneServices services{
        [](void *context, void *, void **out) {
            auto &host = *static_cast<Host *>(context);
            host.events += 'F';
            *out = host.siblings.front();
            return 1;
        },
        [](void *context, void *sibling) -> void * {
            const auto &nodes = static_cast<Host *>(context)->siblings;
            const auto next = std::next(std::find(nodes.begin(), nodes.end(), sibling));
            return next == nodes.end() ? nullptr : *next;
        },
        [](void *context, void *sibling, long *plane) {
            const auto &host = *static_cast<Host *>(context);
            const auto node = static_cast<Node *>(sibling);
            if (host.error)
                return host.error;
            if (!node->kidspace)
                return 0;
            *plane = node->plane;
            return 1;
        },
        [](void *context, void *object, void **out) {
            auto &host = *static_cast<Host *>(context);
            host.events += 'P';
            const auto found = std::find(host.siblings.begin(), host.siblings.end(), object);
            *out = found == host.siblings.begin() ? nullptr : *std::prev(found);
            return 1;
        },
        [](void *context, void *object, void *after) {
            auto &host = *static_cast<Host *>(context);
            host.events += 'M';
            auto &nodes = host.siblings;
            nodes.erase(std::find(nodes.begin(), nodes.end(), object));
            nodes.insert(after ? std::next(std::find(nodes.begin(), nodes.end(), after)) : nodes.begin(),
                         static_cast<Node *>(object));
            return 1;
        },
        [](void *context, void *object) {
            auto &host = *static_cast<Host *>(context);
            CHECK(static_cast<Node *>(object)->plane == host.old_plane);
            CHECK(host.events.back() == 'M');
            host.events += 'R';
            return 1;
        }};
    const auto check = [&](std::vector<Node *> before, long current, long requested, std::vector<Node *> after,
                           const char *events) {
        host.siblings = std::move(before);
        host.events.clear();
        host.old_plane = current;
        object.plane = current;
        const auto status = mm_kidspace_object_set_z_plane(&object.plane, requested, &object, &services, &host);
        CHECK(status == (host.error ? host.error : 1));
        CHECK(object.plane == (host.error ? current : requested));
        CHECK(host.siblings == after && host.events == events);
    };
    check({&high, &object, &low}, 8, 8, {&high, &object, &low}, "");
    check({&high, &plain, &equal, &object}, 2, 8, {&high, &object, &plain, &equal}, "FPMR");
    check({&high, &object, &plain, &low}, 8, 6, {&high, &object, &plain, &low}, "F");
    check({&high, &object, &low}, 8, 9, {&high, &object, &low}, "FP");
    check({&plain, &high, &object, &low}, 8, 40, {&object, &plain, &high, &low}, "FPMR");
    check({&high, &object, &low, &plain}, 8, -4, {&high, &low, &object, &plain}, "FPMR");
    host.error = -7;
    check({&high, &object, &low}, 8, 20, {&high, &object, &low}, "F");
}

int main()
{
    for (bool big : {false, true})
    {
        // Original GOKDF/LOP/cursor-map bytes, built independently of C++ structs.
        std::vector<byte> bytes;
        Word(bytes, 1, big, 2);
        Word(bytes, 0x0303, big, 2);
        const LegacyUlong words[] = {0x12345678, // GOK kind
                                     0x1234,
                                     static_cast<LegacyUlong>(-7),
                                     23,
                                     static_cast<LegacyUlong>(-11),
                                     0,
                                     31,
                                     static_cast<LegacyUlong>(-47),
                                     8, // terminating/default location
                                     0xC0,
                                     0x80,
                                     0x80000000,
                                     0x11223344,
                                     0x55667788,
                                     0x1234567,
                                     0x98765432};
        for (auto word : words)
            Word(bytes, word, big);
        CHECK((bytes.size)() == 68);
        auto file = ChunkyFile::PcflCreateTemp();
        CHECK(file);
        ChunkNumber number;
        CHECK(file->FAddPv(bytes.data(), static_cast<LegacyLong>((bytes.size)()), 'GOKD', &number));
        ChunkNumber malformed;
        CHECK(file->FAddPv(bytes.data(), static_cast<LegacyLong>((bytes.size)() - 4), 'GOKD', &malformed));
        const std::vector<byte> cursorRow(bytes.end() - 28, bytes.end());
        for (unsigned i = 0; i < 32; ++i)
            bytes.insert(bytes.end(), cursorRow.begin(), cursorRow.end());
        ChunkNumber packedNumber;
        CHECK(file->FAddPv(bytes.data(), static_cast<LegacyLong>((bytes.size)()), 'GOKD', &packedNumber));
        CHECK(file->FPackData('GOKD', packedNumber) && file->FPacked('GOKD', packedNumber));

        auto resources = ChunkyResourceFile::PcrfNew(file, 4096);
        auto empty = ChunkyFile::PcflCreateTemp();
        auto manager = ChunkyResourceManager::PcrmNew(2);
        CHECK(resources && empty && manager && manager->FAddCfl(empty, 0));
        auto cache = mm_resource_cache_typed_sibling(resources->CoreCache(), 4096);
        CHECK(cache && mm_resource_manager_add_cache(manager->CoreManager(), cache, nullptr) == MM_STORAGE_OK);
        mm_resource_cache_release(cache);
        ReleasePpo(&resources);
        ReleasePpo(&empty);
        ReleasePpo(&file);

        const auto &access = manager->Resources();
        auto owner = FetchKidspaceDescriptor(access, 'GOKD', number);
        CHECK(owner);
        auto same = FetchKidspaceDescriptor(access, 'GOKD', number);
        CHECK(same == owner);
        mm_kidspace_owner_release(same);
        const auto binding = mm_kidspace_owner_binding(owner);
        CHECK(binding->cache == cache && binding->type == 'GOKD' && binding->number == number && binding->attached);
        const auto descriptor = mm_kidspace_owner_descriptor(owner);
        CHECK(descriptor->kind == 0x12345678);
        TestWorldCreation(owner, number);
        TestObjectStartup(owner);
        MMKidspaceLocation location;
        mm_kidspace_location(descriptor, 0x1234, &location);
        CHECK(location.hidPar == 0x1234 && location.xp == -7 && location.yp == 23 && location.zp == -11);
        mm_kidspace_location(descriptor, 0x5678, &location);
        CHECK(!location.hidPar && location.xp == 31 && location.yp == -47 && location.zp == 8);
        MMKidspaceCursor cursor;
        CHECK(mm_kidspace_cursor(descriptor, 0x80, 31, &cursor));
        CHECK(cursor.grfcustMask == 0xC0 && cursor.grfcust == 0x80 && cursor.grfbitSno == 0x80000000 &&
              cursor.cnoCurs == 0x11223344 && cursor.chidScript == 0x55667788 && cursor.cidDefault == 0x1234567 &&
              cursor.cnoTopic == 0x98765432);
        CHECK(!mm_kidspace_cursor(descriptor, 0x40, 31, &cursor) && !mm_kidspace_cursor(descriptor, 0x80, 30, &cursor));
        CHECK(mm_kidspace_cursor(descriptor, 0x80, -1, &cursor));
        int error = 1;
        CHECK(!FetchKidspaceDescriptor(access, 'GOKD', packedNumber + 1, &error) && !error);
        CHECK(!FetchKidspaceDescriptor(access, 'GOKD', malformed, &error) && error);
        auto packed = FetchKidspaceDescriptor(access, 'GOKD', packedNumber);
        CHECK(packed && mm_kidspace_owner_descriptor(packed)->cursors == 33 && cache->count == 2);
        mm_kidspace_owner_priority(packed, MM_RESOURCE_TOSS_PRIORITY);
        mm_kidspace_owner_release(packed);
        CHECK(cache->count == 1);
        ReleasePpo(&manager);
        CHECK(!binding->attached && !binding->cache);
        MMKidspaceObjectBinding detached{};
        detached.location.zp = 19;
        CHECK(!mm_kidspace_object_bind(owner, 0, &detached) && detached.location.zp == 19);
        CHECK(mm_kidspace_cursor(descriptor, 0x80, 31, &cursor) && cursor.cnoCurs == 0x11223344);
        mm_kidspace_owner_release(owner);
    }
    TestZPlaneOrder();
    TestVideoResource();
    TestVideoPlayback();
    TestModalHelp();
    TestFillAndTileResources();
    TestFillLayout();
    TestBitmapRepresentation();
    TestTileLayout();
    TestTileDrawing();
    TestRepresentationPlacement();
    TestRepresentationSelection();
    TestAnimationSelection();
    TestAnimationFrames();
    TestAnimationAlarms();
    TestMouseTransitions();
    TestMouseRouting();
    TestTooltipRouting();
    TestCommandFilters();
    TestObjectSounds();
    std::puts("Kidspace descriptors, representations, animation, routing and command filters passed.");
}
