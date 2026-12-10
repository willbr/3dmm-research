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
