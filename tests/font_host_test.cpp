/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_host.h"
#include "font_catalog.h"
#include "font_locations.h"
#include "font_names.h"
#include "mm/collection_storage.h"
#include "mm/file_font_locations.h"
#include "mm/freetype_caption.h"
#include "mm/freetype_host.h"
#include "mm/native_text.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#define CHECK(value)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(value))                                                                                                  \
        {                                                                                                              \
            std::fprintf(stderr, "Font host failed at line %d\n", __LINE__);                                           \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
using namespace KauaiFonts;
FontPath Path(const char *text)
{
    FontPath result;
    for (; *text; ++text)
        result += static_cast<KauaiFiles::PathChar>(*text);
    return result;
}
FontPath Child(FontPath root, const char *leaf)
{
    return root + KauaiFiles::Separator() + Path(leaf);
}
bool Read(const FontPath &path, std::vector<std::uint8_t> &bytes)
{
    auto file = KauaiFiles::Open(path.c_str(), {});
    if (!file)
        return false;
    std::uint32_t size;
    bool result = KauaiFiles::Size(file, &size);
    if (result)
    {
        bytes.resize(size);
        result = KauaiFiles::Read(file, bytes.data(), size);
    }
    KauaiFiles::Close(file);
    return result;
}
bool Copy(const FontPath &source, const FontPath &destination)
{
    std::vector<std::uint8_t> bytes;
    if (!Read(source, bytes))
        return false;
    KauaiFiles::OpenOptions options;
    options.write = true;
    options.creation = KauaiFiles::Creation::CreateAlways;
    auto file = KauaiFiles::Open(destination.c_str(), options);
    if (!file)
        return false;
    const bool result = KauaiFiles::Write(file, bytes.data(), static_cast<std::uint32_t>(bytes.size()));
    KauaiFiles::Close(file);
    return result;
}
struct Cleanup
{
    FontPath root, nested, deeper, outline, duplicate, bitmap, caption;
    ~Cleanup()
    {
        KauaiFiles::Delete(outline.c_str());
        KauaiFiles::Delete(duplicate.c_str());
        KauaiFiles::Delete(bitmap.c_str());
        KauaiFiles::Delete(caption.c_str());
        KauaiFiles::DeleteDirectory(deeper.c_str());
        KauaiFiles::DeleteDirectory(nested.c_str());
        KauaiFiles::DeleteDirectory(root.c_str());
    }
};
int main(int argc, char **argv)
{
    if (argc != 4)
        return 2;
    Cleanup fixture;
    fixture.root = Path(argv[3]);
    fixture.nested = Child(fixture.root, "nested");
    fixture.deeper = Child(fixture.nested, "deeper");
    fixture.outline = Child(fixture.deeper, "outline.ttf");
    fixture.duplicate = Child(fixture.deeper, "DUPLICATE.TTF");
    fixture.bitmap = Child(fixture.root, "system.fon");
    fixture.caption = Child(fixture.root, "caption.ttf");
    CHECK(KauaiFiles::MakeDirectory(fixture.root.c_str()));
    CHECK(KauaiFiles::MakeDirectory(fixture.nested.c_str()));
    CHECK(KauaiFiles::MakeDirectory(fixture.deeper.c_str()));
    CHECK(Copy(Path(argv[1]), fixture.outline) && Copy(Path(argv[1]), fixture.duplicate) &&
          Copy(Path(argv[2]), fixture.bitmap));
    FontCatalog catalog;
    CHECK(catalog.AddTree(fixture.root, 0) && catalog.Families().empty());
    CHECK(catalog.AddTree(fixture.root, 1) && catalog.Families().empty());
    CHECK(catalog.AddTree(fixture.root, 2) && !catalog.Families().empty());
    CHECK(!catalog.AddTree(fixture.root, 33));
    const auto family = catalog.Families().front().name;
    const auto *selected = catalog.Find(family, {});
    CHECK(selected && selected->path == fixture.duplicate);
    MMFileFontRoot root{fixture.root.c_str(), 1};
    MMFileFontLocations config{&root, 1, fixture.bitmap.c_str(), nullptr, 0};
    MMFileFontHost catalogue{};
    const std::unique_ptr<MMFileFontHost, decltype(&mm_file_font_host_clear)> host{&catalogue, mm_file_font_host_clear};
    MMCollectionStorage storage{};
    CHECK(mm_storage_init(&storage, nullptr) == MM_STORAGE_OK);
    const std::unique_ptr<MMCollectionStorage, decltype(&mm_storage_dispose)> tableBytes{&storage, mm_storage_dispose};
    MMStringTable table{};
    table.stride = 2 * sizeof(MMI32);
    table.unit_bytes = 1;
    table.free_count = -1;
    table.context = &storage;
    table.reserve = mm_strings_reserve_storage;
    const auto compare = [](void *, const void *a, MMU32 na, const void *b, MMU32 nb) {
        return mm_native_text_compare(a, na, b, nb, 0, 1);
    };
    MMU32 systemIndex = 77;
    CHECK(!mm_freetype_host_font_list(host.get(), mm_native_text_host(), &table, compare, &systemIndex));
    CHECK(!table.count && systemIndex == 77 && mm_freetype_host_configure(host.get(), &config));
    auto rejected = table;
    rejected.reserve = [](void *, MMStringTable *, MMU32, MMU32) { return 0; };
    CHECK(!mm_freetype_host_font_list(host.get(), mm_native_text_host(), &rejected, compare, &systemIndex));
    CHECK(!rejected.count && systemIndex == 77);
    CHECK(mm_freetype_host_font_list(host.get(), mm_native_text_host(), &table, compare, &systemIndex));
    const void *systemName;
    MMU32 systemLength;
    CHECK(table.count >= 2 && mm_strings_get(&table, systemIndex, &systemName, &systemLength));
    CHECK(systemLength == 6 && std::memcmp(systemName, "System", systemLength) == 0);
    CHECK(!OpenFileFont(host.get(), {"Missing family", 14}, 16, false, false, false));
    auto system = OpenFileFont(host.get(), {"System", 6}, 16, false, false, false);
    Metrics bitmapMetrics;
    CHECK(system && KauaiFonts::Measure(*system, {"AV fj", 5}, bitmapMetrics) && bitmapMetrics.cellHeight > 0);
    auto largeSystem = OpenFileFont(host.get(), {"System", 6}, 24, false, false, false);
    Metrics largeBitmap;
    CHECK(largeSystem && KauaiFonts::Measure(*largeSystem, {"AV fj", 5}, largeBitmap));
    CHECK(largeBitmap.cellHeight == bitmapMetrics.cellHeight && largeBitmap.advance == bitmapMetrics.advance);
    {
        struct Installed
        {
            const MMFileFontHost *host;
            unsigned attempts, successes;
        } installed{host.get(), 0, 0};
        const MMCaptionInstalledFonts provider{&installed,
            [](void *p) -> const MMFileFontHost * { return static_cast<Installed *>(p)->host; },
            [](void *p, int opened) {
                auto &state = *static_cast<Installed *>(p);
                ++state.attempts;
                state.successes += opened != 0;
            }};
        std::unique_ptr<MMCaptionFontHost, decltype(&mm_caption_font_host_destroy)> caption{
            mm_caption_font_host_create(nullptr, &provider), mm_caption_font_host_destroy};
        FontCatalog bundled;
        CHECK(caption && Copy(Path(argv[1]), fixture.caption) && bundled.AddFile(fixture.caption));
        mm_caption_font_host_catalog(caption.get(), bundled.NativeSources());
        const auto services = mm_caption_font_host_services(caption.get());
        MMCaptionStyle style{{family.data(), family.size()}, 16, 4, 0, 0, 0};
        const unsigned short text[] = {'A', 'g'};
        MMCaptionMetrics measured;
        CHECK(services.face(services.context, &style) && !installed.attempts);
        CHECK(services.measure(services.context, text, 2, &measured) && measured.advance > 0);
        MMCaptionMaskOwner mask{};
        CHECK(services.mask(services.context, text, 2, &mask) && mask.raster.ink && mask.raster.paper && mask.bytes);
        const auto heldPixel = mask.raster.ink[0];
        CHECK(KauaiFiles::Delete(fixture.caption.c_str()));
        CHECK(services.face(services.context, &style) && !installed.attempts);
        mm_caption_font_host_catalog(caption.get(), bundled.NativeSources());
        CHECK(!services.face(services.context, &style) && !installed.attempts);
        CHECK(mask.raster.ink[0] == heldPixel);
        mask.release(mask.owner);

        mm_caption_font_host_catalog(caption.get(), nullptr);
        const char absent[] = "Missing caption family";
        style.font = {absent, sizeof(absent) - 1};
        CHECK(services.face(services.context, &style) && installed.attempts == 2 && installed.successes == 1);
        CHECK(services.face(services.context, &style) && installed.attempts == 2);
        CHECK(mm_caption_font_host_sample(caption.get(), &style, "Ag", 2, &mask));
        CHECK(mask.raster.ink && !mask.raster.paper && installed.attempts == 2);
        mask.release(mask.owner);
    }
    // A failed reconfiguration must preserve both the catalog and System face.
    const auto missing = Child(fixture.root, "missing.fon");
    auto invalid = config;
    invalid.system_bitmap = missing.c_str();
    CHECK(!mm_freetype_host_configure(host.get(), &invalid));
    CHECK(OpenFileFont(host.get(), {"System", 6}, 16, false, false, false));
    const MMFileFontName fallbacks[] = {{"Not an installed family", 23}, {family.data(), family.size()}};
    config.system_bitmap = nullptr;
    config.system_families = fallbacks;
    config.system_family_count = sizeof(fallbacks) / sizeof(fallbacks[0]);
    CHECK(mm_freetype_host_configure(host.get(), &config));
    for (auto encoding : {Encoding::legacyBytes, Encoding::utf16})
    {
        std::vector<std::uint8_t> name;
        CHECK(NameFromUtf8(family, encoding, name));
        auto actual = OpenFileFont(host.get(), {name.data(), name.size() / (encoding == Encoding::utf16 ? 2 : 1), encoding},
                                   16, true, true, true);
        auto alias = OpenFileFont(host.get(), {"System", 6}, 16, true, true, true);
        Metrics expected, measured;
        Mask mask;
        CHECK(actual && alias && KauaiFonts::Measure(*actual, {"AV fj", 5}, expected) && KauaiFonts::Measure(*alias, {"AV fj", 5}, measured));
        CHECK(expected.cellHeight == measured.cellHeight && expected.advance == measured.advance &&
              expected.ascent == measured.ascent);
        CHECK(KauaiFonts::Rasterize(*alias, {"AV fj", 5}, mask) && mask.bytes != 0);
    }
    root.recursive = 0;
    CHECK(!mm_freetype_host_configure(host.get(), &config)); // The outline lives two levels down.
    CHECK(OpenFileFont(host.get(), {"System", 6}, 16, false, false, false));
#ifdef _WIN32
    CHECK(_putenv_s("KAUAI_FONT_PATH", argv[3]) == 0);
#else
    CHECK(setenv("KAUAI_FONT_PATH", argv[3], 1) == 0);
#endif
    const std::unique_ptr<MMOwnedFileFontLocations, decltype(&mm_file_font_locations_destroy)> discovered{
        mm_file_font_locations_default(), mm_file_font_locations_destroy};
    CHECK(discovered);
    const auto &locations = *mm_file_font_locations_get(discovered.get());
    CHECK(locations.root_count && locations.roots[0].path == fixture.root && locations.roots[0].recursive);
    std::array<const MMFileFontHost *, 8> catalogues{};
    std::array<std::thread, catalogues.size()> readers;
    std::atomic<bool> start{false};
    for (std::size_t i = 0; i < readers.size(); ++i)
        readers[i] = std::thread([&, i] {
            while (!start)
                std::this_thread::yield();
            const auto *shared = mm_studio_file_font_host();
            if (shared && shared->system_family.name)
                catalogues[i] = shared;
        });
    start = true;
    for (auto &reader : readers)
        reader.join();
    CHECK(catalogues.front());
    for (const auto *shared : catalogues)
        CHECK(shared == catalogues.front());
    const auto *discoveredFace = mm_file_font_host_find(catalogues.front(), family.data(), family.size(), 16, 0, 0);
    CHECK(discoveredFace && discoveredFace->path == fixture.duplicate);
    const std::string longFamily(300, 'X');
    auto longSource = *discoveredFace;
    longSource.info.face.family = longFamily.data();
    longSource.info.face.family_length = longFamily.size();
    MMFileFontHost longHost{};
    longHost.installed.faces = &longSource;
    longHost.installed.count = 1;
    std::vector<unsigned short> wideFamily(longFamily.begin(), longFamily.end());
    CHECK(OpenFileFont(&longHost, {longFamily.data(), longFamily.size()}, 16, false, false, false));
    CHECK(OpenFileFont(&longHost, {wideFamily.data(), wideFamily.size(), Encoding::utf16}, 16, false, false, false));
    wideFamily.push_back(0xd800);
    CHECK(!OpenFileFont(&longHost, {wideFamily.data(), wideFamily.size(), Encoding::utf16}, 16, false, false, false));
    wideFamily.back() = 0;
    CHECK(!OpenFileFont(&longHost, {wideFamily.data(), wideFamily.size(), Encoding::utf16}, 16, false, false, false));
    const auto before = FontProviderStats();
    CHECK(CreateStudioFace({"System", 6}, 16, false, false, false));
    CHECK(!CreateStudioFace({"Missing Studio family", 21}, 16, false, false, false));
    const auto stats = FontProviderStats();
    CHECK(stats.portable == before.portable + 1 && stats.fallback == before.fallback + 1);
    CHECK(!stats.native && !stats.nativeBootstraps && !stats.nativeDraws && !stats.nativeEnumerations);
    std::puts("Portable font host: discovery depth, bitmap/outline System policy, encoding, reconfiguration and "
              "rendering passed.");
    return 0;
}
