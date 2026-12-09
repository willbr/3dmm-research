/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "kauai_core.h"
#include "groups.h"
#include "cursor_format.h"
#include "handle_services.h"
#include "mm/collections.h"
#include "mm/studio_resource.h"
#undef size
ASSERTNAME
void WarnProc(schar *, LegacyLong, schar *)
{
}
bool FAssertProc(schar *, LegacyLong, schar *, void *, LegacyLong)
{
    std::abort();
}
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            std::fprintf(stderr, "Cursor data check failed at %d\n", __LINE__);                                        \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

static bool Read(DataBlock &block, int width, int height, MMStudioCursor &image)
{
    MMBlockIO io;
    MMReadStream stream;
    return block.FUnpackData() && mm_owned_block_io(block.CoreBlock(), &io) == MM_DATA_OK &&
           mm_block_io_stream(&io, &stream) == MM_DATA_OK && mm_studio_cursor_read(&stream, width, height, &image);
}

static int CheckImport(PChunkyFile file)
{
    constexpr ChunkTagOrType tag = 'CRSR';
    // Both directory rows address the same 16-pixel image.
    constexpr byte header[] = {0, 0, 2, 0, 2, 0};
    constexpr byte entry[] = {16, 16, 0, 0, 3, 1, 4, 1, 176, 0, 0, 0, 38, 0, 0, 0};
    constexpr byte dib[] = {40, 0, 0, 0, 16, 0, 0, 0, 32, 0, 0, 0, 1, 0, 1, 0};
    byte source[38 + 48 + 128]{};
    memcpy(source, header, sizeof(header));
    memcpy(source + 6, entry, sizeof(entry));
    memcpy(source + 22, entry, sizeof(entry));
    memcpy(source + 38, dib, sizeof(dib));
    for (unsigned i = 0; i < 128; ++i)
        source[86 + i] = static_cast<byte>(i * 13);

    ChunkNumber number;
    CHECK(file->FAdd(0, tag, &number));
    const MMChunkRecordKey key{tag, number};
    const auto archive = file->WriteOwnerIndex();
    MMMemoryStream input;
    CHECK(mm_memory_stream_init(&input, source, sizeof(source)));
    CHECK(mm_studio_cursor_import(&input.stream, nullptr, &archive, key, nullptr) == MM_CURSOR_IMPORT_OK);

    DataBlock block;
    MMStudioCursor image;
    CHECK(file->FFind(tag, number, &block) && Read(block, 32, 32, image));
    CHECK(image.width == 16 && image.hot_x == 3 && image.hot_y == 4);
    for (unsigned i = 0; i < 64; ++i)
    {
        const byte expected = static_cast<byte>((4 * (31 - i / 2) + i % 2) * 13);
        CHECK((i < 32 ? image.and_bits[i] : image.xor_bits[i - 32]) == expected);
    }

    MMBlockIO io;
    MMReadStream stored;
    MMCollectionHeader group;
    MMU32 offset;
    MMI32 bytes;
    CHECK(mm_owned_block_io(block.CoreBlock(), &io) == MM_DATA_OK && mm_block_io_stream(&io, &stored) == MM_DATA_OK);
    CHECK(mm_collection_header_read(&stored, MM_COLLECTION_GROUP, 0, &group) == MM_STORAGE_OK && group.count == 2);
    CHECK(mm_collection_group_read_row(&stored, &group, 1, &offset, &bytes) == MM_STORAGE_OK && bytes == 64);
    byte second[64];
    CHECK(mm_read_exact(&stored, group.header_bytes + offset + group.width, second, sizeof(second)));
    // The second row sees the first row's in-place compaction in the shared image.
    const byte expectedSecond[] = {0x00, 0x0d, 0x34, 0x41, 0x68, 0x75, 0x9c, 0xa9};
    CHECK(!memcmp(second, expectedSecond, sizeof(expectedSecond)) && second[62] == 0x4c && second[63] == 0x59);

    std::vector<byte> saved(stored.length), remaining(stored.length);
    CHECK(mm_read_exact(&stored, 0, saved.data(), saved.size()));
    const MMReadStream unreadable{&input.stream, input.stream.length,
        [](void *context, MMU32 offset, void *out, std::size_t count) -> int {
            return offset == 0 && mm_read_exact(static_cast<MMReadStream *>(context), offset, out, count);
        }};
    CHECK(mm_studio_cursor_import(&unreadable, nullptr, &archive, key, nullptr) == MM_CURSOR_IMPORT_STORAGE);
    source[24] = 1;
    CHECK(mm_studio_cursor_import(&input.stream, nullptr, &archive, key, nullptr) == MM_CURSOR_IMPORT_INVALID);
    CHECK(file->FFind(tag, number, &block) && mm_owned_block_io(block.CoreBlock(), &io) == MM_DATA_OK &&
          mm_block_io_stream(&io, &stored) == MM_DATA_OK && stored.length == saved.size());
    CHECK(mm_read_exact(&stored, 0, remaining.data(), remaining.size()) && remaining == saved);
    return 0;
}

int main()
{
    auto file = ChunkyFile::PcflCreateTemp();
    CHECK(file);
    CHECK(CheckImport(file) == 0);
    for (short order : {kboCur, kboOther})
        for (int invalid = 0; invalid < 5; ++invalid)
        {
            auto group = GeneralGroup::PggNew(sizeof(CursorOnFile));
            CHECK(group);
            for (int width : {16, 32})
            {
                CursorOnFile header = {curtMonochrome, 3, 4, static_cast<byte>(width), static_cast<byte>(width)};
                std::vector<byte> planes(width * width / 4);
                for (std::size_t i = 0; i < planes.size(); ++i)
                    planes[i] = static_cast<byte>(i * 37 + width);
                if (width == 32)
                    switch (invalid)
                    {
                    case 1:
                        header.curt = 1;
                        break;
                    case 2:
                        header.xp = 32;
                        break;
                    case 3:
                        header.dyp = 16;
                        break;
                    case 4:
                        planes.pop_back();
                        break;
                    }
                if (order == kboOther)
                    SwapBytesBom(&header, kbomCurf);
                CHECK(group->FAdd(static_cast<LegacyLong>(planes.size()), nullptr, planes.data(), &header));
            }
            DataBlock block;
            ChunkNumber number;
            CHECK(file->FAdd(group->CbOnFile(), 'GGCR', &number, &block) && group->FWrite(&block, order));
            ReleasePpo(&group);
            MMStudioCursor image;
            CHECK(Read(block, 32, 32, image));
            const int expected = invalid ? 16 : 32;
            CHECK(image.width == expected && image.height == expected && image.pitch == expected / 8 &&
                  image.hot_x == 3 && image.hot_y == 4);
            const int planeBytes = expected * expected / 8;
            for (int i = 0; i < planeBytes; ++i)
                CHECK(image.and_bits[i] == static_cast<byte>(i * 37 + expected) &&
                      image.xor_bits[i] == static_cast<byte>((i + planeBytes) * 37 + expected));
            CHECK(Read(block, 24, 24, image) && image.width == 16);
            const MMStudioCursor previous = image;
            CHECK(!Read(block, 8, 8, image) && image.width == 16 &&
                  !memcmp(image.and_bits, previous.and_bits, sizeof(image.and_bits)));
            CHECK(!Read(block, 0, 32, image) && !memcmp(image.and_bits, previous.and_bits, sizeof(image.and_bits)));
            CHECK(Read(block, INT32_MAX, INT32_MAX, image) && image.width == expected);
        }
    // Reject an incompatible GG fixed-record size and an empty cursor list.
    for (int fixed : {4, 8})
    {
        auto group = GeneralGroup::PggNew(fixed);
        CHECK(group);
        if (fixed == 4)
        {
            byte header[4] = {};
            CHECK(group->FAdd(0, nullptr, nullptr, header));
        }
        DataBlock block;
        ChunkNumber number;
        CHECK(file->FAdd(group->CbOnFile(), 'GGCR', &number, &block) && group->FWrite(&block));
        MMStudioCursor image;
        CHECK(!Read(block, 32, 32, image));
        ReleasePpo(&group);
    }
    // A location may not point into the location table, even if its total byte count looks valid.
    byte invalid[] = {1, 0, 3, 3, 1, 0, 0, 0, 0, 0, 0, 0, 255, 255, 255, 255, 8, 0, 0, 0,
                      0, 0, 0, 0, 8, 0, 0, 0};
    MMMemoryStream memory;
    MMStudioCursor image;
    CHECK(mm_memory_stream_init(&memory, invalid, sizeof(invalid)) &&
          !mm_studio_cursor_read(&memory.stream, 32, 32, &image));
    ReleasePpo(&file);
    std::puts("Cursor data: endian records, size selection, original planes/hotspots and malformed candidates passed.");
    return 0;
}
