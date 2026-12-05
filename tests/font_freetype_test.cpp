/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_freetype.h"
#include "font_catalog.h"
#include "mm/freetype_face.h"
#include "pixel_canvas.h"
#include <fstream>
#include <iterator>
#include <cstdio>
#include <cstring>
#define CHECK(value)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(value))                                                                                                  \
        {                                                                                                              \
            std::fprintf(stderr, "FreeType font check failed at line %d\n", __LINE__);                                 \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
static std::vector<std::uint8_t> Read(const char *path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
}
static std::string Family(const MMFontSource &source)
{
    return {source.info.face.family, source.info.face.family_length};
}
static bool SamePlanes(const KauaiFonts::Mask &a, const KauaiFonts::Mask &b)
{
    return a.bytes == b.bytes && bool(a.planes.background) == bool(b.planes.background) &&
           (!a.bytes || (!std::memcmp(a.planes.coverage, b.planes.coverage, a.bytes) &&
                         (!a.planes.background || !std::memcmp(a.planes.background, b.planes.background, a.bytes))));
}
int main(int argc, char **argv)
{
    using namespace KauaiFonts;
    if (argc != 3 && argc != 4)
        return 2;
    FreeTypeOptions options;
    FontCatalog catalog;
    for (int source = 1; source < argc; ++source)
    {
        FontPath path;
        for (auto ch = argv[source]; *ch; ++ch)
            path += static_cast<KauaiFiles::PathChar>(*ch);
        CHECK(catalog.AddFile(path));
        auto count = catalog.Count();
        CHECK(count > 0 && catalog.AddFile(path) && catalog.Count() == count);
    }
    CHECK(!catalog.Find("Missing font family", options));
    CHECK(!catalog.Open("Missing font family", options));
    CHECK(!catalog.AddFile(FontPath()));
    const auto outlines = catalog.Families();
    const auto allFamilies = catalog.Families(true);
    CHECK(!outlines.empty() && allFamilies.size() > outlines.size());
    for (const auto &family : outlines)
    {
        bool outline = false;
        for (std::size_t i = 0; i < catalog.Count(); ++i)
            outline |= Family(catalog.Source(i)) == family.name && catalog.Source(i).info.face.bitmap_pixels == 0;
        CHECK(outline);
    }
    for (const auto &family : allFamilies)
        CHECK(catalog.Find(family.name, options));
    for (std::size_t i = 0; i < catalog.Count(); ++i)
    {
        const auto &source = catalog.Source(i);
        CHECK(source.info.face.family_length && source.info.face_index >= 0);
        options.legacyCellMetrics = true;
        auto selected = catalog.Open(Family(source), options);
        CHECK(selected);
        Metrics metrics;
        CHECK(KauaiFonts::Measure(*selected, {"AV fj", 5}, metrics) && metrics.cellHeight > 0 && metrics.ascent > 0);
    }
    FontPath fixtureDirectory;
    for (auto ch = argv[1]; *ch; ++ch)
        fixtureDirectory += static_cast<KauaiFiles::PathChar>(*ch);
    const auto slash = fixtureDirectory.find_last_of(
        FontPath{static_cast<KauaiFiles::PathChar>('/'), static_cast<KauaiFiles::PathChar>('\\')});
    fixtureDirectory = slash == FontPath::npos ? FontPath(1, static_cast<KauaiFiles::PathChar>('.'))
                                               : fixtureDirectory.substr(0, slash + 1);
    FontCatalog scanned;
    CHECK(scanned.AddDirectory(fixtureDirectory));
    CHECK(scanned.Count());
    for (std::size_t i = 0; i < scanned.Count(); ++i)
    {
        const auto &source = scanned.Source(i);
        FreeTypeOptions style;
        style.bold = source.info.face.bold;
        style.italic = source.info.face.italic;
        const auto selected = scanned.Find(Family(source), style);
        CHECK(selected && selected->info.face.bold == style.bold && selected->info.face.italic == style.italic);
    }
    for (std::size_t i = 0; i < catalog.Count(); ++i)
    {
        const auto &source = catalog.Source(i);
        if (FontPath(source.path).find(fixtureDirectory) == 0)
            CHECK(scanned.Find(Family(source), options));
    }
    if (argc == 4)
    {
        std::vector<FontInfo> collection;
        const auto bytes = Read(argv[3]);
        CHECK(InspectFreeTypeFont(bytes, collection) && collection.size() > 1);
        for (const auto &info : collection)
        {
            options = {};
            options.faceIndex = info.faceIndex;
            auto face = CreateFreeTypeFace(bytes, options);
            Metrics metrics;
            CHECK(face && KauaiFonts::Measure(*face, {"AV fj", 5}, metrics) && metrics.cellHeight > 0);
        }
    }
    options = {};
    CHECK(!CreateFreeTypeFace({}, options));
    CHECK(!CreateFreeTypeFace(std::vector<std::uint8_t>(128, 0), options));
    const auto regularBytes = Read(argv[1]);
    std::vector<FontInfo> regularInfo;
    CHECK(InspectFreeTypeFont(regularBytes, regularInfo) && !regularInfo.empty());
    {
        int reports = 0;
        CHECK(!mm_freetype_inspect(regularBytes.data(), regularBytes.size(), [](void *context, const MMFontSourceInfo *) {
            ++*static_cast<int *>(context);
            return 0;
        }, &reports) && reports == 1);
        MMFreeTypeRequest request{16, 65535, 1, 0, 0, 1, 0, nullptr};
        CHECK(!mm_freetype_open(regularBytes.data(), regularBytes.size(), &request));
        struct TrackedBytes
        {
            MMFontBytes bytes{};
            int releases = 0;
        } storage;
        const auto takeBytes = [&]() -> MMFreeTypeData {
            if (!mm_font_bytes_allocate(&storage.bytes, regularBytes.size()))
                return {};
            std::memcpy(storage.bytes.data, regularBytes.data(), regularBytes.size());
            return {storage.bytes.data, storage.bytes.size, &storage, [](void *owner) {
                auto &storage = *static_cast<TrackedBytes *>(owner);
                mm_font_bytes_clear(&storage.bytes);
                ++storage.releases;
            }};
        };
        auto data = takeBytes();
        CHECK(data.bytes && !mm_freetype_open_owned(&data, &request));
        CHECK(!data.bytes && !data.size && !data.owner && !data.release && storage.releases == 1);

        request.face_index = regularInfo.front().faceIndex;
        data = takeBytes();
        CHECK(data.bytes);
        std::unique_ptr<MMFreeTypeFace, decltype(&mm_freetype_close)> native{
            mm_freetype_open_owned(&data, &request), mm_freetype_close};
        CHECK(native && !data.bytes && !data.size && !data.owner && !data.release && storage.releases == 1);
        MMFreeTypeRun run;
        mm_freetype_begin_run(native.get(), &run);
        MMGlyphPosition position{42, 45};
        MMGlyphMask coverage{};
        CHECK(!mm_freetype_glyph(native.get(), 'A', &run.layout, &position, nullptr));
        CHECK(!run.layout.pen && position.x == 42 && position.y == 45);
        CHECK(mm_freetype_glyph(native.get(), 'A', &run.layout, &position, &coverage) && run.layout.pen > 0);

        const std::vector<char> longRun(129, 'A');
        const MMFreeTypeText text{longRun.data(), longRun.size(), 1};
        const MMFreeTypeText empty{nullptr, 0, 1};
        const MMFreeTypeText invalid{nullptr, 1, 1};
        MMFreeTypeMetrics measured;
        CHECK(mm_freetype_measure(native.get(), nullptr, &text, &measured));
        CHECK(measured.advance == run.layout.pen * static_cast<MMI32>(longRun.size()));
        CHECK(!mm_freetype_measure(native.get(), nullptr, &invalid, &measured));
        CHECK(!measured.advance && measured.cell.cell_height == run.cell.cell_height);

        int allocations = 0;
        const auto reject = [](void *context, std::size_t, int, MMGlyphPlanes *) -> int {
            ++*static_cast<int *>(context);
            return 0;
        };
        MMGlyphBounds bounds{42, 45, 49, 50};
        CHECK(!mm_freetype_rasterize(native.get(), nullptr, &text, 1, 1, &bounds, &allocations, reject));
        CHECK(allocations == 1 && bounds.left == 42 && bounds.top == 45 && bounds.width == 49 && bounds.height == 50);
        CHECK(mm_freetype_rasterize(native.get(), nullptr, &empty, 1, 1, &bounds, &allocations, reject));
        CHECK(allocations == 1 && !bounds.left && !bounds.top && !bounds.width && !bounds.height);

        native.reset();
        CHECK(storage.releases == 2 && !storage.bytes.data);
        CHECK(coverage.coverage && coverage.width > 0 && coverage.height > 0);
        mm_glyph_mask_clear(&coverage);
    }
    FacePtr bundledFace;
    std::unique_ptr<MMFreeTypeFace, decltype(&mm_freetype_close)> nativeBundled{nullptr, mm_freetype_close};
    const MMFreeTypeRequest sourceRequest{16, 65535, 1, 0, 0, 1, 0, nullptr};
    {
        FontCatalog bundled;
        MMFontBytes bytes{};
        CHECK(mm_font_bytes_allocate(&bytes, regularBytes.size()));
        std::memcpy(bytes.data, regularBytes.data(), bytes.size);
        CHECK(bundled.AddMemory(bytes) && !bytes.data && bundled.Count() == regularInfo.size());
        bundledFace = bundled.Open(regularInfo.front().family, options);
        CHECK(bundledFace);
        nativeBundled.reset(mm_freetype_open_source(bundled.Find(regularInfo.front().family, options), &sourceRequest));
        CHECK(nativeBundled);
    }
    Metrics bundledMetrics;
    CHECK(KauaiFonts::Measure(*bundledFace, {"AV fj", 5}, bundledMetrics) && bundledMetrics.cellHeight > 0);
    const MMFreeTypeText sample{"AV fj", 5, 1};
    MMFreeTypeMetrics nativeMetrics;
    CHECK(mm_freetype_measure(nativeBundled.get(), nullptr, &sample, &nativeMetrics));
    CHECK(nativeMetrics.advance == bundledMetrics.advance && nativeMetrics.cell.cell_height == bundledMetrics.cellHeight);
    MMFontSource installed{};
    CHECK(!mm_freetype_open_source(&installed, &sourceRequest));
    const auto installedSource = catalog.Find(regularInfo.front().family, options);
    CHECK(installedSource && installedSource->path);
    installed.info.face_index = installedSource->info.face_index;
    installed.path = installedSource->path;
    std::unique_ptr<MMFreeTypeFace, decltype(&mm_freetype_close)> nativeInstalled{
        mm_freetype_open_source(&installed, &sourceRequest), mm_freetype_close};
    CHECK(nativeInstalled && mm_freetype_measure(nativeInstalled.get(), nullptr, &sample, &nativeMetrics));
    CHECK(nativeMetrics.advance == bundledMetrics.advance && nativeMetrics.cell.cell_height == bundledMetrics.cellHeight);
    const char16_t malformed[] = {'A', 0xd800, 'B', 0xdc00};
    const char16_t replaced[] = {'A', 0xfffd, 'B', 0xfffd};
    Mask beforeReplacement, afterReplacement;
    CHECK(KauaiFonts::Rasterize(*bundledFace, {malformed, 4, Encoding::utf16}, beforeReplacement, true) &&
          KauaiFonts::Rasterize(*bundledFace, {replaced, 4, Encoding::utf16}, afterReplacement, true));
    CHECK(beforeReplacement.bounds.left == afterReplacement.bounds.left &&
          beforeReplacement.bounds.top == afterReplacement.bounds.top &&
          beforeReplacement.bounds.width == afterReplacement.bounds.width &&
          beforeReplacement.bounds.height == afterReplacement.bounds.height &&
          SamePlanes(beforeReplacement, afterReplacement));
    if (!regularInfo.front().bold)
        for (int pixels : {18, 36, 48, 72})
        {
            FreeTypeOptions legacy;
            legacy.pixels = pixels;
            legacy.legacyCellMetrics = true;
            auto normal = CreateFreeTypeFace(regularBytes, legacy);
            legacy.bold = true;
            auto bold = CreateFreeTypeFace(regularBytes, legacy);
            const char phrase[] = " A Newdream Production";
            Metrics a, b;
            Mask plainInk, boldInk;
            CHECK(normal && bold && KauaiFonts::Measure(*normal, {phrase, sizeof(phrase) - 1}, a) &&
                  KauaiFonts::Measure(*bold, {phrase, sizeof(phrase) - 1}, b));
            CHECK(b.advance == a.advance + sizeof(phrase) - 1 && b.cellHeight == a.cellHeight && b.ascent == a.ascent);
            CHECK(KauaiFonts::Rasterize(*normal, {"H", 1}, plainInk) && KauaiFonts::Rasterize(*bold, {"H", 1}, boldInk));
            CHECK(boldInk.bounds.height == plainInk.bounds.height && boldInk.bounds.top == plainInk.bounds.top &&
                  boldInk.bounds.width == plainInk.bounds.width + 1);
        }
    for (int source = 1; source < 3; ++source)
    {
        const auto bytes = Read(argv[source]);
        CHECK(!bytes.empty());
        for (int style = 0; style < 8; ++style)
        {
            options.bold = (style & 1) != 0;
            options.italic = (style & 2) != 0;
            options.underline = (style & 4) != 0;
            auto face = CreateFreeTypeFace(bytes, options);
            CHECK(face);
            const char narrow[] = "AV fj\xE9";
            const char16_t wide[] = u"AV fj\u00E9";
            Metrics a, b;
            Mask first, again;
            if (!KauaiFonts::Measure(*face, {narrow, 6}, a))
            {
                std::fprintf(stderr, "Measure failed: source=%d style=%d\n", source, style);
                return 1;
            }
            CHECK(KauaiFonts::Measure(*face, {wide, 6, Encoding::utf16}, b));
            CHECK(a.advance > 0 && a.advance == b.advance && a.cellHeight == b.cellHeight && a.ascent > 0);
            CHECK(KauaiFonts::Rasterize(*face, {narrow, 6}, first, true));
            CHECK(KauaiFonts::Rasterize(*face, {wide, 6, Encoding::utf16}, again, true));
            CHECK(first.bounds.width == again.bounds.width && first.bounds.height == again.bounds.height &&
                  first.bounds.left == again.bounds.left && first.bounds.top == again.bounds.top &&
                  SamePlanes(first, again) && first.bytes != 0);
            bool ink = false;
            for (std::size_t i = 0; i < first.bytes; ++i)
            {
                const auto alpha = first.planes.coverage[i];
                CHECK(alpha == 0 || alpha == 255);
                ink |= alpha != 0;
            }
            CHECK(ink);
            Mask repeat;
            CHECK(KauaiFonts::Rasterize(*face, {narrow, 6}, repeat, true));
            CHECK(SamePlanes(repeat, first));
            std::vector<std::uint32_t> pixels(256 * 128, 0x112233);
            KauaiPixels::Surface32 surface = {pixels.data(), 256, 128, 256 * 4};
            Placement placement;
            CHECK(Place(a, 15, 15, Horizontal::left, Vertical::top, placement));
            Image32 image;
            CHECK(KauaiFonts::Paint32(*face, {narrow, 6}, surface, placement, 0xFF0000, Background::opaque, 0xFFFFFF, image));
            CHECK(image.view.width > 0 && image.view.height > 0 && image.view.count != 0);
            for (auto pixel : pixels)
                CHECK(pixel == 0x112233);
            CHECK(!KauaiFonts::Measure(*face, {nullptr, 1}, b));
        }
    }
    options = {};
    options.monochrome = false;
    // Non-Windows outline fonts can omit OS/2. Rename the table in a private
    // copy of the local fixture and require the host's legacy request to use
    // FreeType's normal cell metrics rather than reject the face.
    auto noWindowsTables = Read(argv[1]);
    CHECK(noWindowsTables.size() >= 12);
    const auto tables = (unsigned(noWindowsTables[4]) << 8) | noWindowsTables[5];
    CHECK(12 + std::size_t(tables) * 16 <= noWindowsTables.size());
    for (unsigned table = 0; table < tables; ++table)
    {
        auto tag = noWindowsTables.data() + 12 + table * 16;
        if (!std::memcmp(tag, "OS/2", 4))
            std::memcpy(tag, "zOS2", 4);
    }
    auto generic = CreateFreeTypeFace(noWindowsTables, options);
    options.legacyCellMetrics = true;
    auto legacy = CreateFreeTypeFace(noWindowsTables, options);
    Metrics genericMetrics, legacyMetrics;
    CHECK(generic && legacy && KauaiFonts::Measure(*generic, {"AV", 2}, genericMetrics) &&
          KauaiFonts::Measure(*legacy, {"AV", 2}, legacyMetrics));
    CHECK(genericMetrics.cellHeight == legacyMetrics.cellHeight && genericMetrics.ascent == legacyMetrics.ascent &&
          genericMetrics.externalLeading == legacyMetrics.externalLeading);
    options.legacyCellMetrics = false;
    auto smooth = CreateFreeTypeFace(Read(argv[1]), options);
    CHECK(smooth);
    Mask gray;
    CHECK(KauaiFonts::Rasterize(*smooth, {"AV fj", 5}, gray));
    bool fractional = false;
    for (std::size_t i = 0; i < gray.bytes; ++i)
    {
        const auto alpha = gray.planes.coverage[i];
        fractional |= alpha != 0 && alpha != 255;
    }
    CHECK(fractional);
    CHECK(KauaiFonts::Rasterize(*smooth, {nullptr, 0}, gray) && !gray.bytes && !gray.planes.coverage && !gray.bounds.width);
    CHECK(KauaiFonts::Rasterize(*smooth, {"AV", 2}, gray, true) && gray.planes.background);
    CHECK(!KauaiFonts::Rasterize(*smooth, {nullptr, 1}, gray) && !gray.bytes && !gray.planes.coverage &&
          !gray.planes.background && !gray.bounds.width);
    options.useCellMetrics = true;
    options.cellMetrics = {0, 23, 18, 2};
    auto compatible = CreateFreeTypeFace(Read(argv[1]), options);
    CHECK(compatible);
    Metrics retained;
    CHECK(KauaiFonts::Measure(*compatible, {"AV", 2}, retained));
    CHECK(retained.cellHeight == 23 && retained.ascent == 18 && retained.externalLeading == 2);
    options = {};
    options.legacyCellMetrics = true;
    auto originalBitmap = CreateFreeTypeFace(Read(argv[2]), options);
    options.bitmapScale = 2;
    auto enlargedBitmap = CreateFreeTypeFace(Read(argv[2]), options);
    Metrics originalMetrics, enlargedMetrics;
    Mask originalMask, enlargedMask;
    CHECK(originalBitmap && enlargedBitmap);
    CHECK(KauaiFonts::Measure(*originalBitmap, {"AV", 2}, originalMetrics) && KauaiFonts::Measure(*enlargedBitmap, {"AV", 2}, enlargedMetrics));
    CHECK(enlargedMetrics.advance == originalMetrics.advance * 2 &&
          enlargedMetrics.cellHeight == originalMetrics.cellHeight * 2 &&
          enlargedMetrics.ascent == originalMetrics.ascent * 2);
    CHECK(KauaiFonts::Rasterize(*originalBitmap, {"AV", 2}, originalMask, true) &&
          KauaiFonts::Rasterize(*enlargedBitmap, {"AV", 2}, enlargedMask, true));
    const auto &small = originalMask.bounds;
    const auto &large = enlargedMask.bounds;
    CHECK(large.width == small.width * 2 && large.height == small.height * 2 &&
          large.left == small.left * 2 && large.top == small.top * 2);
    for (int y = 0; y < large.height; ++y)
        for (int x = 0; x < large.width; ++x)
            CHECK(enlargedMask.planes.coverage[std::size_t(y) * large.width + x] ==
                  originalMask.planes.coverage[std::size_t(y / 2) * small.width + x / 2]);
    std::puts("FreeType: TrueType/WinFNT, encoding, styles, coverage, cell metrics, repeat rendering and color "
              "painting passed.");
    return 0;
}
