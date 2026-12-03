#include "caption_font_host.h"
#include "font_catalog.h"
#include "font_host.h"
#include "mm/caption_faces.h"
#include <exception>
#include <memory>
#include <new>

struct MMCaptionFontHost
{
    MMCaptionFaces cache{};
    KauaiFonts::FontCatalog *bundle = nullptr;
    KauaiFonts::Face *face = nullptr;
    std::exception_ptr failure;

    template <class Read> int ReadFont(Read read)
    {
        try { return read(); }
        catch (...) { failure = std::current_exception(); return 0; }
    }
};

MMCaptionFontHost *mm_caption_font_host_create(void)
{
    return new (std::nothrow) MMCaptionFontHost;
}

void mm_caption_font_host_destroy(MMCaptionFontHost *host)
{
    if (host)
        mm_caption_faces_clear(&host->cache);
    delete host;
}

void mm_caption_font_host_catalog(MMCaptionFontHost *host, KauaiFonts::FontCatalog *catalog)
{
    mm_caption_faces_clear(&host->cache);
    host->face = nullptr;
    host->bundle = catalog;
}

KauaiFonts::Face *mm_caption_font_host_face(MMCaptionFontHost *host, const MMCaptionStyle &style)
{
    struct Source
    {
        KauaiFonts::FontCatalog *bundle;
        std::exception_ptr failure;
    } source{host->bundle, {}};
    const MMCaptionFaceServices services{
        &source,
        host->bundle ? +[](void *p, const MMCaptionFont *name, const MMCaptionFaceOptions *settings, void **out) -> int {
            auto &source = *static_cast<Source *>(p);
            try
            {
                const std::string family(name->name, name->length);
                KauaiFonts::FreeTypeOptions options;
                options.pixels = settings->pixels;
                options.bold = settings->bold;
                options.italic = settings->italic;
                options.underline = settings->underline;
                options.legacyCellMetrics = true;
                if (!source.bundle->Find(family, options))
                    return MM_CAPTION_FACE_MISSING;
                auto face = source.bundle->Open(family, options);
                if (!face)
                    return MM_CAPTION_FACE_FAILED;
                *out = face.release();
                return MM_CAPTION_FACE_READY;
            }
            catch (...) { source.failure = std::current_exception(); return MM_CAPTION_FACE_FAILED; }
        } : nullptr,
        [](void *p, const void *name, std::size_t length, int utf16,
           const MMCaptionFaceOptions *settings, void **out) -> int {
            auto &source = *static_cast<Source *>(p);
            try
            {
                const auto encoding = utf16 ? KauaiFonts::Encoding::utf16 : KauaiFonts::Encoding::legacyBytes;
                auto face = KauaiFonts::CreateStudioFace({name, length, encoding}, settings->pixels,
                                                         settings->bold, settings->italic, settings->underline);
                if (!face)
                    return MM_CAPTION_FACE_MISSING;
                *out = face.release();
                return MM_CAPTION_FACE_READY;
            }
            catch (...) { source.failure = std::current_exception(); return MM_CAPTION_FACE_FAILED; }
        },
        [](void *p) { delete static_cast<KauaiFonts::Face *>(p); }};
    void *face = nullptr;
    const int status = mm_caption_face_get(&host->cache, &style, &services, &face);
    if (source.failure)
        std::rethrow_exception(source.failure);
    if (status == MM_CAPTION_FACE_MEMORY)
        throw std::bad_alloc();
    return static_cast<KauaiFonts::Face *>(face);
}

MMCaptionFonts mm_caption_font_host_services(MMCaptionFontHost *host)
{
    host->failure = {};
    return {host,
        [](void *p, const MMCaptionStyle *style) -> int {
            auto &host = *static_cast<MMCaptionFontHost *>(p);
            return host.ReadFont([&] {
                host.face = mm_caption_font_host_face(&host, *style);
                return host.face != nullptr;
            });
        },
        [](void *p, const unsigned short *chars, MMI32 count, MMCaptionMetrics *out) -> int {
            auto &host = *static_cast<MMCaptionFontHost *>(p);
            return host.ReadFont([&] {
                KauaiFonts::Metrics metrics;
                const KauaiFonts::Text text{chars, static_cast<std::size_t>(count), KauaiFonts::Encoding::utf16};
                if (!host.face->Measure(text, metrics))
                    return false;
                *out = {metrics.advance, metrics.ascent, metrics.cellHeight, metrics.externalLeading};
                return true;
            });
        },
        [](void *p, const unsigned short *chars, MMI32 count, MMCaptionMaskOwner *out) -> int {
            auto &host = *static_cast<MMCaptionFontHost *>(p);
            return host.ReadFont([&] {
                auto mask = std::make_unique<KauaiFonts::Mask>();
                const KauaiFonts::Text text{chars, static_cast<std::size_t>(count), KauaiFonts::Encoding::utf16};
                if (!host.face->Rasterize(text, *mask, true))
                    return false;
                const MMCaptionRaster raster{{mask->left, mask->top, mask->width, mask->height, mask->pitch},
                    mask->coverage.empty() ? nullptr : mask->coverage.data(),
                    mask->background.empty() ? nullptr : mask->background.data(), 0, 1.f};
                *out = {raster, mask->coverage.size() + mask->background.size(), mask.get(),
                        [](void *value) { delete static_cast<KauaiFonts::Mask *>(value); }};
                mask.release();
                return true;
            });
        }};
}

void mm_caption_font_host_check(const MMCaptionFontHost *host)
{
    if (host->failure)
        std::rethrow_exception(host->failure);
}
