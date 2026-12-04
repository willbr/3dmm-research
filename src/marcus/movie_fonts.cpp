#include "movie_fonts.h"
#include "movie_input.h"
#include "movie_zip.h"
#include "caption_font_host.h"
#include "font_catalog.h"
#include "mm/content_vfs.hpp"
#include <stdexcept>

namespace fs = std::filesystem;
namespace
{
auto ReadBundledFonts(const fs::path &directory, MM::Content::Vfs &files)
{
    std::vector<MM::Content::File> mounts;
    for (const auto &entry : fs::directory_iterator(directory))
        if (!entry.is_symlink() && entry.is_regular_file() && marcus_zip_is_font(entry.path().u8string().c_str()))
            mounts.push_back({entry.path().filename().u8string(), entry.path()});
    files.Mount("movie-fonts", mounts);
    auto catalog = std::make_shared<KauaiFonts::FontCatalog>();
    for (const auto &entry : files.Entries("movie-fonts"))
    {
        if (!marcus_zip_is_font(entry.name.c_str())) continue;
        auto stream = files.Open("movie-fonts", entry.name);
        stream.seekg(0, std::ios::end);
        const auto size = stream.tellg();
        if (size <= 0 || std::uint64_t(size) > MARCUS_ZIP_FONT_FILE_BYTES)
            throw std::runtime_error("Invalid bundled font size: " + entry.name);
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        stream.seekg(0);
        stream.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!stream || !catalog->AddMemory(std::move(bytes)))
            throw std::runtime_error("Cannot decode bundled font: " + entry.name);
    }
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
