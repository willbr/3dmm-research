#ifndef MARCUS_LIVE_EDITS_H
#define MARCUS_LIVE_EDITS_H
#include "archive_file.h"
#include "journal_ref.h"
#include "live_document.h"
#include "mm/movie_scene_journal.h"
#include "storyboard.h"
#include "timing_request.h"
#include <map>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
struct MarcusEditFile
{
    using Lease = MarcusFileRef;

    static const MMMovieEditFileServices *Services()
    {
        return marcus_file_lease_services();
    }
    static Lease Hold(const std::shared_ptr<MarcusMovieFile> &movie)
    {
        if (!movie)
            return {nullptr, marcus_file_lease_release};
        const auto path = movie->path.u8string();
        const auto origin = movie->contentOrigin.u8string();
        const auto directory = movie->fontDirectory.u8string();
        const MarcusMoviePaths paths{path.c_str(), origin.c_str(), directory.c_str()};
        struct Owner
        {
            std::shared_ptr<MarcusMovieFile> movie;
            std::shared_ptr<MarcusBundledFonts> fonts;
        };
        auto *owner = new Owner{movie, movie->fonts};
        auto *lease = marcus_file_lease_create_movie(owner,
            [](void *p) noexcept { delete static_cast<Owner *>(p); }, &paths, owner->fonts.get());
        if (!lease)
            throw std::bad_alloc();
        return {lease, marcus_file_lease_release};
    }
    template <class T> static Lease HoldPath(const std::shared_ptr<T> &owner, const std::filesystem::path &path)
    {
        const auto name = path.u8string();
        using Reference = std::shared_ptr<T>;
        auto *lease = marcus_file_lease_create_path(new Reference(owner),
            [](void *p) noexcept { delete static_cast<Reference *>(p); }, name.c_str());
        if (!lease)
            throw std::bad_alloc();
        return {lease, marcus_file_lease_release};
    }
    static Lease Retain(const MarcusFileLease *lease)
    {
        return {static_cast<MarcusFileLease *>(marcus_file_lease_pin(lease)), marcus_file_lease_release};
    }
};

struct MarcusDraftStage
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    const std::string temporary = [] {
        std::error_code error;
        return std::filesystem::temp_directory_path(error).u8string();
    }();
    MarcusFileLease *pending = nullptr;

    MarcusDraftStage() = default;
    MarcusDraftStage(const MarcusDraftStage &) = delete;
    MarcusDraftStage &operator=(const MarcusDraftStage &) = delete;
    ~MarcusDraftStage() { marcus_file_lease_release(pending); }

    MarcusEventFiles Files() { return {&profile, temporary.c_str(), &pending}; }
    MarcusFileLease *Take() { return std::exchange(pending, nullptr); }
};
#endif
