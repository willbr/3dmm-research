#include "scene_edit.h"
#include "live_edits.h"
#include "archive_diagnostics.h"
#include "storyboard_export.h"
#include <cstdlib>
#include <stdexcept>
#include "mm/movie_data.h"
#include "mm/native_text.h"
#include "mm/scene_reframe.h"

namespace
{
void Require(bool value, const char *message)
{
    if (!value) throw std::runtime_error(message);
}
}
void MarcusCheckTextName(int status)
{
    const auto message = marcus_archive_text_name_error(status);
    Require(!message, message);
}

void MarcusCheckClipboard(const MarcusClipboardError &error)
{
    const auto message = marcus_archive_clipboard_error(&error);
    Require(!message, message);
}

void MarcusCheckReframe(int status)
{
    static const char *const messages[] = {
        nullptr,
        "The work and movie cameras need valid perspective lenses.",
        "The camera transform would move an object out of range.",
        "This scene has no objects to transform.",
        "Cannot allocate the reframed object tracks.",
        "Cannot read an object for the camera transform.",
        "Cannot copy an object and retain its content.",
        "Cannot read an object track for the camera transform.",
        "Invalid object entrance for the camera transform.",
        "Invalid object position on its track.",
        "Invalid object subroute.",
        "Cannot insert the reframed animation events.",
        "Cannot write the reframed object track.",
        "Cannot link the reframed object."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_SCENE_REFRAME_LINK + 1, "reframe diagnostics");
    Require(status == MM_SCENE_REFRAME_OK, messages[status]);
}

std::unique_ptr<MarcusObjectClipboard> MarcusCopyObject(const MarcusArchiveActorCopy &copy)
{
    auto result = std::make_unique<MarcusObjectClipboard>();
    MarcusDraftStage stage;
    const auto files = stage.Files();
    const auto track = marcus_event_file_stage(&files, nullptr, nullptr);
    Require(track, "Cannot prepare the actor clipboard file.");
    const MarcusArchiveDrafts drafts{&stage.profile, mm_native_text_host()};
    MarcusArchiveCopyResult error;
    result->track.reset(marcus_archive_copy_object(track, &copy, &drafts, &stage.profile, MM_MOVIE_CREATOR, &error));
    if (!result->track)
        throw std::runtime_error(marcus_archive_actor_copy_error(&error));
    result->file.reset(stage.Take());
    return result;
}

void MarcusSaveMovieCopy(const std::filesystem::path &source, const std::filesystem::path &destination,
    MMMovieCopyFormat format, const MarcusArchiveMovieEdits &pending,
    const std::filesystem::path &templates, const MMVmmDependencyList *dependencies,
    const std::vector<std::filesystem::path> &portableContent)
{
    const auto profile = marcus_archive_profile();
    const auto sourcePath = source.u8string(), destinationPath = destination.u8string();
    const auto templatePath = pending.members->additions ? templates.u8string() : std::string{};
    const bool storyboard = format == MM_MOVIE_COPY_BUNDLE && pending.boards->count;
    std::vector<std::string> names;
    names.reserve(portableContent.size());
    for (const auto &path : portableContent)
        names.push_back(path.u8string());
    std::vector<const char *> paths;
    paths.reserve(names.size());
    for (const auto &name : names)
        paths.push_back(name.c_str());

    const MarcusArchiveDrafts drafts{&profile, mm_native_text_host()};
    const MarcusStoryboardPackaging package{nullptr, paths.data(), paths.size()};
    const MarcusArchiveMovieSave save{sourcePath.c_str(), destinationPath.c_str(), templatePath.c_str(), &pending,
        &drafts, &profile, MM_MOVIE_CREATOR, format, dependencies, storyboard ? &package : nullptr};
    MarcusArchiveSaveError error;
    if (!marcus_archive_save_movie(&save, &error))
    {
        const std::unique_ptr<char, decltype(&std::free)> diagnostic(error.owned, std::free);
        if (!error.message) throw std::bad_alloc();
        throw std::runtime_error(error.message);
    }
}
