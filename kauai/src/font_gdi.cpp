/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_gdi.h"
#include "mm/font_paint.h"
#include "pixel_canvas.h"
#ifdef KAUAI_FREETYPE
#include "font_freetype.h"
#include "mm/font_sfnt.h"
#endif
#define NOMINMAX
#include <windows.h>
#include <cstring>
#include <cstdlib>
namespace KauaiFonts
{
namespace
{
#ifdef KAUAI_FREETYPE
struct DcGuard
{
    HDC value;
    ~DcGuard()
    {
        if (value)
            DeleteDC(value);
    }
};
struct FileGuard
{
    HANDLE value;
    ~FileGuard()
    {
        if (value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};
std::vector<std::uint8_t> ReadSfnt(HDC dc)
{
    std::vector<std::uint8_t> data;
    struct Reader
    {
        HDC dc;
        std::vector<std::uint8_t> &data;
    } reader{dc, data};
    const MMFontSfntHost host{&reader,
        [](void *context, const unsigned char *tag, unsigned char *bytes, MMU32 count) -> MMU32 {
            const auto &reader = *static_cast<Reader *>(context);
            const DWORD table = tag ? DWORD(tag[0]) | (DWORD(tag[1]) << 8) | (DWORD(tag[2]) << 16) |
                                          (DWORD(tag[3]) << 24) : 0;
            return GetFontData(reader.dc, table, 0, bytes, count);
        },
        [](void *context, std::size_t count) -> unsigned char * {
            auto &data = static_cast<Reader *>(context)->data;
            if (count > data.max_size())
                return nullptr;
            try
            {
                data.resize(count);
                return data.data();
            }
            catch (const std::bad_alloc &)
            {
                return nullptr;
            }
        }};
    if (!mm_font_sfnt_rebuild(&host))
        return {};
    return data;
}
#endif
struct GdiBitmap32
{
    HDC dc;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;

    bool Create(MMI32 width, MMI32 height, MMPixelSurface &surface)
    {
        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void *pixels = nullptr;
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!bitmap || !pixels)
            return false;
        const auto selected = SelectObject(dc, bitmap);
        if (!selected || selected == HGDI_ERROR)
            return false;
        previous = selected;
        surface = {pixels, width, height, width * 4, 32};
        return true;
    }

    ~GdiBitmap32()
    {
        if (previous)
            SelectObject(dc, previous);
        if (bitmap)
            DeleteObject(bitmap);
    }
};

class GdiFace final : public Face
{
    HDC dc = nullptr;
    HFONT normal = nullptr, monochrome = nullptr;

    bool Draw(Text text, int x, int y)
    {
        const bool drawn = text.encoding == Encoding::legacyBytes
            ? TextOutA(dc, x, y, static_cast<const char *>(text.data), static_cast<int>(text.units))
            : TextOutW(dc, x, y, static_cast<const wchar_t *>(text.data), static_cast<int>(text.units));
        GdiFlush();
        return drawn;
    }

  public:
    bool Init(HFONT source)
    {
        LOGFONTW description = {};
        if (!GetObjectW(source, sizeof(description), &description))
            return false;
        normal = CreateFontIndirectW(&description);
        description.lfQuality = NONANTIALIASED_QUALITY;
        monochrome = CreateFontIndirectW(&description);
        dc = CreateCompatibleDC(nullptr);
        return dc && normal && monochrome;
    }
    ~GdiFace() override
    {
        if (dc)
            DeleteDC(dc);
        if (normal)
            DeleteObject(normal);
        if (monochrome)
            DeleteObject(monochrome);
    }
    bool Measure(Text text, Metrics &metrics) override
    {
        if ((!text.data && text.units) || text.units > INT_MAX ||
            (text.encoding != Encoding::legacyBytes && text.encoding != Encoding::utf16))
            return false;
        SelectObject(dc, normal);
        SIZE extent = {};
        TEXTMETRICW native = {};
        const bool measured = text.encoding == Encoding::legacyBytes
                                  ? GetTextExtentPoint32A(dc, text.data ? static_cast<const char *>(text.data) : "",
                                                          static_cast<int>(text.units), &extent)
                                  : GetTextExtentPoint32W(dc, text.data ? static_cast<const wchar_t *>(text.data) : L"",
                                                          static_cast<int>(text.units), &extent);
        if (!measured || !GetTextMetricsW(dc, &native))
            return false;
        metrics = {extent.cx, native.tmHeight, native.tmAscent, native.tmExternalLeading};
        return true;
    }
    bool Rasterize(Text text, Mask &mask, bool opaqueBackground) override
    {
        mask = {};
        Metrics metrics;
        if (!Measure(text, metrics))
            return false;
        if (!text.units)
            return true;
        MMPixelSurface surface;
        MMI32 origin;
        if (!mm_font_gdi_mask_surface(metrics.advance, metrics.cellHeight, &surface, &origin))
            return false;
        GdiBitmap32 bitmap{dc};
        if (!bitmap.Create(surface.width, surface.height, surface))
            return false;
        SelectObject(dc, monochrome);
        SetTextAlign(dc, TA_LEFT | TA_TOP);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        struct Raster
        {
            GdiFace &face;
            Text text;
            MMI32 origin;
            Mask &mask;
        } raster{*this, text, origin, mask};
        const MMFontGdiMask services{&raster,
            [](void *context, int opaque) -> int {
                auto &data = *static_cast<Raster *>(context);
                if (opaque)
                {
                    SetBkMode(data.face.dc, OPAQUE);
                    SetBkColor(data.face.dc, RGB(255, 255, 255));
                }
                return data.face.Draw(data.text, data.origin, data.origin);
            },
            [](void *context, std::size_t bytes, int opaque, MMGlyphPlanes *planes) -> int {
                auto &mask = static_cast<Raster *>(context)->mask;
                if (bytes > mask.coverage.max_size())
                    return 0;
                try
                {
                    mask.coverage.resize(bytes);
                    if (opaque)
                        mask.background.resize(bytes);
                }
                catch (const std::bad_alloc &)
                {
                    return 0;
                }
                *planes = {mask.coverage.data(), opaque ? mask.background.data() : nullptr};
                return 1;
            }};
        MMGlyphBounds bounds;
        const bool ok = mm_font_gdi_raster_mask(&surface, origin, opaqueBackground, &services, &bounds) != 0;
        if (ok)
        {
            mask.left = bounds.left;
            mask.top = bounds.top;
            mask.width = mask.pitch = bounds.width;
            mask.height = bounds.height;
        }
        else
            mask = {};
        return ok;
    }
    bool Paint32(Text text, const KauaiPixels::Surface32 &destination, const Placement &placement,
                 std::uint32_t foreground, Background background, std::uint32_t backgroundColor,
                 Image32 &image) override
    {
        image = {};
        Metrics metrics;
        if (!Measure(text, metrics))
            return false;
        const MMPixelSurface source{destination.pixels, destination.width, destination.height, destination.pitch, 32};
        if (!text.units)
            return mm_pixel_surface_valid(&source) != 0;
        const auto &logical = placement.logical;
        const auto &cell = placement.cell;
        const MMFontPlacement native{{logical.left, logical.top, logical.right, logical.bottom},
                                     {cell.left, cell.top, cell.right, cell.bottom}};
        struct Paint
        {
            GdiFace &face;
            Text text;
            COLORREF ink, paper;
            Image32 &image;
            GdiBitmap32 bitmap;
        } paint{*this, text, RGB((foreground >> 16) & 255, (foreground >> 8) & 255, foreground & 255),
                RGB((backgroundColor >> 16) & 255, (backgroundColor >> 8) & 255, backgroundColor & 255), image, {dc}};
        const MMFontGdiPaint services{&paint,
            [](void *context, std::size_t count) -> void * {
                auto &pixels = static_cast<Paint *>(context)->image.pixels;
                if (count > pixels.max_size())
                    return nullptr;
                try
                {
                    pixels.resize(count);
                    return pixels.data();
                }
                catch (const std::bad_alloc &)
                {
                    return nullptr;
                }
            },
            [](void *context, MMI32 width, MMI32 height, MMPixelSurface *surface) -> int {
                return static_cast<Paint *>(context)->bitmap.Create(width, height, *surface);
            },
            [](void *context, MMI32 x, MMI32 y, int opaque) -> int {
                auto &paint = *static_cast<Paint *>(context);
                const auto dc = paint.face.dc;
                SelectObject(dc, paint.face.normal);
                SetTextAlign(dc, TA_LEFT | TA_TOP);
                SetBkMode(dc, opaque ? OPAQUE : TRANSPARENT);
                SetTextColor(dc, paint.ink);
                SetBkColor(dc, paint.paper);
                return paint.face.Draw(paint.text, x, y);
            }};
        MMPixelRect bounds;
        if (!mm_font_gdi_paint32(&source, &native, metrics.cellHeight, metrics.externalLeading,
                                 static_cast<int>(background), &services, &bounds))
        {
            image = {};
            return false;
        }
        image.left = bounds.left;
        image.top = bounds.top;
        image.width = bounds.right - bounds.left;
        image.height = bounds.bottom - bounds.top;
        return true;
    }
};
} // namespace
std::unique_ptr<Face> CreateGdiFace(void *nativeFont)
{
    std::unique_ptr<GdiFace> face(new GdiFace);
    if (!face->Init(static_cast<HFONT>(nativeFont)))
        return nullptr;
    return face;
}
std::unique_ptr<Face> CreateStudioFace(void *nativeFont)
{
    RecordNativeFontBootstrap();
#ifdef KAUAI_FREETYPE
    if (std::strcmp(StudioFontProvider(), "freetype") == 0)
    {
        LOGFONTW description = {};
        TEXTMETRICW metrics = {};
        DcGuard ownedDc = {CreateCompatibleDC(nullptr)};
        HDC dc = ownedDc.value;
        std::vector<std::uint8_t> bytes;
        bool valid = dc && GetObjectW(static_cast<HFONT>(nativeFont), sizeof(description), &description);
        if (valid)
        {
            SelectObject(dc, static_cast<HFONT>(nativeFont));
            valid = GetTextMetricsW(dc, &metrics) != 0;
            bytes = ReadSfnt(dc);
            if (bytes.empty() && _wcsicmp(description.lfFaceName, L"System") == 0)
            {
                wchar_t path[MAX_PATH];
                const auto length = GetWindowsDirectoryW(path, MAX_PATH);
                if (length && length + 32 < MAX_PATH)
                {
                    std::wcscat(path, metrics.tmHeight > 18 ? L"\\Fonts\\8514sys.fon" : L"\\Fonts\\vgasys.fon");
                    FileGuard ownedFile = {
                        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)};
                    auto file = ownedFile.value;
                    if (file != INVALID_HANDLE_VALUE)
                    {
                        LARGE_INTEGER size = {};
                        DWORD read = 0;
                        if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= INT32_MAX)
                        {
                            bytes.resize(static_cast<std::size_t>(size.QuadPart));
                            if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) ||
                                read != bytes.size())
                                bytes.clear();
                        }
                    }
                }
            }
        }
        if (valid && !bytes.empty())
        {
            FreeTypeOptions request;
            const auto pixels = description.lfHeight < 0 ? -std::int64_t(description.lfHeight) : metrics.tmHeight;
            request.pixels = pixels > 0 && pixels <= 32767 ? static_cast<std::int32_t>(pixels) : 0;
            request.bold = description.lfWeight >= FW_BOLD;
            request.italic = description.lfItalic != 0;
            request.underline = description.lfUnderline != 0;
            request.useCellMetrics = true;
            request.cellMetrics = {0, metrics.tmHeight, metrics.tmAscent, metrics.tmExternalLeading};
            auto face = CreateFreeTypeFace(std::move(bytes), request);
            if (face)
            {
                RecordFontFace(true);
                return face;
            }
        }
        RecordFontCreationFallback();
    }
#endif
    RecordFontFace(false);
    return CreateGdiFace(nativeFont);
}
} // namespace KauaiFonts
