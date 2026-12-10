#include "scene_edit.h"
#include "live_edits.h"
#include "object_clipboard.h"
#include "caption_edit.h"
#include "sound_edit_core.h"
#include "storyboard_export.h"
#include <algorithm>
#include <exception>
#include <cstring>
#include <optional>
#include <random>
#include <stdexcept>
#include "mm/movie_data.h"
#include "archive_file.h"
#include "mm/actor_archive.h"
#include "mm/native_text.h"
#include "mm/scene_data.h"
#include "mm/text.h"
#include "mm/text_resource.h"
#include "mm/scene_reframe.h"
#include "mm/v3dmm.h"

namespace
{
void Require(bool value, const char *message)
{
    if (!value) throw std::runtime_error(message);
}
}
static std::shared_ptr<MarcusMovieFile> WorkingCopy(const std::filesystem::path &source,
    std::shared_ptr<MarcusMovieFile> origin)
{
    auto result = MarcusCreateWorkingFile(MARCUS_WORKING_MOVIE, source);
    if (origin)
    {
        // Retain the original dependencies, rather than every superseded copy.
        auto dependencies = origin;
        while (dependencies->origin) dependencies = dependencies->origin;
        result->origin = dependencies;
        result->contentOrigin = origin->contentOrigin.empty() ? dependencies->path : origin->contentOrigin;
        result->fonts = origin->fonts;
        result->fontDirectory = origin->fontDirectory;
    }
    return result;
}
static void CheckMovieSource(int status)
{
    static const char *const messages[] = {
        nullptr,
        "Cannot read movie content sources.",
        "The movie content source table is invalid.",
        "This movie has no available content source IDs.",
        "Cannot allocate the movie content sources.",
        "Cannot write movie content sources.",
        "Cannot link movie content sources.",
        "The copied object uses an unknown content source."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_MOVIE_SOURCE_EDIT_UNKNOWN + 1, "source diagnostics");
    Require(status == MM_MOVIE_SOURCE_EDIT_OK, messages[status]);
}

static void CheckSceneArchive(int status)
{
    static const char *const messages[] = {
        nullptr,
        "Cannot create the movie header.",
        "Cannot retain the movie's scene order.",
        "This movie has no available scene slots.",
        "Cannot create the new scene.",
        "Cannot add the new scene to the movie."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_MOVIE_SCENE_ARCHIVE_LINK + 1, "scene diagnostics");
    Require(status == MM_MOVIE_SCENE_ARCHIVE_OK, messages[status]);
}

static void CheckSceneFrameEdit(int status)
{
    static const char *const messages[] = {
        nullptr,
        "Cannot read scene metadata.",
        "The scene range must retain its original frames.",
        "Cannot read scene frame events.",
        "Cannot decode scene frame events.",
        "Cannot insert the scene camera change.",
        "Cannot write the edited scene frame events.",
        "Cannot link the edited scene frame events.",
        "Cannot write the extended scene."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_SCENE_ARCHIVE_EDIT_WRITE_SCENE + 1,
                  "scene archive edit diagnostics");
    Require(status == MM_SCENE_ARCHIVE_EDIT_OK, messages[status]);
}


static void CheckActorArchiveEdit(int result)
{
    static const char *const messages[] = {
        nullptr,
        "The selected object does not belong to this scene.",
        "Cannot read the object placement.",
        "The object placement or shape is out of range.",
        "Cannot write the object placement.",
        "Cannot retain the object animation.",
        "Cannot save the object's appearance.",
        "Cannot read the object's animation events.",
        "Cannot edit the object's animation events.",
        "Cannot write the object's animation events.",
        "Cannot link the object's animation events.",
        "Cannot link the moved object."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_ACTOR_EDIT_ARCHIVE_LINK_ACTOR + 1, "actor edit diagnostics");
    Require(result == MM_ACTOR_EDIT_ARCHIVE_OK, messages[result]);
}

static void CheckActorRegistration(int status)
{
    static const char *const messages[] = {
        nullptr,
        "No available child slots for the pasted object.",
        "Cannot read the scene's object list.",
        "The scene start events are invalid.",
        "Cannot register the scene object.",
        "Cannot link scene start events.",
        "Cannot read the movie roll call.",
        "The movie roll call is invalid.",
        "Cannot write the movie roll call.",
        "Cannot allocate the scene object listing."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_ACTOR_REGISTER_MEMORY + 1, "registration diagnostics");
    Require(status == MM_ACTOR_REGISTER_OK, messages[status]);
}

static void CheckActorAuthor(int status, int detail)
{
    static const char *const messages[] = {
        nullptr,
        "Cannot read the selected prop template.",
        "The selected object template is invalid.",
        "The prop insertion frame is outside this scene.",
        "The object position is outside the native coordinate range.",
        nullptr,
        nullptr,
        "Cannot embed the 3D text template.",
        "Cannot write the 3D text font reference.",
        "Cannot read the edited text actor.",
        "Cannot write the actor instance.",
        "The new object ID is already in use.",
        "Cannot link the embedded 3D text template.",
        "Cannot write the object's stationary track.",
        "Cannot copy the text appearance.",
        "Cannot embed the text appearance.",
        nullptr,
        nullptr
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_ACTOR_AUTHOR_REGISTER + 1,
                  "actor archive diagnostics");
    switch (status)
    {
    case MM_ACTOR_AUTHOR_ROOT: CheckSceneArchive(detail); break;
    case MM_ACTOR_AUTHOR_SOURCE: CheckMovieSource(detail); break;
    case MM_ACTOR_AUTHOR_MATERIAL_EVENTS: CheckActorArchiveEdit(detail); break;
    case MM_ACTOR_AUTHOR_REGISTER: CheckActorRegistration(detail); break;
    default: Require(status == MM_ACTOR_AUTHOR_OK, messages[status]); break;
    }
}

void MarcusCheckTextName(int status)
{
    static const char *const messages[] = {
        nullptr,
        "Enter some text first.",
        "3D text needs 1 to 50 characters, including at least one visible character.",
        "Enter valid UTF-8 for 3D text.",
        "Use a single line of characters supported by the original 3D fonts."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_TEXT_NAME_CHARACTERS + 1, "3D text diagnostics");
    Require(status == MM_TEXT_NAME_OK, messages[status]);
}

std::shared_ptr<MarcusMovieFile> MarcusCreateEventFile() { return WorkingCopy({}, nullptr); }
std::shared_ptr<MarcusMovieFile> MarcusCopyMovie(const std::shared_ptr<MarcusMovieFile> &source)
{ return WorkingCopy(source->path, source); }
std::shared_ptr<MarcusMovieFile> MarcusCopyMovie(const std::filesystem::path &path,
    const std::shared_ptr<MarcusMovieFile> &source)
{ return WorkingCopy(path, source); }

void MarcusCheckClipboard(const MarcusClipboardError &error)
{
    static const char *const messages[] = {
        nullptr,
        "Cannot copy the object's native track.",
        "The pasted object track would exceed the frame range.",
        "The embedded template is missing.",
        "Cannot read the copied 3D text font.",
        "Invalid copied 3D text font.",
        "Cannot write the copied 3D text font.",
        "The copied object is missing an embedded asset.",
        "No available child slots for the pasted object.",
        "Cannot retain the object's embedded asset.",
        "Cannot link the copied actor sound.",
        "The copied object uses an unknown content source.",
        "Cannot write the pasted object ID.",
        "Cannot read the object's animation events.",
        "Cannot write the pasted animation events.",
        "Cannot allocate the copied sound links."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_ACTOR_ARCHIVE_MEMORY + 1, "archive diagnostics");
    Require(!error.message, error.message);
    CheckSceneArchive(error.scene);
    CheckMovieSource(error.source);
    Require(error.actor == MM_ACTOR_ARCHIVE_OK, messages[error.actor]);
    CheckActorRegistration(error.registration);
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

static void CheckAppearanceEdit(const MarcusArchiveActorResult &edit)
{
    Require(edit.text != MARCUS_ARCHIVE_TEXT_OPEN, "Cannot open the edited text template.");
    CheckActorAuthor(edit.text, edit.text_detail);
    CheckActorArchiveEdit(edit.track);
}

struct ArchiveDraftHost
{
    std::exception_ptr failure;

    MarcusArchiveDrafts Services()
    {
        return {this, [](void *p, const void *file) -> MMPrivateArchive * {
            try
            {
                return MarcusOpenArchive(MarcusEditFile::File(file)->path, MM_PRIVATE_ARCHIVE_READ).release();
            }
            catch (...)
            {
                static_cast<ArchiveDraftHost *>(p)->failure = std::current_exception();
                return nullptr;
            }
        }, mm_native_text_host()};
    }
    void Check() const
    {
        if (failure)
            std::rethrow_exception(failure);
    }
};

std::unique_ptr<MarcusObjectClipboard> MarcusCopyObject(const MarcusArchiveActorCopy &copy)
{
    auto result = std::make_unique<MarcusObjectClipboard>();
    result->file = MarcusCreateEventFile();
    const auto profile = marcus_archive_profile();
    const auto track = result->file->path.u8string();
    ArchiveDraftHost host;
    const auto drafts = host.Services();
    MarcusArchiveCopyResult error;
    result->track.reset(marcus_archive_copy_object(track.c_str(), &copy, &drafts, &profile, MM_MOVIE_CREATOR, &error));
    host.Check();
    if (!result->track)
    {
        MarcusCheckClipboard(error.transfer);
        if (error.insertion == MM_MOVIE_ACTORS_NAME)
            MarcusCheckTextName(error.status);
        if (error.insertion == MM_MOVIE_ACTORS_INSERT)
            CheckActorAuthor(error.status, error.detail);
        CheckAppearanceEdit(error.pose);
        CheckActorArchiveEdit(error.pose.status);
        throw std::runtime_error("Cannot copy the selected actor.");
    }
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
    const auto temporary = storyboard ? std::filesystem::temp_directory_path().u8string() : std::string{};
    std::vector<std::string> names;
    names.reserve(portableContent.size());
    for (const auto &path : portableContent)
        names.push_back(path.u8string());
    std::vector<const char *> paths;
    paths.reserve(names.size());
    for (const auto &name : names)
        paths.push_back(name.c_str());

    ArchiveDraftHost host;
    const auto drafts = host.Services();
    MM::V3dmm::PublicationChecks checks;
    const auto hooks = checks.Hooks();
    struct Entropy
    {
        std::optional<std::random_device> random;
        std::exception_ptr failure;
    } entropy;
    const MarcusStoryboardPackaging package{temporary.c_str(), paths.data(), paths.size(), &entropy,
        [](void *p, MMU32 *first, MMU32 *second) noexcept -> int {
            auto &host = *static_cast<Entropy *>(p);
            try
            {
                if (!host.random) host.random.emplace();
                *first = (*host.random)();
                *second = (*host.random)();
                return 1;
            }
            catch (...) { host.failure = std::current_exception(); return 0; }
        }};
    const MarcusArchiveMovieSave save{sourcePath.c_str(), destinationPath.c_str(), templatePath.c_str(), &pending,
        &drafts, &profile, MM_MOVIE_CREATOR, format, dependencies, &hooks, storyboard ? &package : nullptr};
    MarcusArchiveMovieResult edit;
    const auto status = marcus_archive_save_movie(&save, &edit);
    host.Check();
    if (entropy.failure) std::rethrow_exception(entropy.failure);
    checks.Check(edit.vmm_status);
    switch (edit.edit_result)
    {
    case MARCUS_MATERIALIZE_OK: break;
    case MARCUS_MATERIALIZE_SCENE: CheckSceneArchive(edit.status); break;
    case MARCUS_MATERIALIZE_SOURCE: CheckMovieSource(edit.status); break;
    case MARCUS_MATERIALIZE_BOARD: throw std::runtime_error(edit.board_error);
    case MARCUS_MATERIALIZE_FRAME: CheckSceneFrameEdit(edit.status); break;
    case MARCUS_MATERIALIZE_LIBRARY: throw std::runtime_error("Cannot open the prop library.");
    case MARCUS_MATERIALIZE_TEXT_OPEN: throw std::runtime_error("Cannot open the 3D text template.");
    case MARCUS_MATERIALIZE_TEXT_NAME: MarcusCheckTextName(edit.status); break;
    case MARCUS_MATERIALIZE_INSERT: CheckActorAuthor(edit.status, edit.detail); break;
    case MARCUS_MATERIALIZE_REMOVE: throw std::runtime_error("Cannot remove an actor from the movie working copy.");
    case MARCUS_MATERIALIZE_PASTE: MarcusCheckClipboard(edit.paste); break;
    case MARCUS_MATERIALIZE_MEMORY: throw std::bad_alloc();
    case MARCUS_MATERIALIZE_ACTOR:
        CheckAppearanceEdit(edit.actor);
        CheckActorArchiveEdit(edit.actor.status);
        break;
    case MARCUS_MATERIALIZE_ROLLCALL: throw std::runtime_error("Cannot write the movie's empty roll call.");
    case MARCUS_MATERIALIZE_SCENE_SOUND: throw std::runtime_error(marcus_sound_edit_error(edit.status));
    case MARCUS_MATERIALIZE_CAPTIONS: MarcusCheckTextArchive(edit.status); break;
    default: throw std::runtime_error("Unexpected movie materialization status.");
    }
    switch (edit.archive_status)
    {
    case MM_NATIVE_ARCHIVE_SAVE_OK: break;
    case MM_NATIVE_ARCHIVE_SAVE_MEMORY: throw std::bad_alloc();
    case MM_NATIVE_ARCHIVE_SAVE_COPY: throw std::runtime_error("Cannot copy the source movie into the save candidate.");
    case MM_NATIVE_ARCHIVE_SAVE_OPEN: throw std::runtime_error("Cannot open the movie save candidate.");
    default: throw std::runtime_error("Cannot write the movie save candidate.");
    }
    if (status == MM_MOVIE_PUBLISH_STAGE_FAILED)
        throw std::runtime_error("Cannot reserve movie save staging in the destination directory.");
    if (status == MM_MOVIE_PUBLISH_REPLACE_FAILED)
        throw std::runtime_error("Cannot replace the destination movie.");
    Require(status == MM_MOVIE_PUBLISH_OK, "Cannot write the movie copy.");
}
