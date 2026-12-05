#include "movie_fonts.h"
#include "movie_font_files.h"
#include "movie_input.h"
#include "mm/freetype_caption.h"
#include "font_catalog.h"
#include "font_host.h"
#include "mm/content_vfs.hpp"
#include <new>
#include <stdexcept>

namespace fs = std::filesystem;
namespace
{
struct FontBytes
{
    KauaiFonts::FontCatalog &catalog;
    MMFontBytes bytes{};
    bool allocationFailed = false;

    ~FontBytes()
    {
        mm_font_bytes_clear(&bytes);
    }

    static void *Buffer(void *context, size_t count) noexcept
    {
        auto &state = *static_cast<FontBytes *>(context);
        state.allocationFailed = !mm_font_bytes_allocate(&state.bytes, count);
        return state.allocationFailed ? nullptr : state.bytes.data;
    }

    static int Add(void *context) noexcept
    {
        auto &state = *static_cast<FontBytes *>(context);
        return state.catalog.AddMemory(state.bytes);
    }
};

auto ReadBundledFonts(const fs::path &directory, MM::Content::Vfs &files)
{
    auto catalog = std::make_shared<KauaiFonts::FontCatalog>();
    FontBytes state{*catalog};
    const MarcusBundledFontSink sink{&state, FontBytes::Buffer, FontBytes::Add};
    const auto path = fs::absolute(directory).u8string();
    const char *detail = nullptr;
    const auto error = marcus_read_bundled_fonts(path.c_str(), files.Handle(), &sink, &detail);
    if (state.allocationFailed)
        throw std::bad_alloc();
    if (error) throw std::runtime_error(std::string(error) + (detail ? detail : ""));
    return catalog;
}
}

void MarcusMovieFile::LoadFonts(const fs::path &directory)
{
    auto files = std::make_shared<MM::Content::Vfs>();
    auto catalog = ReadBundledFonts(directory, *files);
    fontDirectory = directory;
    fontFiles = std::move(files);
    fonts = std::move(catalog);
}

struct MarcusMovieFonts
{
    std::shared_ptr<KauaiFonts::FontCatalog> catalog;
    std::unique_ptr<MMCaptionFontHost, decltype(&mm_caption_font_host_destroy)> provider{
        KauaiFonts::CreateCaptionFontHost(), mm_caption_font_host_destroy};
};

MarcusMovieFonts *marcus_movie_fonts_open(const char *directory, MMCaptionFonts *out)
try
{
    auto owner = std::make_unique<MarcusMovieFonts>();
    if (!owner->provider)
        return nullptr;
    if (*directory)
    {
        MM::Content::Vfs files;
        owner->catalog = ReadBundledFonts(fs::u8path(directory), files);
        mm_caption_font_host_catalog(owner->provider.get(), owner->catalog->NativeSources());
    }
    *out = mm_caption_font_host_services(owner->provider.get());
    return owner.release();
}
catch (...)
{
    return nullptr;
}

void marcus_movie_fonts_close(MarcusMovieFonts *owner)
{
    delete owner;
}
