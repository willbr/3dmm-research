/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "kidspace_descriptor.h"
#include "mm/kidspace_video.h"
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
        MMKidspaceVideo output{nullptr, 25, 40, -1};
        CHECK(mm_kidspace_video_load(cache, 'VIDE', number, &name, &services, &output) == status);
        CHECK(host.events == events && host.windowed == windowed);
        if (status == MM_KIDSPACE_VIDEO_READY)
            CHECK(output.player == &host && output.width == 320 && output.height == 196 && output.windowed == windowed);
        else
            CHECK(!output.player && output.width == 25 && output.height == 40 && output.windowed == -1);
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
        CHECK(mm_kidspace_cursor(descriptor, 0x80, 31, &cursor) && cursor.cnoCurs == 0x11223344);
        mm_kidspace_owner_release(owner);
    }
    TestVideoResource();
    std::puts("Kidspace descriptors and video resources: endian decoding, payloads, owner lifetime and open policy passed.");
}
