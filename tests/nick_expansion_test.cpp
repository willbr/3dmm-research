/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/nick_expansion.h"
#include "mm/nick_sources.h"
#include "mm/native_stage.h"
#include "mm/sha256.h"
#include "mm/stock_iso.h"
#include "nick_images.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "soc_core.h"
#undef size
ASSERTNAME
namespace fs = std::filesystem;
using Bytes = std::vector<byte>;
void WarnProc(schar *file, LegacyLong line, schar *message)
{
    std::fprintf(stderr, "%s:%d %s\n", file, int(line), message);
}
bool FAssertProc(schar *file, LegacyLong line, schar *message, void *, LegacyLong)
{
    WarnProc(file, line, message);
    std::exit(1);
}
void Check(bool condition)
{
    if (!condition)
        std::exit(1);
}
Filename Name(const fs::path &path)
{
    String text;
    auto value = fs::absolute(path).string();
    text.SetSzs(value.data());
    Filename name;
    Check(name.FBuildFromPath(&text));
    return name;
}
void Word(Bytes &bytes, std::size_t offset, unsigned value, unsigned width = 4)
{
    for (unsigned i = 0; i < width; ++i)
        bytes[offset + i] = byte(value >> (8 * i));
}
Bytes Palette()
{
    Bytes bytes(1036);
    Word(bytes, 0, 0x03030001);
    Word(bytes, 4, 4);
    Word(bytes, 8, 256);
    for (unsigned i = 0; i < 256; ++i)
        bytes[12 + 4 * i] = bytes[13 + 4 * i] = bytes[14 + 4 * i] = byte(i);
    return bytes;
}
Bytes Texture()
{
    Bytes bytes(20 + 12 * 8, 0x99);
    std::fill_n(bytes.begin(), 20, 0);
    Word(bytes, 0, 0x03030001);
    Word(bytes, 4, 12, 2);
    bytes[6] = 3;
    bytes[7] = 2;
    Word(bytes, 12, 8, 2);
    Word(bytes, 14, 8, 2);
    for (unsigned y = 0; y < 8; ++y)
        for (unsigned x = 0; x < 8; ++x)
            bytes[20 + 12 * y + x] = byte(x + 10);
    bytes[20] = 0; // Texture transparency remains index zero.
    return bytes;
}
Bytes Bitmap()
{
    Bytes bytes(40);
    Word(bytes, 0, 0x03030001);
    Word(bytes, 16, 4); // Rectangle width.
    Word(bytes, 20, 2); // Rectangle height.
    Word(bytes, 24, 40);
    Word(bytes, 28, 4, 2);
    Word(bytes, 30, 4, 2);
    bytes[32] = bytes[36] = 1; // One transparent pixel before each run.
    bytes[33] = bytes[37] = 2;
    bytes[34] = bytes[38] = 12;
    bytes[35] = bytes[39] = 31;
    return bytes;
}
void ImageRules()
{
    auto bytes = Palette();
    MMNickPalette source, target;
    Check(mm_nick_base_palette(bytes.data(), bytes.size(), &source) == MM_NICK_IMAGE_OK);
    target = source;
    std::memcpy(target.rgb[31], target.rgb[30], 3);
    MMNickImageMaps maps;
    mm_nick_image_maps(&source, &target, &maps);
    Check(maps.material[0] == 0 && maps.material[30] == 30);
    Check(maps.material[156] == 155 && maps.background[156] == 156 && maps.background[245] == 245 &&
          maps.background[246] == 155);

    bytes.assign(956, 0xa5);
    Word(bytes, 0, 0x03030001);
    Word(bytes, 4, 4);
    Word(bytes, 8, 236);
    auto expected = bytes;
    for (unsigned i = 10; i < 156; ++i)
        std::memcpy(expected.data() + 12 + 4 * (i - 10), target.rgb[i], 3);
    Check(mm_nick_background_palette(bytes.data(), bytes.size(), &target) == MM_NICK_IMAGE_OK && bytes == expected);
    Check(mm_nick_background_palette(bytes.data(), bytes.size() - 1, &target) == MM_NICK_IMAGE_BACKGROUND_PALETTE);

    bytes = Texture();
    Check(mm_nick_texture(bytes.data(), 15, &maps) == MM_NICK_IMAGE_TRUNCATED);
    Check(mm_nick_texture(bytes.data(), 19, &maps) == MM_NICK_IMAGE_TEXTURE);
    Check(mm_nick_texture(bytes.data(), bytes.size() - 1, &maps) == MM_NICK_IMAGE_TEXTURE);

    Bytes constant(32);
    Word(constant, 0, 0x03030001);
    constant[4] = 1;
    constant[5] = 156;
    Word(constant, 8, 0xfffffffe); // Left -2, right 2.
    Word(constant, 12, 0xffffffff); // Top -1, bottom 0.
    Word(constant, 16, 2);
    Word(constant, 24, 32);
    Word(constant, 28, 2, 2);
    constant[30] = 1;
    constant[31] = 2;
    bytes = constant;
    Check(mm_nick_bitmap(bytes.data(), bytes.size(), &maps, 1) == MM_NICK_IMAGE_OK && bytes == constant);
    expected = constant;
    expected[5] = 155;
    Check(mm_nick_bitmap(bytes.data(), bytes.size(), &maps, 0) == MM_NICK_IMAGE_OK && bytes == expected);

    bytes = constant;
    Word(bytes, 8, 0x80000000);
    Word(bytes, 16, 0x7fffffff);
    Check(mm_nick_bitmap(bytes.data(), bytes.size(), &maps, 0) == MM_NICK_IMAGE_BITMAP_BOUNDS);
    bytes = constant;
    Word(bytes, 28, 3, 2);
    Check(mm_nick_bitmap(bytes.data(), bytes.size(), &maps, 0) == MM_NICK_IMAGE_BITMAP_ROW);
    Word(bytes, 28, 1, 2);
    Check(mm_nick_bitmap(bytes.data(), bytes.size(), &maps, 0) == MM_NICK_IMAGE_BITMAP_TRUNCATED_RUN);
    Word(bytes, 28, 0, 2);
    Check(mm_nick_bitmap(bytes.data(), bytes.size(), &maps, 0) == MM_NICK_IMAGE_BITMAP_TRAILING);
    bytes = constant;
    bytes[4] = 0;
    Check(mm_nick_bitmap(bytes.data(), bytes.size(), &maps, 0) == MM_NICK_IMAGE_BITMAP_RUN);
}
void Put(PChunkyFile file, ChunkTagOrType type, unsigned number, Bytes bytes)
{
    Check(file->FPutPv(bytes.data(), LegacyLong(bytes.size()), type, number));
}
void Label(PChunkyFile file, ChunkTagOrType type, unsigned number, const char *name)
{
    String text;
    text.SetSzs(const_cast<char *>(name));
    Check(file->FSetName(type, number, &text));
}
Bytes Read(PChunkyFile file, ChunkTagOrType type, unsigned number)
{
    DataBlock block;
    Check(file->FFind(type, number, &block) && block.FUnpackData());
    Bytes bytes(block.Cb());
    Check(block.FReadRgb(bytes.data(), block.Cb(), 0));
    return bytes;
}
const char *discNames[] = {"ACTOR.NTH", "BKGDS.3CN", "BKGDS.NTH", "MTRL.NTH", "MTRLS.3CN",
                           "PROP.NTH",  "SNDS.3CN",  "SOUND.NTH", "TDFS.3CN", "TMPLS.3CN"};
const char *expNames[] = {"NICKACTOR.3TH", "NICKBKGDS.3CN", "NICKBKGDS.3TH", "NICKMTRL.3TH", "NICKMTRLS.3CN",
                          "NICKPROP.3TH",  "NICKSNDS.3CN",  "NICKSOUND.3TH", "NICKTDFS.3CN", "NICKTMPLS.3CN"};
void CheckStockIsoImport(const fs::path &root)
{
    const auto stage = root / "stock-stage";
    Check(fs::create_directory(stage));
    const auto output = stage.u8string();
    const auto missing = (root / "missing.iso").u8string();
    MMStockIsoImportError error{};
    Check(mm_stock_import_iso(MM_STOCK_FRANKIE, missing.c_str(), nullptr, nullptr, output.c_str(), &error) ==
          MM_STOCK_ISO_LOOSE_ONLY);
    Check(mm_stock_import_iso(MM_STOCK_NICK, missing.c_str(), "", "fixups.zip", output.c_str(), &error) ==
          MM_STOCK_ISO_NEEDS_SUPPORT);
    Check(mm_stock_import_iso(MM_STOCK_NICK, missing.c_str(), "base.iso", "", output.c_str(), &error) ==
          MM_STOCK_ISO_NEEDS_SUPPORT);
    const auto emptyFile = stage / "empty.file";
    std::ofstream(emptyFile).close();
    Check(mm_stock_import_iso(MM_STOCK_DORAEMON, missing.c_str(), nullptr, nullptr, output.c_str(), &error) ==
          MM_STOCK_ISO_STAGE_OCCUPIED);
    Check(fs::remove(emptyFile));
    Check(mm_stock_import_iso(MM_STOCK_NICK, missing.c_str(), "base.iso", "fixups.zip", output.c_str(), &error) ==
          MM_STOCK_ISO_DISC_ERROR);
    Check(error.disc == MM_STOCK_ISO_EXPANSION_DISC && error.native_error && !error.disc_member);
    const auto shortPath = root / "short.iso";
    std::ofstream(shortPath, std::ios::binary).put('X');
    Check(mm_stock_import_iso(MM_STOCK_DORAEMON, shortPath.u8string().c_str(), nullptr, nullptr, output.c_str(),
                              &error) == MM_STOCK_ISO_DISC_ERROR);
    Check(error.disc == MM_STOCK_ISO_EXPANSION_DISC && error.disc_status == MM_ISO_SHORT_IMAGE && !error.native_error);
    Check(fs::is_empty(stage) && fs::remove(stage) && fs::remove(shortPath));
}
void CheckStockWorkspace(const fs::path &root)
{
    const auto parent = fs::canonical(root);
    const auto parentName = parent.u8string();
    int status, error;
    char *failedPath;
    auto *first = mm_native_stage_open_ordinary(parentName.c_str(), ".import-", &status, &error, &failedPath);
    Check(first && status == MM_NATIVE_STAGE_OK && !error && !failedPath);
    auto *second = mm_native_stage_open_ordinary(parentName.c_str(), ".import-", &status, &error, &failedPath);
    Check(second && status == MM_NATIVE_STAGE_OK && !error && !failedPath);
    const auto firstPath = fs::u8path(mm_native_stage_directory(first));
    const auto secondPath = fs::u8path(mm_native_stage_directory(second));
    Check(firstPath != secondPath && firstPath.parent_path() == parent && secondPath.parent_path() == parent);
    Check(fs::create_directory(firstPath / "source"));
    std::ofstream(firstPath / "source/chunk").put('X');
    Check(mm_native_stage_remove_tree(first) && !fs::exists(firstPath) && fs::exists(secondPath));
    Check(mm_native_stage_remove_tree(second) && !fs::exists(secondPath));

    const auto missing = parent / "absent";
    Check(!mm_native_stage_open_ordinary(missing.u8string().c_str(), ".import-", &status, &error, &failedPath));
    Check(status == MM_NATIVE_STAGE_FAILED && error && failedPath && fs::u8path(failedPath).parent_path() == missing);
    std::free(failedPath);
}
void CheckSourceDigests()
{
    MMNickSourceBytes sources[MM_NICK_INPUT_COUNT];
    MMNickSourceDigest rows[MM_NICK_INPUT_COUNT];
    char digests[MM_NICK_INPUT_COUNT][MM_SHA256_TEXT_BYTES];
    unsigned char bytes[MM_NICK_INPUT_COUNT];
    for (std::size_t index = 0; index < MM_NICK_INPUT_COUNT; ++index)
    {
        const auto input = mm_nick_input(index);
        if (index < MM_NICK_ARCHIVE_COUNT)
        {
            Check(!std::strcmp(input.leaf, discNames[index]) && !std::strcmp(input.key, discNames[index]));
            Check(!std::strcmp(mm_nick_output_name(index), expNames[index]));
        }
        else if (index == MM_NICK_PALETTE_INPUT)
            Check(!std::strcmp(input.leaf, "NICK3D.CHK") && !std::strcmp(input.key, "NICK3D.CHK"));
        else
            Check(!std::strcmp(input.leaf, "3DMOVIE.CHK") && !std::strcmp(input.key, "BASE/3DMOVIE.CHK"));
        bytes[index] = static_cast<unsigned char>(index);
        sources[index] = {bytes + index, 1};
        MMSha256 hash;
        mm_sha256_init(&hash);
        mm_sha256_update(&hash, sources[index].data, sources[index].size);
        mm_sha256_digest(&hash, digests[index]);
        rows[MM_NICK_INPUT_COUNT - 1 - index] = {input.key, digests[index], std::strlen(input.key),
                                               MM_SHA256_TEXT_BYTES - 1};
    }
    Check(mm_nick_verify_sources(sources, rows, MM_NICK_INPUT_COUNT));
    Check(!mm_nick_verify_sources(sources, rows, MM_NICK_INPUT_COUNT - 1));
    const auto original = rows[0];
    rows[0] = rows[1];
    Check(!mm_nick_verify_sources(sources, rows, MM_NICK_INPUT_COUNT));
    rows[0] = original;
    rows[0].key = "base/3DMOVIE.CHK";
    Check(!mm_nick_verify_sources(sources, rows, MM_NICK_INPUT_COUNT));
    rows[0] = original;
    rows[0].digest_length++;
    Check(!mm_nick_verify_sources(sources, rows, MM_NICK_INPUT_COUNT));
    rows[0] = original;
    bytes[MM_NICK_BASE_INPUT] ^= 1;
    Check(!mm_nick_verify_sources(sources, rows, MM_NICK_INPUT_COUNT));
}
void Fixtures(const fs::path &root)
{
    fs::create_directory(root / "disc");
    fs::create_directory(root / "baseline");
    fs::create_directory(root / "reference");
    for (const auto &path : {root / "disc/NICK3D.CHK", root / "base.chk"})
    {
        auto name = Name(path);
        auto file = ChunkyFile::PcflCreate(&name, fcflWriteEnable);
        Check(file != nullptr);
        Put(file, kctgColorTable, 0, Palette());
        Check(file->FSave(kctgSoc));
        ReleasePpo(&file);
    }
    for (unsigned index = 0; index < 10; ++index)
    {
        auto name = Name(root / "disc" / discNames[index]);
        auto file = ChunkyFile::PcflCreate(&name, fcflWriteEnable);
        Check(file != nullptr);
        Put(file, 'KEEP', 1, {1, 3, 5, 7}); // Opaque model/audio stand-in, never modified.
        if (index != 6 && index != 8)
            Put(file, 'TMAP', 0x100, Texture());
        if (index == 0)
            Put(file, 'MBMP', 77, Bitmap());
        if (index == 2)
        {
            Put(file, 'GOKD', 20, {1});
            Put(file, 'GOKD', 20 + 0xd6d8, {3});
            Put(file, kctgBkth, 0x10000, {2});
            Check(file->FAdoptChild(kctgBkth, 0x10000, 'GOKD', 20, 0));
            Check(file->FAdoptChild(kctgBkth, 0x10000, 'GOKD', 20 + 0xd6d8, 1));
        }
        if (index == 3)
        {
            for (unsigned i = 0x1e99c; i <= 0x1e9a8; ++i)
                Put(file, kctgMtth, i, {1});
            for (unsigned i : {0x1eba0u, 0x1eba3u, 0x1eba4u, 0x1eba8u, 0x1ebacu, 0x1ebb0u, 0x1ebb1u, 0x1ebbcu, 0x1ebbeu,
                               0x1ebc1u, 0x1ebc8u, 0x1ebc9u, 0x1ebcfu})
                Put(file, kctgMtth, i, {1});
            Put(file, kctgMtth, 0x1eba1, {1});
            Put(file, kctgMtth, 0x1eba2, {1});
            Put(file, 'GOKD', 50, {2});
            Check(file->FAdoptChild(kctgMtth, 0x1eba1, 'GOKD', 50, 0));
            Check(file->FAdoptChild(kctgMtth, 0x1eba2, 'GOKD', 50, 0));
            Check(file->FAdoptChild(kctgMtth, 0x1e99c, 'GOKD', 50, 0)); // Shared child survives removal.
            Put(file, 'KEEP', 2, {1});
            Put(file, 'KEEP', 3, {1});
            Check(file->FAdoptChild(kctgMtth, 0x1e99c, 'KEEP', 2, 1));
            Check(file->FAdoptChild('KEEP', 2, 'KEEP', 3, 0));
        }
        if (index == 4 || index == 9)
        {
            Bytes bytes(20);
            Word(bytes, 0, 0x03030001);
            Put(file, kctgMtrl, 0x1e99c, bytes);
            Put(file, kctgMtrl, 0x1e9a4, bytes);
            if (index == 9)
            {
                Put(file, 'CMTL', 0x421b4, {1});
                Put(file, kctgMtrl, 0x22221, bytes);
                Put(file, 'TMAP', 0x222d2, Texture());
                Put(file, 'TMAP', 0x222e3, Texture());
                Label(file, 'TMAP', 0x222e3, "Retain name");
                Check(file->FAdoptChild(kctgMtrl, 0x22221, 'TMAP', 0x222e3, 3, false));
            }
        }
        if (index == 5)
            Put(file, kctgPrth, 0x11010, {1});
        if (index == 7)
        {
            Put(file, kctgSvth, 1, {1});
            Label(file, kctgSvth, 1,
                  "a\x92"
                  "b");
        }
        Check(file->FSave(kctgSoc));
        ReleasePpo(&file);
    }
    MM::NickConversionStats stats;
    std::string error;
    const auto pathPrefix = fs::absolute(root).string().size() + 1;
    Check(pathPrefix < 256);
    const auto farBase = root / std::string(256 - pathPrefix, 'x');
    Check(!MM::ConvertNickExpansion((root / "disc").string(), farBase.string(), (root / "baseline").string(),
                                     stats, error));
    Check(error == "Archive path exceeds the core's 255-byte limit" && fs::is_empty(root / "baseline"));
    Check(MM::ConvertNickExpansion((root / "disc").string(), (root / "base.chk").string(),
                                        (root / "baseline").string(), stats, error));
    Check(stats.archives == 10 && stats.images == 11);
    auto name = Name(root / "baseline/NICKMTRL.3TH");
    auto file = ChunkyFile::PcflOpen(&name, fcflNil);
    Check(file && !file->FFind(kctgMtth, 0x1e99c) && file->FFind('GOKD', 0x1eba2) && !file->FFind('GOKD', 50));
    Check(!file->FFind('KEEP', 2) && !file->FFind('KEEP', 3));
    ChildChunkIdentification child;
    Check(file->FGetKid(kctgMtth, 0x1eba1, 0, &child) && child.cki.cno == 0x1eba2);
    Check(file->FGetKid(kctgMtth, 0x1eba2, 0, &child) && child.cki.cno == 0x1eba2);
    ReleasePpo(&file);
    auto backgroundName = Name(root / "baseline/NICKBKGDS.3TH");
    file = ChunkyFile::PcflOpen(&backgroundName, fcflNil);
    Check(file && !file->FFind('GOKD', 20));
    Check(file->FGetKid(kctgBkth, 0x10000, 0, &child) && child.cki.cno == 20 + 0xd6d8);
    Check(file->FGetKid(kctgBkth, 0x10000, 1, &child) && child.cki.cno == 20 + 2 * 0xd6d8);
    Check(Read(file, 'GOKD', 20 + 0xd6d8) == Bytes{1} && Read(file, 'GOKD', 20 + 2 * 0xd6d8) == Bytes{3});
    ReleasePpo(&file);
    auto materialName = Name(root / "baseline/NICKMTRLS.3CN");
    file = ChunkyFile::PcflOpen(&materialName, fcflNil);
    Check(file != nullptr);
    auto material = Read(file, kctgMtrl, 0x1e99c);
    Check(material[14] == 87 && material[15] == 7);
    auto texture = Read(file, 'TMAP', 0x100);
    Check(texture[20] == 0 && texture[28] == 0x99); // Transparency and row padding.
    ReleasePpo(&file);
    auto templatesName = Name(root / "baseline/NICKTMPLS.3CN");
    file = ChunkyFile::PcflOpen(&templatesName, fcflNil);
    String label;
    Check(file && file->FGetName('CMTL', 0x421b4, &label) && !std::strcmp(label.Psz(), "White"));
    Check(file->FGetName('TMAP', 0x222d2, &label) && !std::strcmp(label.Psz(), "2"));
    Check(file->FGetName('TMAP', 0x222e3, &label) && !std::strcmp(label.Psz(), "Retain name"));
    Check(file->FGetKid(kctgMtrl, 0x22221, 0, &child) && child.chid == 3 && child.cki.cno == 0x222d2);
    material = Read(file, kctgMtrl, 0x1e9a4);
    Check(material[14] == 31 && material[15] == 7);
    ReleasePpo(&file);
    auto soundName = Name(root / "baseline/NICKSOUND.3TH");
    file = ChunkyFile::PcflOpen(&soundName, fcflNil);
    Check(file && file->FGetName(kctgSvth, 1, &label) && !std::strcmp(label.Psz(), "a'b"));
    ReleasePpo(&file);
    // A local reference with independently edited synthetic images. No game art.
    for (const auto &path : fs::directory_iterator(root / "baseline"))
        fs::copy_file(path.path(), root / "reference" / path.path().filename());
    auto actorName = Name(root / "reference/NICKACTOR.3TH");
    file = ChunkyFile::PcflOpen(&actorName, fcflWriteEnable);
    Check(file != nullptr);
    auto bitmap = Read(file, 'MBMP', 77);
    bitmap.erase(bitmap.begin() + 30, bitmap.begin() + 32); // Keep one row-length entry.
    bitmap.resize(34);
    Word(bitmap, 20, 1);
    Word(bitmap, 24, 34);
    bitmap[32] = 91;
    Put(file, 'MBMP', 77, bitmap);
    texture = Read(file, 'TMAP', 0x100);
    Word(texture, 14, 9, 2);
    texture.insert(texture.end(), 12, 21); // Different image dimensions/length.
    Put(file, 'TMAP', 0x100, texture);
    Check(file->FSave(kctgSoc));
    ReleasePpo(&file);
    MM::NickComparison comparison;
    Check(
        MM::CompareNickExpansion((root / "baseline").string(), (root / "reference").string(), comparison, error));
    Check(comparison.otherDifferences == 0 && comparison.imageDifferences == 2);
    fs::create_directory(root / "images");
    fs::create_directory(root / "restored");
    Check(MM::ExportNickImages((root / "reference").string(), (root / "images").string(), error));
    struct ExportCheck
    {
        fs::path output;
        std::ptrdiff_t count;
        unsigned visits = 0;
    } exportCheck{root / "images-stopped", std::distance(fs::directory_iterator(root / "images"),
                                                        fs::directory_iterator())};
    Check(exportCheck.count > 0 && fs::create_directory(exportCheck.output));
    const auto stop = [](void *context, const char *name) -> int {
        auto &probe = *static_cast<ExportCheck *>(context);
        Check(fs::is_regular_file(probe.output / name));
        Check(std::distance(fs::directory_iterator(probe.output), fs::directory_iterator()) == probe.count);
        ++probe.visits;
        return 0;
    };
    MMNickNativeError exportError{};
    Check(mm_nick_native_export_images_utf8((root / "reference").u8string().c_str(),
                                             exportCheck.output.u8string().c_str(), stop, &exportCheck,
                                             &exportError) == 0);
    Check(exportError.result == MM_NICK_NATIVE_OK && exportCheck.visits == 1);
    Check(MM::ReplaceNickImages((root / "baseline").string(), (root / "images").string(),
                                     (root / "restored").string(), error));
    Check(
        MM::CompareNickExpansion((root / "restored").string(), (root / "reference").string(), comparison, error));
    Check(comparison.otherDifferences == 0 && comparison.imageDifferences == 0);
    const auto invalidFixups = root / "invalid-fixups";
    const auto rejected = root / "rejected-fixups-output";
    Check(fs::create_directory(invalidFixups) && fs::create_directory(rejected));
    const auto unexpected = invalidFixups / "unexpected";
    Check(fs::create_directory(unexpected));
    Check(!MM::ReplaceNickImages((root / "baseline").string(), invalidFixups.string(), rejected.string(), error));
    Check(error == "Unexpected image fixup input" && fs::is_empty(rejected));
    Check(fs::remove(unexpected));
    std::ofstream(unexpected, std::ios::binary).close();
    Check(!MM::ReplaceNickImages((root / "baseline").string(), invalidFixups.string(), rejected.string(), error));
    Check(error == "Fixup does not identify an existing image chunk");
    Check(fs::is_regular_file(rejected / "NICKTMPLS.3CN"));
    fs::remove_all(invalidFixups);
    fs::remove_all(rejected);
    auto extraKeys = Name(root / "restored/NICKACTOR.3TH");
    file = ChunkyFile::PcflOpen(&extraKeys, fcflWriteEnable);
    Check(file != nullptr);
    Put(file, 'AAAA', 2, {1});
    Put(file, 'ZZZZ', 3, {1});
    Check(file->FSave(kctgSoc));
    ReleasePpo(&file);
    Check(MM::CompareNickExpansion((root / "reference").string(), (root / "restored").string(), comparison, error));
    Check(comparison.otherDifferences == 2 && comparison.imageDifferences == 0 &&
          comparison.firstDifference == "NICKACTOR.3TH:1094795585:2");
    Check(!MM::ConvertNickExpansion((root / "disc").string(), (root / "base.chk").string(),
                                         (root / "baseline").string(), stats, error));
    const auto collisionDisc = root / "collision-disc";
    fs::copy(root / "disc", collisionDisc, fs::copy_options::recursive);
    auto collisionName = Name(collisionDisc / "MTRL.NTH");
    file = ChunkyFile::PcflOpen(&collisionName, fcflWriteEnable);
    Check(file != nullptr);
    Put(file, 'GOKD', 0x1eba2, {4});
    Check(file->FSave(kctgSoc));
    ReleasePpo(&file);
    fs::create_directory(root / "collision");
    Check(!MM::ConvertNickExpansion(collisionDisc.string(), (root / "base.chk").string(),
                                    (root / "collision").string(), stats, error));
    Check(error == "Browser renumbering collision");
    Check(stats.archives == 3 && !fs::exists(root / "collision/NICKMTRL.3TH"));

    const auto invalidDisc = root / "invalid-disc";
    fs::copy(root / "disc", invalidDisc, fs::copy_options::recursive);
    auto invalidName = Name(invalidDisc / "TMPLS.3CN");
    file = ChunkyFile::PcflOpen(&invalidName, fcflWriteEnable);
    Check(file != nullptr);
    Bytes invalidTexture(19);
    Word(invalidTexture, 0, 0x03030001);
    Put(file, 'TMAP', 0x222e3, invalidTexture);
    Check(file->FSave(kctgSoc));
    ReleasePpo(&file);
    fs::create_directory(root / "invalid-output");
    Check(!MM::ConvertNickExpansion(invalidDisc.string(), (root / "base.chk").string(),
                                    (root / "invalid-output").string(), stats, error));
    Check(error == "Invalid indexed texture" && stats.archives == 9);
    Check(fs::exists(root / "invalid-output/NICKTDFS.3CN") && !fs::exists(root / "invalid-output/NICKTMPLS.3CN"));
}
int main(int argc, char **argv)
{
    if (argc != 2 && argc != 3)
        return 2;
    fs::path root(argv[argc - 1]);
    if (argc == 2)
        root /= "run-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    fs::create_directories(root);
    Check(fs::is_empty(root));
    ImageRules();
    CheckStockIsoImport(root);
    CheckStockWorkspace(root);
    CheckSourceDigests();
    Fixtures(root);
    return 0;
}
