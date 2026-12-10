#ifndef MARCUS_MOVIE_INPUT_H
#define MARCUS_MOVIE_INPUT_H
#include "player.h"
#include "movie_stage.h"
#include "movie_zip.h"
#include "mm/movie_content_resolver.h"
#include "mm/v3dmm.h"
#include <filesystem>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include <functional>
struct MarcusBundledFonts;

// A shared lease keeps an input or generated file alive through
// renderer/content teardown and resource reloads.
struct MarcusMovieFile
{
    std::filesystem::path path, directory;
    std::filesystem::path fontDirectory;
    std::filesystem::path contentOrigin;
    std::shared_ptr<MarcusMovieFile> origin; // Retains ZIP/VMM dependencies and fonts for private edits.
    MMMovieGeneratedSources actorSources;
    std::shared_ptr<MarcusBundledFonts> fonts;
    // Helpers borrow the same private font cache; they never install fonts.
    void LoadFonts(const std::filesystem::path &directory);
    explicit MarcusMovieFile(std::filesystem::path path,
        MM::V3dmm::WorkingFiles ownedWork = {nullptr, mm_vmm_work_close})
        : path(std::move(path)), work(std::move(ownedWork))
    {
        if (!mm_movie_generated_sources_init(&actorSources, nullptr)) throw std::bad_alloc();
    }
    MarcusMovieFile(const MarcusMovieFile &) = delete;
    MarcusMovieFile &operator=(const MarcusMovieFile &) = delete;
    ~MarcusMovieFile();

  private:
    MarcusZipStage zipStage{};
    MM::V3dmm::WorkingFiles work;
    friend struct MarcusMovieInput;
};
std::shared_ptr<MarcusMovieFile> MarcusCreateWorkingFile(int kind, const std::filesystem::path &source = {},
                                                        const char *leaf = nullptr);

struct MarcusMovieInput
{
    struct Impl;
    std::unique_ptr<Impl> impl;
    char error[1024] = {};
    // A background loader can retain its verified extraction until playback
    // takes a lease, avoiding a second decompression on the UI thread.
    std::shared_ptr<MarcusMovieFile> prepared;
    MarcusMovieInput();
    ~MarcusMovieInput();
    void Open(const std::string &path, const std::function<bool()> &cancelled = {});
    int Count() const;
    MarcusMovieEntry Entry(int index) const;
    std::shared_ptr<MarcusMovieFile> Materialize(int index, const std::function<bool()> &cancelled = {});
};
#endif
