#include "movie_fonts.h"
#include "movie_font_files.h"
#include "movie_input.h"
#include "caption_font_host.h"
#include "font_catalog.h"
#include "mm/content_vfs.hpp"
#include <exception>
#include <stdexcept>

namespace fs = std::filesystem;
namespace
{
struct FontBytes
{
    KauaiFonts::FontCatalog &catalog;
    std::vector<std::uint8_t> bytes;
    std::exception_ptr error;

    static void *Buffer(void *context, size_t count) noexcept
    {
        auto &state = *static_cast<FontBytes *>(context);
        try { state.bytes.resize(count); return state.bytes.data(); }
        catch (...) { state.error = std::current_exception(); return nullptr; }
    }

    static int Add(void *context) noexcept
    {
        auto &state = *static_cast<FontBytes *>(context);
        try { return state.catalog.AddMemory(std::move(state.bytes)); }
        catch (...) { state.error = std::current_exception(); return 0; }
    }
};

auto ReadBundledFonts(const fs::path &directory, MM::Content::Vfs &files)
{
    auto catalog = std::make_shared<KauaiFonts::FontCatalog>();
    FontBytes state{*catalog, {}, {}};
    const MarcusBundledFontSink sink{&state, FontBytes::Buffer, FontBytes::Add};
    const auto path = fs::absolute(directory).u8string();
    const char *detail = nullptr;
    const auto error = marcus_read_bundled_fonts(path.c_str(), files.Handle(), &sink, &detail);
    if (state.error) std::rethrow_exception(state.error);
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
        mm_caption_font_host_create(), mm_caption_font_host_destroy};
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
        mm_caption_font_host_catalog(owner->provider.get(), owner->catalog.get());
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
