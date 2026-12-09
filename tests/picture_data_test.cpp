/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
#include "picture_data.h"
#include "handle_services.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
ASSERTNAME
void WarnProc(schar *file, LegacyLong line, schar *message)
{
    std::fprintf(stderr, "%s:%" LEGACY_PRId ": %s\n", file, line, message);
}
bool FAssertProc(schar *file, LegacyLong line, schar *message, void *, LegacyLong)
{
    WarnProc(file, line, message);
    std::exit(1);
}
static void Check(bool condition)
{
    if (!condition)
        std::exit(1);
}

static void CheckNativeCapture(PChunkyFile file, bool big)
{
    struct NativePicture
    {
        int references = 0, queries = 0, reads = 0;
        bool reject = false, shortRead = false;
    } native;
    const MMPictureImportHost host{KauaiHandleServices(), big,
        [](void *, void *context, MMPixelRect *bounds) -> void * {
            auto source = static_cast<NativePicture *>(context);
            Check(!source->references);
            if (source->reject)
                return nullptr;
            ++source->references;
            *bounds = {-6, 2, 20, 34};
            return source;
        },
        [](void *context) {
            auto source = static_cast<NativePicture *>(context);
            Check(source->references == 1);
            --source->references;
        },
        [](void *context, void *bytes, MMU32 capacity) -> MMU32 {
            auto source = static_cast<NativePicture *>(context);
            Check(source->references == 1);
            if (!bytes)
            {
                Check(!capacity);
                ++source->queries;
                return 4;
            }
            Check(capacity == 4);
            ++source->reads;
            std::memset(bytes, source->shortRead ? 0x11 : 0x87, capacity);
            return source->shortRead ? 3 : capacity;
        }, nullptr};
    ChunkNumber number;
    Check(file->FAdd(0, 'META', &number));
    const auto archive = file->WriteOwnerIndex();
    const MMChunkRecordKey key{'META', number};
    Check(mm_picture_import_archive(&host, &native, nullptr, key, nullptr) == MM_PICTURE_IMPORT_OK);
    Check(!native.references && !native.queries && !native.reads);
    Check(mm_picture_import_archive(&host, &native, &archive, key, nullptr) == MM_PICTURE_IMPORT_OK);
    Check(!native.references && native.queries == 1 && native.reads == 1);

    DataBlock block;
    PictureData picture;
    Check(file->FFind(key.ctg, key.cno, &block) && picture.FRead(&block, big));
    RC bounds(-6, 2, 20, 34);
    Check(picture.Bounds() == bounds && picture.PayloadBytes() == 4 && picture.Payload()[0] == 0x87);

    native.shortRead = true;
    Check(mm_picture_import_archive(&host, &native, &archive, key, nullptr) == MM_PICTURE_IMPORT_OUTPUT);
    Check(!native.references && native.queries == 2 && native.reads == 2);
    native.reject = true;
    Check(mm_picture_import_archive(&host, &native, &archive, key, nullptr) == MM_PICTURE_IMPORT_INPUT);
    Check(!native.references && native.queries == 2 && native.reads == 2);
    Check(file->FFind(key.ctg, key.cno, &block) && picture.FRead(&block, big));
    Check(picture.PayloadBytes() == 4 && picture.Payload()[0] == 0x87);
}

int main()
{
    static_assert(PictureData::HeaderBytes == 20, "picture wire header drift");
    static_assert(sizeof(RC) == 16 && sizeof(FileType) == 4 && sizeof(FilePosition) == 4,
                  "legacy data widths must not follow native long");
    // Deliberately not a decodable metafile: the data layer preserves bytes.
    const byte payload[] = {0, 0xff, 3, 1, 4, 0x80};
    RC bounds(-2, 3, 12, 23);
    PChunkyFile file = ChunkyFile::PcflCreateTemp();
    Check(file != pvNil);
    for (int big = 0; big < 2; ++big)
    {
        CheckNativeCapture(file, big != 0);
        PictureData source, loaded;
        Check(source.FInit(bounds, payload, sizeof(payload), big != 0));
        ChunkNumber number;
        DataBlock block;
        Check(file->FAdd(26, 'META', &number, &block));
        Check(source.FWrite(&block));
        byte original[26];
        Check(block.FReadRgb(original, sizeof(original), 0));
        Check(original[big ? 3 : 0] == 0xfe && original[big ? 0 : 3] == 0xff);
        Check(original[big ? 19 : 16] == 26 && !std::memcmp(original + 20, payload, sizeof(payload)));
        Check(loaded.FRead(&block, big != 0));
        RC read = loaded.Bounds();
        Check(read == bounds && loaded.PayloadBytes() == sizeof(payload));
        Check(!std::memcmp(loaded.Payload(), payload, sizeof(payload)));
        ChunkNumber copy;
        DataBlock copied;
        Check(file->FAdd(26, 'META', &copy, &copied) && loaded.FWrite(&copied));
        byte roundTrip[26];
        Check(copied.FReadRgb(roundTrip, sizeof(roundTrip), 0) && !std::memcmp(original, roundTrip, 26));
        byte bad = 0;
        Check(block.FWriteRgb(&bad, 1, big ? 19 : 16));
        Check(!loaded.FRead(&block, big != 0));
        // Failure must leave the previously loaded payload intact.
        Check(loaded.PayloadBytes() == sizeof(payload) && !std::memcmp(loaded.Payload(), payload, sizeof(payload)));
        Check(block.FWriteRgb(original, sizeof(original), 0));
        Check(block.FWriteRgb(original + 4, 4, 12)); // Bottom equals top.
        Check(!loaded.FRead(&block, big != 0));
        read = loaded.Bounds();
        Check(read == bounds && !std::memcmp(loaded.Payload(), payload, sizeof(payload)));

        RC replacement(-20, -5, 10, 25);
        Check(loaded.FInit(replacement, loaded.Payload(), loaded.PayloadBytes(), big != 0));
        read = loaded.Bounds();
        Check(read == replacement && !std::memcmp(loaded.Payload(), payload, sizeof(payload)));
    }
    ReleasePpo(&file);
    return 0;
}
