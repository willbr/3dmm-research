#include "player.h"
#include "mm/actor_archive.h"
#include "mm/archive_reader.h"
#include "mm/background_resource.h"
#include "mm/material_resource.h"
#include "mm/movie_data.h"
#include "mm/movie_placement_batch.h"
#include "mm/movie_publish.h"
#include "mm/movie_scene.h"
#include "mm/movie_source_ids.h"
#include "mm/movie_undo.h"
#include "mm/scene_edit.h"
#include "mm/scene_reframe.h"
#include "mm/sound_resource.h"
#include "mm/playback.h"
#include "mm/preview_render.h"
#include "mm/preview_session.h"
#include "mm/preview_objects.h"
#include "mm/text_resource.h"
#include "mm/vmm_dependencies.h"
#include "content.h"
#include "movie_input.h"
#include "movie_open.h"
#include "playback.h"
#include "playback_scene.h"
#include "render_plan.h"
#include "gpu_renderer.h"
#include "preview_frame_owner.h"
#include "asm_renderer.h"
#include "waveform.h"
#include "sound_timeline.h"
#include "timing_job.h"
#include "frame_previews.h"
#include "frame_preview_snapshot.h"
#include "scene_edit.h"
#include "camera_guide.h"
#include "sound_edit.h"
#include "caption_edit.h"
#include "live_document.h"
#include "live_edits.h"
#include "animation_request.h"
#include "asset_catalog.h"
#include "mm/preview.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <limits>
#include <optional>
#include <map>
#include <set>
#include <cctype>
#include <tuple>
#include <exception>
#include <stdexcept>
#include <cmath>

namespace
{
const std::uint32_t sceneType = 0x5343454e;
template <std::size_t N> void Copy(char (&output)[N], const char *input)
{
    const auto count = std::min(N - 1, std::strlen(input));
    std::memcpy(output, input, count);
    output[count] = 0;
}
template <std::size_t N> void Copy(char (&output)[N], const std::string &input)
{
    // Do not cut a UTF-8 sequence in half at the fixed C record boundary.
    auto count = std::min(N - 1, input.size());
    while (count && count < input.size() && (static_cast<unsigned char>(input[count]) & 0xc0) == 0x80)
        --count;
    std::memcpy(output, input.data(), count);
    output[count] = 0;
}
} // namespace
struct SoundSheet : MarcusSoundSheet
{
    SoundSheet() : MarcusSoundSheet{} {}
    ~SoundSheet() { Clear(); }
    SoundSheet(const SoundSheet &) = delete;
    SoundSheet &operator=(const SoundSheet &) = delete;
    SoundSheet &operator=(SoundSheet &&other) noexcept
    {
        std::swap(static_cast<MarcusSoundSheet &>(*this), static_cast<MarcusSoundSheet &>(other));
        return *this;
    }
    void Clear() { marcus_sound_sheet_clear(this); }
    const MMMovieSoundSheetCue *Cue(int index) const { return marcus_sound_sheet_cue(this, index); }
};
struct MarcusSourceRegistry : MMMovieSourceIds
{
    using Archive = std::shared_ptr<MarcusMovieFile>;
    MarcusSourceRegistry() { mm_movie_source_ids_init(this, nullptr); }
    MarcusSourceRegistry(const MarcusSourceRegistry &) = delete;
    MarcusSourceRegistry &operator=(const MarcusSourceRegistry &) = delete;
    ~MarcusSourceRegistry() { Clear(); }
    void Clear() { mm_movie_source_ids_clear(this, [](void *archive) { delete static_cast<Archive *>(archive); }); }
};
struct MarcusScenes : MarcusSceneRows
{
    MarcusScenes() { marcus_scene_rows_init(this, nullptr); }
    ~MarcusScenes() { marcus_scene_rows_dispose(this); }
    MarcusScenes(const MarcusScenes &) = delete;
    MarcusScenes &operator=(const MarcusScenes &other)
    {
        if (this != &other)
        {
            Resize(other.size());
            if (count)
                std::memcpy(Data(), other.Data(), count * sizeof(MarcusScene));
        }
        return *this;
    }
    std::size_t size() const { return count; }
    bool empty() const { return count == 0; }
    void clear() { count = 0; }
    void swap(MarcusScenes &other) { std::swap(static_cast<MarcusSceneRows &>(*this), static_cast<MarcusSceneRows &>(other)); }
    void Resize(std::size_t size)
    {
        if (!marcus_scene_rows_resize(this, size)) throw std::bad_alloc();
    }
    MarcusScene *Data() { return reinterpret_cast<MarcusScene *>(storage.buffers[0].data); }
    const MarcusScene *Data() const { return reinterpret_cast<const MarcusScene *>(storage.buffers[0].data); }
    MarcusScene &operator[](std::size_t index) { return Data()[index]; }
    const MarcusScene &operator[](std::size_t index) const { return Data()[index]; }
    MMU32 Number(std::size_t index) const { return static_cast<MMU32>((*this)[index].chunk); }
    MM::Id Id(std::size_t index) const { return {sceneType, Number(index)}; }
};
struct MarcusSceneOrder : MMMovieSceneOrder
{
    MarcusSceneOrder() { mm_movie_scene_order_init(this, nullptr); }
    ~MarcusSceneOrder() { mm_movie_scene_order_dispose(this); }
    MarcusSceneOrder(const MarcusSceneOrder &) = delete;
    MarcusSceneOrder &operator=(const MarcusSceneOrder &) = delete;
    void Clear() { count = 0; ready = 0; }
    void Swap(MarcusSceneOrder &other)
    {
        std::swap(static_cast<MMMovieSceneOrder &>(*this), static_cast<MMMovieSceneOrder &>(other));
    }
};
struct ActorNames : MarcusActorNames
{
    ActorNames() { marcus_actor_names_init(this, nullptr); }
    ~ActorNames() { marcus_actor_names_dispose(this); }
    ActorNames(const ActorNames &) = delete;
    ActorNames &operator=(const ActorNames &) = delete;
    void Clear() { marcus_actor_names_clear(this); }
};
struct MarcusObjects : MMPreviewObjectRows
{
    MarcusObjects() { mm_preview_object_rows_init(this, nullptr); }
    ~MarcusObjects() { mm_preview_object_rows_dispose(this); }
    MarcusObjects(const MarcusObjects &) = delete;
    MarcusObjects &operator=(const MarcusObjects &) = delete;
    std::size_t size() const { return count; }
    bool empty() const { return count == 0; }
    void clear() { count = 0; }
    void swap(MarcusObjects &other)
    {
        std::swap(static_cast<MMPreviewObjectRows &>(*this), static_cast<MMPreviewObjectRows &>(other));
    }
    const MMPreviewActorInfo &operator[](std::size_t index) const { return mm_preview_object_rows_data(this)[index]; }
    void Capture(const MM::Preview &preview)
    {
        const auto status = preview.CaptureObjectStates(*this);
        if (status == MM_STORAGE_MEMORY) throw std::bad_alloc();
        if (status != MM_STORAGE_OK) throw std::runtime_error("Cannot read the current scene's objects.");
    }
};
struct MarcusPlayer
{
    // Destroy the renderer before deleting any private VMM working files.
    std::shared_ptr<MarcusContent> content;
    MarcusSourceRegistry sourceIds;
    std::shared_ptr<MarcusMovieFile> asmBoardFile;
    std::unique_ptr<MarcusASMRenderer> asmRenderer;
    MM::Preview preview;
    // Keep devices alive when movie and work cameras use different backends.
    std::unique_ptr<MM::PreviewRasterizer> rasterizers[MARCUS_RENDERER_COUNT];
    int renderer = MARCUS_RENDERER_BRENDER;
    MarcusRenderOptions renderOptions = {};
    int orbitObject = -1;
    MarcusPreviewFrame frame;
    MarcusPreviewFrame cameraThumbnail;
    MM::PreviewImage thumbnail;
    MM::PreviewImage costumeImage;
    MM::PreviewBounds actionPreviewBounds;
    std::tuple<unsigned long, int, std::int32_t, int, int> actionPreviewKey{};
    MarcusPlayback playback{preview};
    MarcusSceneOrder baseSceneOrder;
    MarcusScenes sceneInfo, baseSceneInfo;
    struct AssetCatalog : MarcusAssetCatalog
    {
        AssetCatalog() : MarcusAssetCatalog{} {}
        ~AssetCatalog() { marcus_asset_catalog_clear(this); }
        AssetCatalog(const AssetCatalog &) = delete;
        AssetCatalog &operator=(const AssetCatalog &) = delete;
    } assets[MARCUS_ASSET_KIND_COUNT];
    struct SoundCatalog : MarcusSoundCatalog
    {
        SoundCatalog() : MarcusSoundCatalog{} {}
        ~SoundCatalog() { marcus_sound_catalog_clear(this); }
        SoundCatalog(const SoundCatalog &) = delete;
        SoundCatalog &operator=(const SoundCatalog &) = delete;
    } soundAssets;
    MarcusObjects objects;
    struct WorkerPlacements : MMMovieWorkerPlacements
    {
        WorkerPlacements() { mm_movie_worker_placements_init(this, nullptr); }
        ~WorkerPlacements() { mm_movie_worker_placements_dispose(this); }
        WorkerPlacements(const WorkerPlacements &) = delete;
        WorkerPlacements &operator=(const WorkerPlacements &) = delete;
    } workerPlacements;
    std::vector<MM::PreviewAction> objectActions;
    struct PlacementDrafts : MMMoviePlacementDrafts
    {
        PlacementDrafts() { mm_movie_placement_init(this, nullptr); }
        ~PlacementDrafts() { mm_movie_placement_dispose(this); }
        PlacementDrafts(const PlacementDrafts &) = delete;
        PlacementDrafts &operator=(const PlacementDrafts &) = delete;
    } placementDrafts;
    struct AnimationCache
    {
        MM::PreviewAnimationTimeline timeline;
        MM::Error error;
        bool available = false;
    };
    std::map<int, AnimationCache> animations;
    SoundSheet soundSheet;
    MarcusWaveformCache waveforms;
    int playbackRate = 0, playbackModifier = 0;
    bool inspectionMatched = false;
    bool preserveEditFraming = false;
    unsigned internalOpenDepth = 0;
    bool modified = false;
    std::shared_ptr<const MarcusEditedPoses> poses = std::make_shared<MarcusEditedPoses>();
    using FrameRanges = MarcusEditedRanges;
    std::shared_ptr<const FrameRanges> frameRanges = std::make_shared<FrameRanges>();
    std::shared_ptr<const FrameRanges> materializedFrameRanges;
    std::shared_ptr<const MarcusLiveEdits> edits = std::make_shared<MarcusLiveEdits>();
    const MMMovieSceneOrder *SceneOrder() const { return mm_movie_scene_order_view(&edits->scenes->order, &baseSceneOrder); }
    std::shared_ptr<const MarcusLiveEdits> materializedEdits;
    std::uint64_t nextScene = 0, nextObject = 0, nextEditRevision = 1;
    std::int64_t nextActorId = 0;
    std::int32_t retailSource = 2;
    bool resourcesReady = false, retailPrepared = false;
    bool snapshotWorker = false;
    std::shared_ptr<const MarcusEditedScenes> snapshotBackgrounds;
    std::shared_ptr<const MarcusEditedPoses> materializedPoses;
    std::shared_ptr<MarcusMovieFile> materializedFile;
    struct ActorEdit
    {
        enum Kind { Pose, Appearance, Membership, SceneTracks };
        MMU32 number;
        Kind kind;
        std::optional<MMU32> scene;
    };
    struct UndoState
    {
        std::shared_ptr<const MarcusLiveEdits> edits;
        std::shared_ptr<const MarcusEditedPoses> poses;
        std::shared_ptr<const FrameRanges> frameRanges;
        int scene;
        long frame;
        bool modified;
        std::shared_ptr<MarcusMovieFile> file;
        std::optional<ActorEdit> actorEdit;
    };
    struct UndoHistory
    {
        MMMovieSnapshotStack stack{};
        static void Release(void *record) { delete static_cast<UndoState *>(record); }
        ~UndoHistory() { mm_movie_snapshot_clear(&stack, Release); }
    } undo;
    float inspectionRoll = 0, inspectionFov = 45;
    ActorNames names, baseNames;
    char error[1024] = {};
    MMI32 selected = -1;
    unsigned long document = 0;
    MarcusCaptionTarget captionTarget{};
    std::shared_ptr<MarcusMovieFile> timingInput;
    std::string timingResources, timingContent;
    bool timingFailed = false;
    MarcusBoardPalette paintPalette = {};
    MarcusBoardInks paintInks = {};
    MarcusBoardPaintColours paintTargets;
    bool paintReady = false;
    // Cancel/join before releasing movie/content leases and the live preview.
    std::unique_ptr<MarcusTimingJob> timingJob;
    void ResetTimingJob()
    {
        timingJob.reset();
        timingFailed = false;
    }
};
namespace
{
// Internal reopens retain history; ordinary opens start a new document session.
struct KeepHistory
{
    MarcusPlayer &player;
    explicit KeepHistory(MarcusPlayer &value) : player(value) { ++player.internalOpenDepth; }
    ~KeepHistory() { --player.internalOpenDepth; }
};
MarcusPlayer::UndoState CurrentSnapshot(const MarcusPlayer &movie)
{
    return {movie.edits, movie.poses, movie.frameRanges, movie.selected,
            movie.selected < 0 ? 0 : movie.preview.Info().currentFrame, movie.modified, movie.timingInput};
}
struct EditHistory : KeepHistory
{
    std::unique_ptr<MarcusPlayer::UndoState> record;
    const MarcusPlayer::UndoState &before;
    explicit EditHistory(MarcusPlayer &movie) : KeepHistory(movie),
        record(std::make_unique<MarcusPlayer::UndoState>(CurrentSnapshot(movie))), before(*record)
    {
    }
    void Commit()
    {
        mm_movie_snapshot_put(&player.undo.stack, record.release(), MarcusPlayer::UndoHistory::Release);
        player.modified = true;
    }
};
MM::PreviewObjectShape NativePlacementShape(const MMPreviewActorShape &shape)
{
    MM::PreviewObjectShape result;
    std::copy_n(shape.rotation, 9, result.rotation);
    std::copy_n(shape.scale, 3, result.scale);
    return result;
}
template <typename Shape> MMPreviewActorShape CorePlacementShape(const Shape &shape)
{
    MMPreviewActorShape result;
    std::copy_n(shape.rotation, 9, result.rotation);
    std::copy_n(shape.scale, 3, result.scale);
    return result;
}
const MMPreviewActorInfo *VisiblePlacementObject(const MarcusPlayer &player, int object)
{
    if (object < 0 || static_cast<std::size_t>(object) >= player.objects.size() || !player.objects[object].visible)
        return nullptr;
    return &player.objects[object];
}
struct PlacementHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::shared_ptr<MarcusEditedPoses> poses;
    std::optional<EditHistory> history;
    std::exception_ptr failure;
    MMU32 actor = 0;

    MMMoviePlacementServices Services()
    {
        return {this,
            [](void *p, MMI32 object, float position[3]) -> int {
                const auto &movie = static_cast<PlacementHost *>(p)->movie;
                if (object < 0 || static_cast<std::size_t>(object) >= movie.objects.size())
                    return 0;
                mm_preview_object_position(&movie.objects[object], position);
                return 1;
            },
            [](void *p, MMI32 object, const float value[3], int absolute, float position[3]) -> int {
                auto &h = *static_cast<PlacementHost *>(p);
                auto &preview = h.movie.preview;
                try
                {
                    if (absolute ? !preview.SetObjectOffset(object, value, h.error)
                                 : !preview.TranslateObject(object, value, h.error))
                        return 0;
                    MMPreviewActorInfo published;
                    if (!preview.ReadObjectState(object, published) ||
                        !mm_preview_object_rows_replace(&h.movie.objects, object, &published))
                        return 0;
                    if (position) mm_preview_object_position(&published, position);
                    return 1;
                }
                catch (...) { h.failure = std::current_exception(); return 0; }
            },
            [](void *p, MMI32 object, const MMPreviewActorShape *shape) -> int {
                auto &h = *static_cast<PlacementHost *>(p);
                try { return h.movie.preview.SetObjectShape(object, NativePlacementShape(*shape), h.error); }
                catch (...) { h.failure = std::current_exception(); return 0; }
            },
            [](void *p) { static_cast<PlacementHost *>(p)->movie.playback.InvalidateMovieFrame(); },
            [](void *p) -> MMMoviePoseJournal * {
                auto &h = *static_cast<PlacementHost *>(p);
                try
                {
                    h.poses = std::make_shared<MarcusEditedPoses>(*h.movie.poses);
                    h.history.emplace(h.movie);
                    h.history->record->actorEdit = MarcusPlayer::ActorEdit{h.actor, MarcusPlayer::ActorEdit::Pose};
                    return h.poses.get();
                }
                catch (...) { h.failure = std::current_exception(); return nullptr; }
            },
            [](void *p, int moved) {
                auto &h = *static_cast<PlacementHost *>(p);
                h.movie.poses = std::move(h.poses);
                ++h.movie.document;
                h.history->Commit();
                if (moved) h.movie.preview.ReusePlacementPoint();
            }};
    }
    bool Result(int status)
    {
        if (failure)
            std::rethrow_exception(failure);
        if (status == MM_MOVIE_PLACEMENT_MEMORY)
            throw std::bad_alloc();
        return status == MM_MOVIE_PLACEMENT_OK;
    }
    bool Position(int object, const float requested[3], bool commit)
    {
        const auto entry = VisiblePlacementObject(movie, object);
        if (!entry || !mm_movie_placement_valid_position(requested))
        {
            error.message = "Select a visible object and a position within +/-32700 world units.";
            return false;
        }
        float current[3];
        mm_preview_object_position(entry, current);
        actor = entry->number;
        const auto services = Services();
        return Result(commit ? mm_movie_placement_commit_position(&movie.placementDrafts, object,
                                    movie.sceneInfo.Number(movie.selected), entry->number, current, requested, &services)
                             : mm_movie_placement_preview_position(&movie.placementDrafts, object,
                                    current, requested, &services));
    }
    bool Shape(int object, const MarcusObjectShape *requested, bool commit)
    {
        const auto entry = VisiblePlacementObject(movie, object);
        MM::PreviewObjectShape evaluated;
        if (!requested || !entry || !movie.preview.ObjectShape(object, evaluated, nullptr, nullptr, error))
            return false;
        const auto current = CorePlacementShape(evaluated), desired = CorePlacementShape(*requested);
        actor = entry->number;
        const auto services = Services();
        return Result(commit ? mm_movie_placement_commit_shape(&movie.placementDrafts, object,
                                    movie.sceneInfo.Number(movie.selected), entry->number, &current, &desired, &services)
                             : mm_movie_placement_preview_shape(&movie.placementDrafts, object,
                                    &current, &desired, &services));
    }
};
// Native archives are needed for structural edits and isolated thumbnail helpers,
// never for placement or frame-edge edits. Timing helpers analyze the base
// movie once; cached timing inputs are rescheduled for live frame ranges.
std::shared_ptr<MarcusMovieFile> MaterializedMovie(MarcusPlayer &player)
{
    if (!player.poses->count && !player.frameRanges->count && !player.edits->scenes->count &&
        !player.edits->members->count && !player.edits->cameras->count && !player.edits->texts->count &&
        !player.edits->tracks->count && !player.edits->storyboards->count && !player.edits->sounds->count &&
        !player.edits->captions->count) return player.timingInput;
    if (player.materializedPoses == player.poses && player.materializedFrameRanges == player.frameRanges && player.materializedEdits == player.edits &&
        player.materializedFile) return player.materializedFile;
    auto file = MarcusMaterializeEdits(player.content ? player.content->movie : std::filesystem::path{}, player.timingInput,
        *player.poses, *player.frameRanges, *player.edits, std::filesystem::u8path(player.timingContent) / "tmpls.3cn");
    player.materializedFile = file;
    player.materializedPoses = player.poses;
    player.materializedFrameRanges = player.frameRanges;
    player.materializedEdits = player.edits;
    return file;
}
void UpdateSceneRanges(MarcusPlayer &player)
{
    if (!marcus_scene_rows_rebuild(&player.sceneInfo, &player.baseSceneInfo, &player.baseSceneOrder, &player.edits->scenes->order,
                                  player.frameRanges.get()))
        throw std::bad_alloc();
}
bool EnsureResources(MarcusPlayer &player, MM::Error &error)
{
    if (!player.resourcesReady)
    {
        auto lease = std::make_shared<MarcusMovieFile>(std::filesystem::path{});
        auto content = std::make_shared<MarcusContent>(lease, player.timingContent);
        if (!player.preview.OpenEmpty(player.timingResources, error)) return false;
        player.preview.SetSeekScheduleRate(mm_playback_fps(player.playbackRate, player.playbackModifier));
        player.content = std::move(content);
        player.resourcesReady = true;
    }
    return true;
}
bool EnsureRetailContent(MarcusPlayer &player, MM::Error &error)
{
    if (!EnsureResources(player, error)) return false;
    if (player.retailPrepared) return true;
    player.content->PrepareSource("3dmovie");
    const auto paths = player.content->files.Files("3dmovie", ".3cn");
    if (paths.empty()) { error.message = "The original 3DMM content files are unavailable."; return false; }
    for (const auto &path : paths)
        if (!player.preview.AddContent(player.retailSource, path.u8string(), error)) return false;
    player.ResetTimingJob();
    player.waveforms.Clear();
    player.retailPrepared = true;
    return true;
}
bool MountGeneratedSource(MarcusPlayer &player, MMI32 id, const MarcusSourceRegistry::Archive &file, MM::Error &error)
{
    void *previous;
    if (mm_movie_source_ids_find(&player.sourceIds, id, &previous))
    {
        if (!previous || (*static_cast<const MarcusSourceRegistry::Archive *>(previous))->path != file->path)
        {
            error.message = "The generated content source ID already belongs to another archive.";
            return false;
        }
    }
    else
    {
        auto lease = std::make_unique<MarcusSourceRegistry::Archive>(file);
        if (mm_movie_source_ids_add(&player.sourceIds, id, lease.get()) != MM_MOVIE_SOURCE_ID_ADDED)
            throw std::bad_alloc();
        lease.release();
    }
    bool mounted;
    if (!player.preview.AddContent(id, file->path.u8string(), error, &mounted)) return false;
    for (const auto &source : file->actorSources)
    {
        player.content->PrepareSource(source.name);
        for (const auto &path : player.content->files.Files(source.name, ".3cn"))
        {
            bool added;
            if (!player.preview.AddContent(source.id, path.u8string(), error, &added)) return false;
            mounted |= added;
        }
    }
    if (mounted)
    {
        player.ResetTimingJob();
        player.waveforms.Clear();
    }
    return true;
}
int PublishTextActorName(void *context, std::int32_t actor, const char *name)
{
    if (!marcus_actor_names_set(static_cast<MarcusActorNames *>(context), actor, name, std::strlen(name)))
        throw std::bad_alloc();
    return 1;
}
MMMovieSceneJournal SceneJournal(const MarcusPlayer &movie);

struct LiveDocumentHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::exception_ptr failure;
    bool actorTimingChanged = false;
    bool soundTimingChanged = false;
    bool captionTimingChanged = false;

    template <class Effect> static int Run(void *p, Effect effect)
    {
        auto &h = *static_cast<LiveDocumentHost *>(p);
        try { return effect(h); }
        catch (...) { h.failure = std::current_exception(); return 0; }
    }
    MarcusLiveDocumentServices Services()
    {
        return {this,
            [](void *p) { return Run(p, [](auto &h) { return EnsureResources(h.movie, h.error); }); },
            [](void *p) { return Run(p, [](auto &h) { return EnsureRetailContent(h.movie, h.error); }); },
            [](void *p, MMI32 source, const void *file) {
                return Run(p, [&](auto &h) {
                    return h.movie.snapshotWorker || MountGeneratedSource(h.movie, source, MarcusEditFile::File(file), h.error);
                });
            },
            [](void *p) {
                return Run(p, [](auto &h) {
                    auto &movie = h.movie;
                    return movie.preview.ApplyMovieActorMembership(SceneJournal(movie), *movie.edits->tracks,
                               movie.orbitObject, h.actorTimingChanged, h.error) &&
                           movie.preview.SetSceneSoundEdits(*movie.edits->sounds, h.soundTimingChanged, h.error) &&
                           movie.preview.SetSceneCaptionEdits(*movie.edits->captions, h.captionTimingChanged, h.error);
                });
            },
            [](void *p, const MMMovieTextJournal *texts, MarcusActorNames *names) {
                return Run(p, [&](auto &h) {
                    return h.movie.preview.ReplayActorNames(*texts, names, PublishTextActorName, h.error);
                });
            }};
    }
    bool Result(int status)
    {
        if (failure)
            std::rethrow_exception(failure);
        if (status == MARCUS_LIVE_DOCUMENT_MEMORY)
            throw std::bad_alloc();
        return status == MARCUS_LIVE_DOCUMENT_OK;
    }
};
bool UpdateSeekSchedule(MarcusPlayer &player)
{
    const int status = player.preview.UpdateSeekSchedule(*player.SceneOrder(), *player.frameRanges);
    if (status == MM_SOUND_REFRAME_MEMORY) throw std::bad_alloc();
    return status == MM_SOUND_REFRAME_OK;
}

bool ReadSoundSheet(MarcusPlayer *, int index, MM::Error &, bool deferNewScene = true);

bool HasPastedActors(const MarcusLiveEdits &edits)
{
    for (const auto &member : *edits.members)
        if (member.kind == MM_MOVIE_ACTOR_PASTED && member.membership == MM_ACTOR_MEMBERSHIP_ADDED)
            return true;
    return false;
}

bool HasTimingOverrides(const MarcusPlayer &player)
{
    const auto &edits = *player.edits;
    return edits.sounds->count || edits.captions->count || edits.tracks->count ||
           edits.members->count != edits.members->additions || HasPastedActors(edits);
}

bool ApplyDefinitions(MarcusPlayer &player, MM::Error &error)
{
    const auto &edits = *player.edits;
    const MarcusLiveDocument input{player.retailSource, {edits.scenes.get(), edits.members.get()},
        &edits.scenes->order, edits.storyboards.get(), edits.texts.get(), edits.tracks.get(), player.frameRanges.get(),
        edits.sounds.get(), edits.captions.get()};
    LiveDocumentHost host{player, error, {}};
    const auto services = host.Services();
    const auto cached = mm_movie_sound_schedule_size(player.preview.SeekSchedule());
    if (!host.Result(marcus_live_document_apply(&input, &services, &player.sceneInfo, &player.baseSceneInfo, &player.baseSceneOrder,
                                               &player.names, &player.baseNames)) ||
        !UpdateSeekSchedule(player))
        return false;
    if (host.actorTimingChanged || host.soundTimingChanged || host.captionTimingChanged)
        player.ResetTimingJob();
    const auto selected = static_cast<std::size_t>(player.selected);
    if ((host.soundTimingChanged || host.captionTimingChanged || selected < cached) && selected < player.sceneInfo.size() &&
        player.preview.Info().asset.number == player.sceneInfo.Number(selected) &&
        mm_movie_sound_schedule_size(player.preview.SeekSchedule()) <= selected)
        return ReadSoundSheet(&player, player.selected, error, false);
    return true;
}
bool ApplyCameras(MarcusPlayer &player, int index, const MarcusLiveEdits::Cameras &cameras, MM::Error &error)
{
    return player.preview.SetLiveCameraEdits(mm_movie_camera_journal_preview(&cameras, player.sceneInfo.Number(index)), error);
}
bool ApplyCameras(MarcusPlayer &player, int index, MM::Error &error)
{
    return ApplyCameras(player, index, *player.edits->cameras, error);
}
MMMovieSceneJournal SceneJournal(const MarcusPlayer &movie)
{
    const auto &edits = *movie.edits;
    MMMovieSceneJournal journal{};
    journal.order = *movie.SceneOrder();
    journal.ranges = *movie.frameRanges;
    journal.cameras = *edits.cameras;
    journal.added_scenes = *edits.scenes;
    journal.members = *edits.members;
    journal.texts = *edits.texts;
    journal.poses = *movie.poses;
    return journal;
}

bool ApplyActorEdit(MarcusPlayer &movie, const MarcusPlayer::ActorEdit &edit, MM::Error &error)
{
    const auto scene = movie.sceneInfo.Number(movie.selected);
    if (edit.scene && *edit.scene != scene)
        return true;
    const auto actor = edit.kind == MarcusPlayer::ActorEdit::SceneTracks ? nullptr : &edit.number;
    if (!movie.preview.EditMovieActors(scene, actor, SceneJournal(movie), edit.kind == MarcusPlayer::ActorEdit::Appearance,
                                       error))
        return false;
    movie.objects.Capture(movie.preview);
    movie.animations.clear();
    movie.playback.InvalidateMovieFrame();
    return true;
}

MarcusMovieInput &PrepareInput(MarcusMovieInput &input, const std::shared_ptr<MarcusMovieFile> &file)
{
    input.Open(file->path.u8string());
    // Materialize a new wrapper: never make a retained history lease point to itself.
    auto prepared = input.Materialize(0);
    prepared->origin = file;
    prepared->contentOrigin = file->contentOrigin;
    prepared->fonts = file->fonts;
    prepared->fontFiles = file->fontFiles;
    prepared->fontDirectory = file->fontDirectory;
    input.prepared = std::move(prepared);
    return input;
}
}
// Worker-side IPC adapter: absolute placements avoid both archive reloads and
// accumulating an offset each time the host renders another frame/camera.
bool MarcusPrepareEmpty(MarcusPlayer *player, const char *resources, const char *content, MM::Error &error)
{
    player->timingResources = resources; player->timingContent = content;
    return EnsureRetailContent(*player, error);
}
bool MarcusApplyLiveEdits(MarcusPlayer *player, const MarcusASMRequest &request, const MMPreviewLiveScene *scenes,
                         const MMPreviewLiveProp *props, const MMMovieCameraEdit *cameras, MM::Error &error)
{
    auto edits = std::make_shared<MarcusLiveEdits>();
    auto definitions = std::make_shared<MarcusLiveEdits::Scenes>();
    for (MMU32 i = 0; i < request.scene_count; ++i) definitions->Append(player->baseSceneOrder, scenes[i]);
    edits->scenes = definitions;
    auto named = std::make_shared<MarcusLiveEdits::Actors>();
    for (MMU32 i = 0; i < request.added_prop_count; ++i) named->Append(props[i], "");
    edits->members = named;
    auto changes = std::make_shared<MarcusLiveEdits::Cameras>();
    for (MMU32 i = 0; i < request.camera_count; ++i) changes->Set(cameras[i]);
    edits->cameras = changes;
    edits->revision = MarcusASM::Revision(request);
    player->edits = edits;
    if (!ApplyDefinitions(*player, error)) return false;
    if (!player->preview.Info().scene) player->selected = -1;
    player->objects.Capture(player->preview);
    return true;
}
bool MarcusApplySceneRange(MarcusPlayer *player, std::int32_t first, std::int32_t last, MM::Error &error)
{
    if (!player || player->selected < 0 || !player->preview.SetSceneRange(first, last, error)) return false;
    auto &scene = player->sceneInfo[player->selected];
    scene.first_frame = first;
    scene.last_frame = last;
    return ApplyCameras(*player, player->selected, error);
}
bool MarcusApplyPropOffsets(MarcusPlayer *player, const MarcusASM::PropOffset *offsets, std::size_t count, MM::Error &error)
{
    if (!player->preview.ReplayActorPlacements(offsets, count, error))
        return false;
    player->objects.Capture(player->preview);
    return true;
}
bool MarcusWriteTiming(MarcusPlayer *player, std::ostream &output)
{
    const auto *schedule = player ? player->preview.SeekSchedule() : nullptr;
    return schedule && mm_movie_sound_schedule_size(schedule) == player->sceneInfo.size() &&
           MarcusSoundTimeline::Write(output, schedule);
}
namespace
{
MarcusPlayer::AnimationCache *Animation(MarcusPlayer *player, int object, MM::Error &error)
{
    if (object < 0 || static_cast<std::size_t>(object) >= player->objects.size())
        return nullptr;
    auto found = player->animations.find(object);
    if (found == player->animations.end())
    {
        MarcusPlayer::AnimationCache cache;
        cache.available = player->preview.ReadAnimationTimeline(object, cache.timeline, cache.error);
        found = player->animations.emplace(object, std::move(cache)).first;
    }
    if (!found->second.available)
    {
        error = found->second.error;
        return nullptr;
    }
    return &found->second;
}
bool ReadSoundTimeline(MarcusPlayer *player, int index, const MMMovieRangeJournal &ranges,
                       MMMovieSoundSchedule *staged, MM::Error &error)
{
    const auto &order = *player->SceneOrder();
    if (index < 0 || static_cast<std::size_t>(index) >= order.count)
        return false;
    const auto count = static_cast<std::size_t>(index) + 1;
    if (mm_movie_sound_schedule_size(staged ? staged : player->preview.SeekSchedule()) >= count)
        return true;
    return MarcusPlayback::ExtendTiming(staged, player->preview, order, ranges, count, player->waveforms,
                                        player->timingInput ? player->timingInput->fonts.get() : nullptr, error);
}
bool ReadSoundTimeline(MarcusPlayer *player, int index, MM::Error &error)
{
    return ReadSoundTimeline(player, index, *player->frameRanges, nullptr, error);
}
bool ReadSoundSheet(MarcusPlayer *player, int index, const MMMovieRangeJournal &ranges,
                    MMMovieSoundSchedule *staged, SoundSheet &sheet, MM::Error &error, bool deferNewScene = true)
{
    sheet.Clear();
    // A new empty scene has no authored cues. Let the pending base analysis
    // finish before deriving any sounds carried from earlier scenes.
    if (deferNewScene && static_cast<std::size_t>(index) >= player->baseSceneInfo.size() &&
        !HasTimingOverrides(*player) &&
        mm_movie_sound_schedule_size(staged ? staged : player->preview.SeekSchedule()) < player->baseSceneInfo.size())
        return true;
    if (!ReadSoundTimeline(player, index, ranges, staged, error))
        return false;
    struct Context
    {
        MarcusPlayer &movie;
        std::string title;
        std::exception_ptr failure;
    } context{*player, {}, {}};
    const MarcusSoundSheetNames names{&context,
        [](void *p, MMI32 actor) -> const char * {
            const auto &names = static_cast<Context *>(p)->movie.names;
            return marcus_actor_names_get(&names, actor, nullptr);
        },
        [](void *p, const MMPreviewCue *cue, const char **out) -> int {
            auto &h = *static_cast<Context *>(p);
            try
            {
                *out = h.movie.preview.SoundCueName(*cue, h.title) ? h.title.c_str() : nullptr;
                return 1;
            }
            catch (...) { h.failure = std::current_exception(); return 0; }
        }};
    const auto *schedule = staged ? staged : player->preview.SeekSchedule();
    const int status = marcus_sound_sheet_build(&sheet, schedule, index, &names);
    if (context.failure) std::rethrow_exception(context.failure);
    if (status == MARCUS_SOUND_SHEET_MEMORY) throw std::bad_alloc();
    return status == MARCUS_SOUND_SHEET_OK;
}
bool ReadSoundSheet(MarcusPlayer *player, int index, MM::Error &error, bool deferNewScene)
{
    return ReadSoundSheet(player, index, *player->frameRanges, nullptr, player->soundSheet, error, deferNewScene);
}
MarcusProjection CopyProjection(const MM::PreviewProjection &source)
{
    MarcusProjection result = {};
    result.valid = source.valid;
    std::memcpy(result.transform, source.transform, sizeof(result.transform));
    result.vertical_fov = source.verticalFov;
    result.aspect = source.aspect;
    result.near_clip = source.nearClip;
    result.far_clip = source.farClip;
    result.display_depth = source.displayDepth;
    result.orthographic = source.orthographic;
    result.ortho_height = source.orthoHeight;
    return result;
}
MarcusProjection CopyProjection(const MMPreviewProjection &source)
{
    MarcusProjection result = {};
    result.valid = source.valid;
    std::memcpy(result.transform, source.transform, sizeof(result.transform));
    result.vertical_fov = source.vertical_fov;
    result.aspect = source.aspect;
    result.near_clip = source.near_clip;
    result.far_clip = source.far_clip;
    result.display_depth = source.display_depth;
    result.orthographic = source.orthographic;
    result.ortho_height = source.ortho_height;
    return result;
}
MMPreviewProjection ReadProjection(const MarcusProjection &source)
{
    MMPreviewProjection result = {};
    result.valid = source.valid != 0;
    result.orthographic = source.orthographic != 0;
    std::memcpy(result.transform, source.transform, sizeof(result.transform));
    result.vertical_fov = source.vertical_fov;
    result.aspect = source.aspect;
    result.near_clip = source.near_clip;
    result.far_clip = source.far_clip;
    result.display_depth = source.display_depth;
    result.ortho_height = source.ortho_height;
    return result;
}
bool Render(MarcusPlayer *player, MMPreviewView view, MarcusImage *image, MM::Error &error)
{
    view.output_resolution = true;
    view.fit_depth = true;
    const auto &settings = player->renderOptions;
    const MarcusRenderRequest request{view.width, view.height, player->renderer, view.authored, view.free_camera,
        player->playback.PaletteAnimating(), player->playback.Transitioning(),
        player->edits->storyboards->count || player->edits->tracks->count || HasPastedActors(*player->edits),
        player->placementDrafts.count != 0};
    MarcusRenderPlan plan;
    if (!marcus_render_plan(&request, &settings, &plan))
    {
        error.message = "Supersampling exceeds the 4096-pixel render limit. Choose a smaller resolution or turn AA off.";
        return false;
    }
    view.width = plan.width;
    view.height = plan.height;
    view.display = settings.display_mode;
    view.orthographic = plan.orthographic;
    view.axis = plan.axis;
    if (view.axis) { view.roll = 0; view.vertical_fov = 45; }
    auto *rasterizer = player->rasterizers[player->renderer].get();
    if (rasterizer) MarcusConfigureGPURenderer(rasterizer, settings);
    view.depth = plan.depth;
    if (!image || player->selected < 0)
        return false;
    auto &frame = player->frame;
    if (plan.use_worker)
    {
        if (!plan.materialized && player->asmBoardFile) { player->asmRenderer.reset(); player->asmBoardFile.reset(); }
        if (plan.materialized)
        {
            const auto file = MaterializedMovie(*player);
            if (player->asmBoardFile != file) { player->asmRenderer.reset(); player->asmBoardFile = file; }
        }
        if (!player->asmRenderer)
            player->asmRenderer = std::make_unique<MarcusASMRenderer>((plan.materialized ? player->asmBoardFile->path : player->content->movie).u8string(),
                player->timingResources, player->timingContent, player->content && player->content->bundled && player->timingInput
                    ? (player->timingInput->contentOrigin.empty() ? player->timingInput->path : player->timingInput->contentOrigin).u8string() : std::string{});
        const MMMovieActorPlacement *offsets = nullptr;
        MMU32 offsetCount = 0;
        if (!plan.materialized)
        {
            auto &batch = player->workerPlacements;
            const auto status = player->preview.CollectWorkerPlacements(batch, player->objects, player->placementDrafts,
                *player->poses, player->sceneInfo.Number(player->selected));
            if (status == MM_MOVIE_PLACEMENT_MEMORY) throw std::bad_alloc();
            if (status != MM_MOVIE_PLACEMENT_OK)
            {
                error.message = "Select a scene object first.";
                return false;
            }
            offsets = mm_movie_worker_placements_data(&batch);
            offsetCount = batch.count;
        }
        const auto &range = player->sceneInfo[player->selected];
        if (!player->asmRenderer->Render(player->selected, player->preview.Info().currentFrame, view, frame, error,
                                         offsets, offsetCount, range.first_frame, range.last_frame,
                                         plan.materialized ? nullptr : player->edits.get()))
        { player->asmRenderer.reset(); return false; }
    }
    else if (!player->preview.RenderFrame(view, frame, error, plan.palette != 0, rasterizer)) return false;
    auto &rendered = frame.image;
    int editing;
    const auto *hide = marcus_caption_target_resolve(&player->captionTarget, player->document, player->selected, &editing);
    if (!player->playback.Composite(plan.movie, rendered, error, hide, editing != 0))
        return false;
    if (plan.scale > 1 && !mm_preview_owned_frame_reduce(&frame, plan.width, plan.height, plan.scale))
    {
        error.message = "Renderer returned an invalid supersampled frame.";
        return false;
    }
    if (plan.movie)
        player->playback.PresentMovieFrame(player->selected, frame);
    image->width = static_cast<int>(rendered.width);
    image->height = static_cast<int>(rendered.height);
    image->pitch = image->width * 4;
    image->rgba = rendered.rgba;
    std::fill(image->content_rect, image->content_rect + 4, 0);
    image->camera = {rendered.position[0], rendered.position[1], rendered.position[2], rendered.yaw, rendered.pitch,
                     rendered.move_speed};
    image->projection = CopyProjection(rendered.projection);
    image->scene_camera = CopyProjection(rendered.scene_camera);
    image->scene = player->selected;
    image->frame = player->preview.Info().currentFrame;
    image->authored_camera = plan.movie;
    image->document = player->document;
    if (plan.grid && rendered.depth)
        camera_blend_ground_grid(image, rendered.rgba, rendered.depth);
    return true;
}
template <typename F> int Guard(MarcusPlayer *player, F operation)
{
    if (!player)
        return 0;
    player->error[0] = 0;
    try
    {
        MM::Error error;
        if (operation(error))
            return 1;
        Copy(player->error, error.message.empty() ? "The player could not complete this operation." : error.message);
    }
    catch (const std::exception &error)
    {
        Copy(player->error, error.what());
    }
    catch (...)
    {
        Copy(player->error, "Unexpected error in the movie backend.");
    }
    return 0;
}
bool CancelPropPreviews(MarcusPlayer *player, MM::Error &error)
{
    PlacementHost host{*player, error, {}, {}, {}};
    const auto services = host.Services();
    return host.Result(mm_movie_placement_cancel(&player->placementDrafts, &services));
}
struct RangeEditHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::optional<EditHistory> history;
    std::shared_ptr<const MarcusPlayer::FrameRanges> ranges;
    MarcusScenes scenes;
    std::unique_ptr<MMMovieSoundSchedule, decltype(&mm_movie_sound_schedule_destroy)> timeline{
        nullptr, mm_movie_sound_schedule_destroy};
    SoundSheet sheet;
    MarcusObjects objects;
    std::exception_ptr failure;

    bool Prepare(const MMMovieRangeEdit &edit)
    {
        auto next = std::make_shared<MarcusPlayer::FrameRanges>(*movie.frameRanges);
        const MMMovieSceneRange range{movie.sceneInfo.Number(movie.selected), edit.first, edit.last};
        if (!mm_movie_range_journal_set(next.get(), &range)) throw std::bad_alloc();
        ranges = std::move(next);
        history.emplace(movie);
        scenes = movie.sceneInfo;
        scenes[movie.selected].first_frame = edit.first;
        scenes[movie.selected].last_frame = edit.last;
        MMMovieSoundSchedule *staged;
        const int status = movie.preview.StageSeekSchedule(*movie.SceneOrder(), *ranges, &staged);
        if (status == MM_SOUND_REFRAME_MEMORY) throw std::bad_alloc();
        if (status != MM_SOUND_REFRAME_OK) return false;
        timeline.reset(staged);
        return ReadSoundSheet(&movie, movie.selected, *ranges, timeline.get(), sheet, error);
    }

    static int Effect(void *context, MMMovieRangeEffect effect, const MMMovieRangeEdit *edit, int restoring)
    {
        auto &h = *static_cast<RangeEditHost *>(context);
        auto &movie = h.movie;
        MM::Error ignored;
        auto &error = restoring ? ignored : h.error;
        try
        {
            switch (effect)
            {
            case MM_MOVIE_RANGE_CANCEL_PREVIEWS: return CancelPropPreviews(&movie, error);
            case MM_MOVIE_RANGE_PREPARE: return h.Prepare(*edit);
            case MM_MOVIE_RANGE_SET_BOUNDS: return movie.preview.SetSceneRange(edit->first, edit->last, error);
            case MM_MOVIE_RANGE_SET_FRAME: return movie.preview.SetFrame(edit->frame, error);
            case MM_MOVIE_RANGE_PREPARE_FRAME:
                h.objects.Capture(movie.preview);
                movie.playback.Seek();
                break;
            case MM_MOVIE_RANGE_ABANDON:
                movie.objects.clear();
                movie.animations.clear();
                movie.soundSheet.Clear();
                movie.playback.InvalidateMovieFrame();
                movie.preview.ClearScene();
                movie.playback.Stop();
                break;
            }
            return 1;
        }
        catch (...)
        {
            if (!restoring)
                h.failure = std::current_exception();
            return 0;
        }
    }

    MMMovieRangeServices Services()
    {
        return {this, &movie.selected, &movie.playback.Cursor(),
            [](void *p, MMMovieRangeEdit *out) {
                const auto &info = static_cast<RangeEditHost *>(p)->movie.preview.Info();
                *out = {info.firstFrame, info.lastFrame, info.currentFrame};
            },
            Effect,
            [](void *p) {
                auto &h = *static_cast<RangeEditHost *>(p);
                auto &movie = h.movie;
                movie.frameRanges = std::move(h.ranges);
                movie.sceneInfo.swap(h.scenes);
                movie.preview.InstallSeekSchedule(h.timeline.release());
                movie.soundSheet = std::move(h.sheet);
                movie.objects.swap(h.objects);
                movie.animations.clear();
                movie.playback.InvalidateMovieFrame();
                ++movie.document;
                h.history->Commit();
            }};
    }
};
struct SceneCursorHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::exception_ptr failure;

    static int Effect(void *context, MMMovieSceneCursorEffect effect, MMMovieSceneCursorRequest *request)
    {
        auto &host = *static_cast<SceneCursorHost *>(context);
        auto &movie = host.movie;
        try
        {
            switch (effect)
            {
            case MM_MOVIE_SCENE_CLEAR_VIEW:
                movie.objects.clear();
                mm_movie_placement_clear(&movie.placementDrafts);
                if (!movie.preserveEditFraming) movie.orbitObject = -1;
                movie.animations.clear();
                movie.soundSheet.Clear();
                break;
            case MM_MOVIE_SCENE_STOP_PLAYBACK:
                movie.playback.Stop();
                break;
            case MM_MOVIE_SCENE_LOAD:
            {
                // Borrow the committed editor inputs for synchronous admission.
                const auto journal = SceneJournal(movie);
                const auto &scene = mm_movie_scene_order_data(&journal.order)[request->scene].scene;
                const auto board = marcus_board_store_find(movie.edits->storyboards.get(), scene.number);
                MMTag background{};
                if (board)
                    background = {board->source, nullptr, MM_BACKGROUND, board->background};
                if (movie.snapshotBackgrounds)
                    if (const auto override = mm_movie_scene_definitions_find(movie.snapshotBackgrounds.get(), scene.number))
                        background = {override->source, nullptr, MM_BACKGROUND, override->background};
                return movie.preview.SelectMovieScene(scene.number, journal, background.type ? &background : nullptr,
                                  host.error, request->keep_framing != 0) &&
                       movie.preview.ReplayActorNames(journal.texts, static_cast<MarcusActorNames *>(&movie.names),
                                                      PublishTextActorName, host.error);
            }
            case MM_MOVIE_SCENE_SET_FRAME:
                return movie.preview.SetFrame(request->frame, host.error);
            case MM_MOVIE_SCENE_RESET_FRAMING:
                movie.inspectionMatched = false;
                break;
            case MM_MOVIE_SCENE_SET_PLAYBACK:
                movie.playback.InvalidateMovieFrame();
                movie.playback.Select(request->keep_audio != 0);
                break;
            case MM_MOVIE_SCENE_SYNC_OBJECTS:
                movie.objects.Capture(movie.preview);
                break;
            case MM_MOVIE_SCENE_READ_SOUNDS:
                return movie.snapshotWorker || ReadSoundSheet(&movie, request->scene, host.error);
            case MM_MOVIE_SCENE_CANCEL_PREVIEWS:
                return CancelPropPreviews(&movie, host.error);
            case MM_MOVIE_SCENE_SEEK_PLAYBACK:
                movie.playback.Seek();
                break;
            }
            return 1;
        }
        catch (...) { host.failure = std::current_exception(); return -1; }
    }

    MMMovieSceneCursorServices Services()
    {
        return {this, &movie.selected, &movie.playback.Cursor(), Effect};
    }

    bool Select(MMI32 scene, unsigned flags)
    {
        const auto services = Services();
        return Result(mm_movie_scene_cursor_select(scene, movie.SceneOrder()->count, flags, &services));
    }

    bool Seek(long frame)
    {
        const auto services = Services();
        return Result(mm_movie_scene_cursor_seek(frame, &services));
    }

    bool Result(int status)
    {
        if (failure)
            std::rethrow_exception(failure);
        return status > 0;
    }
};
int SelectScene(MarcusPlayer *player, int index, bool preserveFraming, bool preserveAudio = false)
{
    return Guard(player, [&](MM::Error &error) {
        unsigned flags = 0;
        if (preserveFraming) flags |= MM_MOVIE_SCENE_KEEP_FRAMING;
        if (preserveAudio) flags |= MM_MOVIE_SCENE_KEEP_AUDIO;
        return SceneCursorHost{*player, error, {}}.Select(index, flags);
    });
}
bool OpenEditedBase(MarcusPlayer *player, const std::shared_ptr<MarcusMovieFile> &file, MM::Error &error)
{
    KeepHistory history(*player);
    const auto resources = player->timingResources, directory = player->timingContent;
    const auto nextScene = player->nextScene, nextObject = player->nextObject;
    const auto nextActor = player->nextActorId;
    struct FramingGuard {
        bool &value; bool before;
        explicit FramingGuard(bool &v) : value(v), before(v) { value = true; }
        ~FramingGuard() { value = before; }
    } framing(player->preserveEditFraming);
    bool ok;
    if (file)
    {
        MarcusMovieInput input; PrepareInput(input, file);
        ok = marcus_open_input(player, &input, 0, resources.c_str(), directory.c_str()) != 0;
        if (!ok) error.message = player->error;
    }
    else
    {
        ok = player->preview.OpenEmpty(resources, error);
        if (ok)
        {
            player->preview.SetSeekScheduleRate(mm_playback_fps(player->playbackRate, player->playbackModifier));
            auto empty = std::make_shared<MarcusMovieFile>(std::filesystem::path{});
            player->ResetTimingJob();
            player->content = std::make_shared<MarcusContent>(empty, directory);
            player->timingInput.reset();
            player->baseSceneOrder.Clear(); player->baseSceneInfo.clear(); player->baseNames.Clear(); player->names.Clear();
            player->sceneInfo.clear(); player->objects.clear();
            player->waveforms.Clear(); player->playback.Stop();
            player->soundSheet.Clear();
            player->resourcesReady = true; player->retailPrepared = false;
            player->asmRenderer.reset(); player->asmBoardFile.reset(); player->selected = -1;
            player->sourceIds.Clear();
        }
    }
    player->nextScene = std::max(nextScene, player->nextScene); player->nextObject = std::max(nextObject, player->nextObject);
    player->nextActorId = std::max(nextActor, player->nextActorId);
    player->materializedFile.reset(); player->materializedEdits.reset();
    player->materializedPoses.reset(); player->materializedFrameRanges.reset(); player->playback.InvalidateMovieFrame();
    return ok;
}
struct SnapshotHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::exception_ptr failure;
    MMI32 actor = -1;
    int *outputObject = nullptr;
    int matchedObject = -1;
    bool liveInsertion = false;

    static int Apply(void *p, MMMovieSnapshotEffect effect, const void *record, int recovering)
    {
        auto &h = *static_cast<SnapshotHost *>(p);
        auto &movie = h.movie;
        const auto *snapshot = static_cast<const MarcusPlayer::UndoState *>(record);
        MM::Error ignored;
        auto &error = recovering ? ignored : h.error;
        try
        {
            switch (effect)
            {
            case MM_MOVIE_SNAPSHOT_CANCEL: return CancelPropPreviews(&movie, error);
            case MM_MOVIE_SNAPSHOT_OPEN: return OpenEditedBase(&movie, snapshot->file, error);
            case MM_MOVIE_SNAPSHOT_INSTALL:
                movie.edits = snapshot->edits;
                movie.poses = snapshot->poses;
                movie.frameRanges = snapshot->frameRanges;
                break;
            case MM_MOVIE_SNAPSHOT_DEFINITIONS: return ApplyDefinitions(movie, error);
            case MM_MOVIE_SNAPSHOT_RANGES: UpdateSceneRanges(movie); break;
            case MM_MOVIE_SNAPSHOT_TIMING:
                if (!UpdateSeekSchedule(movie))
                    return 0;
                movie.animations.clear();
                break;
            case MM_MOVIE_SNAPSHOT_ABANDON:
            case MM_MOVIE_SNAPSHOT_CLEAR_SCENE:
                movie.selected = -1;
                movie.playback.InvalidateMovieFrame();
                movie.objects.clear();
                movie.soundSheet.Clear();
                movie.preview.ClearScene();
                movie.playback.Stop();
                break;
            case MM_MOVIE_SNAPSHOT_SELECT:
            case MM_MOVIE_SNAPSHOT_SELECT_RESET_FRAMING:
                if (!SelectScene(&movie, snapshot->scene, effect == MM_MOVIE_SNAPSHOT_SELECT))
                {
                    error.message = movie.error;
                    return 0;
                }
                break;
            case MM_MOVIE_SNAPSHOT_APPLY_VIEW:
            {
                if (snapshot->actorEdit)
                    return snapshot->actorEdit->kind == MarcusPlayer::ActorEdit::Membership ||
                           ApplyActorEdit(movie, *snapshot->actorEdit, error);
                const auto &range = movie.sceneInfo[snapshot->scene];
                return movie.preview.SetSceneRange(range.first_frame, range.last_frame, error) &&
                       ApplyCameras(movie, snapshot->scene, error);
            }
            case MM_MOVIE_SNAPSHOT_SOUNDS: return ReadSoundSheet(&movie, snapshot->scene, error);
            case MM_MOVIE_SNAPSHOT_SEEK:
                if (!marcus_seek(&movie, snapshot->frame))
                {
                    error.message = movie.error;
                    return 0;
                }
                break;
            case MM_MOVIE_SNAPSHOT_VERIFY:
                if (snapshot->actorEdit && snapshot->actorEdit->kind != MarcusPlayer::ActorEdit::Membership &&
                    !ApplyActorEdit(movie, *snapshot->actorEdit, error))
                    return 0;
                if (h.outputObject)
                {
                    if (h.liveInsertion)
                        movie.objects.Capture(movie.preview);
                    h.matchedObject = mm_preview_object_rows_find(&movie.objects, h.actor, h.liveInsertion);
                    if (h.matchedObject < 0)
                    {
                        error.message = h.liveInsertion ? "The new object could not be selected."
                                                        : "Cannot load the pasted object and its content.";
                        return 0;
                    }
                }
                break;
            }
            return 1;
        }
        catch (...)
        {
            if (!recovering)
                h.failure = std::current_exception();
            return 0;
        }
    }

    MMMovieSnapshotServices Services()
    {
        return {this,
            [](void *p, const void *record, MMMovieSnapshotView *out) {
                const auto &movie = static_cast<SnapshotHost *>(p)->movie;
                const auto *snapshot = static_cast<const MarcusPlayer::UndoState *>(record);
                const auto &edits = *(snapshot ? snapshot->edits : movie.edits);
                *out = {snapshot ? snapshot->file.get() : movie.timingInput.get(),
                        edits.scenes.get(), edits.members.get(), edits.storyboards.get(), edits.texts.get(),
                        edits.tracks.get(), snapshot ? snapshot->frameRanges.get() : movie.frameRanges.get(),
                        snapshot ? snapshot->scene : movie.selected, snapshot && snapshot->actorEdit ? 1 : 0,
                        edits.sounds.get(), edits.captions.get()};
            },
            [](const void *left, const void *right) {
                return int(static_cast<const MarcusMovieFile *>(left)->path ==
                           static_cast<const MarcusMovieFile *>(right)->path);
            },
            [](void *p, MMI32 scene) {
                const auto &movie = static_cast<SnapshotHost *>(p)->movie;
                return int(movie.selected == scene && static_cast<std::size_t>(scene) < movie.sceneInfo.size() &&
                           movie.preview.Info().scene && movie.preview.Info().asset.number == movie.sceneInfo.Number(scene));
            },
            Apply,
            [](void *p, const void *record) {
                auto &movie = static_cast<SnapshotHost *>(p)->movie;
                ++movie.document;
                movie.playback.InvalidateMovieFrame();
                movie.materializedFile.reset();
                movie.materializedPoses.reset();
                movie.materializedFrameRanges.reset();
                movie.materializedEdits.reset();
                movie.modified = !record || static_cast<const MarcusPlayer::UndoState *>(record)->modified;
            },
            [](void *p) {
                auto &host = *static_cast<SnapshotHost *>(p);
                host.movie.modified = true;
                if (host.outputObject)
                    *host.outputObject = host.matchedObject;
            }};
    }
};
bool CommitActorEdits(MarcusPlayer &movie, const MarcusPlayer::ActorEdit &edit, std::shared_ptr<const MarcusLiveEdits> edits,
                      MM::Error &error, const MMMovieSceneRange *range = nullptr,
                      std::shared_ptr<const MarcusEditedPoses> poses = {})
{
    EditHistory history(movie);
    history.record->actorEdit = edit;
    auto replacement = history.before;
    replacement.edits = std::move(edits);
    if (poses)
        replacement.poses = std::move(poses);
    if (range)
    {
        auto ranges = std::make_shared<MarcusEditedRanges>(*replacement.frameRanges);
        if (!mm_movie_range_journal_set(ranges.get(), range))
            throw std::bad_alloc();
        replacement.frameRanges = std::move(ranges);
    }
    replacement.modified = true;
    SnapshotHost host{movie, error, {}};
    const auto services = host.Services();
    const auto applied = mm_movie_snapshot_edit_live(&movie.undo.stack, history.record.release(), &replacement,
                                                       MarcusPlayer::UndoHistory::Release, &services);
    if (host.failure)
        std::rethrow_exception(host.failure);
    return applied != 0;
}

bool StageActorTrack(MarcusPlayer &movie, MarcusEditedTracks &tracks, MMU32 scene, MMU32 number,
                     const std::shared_ptr<MarcusMovieFile> &file, bool withRoute, MMI32 last, MM::Error &error)
{
    MMI32 source;
    if (!mm_movie_source_ids_take(&movie.sourceIds, movie.retailSource, &source))
    { error.message = "No actor track source IDs are available."; return false; }
    tracks.Set(scene, number, source, file, withRoute, last);
    return true;
}

bool CommitActorTrack(MarcusPlayer &movie, MMU32 scene, MMU32 number, const std::shared_ptr<MarcusMovieFile> &file,
                      bool withRoute, MMI32 last, MM::Error &error, const MMMovieSceneRange *range = nullptr)
{
    auto edits = std::make_shared<MarcusLiveEdits>(*movie.edits);
    auto tracks = std::make_shared<MarcusEditedTracks>(*edits->tracks);
    if (!StageActorTrack(movie, *tracks, scene, number, file, withRoute, last, error))
        return false;
    edits->tracks = tracks;
    edits->revision = movie.nextEditRevision++;
    return CommitActorEdits(movie, {number, MarcusPlayer::ActorEdit::Appearance, scene}, std::move(edits), error, range);
}

bool CommitPresentationEdit(MarcusPlayer &movie, const MMMovieSceneArchiveEdit &draft,
                            const std::shared_ptr<MarcusMovieFile> &file, bool caption, MM::Error &error)
{
    auto edits = std::make_shared<MarcusLiveEdits>(*movie.edits);
    auto &journal = caption ? edits->captions : edits->sounds;
    auto updated = std::make_shared<MarcusEditedSceneArchives>(*journal);
    updated->Set(draft, file);
    journal = std::move(updated);
    edits->revision = movie.nextEditRevision++;
    EditHistory history(movie);
    auto replacement = history.before;
    replacement.edits = std::move(edits);
    replacement.modified = true;
    SnapshotHost host{movie, error, {}};
    const auto services = host.Services();
    const auto installed = mm_movie_snapshot_edit_live(&movie.undo.stack, history.record.release(), &replacement,
                                                       MarcusPlayer::UndoHistory::Release, &services);
    if (host.failure)
        std::rethrow_exception(host.failure);
    if (installed)
        movie.playback.Seek();
    return installed != 0;
}

std::filesystem::path StoredScenePath(const MarcusPlayer &player, MMU32 scene)
{
    return mm_movie_scene_definitions_find(player.edits->scenes.get(), scene) ? std::filesystem::path{} : player.content->movie;
}

std::filesystem::path CaptionPath(const MarcusPlayer &player, MMU32 scene, const MMMovieSceneArchiveEdit *draft)
{
    return draft ? MarcusEditFile::File(draft->file)->path : StoredScenePath(player, scene);
}

MarcusFramePreviews *CreateFramePreviews(const MarcusPlayer &player, bool cameras)
{
    if (player.selected < 0) return nullptr;
    auto snapshot = std::make_shared<MarcusFramePreviewSnapshot>();
    snapshot->content = player.content;
    snapshot->base = player.timingInput ? player.content->movie.u8string() : std::string{};
    snapshot->mounts.Capture(player.preview, player.sourceIds);
    snapshot->request = MarcusCreateWorkingFile(MARCUS_WORKING_PREVIEW);
    const auto &edits = *player.edits;
    const MarcusPreviewSceneEdits visual{edits.cameras.get(), player.poses.get(), edits.texts.get(), edits.storyboards.get()};
    const MarcusTimingRequest request{player.SceneOrder(), player.frameRanges.get(), edits.scenes.get(), edits.members.get(),
        edits.tracks.get(), edits.sounds.get(), edits.captions.get(), snapshot->mounts.Data(), snapshot->mounts.Count(), &visual};
    if (!marcus_timing_request_write(snapshot->request->path.u8string().c_str(), &request))
        throw std::runtime_error("Cannot prepare the scene snapshot for thumbnails.");
    return new MarcusFramePreviews(player.timingInput, player.timingResources, player.timingContent, player.selected,
                                   cameras, false, {}, std::move(snapshot));
}
bool ApplySceneEdit(MarcusPlayer &movie, std::shared_ptr<const MarcusLiveEdits> edits, MMI32 scene, MMI32 frame,
                    bool keepFraming, bool seekFrame, MM::Error &error)
{
    EditHistory history(movie);
    auto replacement = history.before;
    replacement.edits = std::move(edits);
    replacement.scene = scene;
    replacement.frame = frame;
    replacement.modified = true;
    SnapshotHost host{movie, error, {}};
    const auto services = host.Services();
    const auto applied = mm_movie_snapshot_edit_scene(&movie.undo.stack, history.record.release(), &replacement,
        keepFraming, seekFrame, MarcusPlayer::UndoHistory::Release, &services);
    if (host.failure)
        std::rethrow_exception(host.failure);
    return applied != 0;
}
bool SoundAssetCue(MarcusPlayer *player, int index, MMPreviewCue &cue, MM::Error &error)
{
    MarcusLoadSoundCatalog(player->soundAssets, player->timingContent.c_str());
    const auto asset = marcus_sound_catalog_asset(&player->soundAssets, index);
    if (!asset)
    { error.message = "Choose a built-in sound from the library."; return false; }
    if (!EnsureRetailContent(*player, error)) return false;
    cue = {};
    cue.source = player->retailSource;
    cue.type = MM_SOUND_TYPE;
    cue.number = static_cast<MMU32>(asset->chunk);
    cue.style = asset->style;
    cue.volume = 0x10000;
    cue.motion_cel = -1;
    return true;
}
bool SoundChange(MarcusPlayer *player, int index, const char *path, const MarcusSoundOptions &options, bool remove, MM::Error &error,
    const MarcusSoundAsset *asset = nullptr)
{
    MarcusSoundEditPlan plan;
    const char *message;
    const auto status = marcus_sound_edit_plan(player->sceneInfo.Data(), player->sceneInfo.size(),
        player->selected, &player->soundSheet, player->preview.SeekSchedule(), index, &options, remove,
        path != nullptr, asset, &plan, &message);
    if (status != MARCUS_SOUND_EDIT_READY)
    {
        if (message) error.message = message;
        return status == MARCUS_SOUND_EDIT_UNCHANGED;
    }
    if (!CancelPropPreviews(player, error)) return false;
    if (plan.cue.actor_sound)
    {
        auto edit = plan.values;
        edit.cue = &plan.cue;
        const auto file = MarcusCreateEventFile();
        MMPreviewActorSoundDraft draft{};
        const auto result = player->preview.WriteActorSoundDraft(plan.scene, edit, plan.selected_actor_sound,
                                                                 plan.occurrence, file->path.u8string(), draft);
        if (const auto failure = marcus_sound_edit_error(result))
        {
            error.message = failure;
            return false;
        }
        if (!CommitActorTrack(*player, plan.scene, draft.actor, file, draft.with_route != 0, draft.last, error))
            return false;
        player->playback.Seek();
        return true;
    }
    MMMovieSceneArchiveEdit draft{};
    draft.scene = plan.scene;
    if (!mm_movie_source_ids_take(&player->sourceIds, player->retailSource, &draft.source))
    { error.message = "No scene sound source IDs are available."; return false; }
    const auto prior = mm_movie_scene_archive_journal_find(player->edits->sounds.get(), plan.scene);
    const auto base = prior ? std::string{} : StoredScenePath(*player, plan.scene).u8string();
    const auto library = asset ? (std::filesystem::u8path(player->timingContent) / "snds.3cn").u8string() : std::string{};
    auto file = MarcusEditSceneSound(base.empty() ? nullptr : base.c_str(), prior, draft, plan, path,
                                    asset ? library.c_str() : nullptr, asset ? asset->chunk : 0);
    return CommitPresentationEdit(*player, draft, file, false, error);
}
} // namespace

template <class Owner, class Journal> static std::shared_ptr<Owner> TakePreviewJournal(Journal &journal)
{
    auto owner = std::make_shared<Owner>();
    std::swap(static_cast<Journal &>(*owner), journal);
    return owner;
}

bool MarcusOpenScenePreview(MarcusPlayer *player, const char *base, const char *resources, const char *fonts,
                             const char *request)
{
    return Guard(player, [&](MM::Error &error) {
        player->snapshotWorker = true;
        if (*base)
        {
            MarcusMovieInput input;
            input.Open(base);
            if (fonts && *fonts)
            {
                input.prepared = input.Materialize(0);
                input.prepared->LoadFonts(std::filesystem::u8path(fonts));
            }
            if (!marcus_open_input(player, &input, 0, resources, ""))
            { error.message = player->error; return false; }
        }
        else if (!player->preview.OpenEmpty(resources, error))
            return false;
        player->resourcesReady = player->retailPrepared = true;

        MarcusTimingSceneSnapshot snapshot{};
        const std::unique_ptr<MarcusTimingSceneSnapshot, decltype(&marcus_timing_request_dispose)>
            owner(&snapshot, marcus_timing_request_dispose);
        struct MountHost
        {
            MM::Preview &preview;
            MM::Error &error;
            std::exception_ptr failure;
        } mount{player->preview, error, {}};
        const int loaded = marcus_preview_scene_request_read(request, &snapshot, &mount,
            [](void *p, MMI32 source, const char *path) -> int {
                auto &host = *static_cast<MountHost *>(p);
                try { return host.preview.AddContent(source, path, host.error); }
                catch (...) { host.failure = std::current_exception(); return 0; }
            });
        if (mount.failure) std::rethrow_exception(mount.failure);
        if (!loaded)
        {
            if (error.message.empty()) error.message = "Cannot read the scene snapshot for thumbnails.";
            return false;
        }

        auto edits = std::make_shared<MarcusLiveEdits>();
        auto scenes = TakePreviewJournal<MarcusEditedScenes>(snapshot.added);
        std::swap(scenes->order, snapshot.order);
        edits->scenes = std::move(scenes);
        edits->members = TakePreviewJournal<MarcusEditedActors>(snapshot.members);
        edits->cameras = TakePreviewJournal<MarcusEditedCameras>(snapshot.cameras);
        edits->tracks = TakePreviewJournal<MarcusEditedTracks>(snapshot.tracks);
        edits->texts = TakePreviewJournal<MarcusEditedTexts>(snapshot.texts);
        edits->sounds = TakePreviewJournal<MarcusEditedSceneArchives>(snapshot.sounds);
        edits->captions = TakePreviewJournal<MarcusEditedSceneArchives>(snapshot.captions);
        player->poses = TakePreviewJournal<MarcusEditedPoses>(snapshot.poses);
        player->frameRanges = TakePreviewJournal<MarcusEditedRanges>(snapshot.ranges);
        player->snapshotBackgrounds = TakePreviewJournal<MarcusEditedScenes>(snapshot.backgrounds);
        player->edits = std::move(edits);
        return ApplyDefinitions(*player, error);
    });
}

const MarcusBoardWire *MarcusGetStoryboardView(const MarcusPlayer *player)
{
    if (!player || player->selected < 0) return nullptr;
    const auto board = marcus_board_store_find(player->edits->storyboards.get(), player->sceneInfo.Number(player->selected));
    return board ? marcus_stored_board_view(board) : nullptr;
}
bool MarcusGetStoryboard(MarcusPlayer *player, MarcusStoryboard &board)
{
    const auto view = MarcusGetStoryboardView(player);
    if (!view) return false;
    board = MarcusBoardFromWire(*view);
    return true;
}
bool MarcusApplyStoryboard(MarcusPlayer *player, const MarcusStoryboard &board, bool newScene,
    unsigned long camera, const char *resources, const char *content)
{
    MarcusBoardWire wire{};
    if (!MarcusBoardView(board, wire)) wire = {};
    return MarcusApplyStoryboardView(player, wire, newScene, camera, resources, content);
}
bool MarcusApplyStoryboardView(MarcusPlayer *player, const MarcusBoardWire &wire, bool newScene,
    unsigned long camera, const char *resources, const char *content)
{
    return Guard(player, [&](MM::Error &error) {
        if (!resources || !content || !marcus_board_wire_size(&wire) || camera >= static_cast<unsigned>(wire.values.angle_count) ||
            (!newScene && !marcus_is_storyboard(player)))
        { error.message = "Select a storyboard scene and valid camera settings."; return false; }
        if (newScene && player->nextScene > 0xffffffffULL)
        { error.message = "No scene IDs are available."; return false; }
        if (!player->resourcesReady) { player->timingResources = resources; player->timingContent = content; }
        if (!EnsureResources(*player, error)) return false;
        MMI32 source;
        if (!mm_movie_source_ids_take(&player->sourceIds, player->retailSource, &source))
        { error.message = "No background source IDs are available."; return false; }
        const auto resource = MarcusBoardContent(wire, player->timingResources, player->timingContent);
        const auto scene = newScene ? static_cast<MMU32>(player->nextScene++) : player->sceneInfo.Number(player->selected);
        const auto selected = newScene ? static_cast<int>(player->sceneInfo.size()) : player->selected;
        const auto frame = newScene ? 1 : player->preview.Info().currentFrame;
        auto edits = std::make_shared<MarcusLiveEdits>(*player->edits);
        auto boards = std::make_shared<MarcusStoryboards>(*edits->storyboards);
        boards->Set(scene, source, resource, wire);
        edits->storyboards = boards;
        auto scenes = std::make_shared<MarcusLiveEdits::Scenes>(*edits->scenes);
        const MMPreviewLiveScene definition{scene, resource.background, source};
        if (newScene) scenes->Append(player->baseSceneOrder, definition);
        else mm_movie_scene_definitions_retarget(scenes.get(), &definition);
        edits->scenes = scenes;
        auto cameras = std::make_shared<MarcusLiveEdits::Cameras>(*edits->cameras);
        const auto first = newScene ? 1 : player->preview.Info().firstFrame;
        cameras->Set({scene, mm_scene_camera_key(first, static_cast<MMI32>(frame)),
                      static_cast<MMU32>(camera)});
        edits->cameras = cameras; edits->revision = player->nextEditRevision++;
        return ApplySceneEdit(*player, std::move(edits), selected, static_cast<MMI32>(frame), true, true, error);
    });
}
namespace
{
bool PrepareBoardPaint(MarcusPlayer *player, const unsigned *targets, size_t count)
{
    MarcusBoardPalette palette;
    if (!MarcusGetStoryboardPalette(player, palette)) return false;
    const bool reuse = player->paintReady && palette == player->paintPalette;
    player->paintInks.resize(count);
    for (size_t i = 0; i < count; ++i)
        if (!reuse || i >= player->paintTargets.size() || targets[i] != player->paintTargets[i])
            player->paintInks[i] = MarcusBoardMatchColour(palette, targets[i]);
    player->paintPalette = palette; player->paintTargets.assign(targets, targets + count); player->paintReady = true;
    return true;
}
}
bool MarcusRenderStoryboard(MarcusPlayer *player, const MarcusStoryboard &board, unsigned long camera, MarcusImage &image,
    std::vector<float> *depth, const MarcusBoardAngle *inspection)
{
    MarcusBoardWire wire{};
    if (!MarcusBoardView(board, wire)) return false;
    const auto pose = inspection ? MarcusBoardPoseOf(*inspection) : MarcusBoardPose{};
    return MarcusRenderStoryboardView(player, wire, camera, image, depth, inspection ? &pose : nullptr);
}
bool MarcusRenderStoryboardView(MarcusPlayer *player, const MarcusBoardWire &board, unsigned long camera, MarcusImage &image,
    std::vector<float> *depth, const MarcusBoardPose *inspection)
{
    return Guard(player, [&](MM::Error &error) {
        const auto &values = board.values;
        if (player->selected < 0 || !marcus_board_wire_size(&board) || camera >= static_cast<unsigned>(values.angle_count)) return false;
        const auto &a = inspection ? *inspection : values.angles[camera];
        if (!PrepareBoardPaint(player, values.colours, values.colour_count)) return false;
        MM::PreviewView view;
        view.width = MarcusBoardWidth; view.height = MarcusBoardHeight;
        view.authoredCamera = false; view.freeCamera = true; view.includeDepth = true;
        view.cameraX = a.camera.x; view.cameraY = a.camera.y; view.cameraZ = a.camera.z;
        view.yaw = a.camera.yaw; view.pitch = a.camera.pitch; view.roll = a.roll; view.verticalFov = a.fov; view.nearClip = a.near_clip;
        if (!player->preview.RenderWithLightValues(view, values.lights, values.light_count, player->thumbnail, error))
            return false;
        auto &rendered = player->thumbnail;
        const auto pixels = board.pixels[camera];
        for (size_t i = 0; i < MARCUS_BOARD_PIXELS; ++i)
            if (rendered.depth.empty() || !std::isfinite(rendered.depth[i]) || rendered.depth[i] > a.far_clip)
            {
                const auto rgb = player->paintPalette[MarcusBoardPaintIndex(player->paintInks[pixels[i]], int(i % MarcusBoardWidth), int(i / MarcusBoardWidth))];
                rendered.rgba[i * 4] = static_cast<unsigned char>(rgb >> 16);
                rendered.rgba[i * 4 + 1] = static_cast<unsigned char>(rgb >> 8);
                rendered.rgba[i * 4 + 2] = static_cast<unsigned char>(rgb); rendered.rgba[i * 4 + 3] = 255;
            }
        image = {}; image.width = rendered.width; image.height = rendered.height;
        image.pitch = image.width * 4; image.rgba = rendered.rgba.data();
        image.projection = CopyProjection(rendered.projection);
        if (depth) *depth = rendered.depth;
        return true;
    });
}
bool MarcusGetStoryboardColours(MarcusPlayer *player, MarcusBoardPaintColours &colours)
{
    const auto board = MarcusGetStoryboardView(player);
    if (!board || !PrepareBoardPaint(player, board->values.colours, board->values.colour_count)) return false;
    colours.resize(board->values.colour_count);
    for (unsigned i = 0; i < colours.size(); ++i) colours[i] = player->paintInks[i].rgb;
    return true;
}
bool MarcusGetStoryboardPalette(MarcusPlayer *player, MarcusBoardPalette &palette)
{
    if (!player || player->selected < 0) return false;
    for (unsigned i = 0; i < palette.size(); ++i) palette[i] = player->preview.PresentationColour(0xfe000000 | i) & 0xffffff;
    return true;
}
bool MarcusRenderLocalWorld(MarcusPlayer *player, const MMPreviewView &view,
                            MMPreviewOwnedFrame &frame, MM::Error &error)
{
    return player && player->preview.RenderFrame(view, frame, error);
}
static MM::PreviewTextMaterial NativeMaterial(const MarcusTextMaterial &m)
{
    MM::PreviewTextMaterial out;
    out.textured = m.textured != 0; out.colour = m.colour; out.indexBase = m.index_base; out.indexRange = m.index_range;
    out.ambient = m.ambient; out.diffuse = m.diffuse; out.specular = m.specular; out.shininess = m.shininess;
    std::copy(m.mapping, m.mapping + 6, out.mapping); return out;
}
static MarcusTextMaterial PublicMaterial(const MM::PreviewTextMaterial &m)
{
    MarcusTextMaterial out = {};
    out.enabled = 1; out.textured = m.textured; out.colour = m.colour; out.index_base = m.indexBase; out.index_range = m.indexRange;
    out.ambient = m.ambient; out.diffuse = m.diffuse; out.specular = m.specular; out.shininess = m.shininess;
    std::copy(m.mapping, m.mapping + 6, out.mapping); return out;
}
static MMMaterialAppearance CoreMaterial(const MM::PreviewTextMaterial &m)
{
    MMMaterialAppearance out = {m.colour, m.indexBase, m.indexRange, m.ambient, m.diffuse, m.specular, m.shininess,
                                {}, m.textured};
    std::copy_n(m.mapping, 6, out.mapping);
    return out;
}
static bool ValidMaterial(const MarcusTextMaterial &m, MM::Error &error)
{
    if (!m.enabled) return true;
    const auto value = CoreMaterial(NativeMaterial(m));
    if (!mm_material_appearance_valid(&value))
    { error.message = "Material lighting or texture placement is out of range."; return false; }
    return true;
}
static bool WriteMaterial(MarcusPlayer *p, int object, const MarcusTextMaterial &m, const MarcusMovieFile &file, MM::Error &error)
{
    if (!ValidMaterial(m, error)) return false;
    return p->preview.WriteTextMaterial(object, m.preset != 0, m.source == -1 ? p->retailSource : m.source,
        static_cast<std::uint32_t>(m.chunk), NativeMaterial(m), file.path.u8string(), error);
}
std::shared_ptr<MarcusMovieFile> MarcusPrepareTextPreview(MarcusPlayer *player, int object, const MarcusText &text)
{
    std::shared_ptr<MarcusMovieFile> result;
    Guard(player, [&](MM::Error &error) {
        if (!EnsureRetailContent(*player, error)) return false;
        const auto source = text.font_source == -1 ? player->retailSource : static_cast<MMI32>(text.font_source);
        const auto name = MarcusPrepareTextName(text.text);
        auto file = MarcusCreateTextTemplate(name, static_cast<MMU32>(text.font), source, text.shape);
        const auto &material = text.appearance;
        MM::PreviewTextMaterial native;
        MMI32 materialSource = 0;
        MMU32 materialChunk = 0;
        bool preset = false;
        if (material.enabled)
        {
            native = NativeMaterial(material);
            materialSource = material.source == -1 ? player->retailSource : material.source;
            materialChunk = static_cast<MMU32>(material.chunk);
            preset = material.preset != 0;
        }
        if (!player->preview.WriteTextPreview(object, preset, materialSource, materialChunk,
                material.enabled ? &native : nullptr, file->path.u8string(), source, text.font, error))
            return false;
        result = file; return true;
    });
    return result;
}
static bool CommitActorMembership(MarcusPlayer *player, const MMPreviewLiveProp &actor,
                                  std::shared_ptr<const MarcusLiveEdits> edits, int &result, MM::Error &error)
{
    EditHistory history(*player);
    history.record->actorEdit = MarcusPlayer::ActorEdit{actor.number, MarcusPlayer::ActorEdit::Membership};
    auto replacement = history.before;
    replacement.edits = std::move(edits);
    replacement.modified = true;
    SnapshotHost host{*player, error, {}, actor.actor_id, &result, -1, true};
    const auto services = host.Services();
    const auto applied = mm_movie_snapshot_edit_live(&player->undo.stack, history.record.release(), &replacement,
                                                       MarcusPlayer::UndoHistory::Release, &services);
    if (host.failure)
        std::rethrow_exception(host.failure);
    if (!applied)
        return false;
    ++player->nextObject;
    ++player->nextActorId;
    player->animations.clear();
    result = host.matchedObject;
    return true;
}

static bool InsertObject(MarcusPlayer *player, MMPreviewLiveProp definition, const char *name, int &result,
                         MM::Error &error, const std::shared_ptr<MarcusMovieFile> &file = {},
                         const MMTextAuthorName *styledText = nullptr)
{
    if (player->selected < 0) { error.message = "Create or open a scene before inserting an object."; return false; }
    if (!EnsureRetailContent(*player, error)) return false;
    if (player->nextObject > 0xffffffffULL || player->nextActorId > std::numeric_limits<std::int32_t>::max())
    { error.message = "No object IDs are available."; return false; }
    if (!player->preview.NextPlacementPoint(definition.point)) { error.message = "This scene has no background placement point."; return false; }
    struct PlacementGuard
    {
        MM::Preview &preview;
        bool committed = false;
        ~PlacementGuard() { if (!committed) preview.ReusePlacementPoint(); }
    } placement{player->preview};
    if (!mm_movie_prop_placement_valid(definition.point))
    { error.message = "The placement point is out of range."; return false; }
    definition.scene = player->sceneInfo.Number(player->selected);
    definition.number = static_cast<std::uint32_t>(player->nextObject);
    definition.actor_id = static_cast<std::int32_t>(player->nextActorId);
    definition.first = player->preview.Info().currentFrame;
    definition.last = player->preview.Info().lastFrame;
    auto edits = std::make_shared<MarcusLiveEdits>(*player->edits);
    auto members = std::make_shared<MarcusLiveEdits::Actors>(*edits->members);
    members->Append(definition, name, file); edits->members = members; edits->revision = player->nextEditRevision++;
    if (styledText)
    {
        auto texts = std::make_shared<MarcusLiveEdits::Texts>(*edits->texts);
        const MMMovieActorTextEdit initial{definition.scene, definition.number, definition.source, nullptr,
                                           *styledText, 1, 1};
        texts->Set(initial, file);
        edits->texts = texts;
    }
    if (!CommitActorMembership(player, definition, std::move(edits), result, error))
        return false;
    placement.committed = true;
    return true;
}
static int ReadCatalogue(MarcusPlayer *player, const char *directory, MarcusAssetKind kind)
{
    const bool ok = Guard(player, [&](MM::Error &error) {
        if (!directory) return false;
        switch (MarcusLoadAssetCatalog(player->assets[kind], kind, directory))
        {
        case MM_ARCHIVE_READ_OK: return true;
        case MM_ARCHIVE_MEMORY: error.message = "Insufficient memory to read the asset catalog."; break;
        case MM_ARCHIVE_MISSING_PAYLOAD: error.message = "Cannot read this chunk."; break;
        case MM_ARCHIVE_BAD_PACKED_HEADER: error.message = "Invalid compressed payload header."; break;
        case MM_ARCHIVE_PACKED_LIMIT: error.message = "Packed payload exceeds this session's decode budget."; break;
        case MM_ARCHIVE_DECODE_FAILED: error.message = "Cannot decode this payload."; break;
        default: error.message = "Cannot open this file as a chunky archive."; break;
        }
        return false;
    });
    return ok ? player->assets[kind].count : -1;
}
template <typename Row> int CatalogueRow(const MarcusPlayer *player, MarcusAssetKind kind, int index, Row *out)
{
    if (!player || !out) return 0;
    const auto row = marcus_asset_catalog_row(&player->assets[kind], index);
    if (!row) return 0;
    static_assert(sizeof(out->name) == sizeof(row->name), "catalogue name sizes");
    std::memcpy(out->name, row->name, sizeof(out->name));
    out->chunk = row->chunk;
    return 1;
}
static int InsertTemplate(MarcusPlayer *player, unsigned long chunk, bool actor)
{
    int result = -1;
    const bool ok = Guard(player, [&](MM::Error &error) {
        const auto kind = actor ? MARCUS_ASSET_ACTOR : MARCUS_ASSET_PROP;
        const auto &entries = player->assets[kind];
        const auto directory = player->timingContent.c_str();
        if (!marcus_asset_catalog_matches(&entries, directory) && ReadCatalogue(player, directory, kind) < 0)
        { error.message = player->error; return false; }
        const auto found = marcus_asset_catalog_find(&entries, chunk);
        if (!found) { error.message = "The selected object is unavailable."; return false; }
        static_assert(sizeof(found->name) <= MM_MOVIE_ACTOR_NAME_BYTES, "catalogue name must fit the insert journal");
        MMPreviewLiveProp definition{};
        definition.source = player->retailSource;
        definition.template_number = static_cast<MMU32>(chunk);
        return InsertObject(player, definition, found->name, result, error);
    });
    return ok ? result : -1;
}
extern "C"
{
    MarcusPlayer *marcus_create(void)
    {
        try
        {
            return new MarcusPlayer;
        }
        catch (...)
        {
            return nullptr;
        }
    }
    void marcus_destroy(MarcusPlayer *player)
    {
        delete player;
    }
    int marcus_is_storyboard(const MarcusPlayer *player)
    {
        return MarcusGetStoryboardView(player) != nullptr;
    }
    int marcus_board_copy_camera(MarcusPlayer *player, const MarcusImage *work)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!marcus_is_storyboard(player))
            { error.message = "Copy to camera requires a storyboard scene."; return false; }
            const auto &info = player->preview.Info();
            MarcusBoardPose pose;
            if (!work || work->scene != player->selected || work->frame != info.currentFrame ||
                work->document != player->document || !marcus_board_pose_from_view(work, &pose))
            { error.message = "Use a current perspective work view."; return false; }
            const auto board = MarcusGetStoryboardView(player);
            if (!board || info.currentCamera >= static_cast<unsigned>(board->values.angle_count))
            { error.message = "The active storyboard angle is unavailable."; return false; }
            const auto camera = info.currentCamera;
            auto changed = *board;
            pose.camera.move_speed = changed.values.angles[camera].camera.move_speed;
            changed.values.angles[camera] = pose;
            if (MarcusApplyStoryboardView(player, changed, false, camera, player->timingResources.c_str(),
                                          player->timingContent.c_str())) return true;
            error.message = player->error;
            return false;
        });
    }
    int marcus_requires_vmm(const MarcusPlayer *player)
    {
        if (!player) return 0;
        if (player->edits->storyboards->count) return 1;
        if (!player->content) return 0;
        if (player->content->bundled) return 1;
        const auto dependencies = player->content->Dependencies();
        return std::any_of(dependencies.begin(), dependencies.end(), [](const auto &d) { return d.archive.length != 0; });
    }
    int marcus_save_copy(MarcusPlayer *player, const char *path)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!path || player->sceneInfo.empty()) { error.message = "Add a scene before saving a movie copy."; return false; }
            auto destination = std::filesystem::absolute(std::filesystem::u8path(path));
            const auto extension = destination.extension().u8string();
            MMMovieCopyFormat format;
            const char *appendSuffix;
            auto decision = mm_movie_copy_format(extension.c_str(), 0, &format, &appendSuffix);
            if (decision == MM_MOVIE_COPY_BAD_EXTENSION)
            { error.message = "Save the movie copy with a .3mm or .vmm extension."; return false; }
            if (format == MM_MOVIE_COPY_NATIVE && marcus_requires_vmm(player))
                decision = mm_movie_copy_format(extension.c_str(), 1, &format, &appendSuffix);
            if (decision == MM_MOVIE_COPY_BUNDLE_REQUIRED)
            { error.message = "This movie includes storyboard or V3DMM content. Save it with a .vmm filename."; return false; }
            if (appendSuffix) destination += appendSuffix;
            std::error_code sameSourceError;
            if (player->timingInput && std::filesystem::equivalent(player->timingInput->path, destination, sameSourceError))
            { error.message = "Choose a different filename for Save copy; the current movie is open."; return false; }
            if (player->timingInput && !player->timingInput->contentOrigin.empty() &&
                std::filesystem::equivalent(player->timingInput->contentOrigin, destination, sameSourceError))
            { error.message = "Choose a different filename for Save copy; the current bundle is open."; return false; }
            const auto file = MaterializedMovie(*player);
            if (!file) return false;
            std::error_code equivalentError;
            if (std::filesystem::equivalent(file->path, destination, equivalentError)) return true;
            MM::V3dmm::SaveAtomically(destination, [&](const std::filesystem::path &temporary) {
                if (format == MM_MOVIE_COPY_NATIVE)
                {
                    std::filesystem::copy_file(file->path, temporary);
                    return;
                }
                const auto dependencies = player->content ? player->content->Dependencies()
                    : std::vector<MM::V3dmm::Dependency>{{mm_vmm_library_name(MM_VMM_BASE_LIBRARY), {}}};
                if (!player->edits->storyboards->count) MM::V3dmm::WriteBundle(MM::V3dmm::WholeFile(
                    player->content && player->content->bundled && file == player->timingInput ? player->content->movie : file->path), dependencies, temporary);
                else MarcusWriteStoryboardBundle(*file, *player->edits->storyboards, player->timingResources, player->timingContent,
                    dependencies, player->content ? player->content->files.Files("v3dmm", ".3cn") : std::vector<std::filesystem::path>{}, temporary);
            });
            return true;
        });
    }

    int marcus_get_renderer(const MarcusPlayer *player)
    {
        return player ? player->renderer : -1;
    }

    int marcus_set_renderer(MarcusPlayer *player, int renderer)
    {
        return Guard(player, [&](MM::Error &error) {
            if (renderer < 0 || renderer >= MARCUS_RENDERER_COUNT)
            {
                error.code = MM::ErrorCode::invalid_argument;
                error.message = "Unknown movie renderer.";
                return false;
            }
            if (renderer == MARCUS_RENDERER_BRENDER_ASM && !MarcusASMRenderer::Available(error)) return false;
            if (marcus_renderer_is_gpu(renderer) && !player->rasterizers[renderer])
            {
                auto replacement = MarcusCreateGPURenderer(renderer == MARCUS_RENDERER_BRENDER_COMPUTE, error);
                if (!replacement) return false;
                player->rasterizers[renderer] = std::move(replacement);
            }
            player->renderer = renderer;
            return true;
        });
    }
    int marcus_set_render_options(MarcusPlayer *player, const MarcusRenderOptions *options)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!marcus_render_options_valid(options))
            {
                error.message = "Camera render settings are invalid.";
                return false;
            }
            if (!marcus_render_options_supported(player->renderer, options))
            {
                error.message = "Depth, normals, wire overlay, AA and filtering require a GPU renderer.";
                return false;
            }
            player->renderOptions = *options;
            return true;
        });
    }
    const char *marcus_error(const MarcusPlayer *player)
    {
        return player ? player->error : "Player is unavailable.";
    }
    int marcus_open(MarcusPlayer *player, const char *movie, const char *resources, const char *directory)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!movie)
                return false;
            MarcusMovieInput input;
            input.Open(movie);
            if (input.Count() != 1)
            {
                error.message = "This ZIP contains several movies. Select one from the movie list.";
                return false;
            }
            if (!marcus_open_input(player, &input, 0, resources, directory))
            {
                error.message = player->error;
                return false;
            }
            return true;
        });
    }
    int marcus_reload(MarcusPlayer *player, const char *resources, const char *directory)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!resources || !directory) return false;
            KeepHistory history(*player);
            const auto scene = player->selected;
            const auto poses = player->poses;
            const auto ranges = player->frameRanges;
            const auto edits = player->edits;
            const auto nextScene = player->nextScene, nextObject = player->nextObject;
            const auto nextActor = player->nextActorId;
            if (player->timingInput)
            {
                MarcusMovieInput input;
                PrepareInput(input, player->timingInput);
                if (!marcus_open_input(player, &input, 0, resources, directory))
                { error.message = player->error; return false; }
            }
            else
            {
                if (!player->preview.OpenEmpty(resources, error)) return false;
                player->preview.SetSeekScheduleRate(mm_playback_fps(player->playbackRate, player->playbackModifier));
                auto lease = std::make_shared<MarcusMovieFile>(std::filesystem::path{});
                player->content = std::make_shared<MarcusContent>(lease, directory);
                player->resourcesReady = true; player->retailPrepared = false;
                player->timingResources = resources; player->timingContent = directory;
                player->selected = -1; player->asmRenderer.reset();
            }
            player->poses = poses; player->frameRanges = ranges; player->edits = edits;
            player->nextScene = std::max(nextScene, player->nextScene);
            player->nextObject = std::max(nextObject, player->nextObject);
            player->nextActorId = std::max(nextActor, player->nextActorId);
            if (!ApplyDefinitions(*player, error))
                return false;
            if (scene >= 0 && !marcus_select_scene(player, scene)) { error.message = player->error; return false; }
            return true;
        });
    }
    int marcus_can_undo(const MarcusPlayer *player) { return player && player->undo.stack.count != 0; }
    int marcus_modified(const MarcusPlayer *player) { return player && player->modified; }
    int marcus_undo(MarcusPlayer *player)
    {
        return Guard(player, [&](MM::Error &error) {
            const auto prior = CurrentSnapshot(*player);
            SnapshotHost host{*player, error, {}};
            const auto services = host.Services();
            const int restored = mm_movie_snapshot_undo(&player->undo.stack, &prior,
                                                        MarcusPlayer::UndoHistory::Release, &services);
            if (host.failure)
                std::rethrow_exception(host.failure);
            return restored != 0;
        });
    }
    int marcus_material_count(MarcusPlayer *player, const char *directory) { return ReadCatalogue(player, directory, MARCUS_ASSET_MATERIAL); }
    int marcus_material(const MarcusPlayer *player, int index, MarcusProp *material)
    {
        return CatalogueRow(player, MARCUS_ASSET_MATERIAL, index, material);
    }
    int marcus_text_material_preset(MarcusPlayer *player, unsigned long chunk, MarcusTextMaterial *material)
    {
        return Guard(player, [&](MM::Error &error) {
            MM::PreviewTextMaterial value;
            if (!material || !EnsureRetailContent(*player, error) || !player->preview.TextMaterial(-1, true, player->retailSource, chunk, value, error)) return false;
            *material = PublicMaterial(value); material->preset = 1; material->source = -1; material->chunk = chunk; return true;
        });
    }
    int marcus_prop_count(MarcusPlayer *player, const char *directory) { return ReadCatalogue(player, directory, MARCUS_ASSET_PROP); }
    int marcus_actor_count(MarcusPlayer *player, const char *directory) { return ReadCatalogue(player, directory, MARCUS_ASSET_ACTOR); }
    int marcus_font_count(MarcusPlayer *player, const char *directory) { return ReadCatalogue(player, directory, MARCUS_ASSET_FONT); }
    int marcus_prop(const MarcusPlayer *player, int index, MarcusProp *prop)
    {
        return CatalogueRow(player, MARCUS_ASSET_PROP, index, prop);
    }
    int marcus_actor(const MarcusPlayer *player, int index, MarcusProp *actor)
    {
        return CatalogueRow(player, MARCUS_ASSET_ACTOR, index, actor);
    }
    int marcus_font(const MarcusPlayer *player, int index, MarcusProp *font)
    {
        return CatalogueRow(player, MARCUS_ASSET_FONT, index, font);
    }
    int marcus_add_prop(MarcusPlayer *player, unsigned long chunk) { return InsertTemplate(player, chunk, false); }
    int marcus_add_actor(MarcusPlayer *player, unsigned long chunk) { return InsertTemplate(player, chunk, true); }
    MarcusObjectClipboard *marcus_copy_object(MarcusPlayer *player, int object)
    {
        std::unique_ptr<MarcusObjectClipboard> copy;
        Guard(player, [&](MM::Error &error) {
            MarcusObject selected;
            if (player->selected < 0 || !marcus_object(player, object, &selected))
            { error.message = "Select an object to copy."; return false; }
            const auto movie = player->content->movie.u8string();
            const auto templates = (std::filesystem::u8path(player->timingContent) / "tmpls.3cn").u8string();
            const auto &frame = player->preview.Info();
            const auto &edits = *player->edits;
            const MarcusArchiveActorCopy source{movie.c_str(), templates.c_str(), &selected,
                player->sceneInfo.Number(player->selected), frame.currentFrame, frame.firstFrame, frame.lastFrame,
                edits.members.get(), player->poses.get(), edits.texts.get(), edits.tracks.get()};
            copy = MarcusCopyObject(source);
            return bool(copy);
        });
        return copy.release();
    }
    void marcus_object_clipboard_destroy(MarcusObjectClipboard *clipboard) { delete clipboard; }
    int marcus_paste_object(MarcusPlayer *player, const MarcusObjectClipboard *clipboard)
    {
        int object = -1;
        Guard(player, [&](MM::Error &error) {
            if (!clipboard || player->selected < 0)
            { error.message = "Copy an object and open a destination scene first."; return false; }
            if (player->nextObject > 0xffffffffULL || player->nextActorId > std::numeric_limits<std::int32_t>::max())
            { error.message = "No object IDs are available."; return false; }
            if (!CancelPropPreviews(player, error) || !EnsureRetailContent(*player, error)) return false;
            MMMovieActorMembership member{};
            member.actor.scene = player->sceneInfo.Number(player->selected);
            member.actor.number = static_cast<MMU32>(player->nextObject);
            member.actor.actor_id = static_cast<MMI32>(player->nextActorId);
            if (!mm_movie_source_ids_take(&player->sourceIds, player->retailSource, &member.actor.source))
            { error.message = "No pasted actor source IDs are available."; return false; }
            const auto file = MarcusCreateEventFile();
            struct Sources
            {
                MarcusPlayer &player;
                MarcusMovieFile &file;
                std::exception_ptr failure;
                static int Assign(void *context, const char *name, MMI32 *id)
                {
                    auto &s = *static_cast<Sources *>(context);
                    try
                    {
                        const auto key = MM::Content::SourceKey(name);
                        if (key.empty()) return 0;
                        if (key == "3dmovie") { *id = s.player.retailSource; return 1; }
                        for (const auto &source : s.file.actorSources)
                            if (source.key == key) { *id = source.id; return 1; }
                        if (!mm_movie_source_ids_take(&s.player.sourceIds, s.player.retailSource, id)) return 0;
                        s.file.actorSources.push_back({*id, name, key});
                        return 1;
                    }
                    catch (...) { s.failure = std::current_exception(); return 0; }
                }
            } sources{*player, *file, {}};
            try
            {
                MarcusPreparePastedObject(*file, *clipboard, member, player->preview.Info().currentFrame,
                                          player->retailSource, &sources, Sources::Assign);
            }
            catch (...)
            {
                if (sources.failure) std::rethrow_exception(sources.failure);
                throw;
            }
            auto edits = std::make_shared<MarcusLiveEdits>(*player->edits);
            auto members = std::make_shared<MarcusLiveEdits::Actors>(*edits->members);
            members->AppendPaste(member, file);
            edits->members = members;
            edits->revision = player->nextEditRevision++;
            return CommitActorMembership(player, member.actor, std::move(edits), object, error);
        });
        return object;
    }
    int marcus_copy_to_camera(MarcusPlayer *player, const MarcusImage *work)
    {
        return Guard(player, [&](MM::Error &error) {
            const auto &info = player->preview.Info();
            const auto count = player->preview.SceneActorCount();
            if (player->selected < 0 || !count)
            { error.message = "This scene has no objects to transform."; return false; }
            if (!work || work->scene != player->selected || work->frame != info.currentFrame ||
                work->document != player->document || work->authored_camera || !work->projection.valid || work->projection.orthographic)
            { error.message = "Use the current perspective work view."; return false; }
            MarcusProjection camera;
            if (!marcus_camera_projection(player, info.currentCamera, &camera) || !camera.valid || camera.orthographic)
            { error.message = "This scene does not have a perspective movie camera."; return false; }
            if (!CancelPropPreviews(player, error)) return false;
            const MMSceneReframeCamera workCamera{work->projection.transform, work->projection.vertical_fov,
                                                  work->projection.aspect};
            const MMSceneReframeCamera fixedCamera{camera.transform, camera.vertical_fov, camera.aspect};
            MMSceneReframeTransform transform;
            MarcusCheckReframe(mm_scene_reframe_transform(&workCamera, &fixedCamera, &transform));
            const auto scene = player->sceneInfo.Number(player->selected);
            auto edits = std::make_shared<MarcusLiveEdits>(*player->edits);
            auto tracks = std::make_shared<MarcusEditedTracks>(*edits->tracks);
            auto poses = std::make_shared<MarcusEditedPoses>(*player->poses);
            for (MMU32 i = 0; i < count; ++i)
            {
                MMPreviewActorInfo actor{};
                if (!player->preview.ReadObjectState(static_cast<int>(i), actor))
                    MarcusCheckReframe(MM_SCENE_REFRAME_ACTOR);
                if (!actor.has_lifetime)
                    continue;
                const auto file = MarcusCreateEventFile();
                MarcusCheckReframe(player->preview.WriteReframedActor(i, transform, file->path.u8string()));
                if (!StageActorTrack(*player, *tracks, scene, actor.number, file, true, actor.last, error))
                    return false;
                if (!mm_movie_pose_journal_clear_shape(poses.get(), scene, actor.number))
                    throw std::bad_alloc();
            }
            edits->tracks = tracks;
            edits->revision = player->nextEditRevision++;
            if (!CommitActorEdits(*player, {0, MarcusPlayer::ActorEdit::SceneTracks}, std::move(edits), error,
                                  nullptr, std::move(poses)))
                return false;
            player->playback.Seek();
            return true;
        });
    }
    MarcusCaptionList *marcus_captions(MarcusPlayer *player)
    {
        std::unique_ptr<MarcusCaptionList, decltype(&marcus_captions_destroy)> result(nullptr, marcus_captions_destroy);
        Guard(player, [&](MM::Error &error) {
            if (player->selected < 0 || std::size_t(player->selected) >= player->sceneInfo.size())
            { error.message = "Open a scene before editing 2D text."; return false; }
            const auto &info = player->preview.Info();
            if (std::int64_t(info.lastFrame) - info.firstFrame >= std::numeric_limits<int>::max())
            { error.message = "The scene has too many frames for the 2D text editor."; return false; }
            if (!CancelPropPreviews(player, error)) return false;
            decltype(result) list(marcus_caption_catalog_create(player->document,
                player->sceneInfo.Number(player->selected), info.firstFrame, info.lastFrame, info.currentFrame),
                marcus_captions_destroy);
            if (!list) throw std::bad_alloc();
            const auto draft = mm_movie_scene_archive_journal_find(player->edits->captions.get(), list->scene);
            MarcusReadCaptions(CaptionPath(*player, list->scene, draft), draft ? draft->chunk : list->scene, player->preview, *list);
            result = std::move(list);
            return true;
        });
        return result.release();
    }
    static bool CurrentCaptions(const MarcusPlayer *player, const MarcusCaptionList *list)
    {
        return player && marcus_caption_catalog_current(list, player->document, &player->sceneInfo, player->selected);
    }
    int marcus_caption_font_count(MarcusPlayer *player, MarcusCaptionList *list)
    {
        if (!Guard(player, [&](MM::Error &) {
            if (!CurrentCaptions(player, list)) return false;
            MarcusReadCaptionFonts(*list, player->timingInput ? player->timingInput->fonts.get() : nullptr);
            return true;
        })) return 0;
        return list->font_count;
    }
    int marcus_caption_font_sample(MarcusPlayer *player, const MarcusCaptionList *list, int index, MarcusImage *image)
    {
        if (!image) return 0;
        *image = {};
        return Guard(player, [&](MM::Error &) {
            const auto *name = marcus_caption_font_name(list, index);
            if (!CurrentCaptions(player, list) || !name)
                return false;
            return player->playback.CaptionFontSample(name, *image);
        });
    }
    void marcus_caption_preview(MarcusPlayer *player, const MarcusCaptionList *list, int index)
    {
        if (!player) return;
        player->playback.ClearCaptionDraft();
        marcus_caption_target_set(&player->captionTarget, list, index, player->document, &player->sceneInfo,
                                  player->selected, 0);
    }
    int marcus_caption_draft(MarcusPlayer *player, const MarcusCaptionList *list, int index,
                             const MarcusCaptionOptions *options, const char *text)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!CurrentCaptions(player, list) || !marcus_caption_catalog_valid_edit(list, index, options, text, 0))
            {
                error.message = "Choose a valid 2D text box.";
                return false;
            }
            const auto prior = mm_movie_scene_archive_journal_find(player->edits->captions.get(), list->scene);
            MMPreviewOwnedCaption draft{};
            const std::unique_ptr<MMPreviewOwnedCaption, decltype(&mm_preview_owned_caption_dispose)>
                owner(&draft, mm_preview_owned_caption_dispose);
            MarcusDraftCaption(CaptionPath(*player, list->scene, prior), *list, index, *options, text, draft);
            if (!player->playback.CaptionDraft(draft, error))
                return false;
            marcus_caption_target_set(&player->captionTarget, list, index, player->document, &player->sceneInfo,
                                      player->selected, 1);
            return true;
        });
    }
    const MarcusCaptionStop *marcus_caption_positions(const MarcusPlayer *player, int *count, int *scroll)
    {
        *count = *scroll = 0;
        if (!player)
            return nullptr;
        return player->playback.CaptionPositions(*count, *scroll);
    }
    int marcus_caption_caret(MarcusPlayer *player, int offset)
    {
        return player && player->playback.CaptionCaret(offset);
    }
    int marcus_caption_at(const MarcusPlayer *player, const MarcusCaptionList *list, int x, int y)
    {
        if (!CurrentCaptions(player, list)) return -1;
        const auto *hide = marcus_caption_target_resolve(&player->captionTarget, player->document, player->selected, nullptr);
        return player->playback.CaptionAt(list, x, y, hide);
    }
    int marcus_edit_caption(MarcusPlayer *player, const MarcusCaptionList *list, int index,
                            const MarcusCaptionOptions *options, const char *text)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!CurrentCaptions(player, list))
            { error.message = "Reopen the 2D text editor for the current scene."; return false; }
            if (!marcus_caption_catalog_valid_edit(list, index, options, text, 1))
            { error.message = "Choose a valid 2D text box."; return false; }
            if (!CancelPropPreviews(player, error)) return false;
            const auto prior = mm_movie_scene_archive_journal_find(player->edits->captions.get(), list->scene);
            MMMovieSceneArchiveEdit draft{};
            draft.scene = list->scene;
            const auto file = MarcusWriteCaption(prior ? std::filesystem::path{} : StoredScenePath(*player, list->scene),
                                                 prior, draft.chunk, *list, index, options, text);
            if (!file) return true;
            if (!mm_movie_source_ids_take(&player->sourceIds, player->retailSource, &draft.source))
            { error.message = "No caption source IDs are available."; return false; }
            return CommitPresentationEdit(*player, draft, file, true, error);
        });
    }
    int marcus_costume_count(MarcusPlayer *player, int object)
    {
        int count = -1;
        Guard(player, [&](MM::Error &error) {
            std::vector<MM::PreviewCostume> values;
            if (!player->preview.ObjectCostumes(object, values, error)) return false;
            count = int(values.size()); return true;
        });
        return count;
    }
    int marcus_costume(MarcusPlayer *player, int object, int index, MarcusCostume *costume)
    {
        return Guard(player, [&](MM::Error &error) {
            std::vector<MM::PreviewCostume> values;
            if (!costume || !player->preview.ObjectCostumes(object, values, error) || index < 0 || std::size_t(index) >= values.size()) return false;
            const auto &c = values[index]; *costume = {c.bodySet, c.costume, c.selected, c.accessory}; return true;
        });
    }
    static int CostumePreview(MarcusPlayer *player, int object, int bodySet, const MarcusCostume *choices, int count,
        float yaw, float pitch, float zoom, int width, int height, MarcusImage *image)
    {
        if (!image) return 0;
        *image = {};
        return Guard(player, [&](MM::Error &error) {
            if (count < 0 || count > 512 || (count && !choices) || width < 64 || height < 64 || width > 1024 || height > 1024) return false;
            std::vector<MM::PreviewCostume> values;
            for (int i = 0; i < count; ++i) values.push_back({choices[i].body_set, choices[i].costume});
            MM::PreviewView view;
            view.width = width; view.height = height; view.yaw = yaw; view.pitch = pitch; view.zoom = zoom;
            if (!player->preview.RenderObjectCostumes(object, values, view, player->costumeImage, error, bodySet)) return false;
            image->width = int(player->costumeImage.width); image->height = int(player->costumeImage.height);
            image->pitch = image->width * 4; image->rgba = player->costumeImage.rgba.data();
            image->projection = CopyProjection(player->costumeImage.projection);
            std::copy(player->costumeImage.contentRect, player->costumeImage.contentRect + 4, image->content_rect);
            image->scene = player->selected; image->frame = player->preview.Info().currentFrame; image->document = player->document;
            return true;
        });
    }
    int marcus_costume_preview(MarcusPlayer *player, int object, const MarcusCostume *choices, int count,
        float yaw, float pitch, float zoom, int width, int height, MarcusImage *image)
    { return CostumePreview(player, object, -1, choices, count, yaw, pitch, zoom, width, height, image); }
    int marcus_costume_part_preview(MarcusPlayer *player, int object, int bodySet, const MarcusCostume *choices, int count,
        float yaw, float pitch, float zoom, int width, int height, MarcusImage *image)
    { return CostumePreview(player, object, bodySet, choices, count, yaw, pitch, zoom, width, height, image); }
    int marcus_set_costumes(MarcusPlayer *player, int object, const MarcusCostume *choices, int count)
    {
        return Guard(player, [&](MM::Error &error) {
            if (count < 0 || count > 512 || (count && !choices) || player->selected < 0) return false;
            MarcusObject selected;
            if (!marcus_object(player, object, &selected) || selected.text || !selected.visible)
            { error.message = "Select a visible actor or prop."; return false; }
            std::vector<MM::PreviewCostume> available, changes;
            if (!player->preview.ObjectCostumes(object, available, error)) return false;
            std::set<int> sets;
            for (int i = 0; i < count; ++i)
            {
                const auto &c = choices[i];
                const auto found = std::find_if(available.begin(), available.end(), [&](const auto &v) { return v.bodySet == c.body_set && v.costume == c.costume; });
                if (found == available.end() || !sets.insert(c.body_set).second)
                { error.message = "Choose one available costume per body part."; return false; }
                if (!found->selected) changes.push_back(*found);
            }
            if (changes.empty()) return true;
            if (!CancelPropPreviews(player, error)) return false;
            const auto actor = static_cast<MMU32>(selected.chunk);
            const auto scene = player->sceneInfo.Number(player->selected);
            const auto prior = mm_movie_track_journal_find(player->edits->tracks.get(), scene, actor);
            const bool withRoute = prior && prior->with_route;
            auto file = MarcusCreateEventFile();
            if (!player->preview.WriteObjectCostumes(object, changes, file->path.u8string(), error, withRoute))
                return false;
            return CommitActorTrack(*player, scene, actor, file, withRoute, static_cast<MMI32>(selected.last_frame), error);
        });
    }
    int marcus_object_action_count(MarcusPlayer *player, int object)
    {
        return Guard(player, [&](MM::Error &error) {
            return player->preview.ObjectActions(object, player->objectActions, error);
        }) ? static_cast<int>(player->objectActions.size()) : 0;
    }
    int marcus_object_action(const MarcusPlayer *player, int index, MarcusObjectAction *action)
    {
        if (!player || !action || index < 0 || std::size_t(index) >= player->objectActions.size()) return 0;
        const auto &entry = player->objectActions[index];
        Copy(action->name, entry.name);
        action->cels = static_cast<int>(entry.celCount);
        return 1;
    }
    int marcus_action_preview(MarcusPlayer *player, int object, int action, int cel, int clip,
        float yaw, float pitch, float zoom, int width, int height, MarcusImage *image)
    {
        if (!image) return 0;
        *image = {};
        return Guard(player, [&](MM::Error &error) {
            if (width < 64 || height < 64 || width > 1024 || height > 1024) return false;
            const auto frame = player->preview.Info().currentFrame;
            if (clip)
            {
                const auto key = std::make_tuple(player->document, player->selected, frame, object, action);
                if (player->actionPreviewKey != key) player->actionPreviewBounds = {};
                player->actionPreviewKey = key;
            }
            MM::PreviewView view;
            view.width = width; view.height = height; view.yaw = yaw; view.pitch = pitch; view.zoom = zoom;
            auto &rendered = player->costumeImage;
            if (!player->preview.RenderObjectAction(object, action, cel, view, rendered, error,
                clip ? &player->actionPreviewBounds : nullptr)) return false;
            image->width = int(rendered.width); image->height = int(rendered.height);
            image->pitch = image->width * 4; image->rgba = rendered.rgba.data();
            image->projection = CopyProjection(rendered.projection);
            image->scene = player->selected; image->frame = frame; image->document = player->document;
            return true;
        });
    }
    int marcus_edit_animation(MarcusPlayer *player, int object, const MMActorAnimation *edit)
    {
        static_assert(int(MARCUS_PATH_MAX_POINTS) == int(MM_ACTOR_ANIMATION_MAX_POINTS), "animation path point limit");
        return Guard(player, [&](MM::Error &error) {
            if (!edit) return false;
            MarcusObject selected;
            if (player->selected < 0 || !marcus_object(player, object, &selected) || !selected.visible)
            {
                error.message = "Select an on-stage object.";
                return false;
            }
            if (!CancelPropPreviews(player, error)) return false;
            const auto track = MarcusCreateEventFile();
            int lastActorFrame, lastEditedFrame;
            if (!player->preview.WriteObjectAnimationRequest(object, *edit, track->path.u8string(),
                                                            lastActorFrame, lastEditedFrame, error)) return false;
            const auto scene = player->sceneInfo.Number(player->selected);
            const auto actor = static_cast<MMU32>(selected.chunk);
            const auto &info = player->preview.Info();
            const MMMovieSceneRange range{scene, info.firstFrame,
                mm_actor_archive_animation_last(info.lastFrame, static_cast<MMI32>(selected.last_frame),
                                                lastActorFrame, lastEditedFrame)};
            if (!CommitActorTrack(*player, scene, actor, track, true, lastActorFrame, error,
                                  range.last == info.lastFrame ? nullptr : &range))
                return false;
            player->playback.Seek();
            return true;
        });
    }
    int marcus_add_text(MarcusPlayer *player, const char *text, unsigned long font, int shape)
    {
        if (!text || std::strlen(text) >= sizeof(MarcusText::text)) return -1;
        MarcusText options = {}; Copy(options.text, text); options.font = font; options.font_source = -1; options.shape = shape;
        return marcus_add_text_options(player, &options);
    }
    int marcus_add_text_options(MarcusPlayer *player, const MarcusText *options)
    {
        if (!options || !std::memchr(options->text, 0, sizeof(options->text))) return -1;
        const auto text = options->text; const auto font = options->font; const auto shape = options->shape;
        int result = -1;
        const bool ok = Guard(player, [&](MM::Error &error) {
            if (player->selected < 0) { error.message = "Create or open a scene before adding 3D text."; return false; }
            if (!EnsureRetailContent(*player, error)) return false;
            const auto &fonts = player->assets[MARCUS_ASSET_FONT];
            const auto directory = player->timingContent.c_str();
            if (!marcus_asset_catalog_matches(&fonts, directory) &&
                ReadCatalogue(player, directory, MARCUS_ASSET_FONT) < 0) { error.message = player->error; return false; }
            if (!marcus_asset_catalog_find(&fonts, font))
            { error.message = "The selected 3D font is unavailable."; return false; }
            MMPreviewLiveProp definition{};
            if (!mm_movie_source_ids_take(&player->sourceIds, player->retailSource, &definition.source))
            { error.message = "No text source IDs are available."; return false; }
            static_assert(MM_TEXT_NAME_UTF8_BYTES <= MM_MOVIE_ACTOR_NAME_BYTES,
                          "validated text must fit the insert journal");
            const auto name = MarcusPrepareTextName(text);
            const auto file = MarcusCreateTextTemplate(name, static_cast<MMU32>(font), player->retailSource, shape);
            const bool styled = options->appearance.enabled != 0;
            if (styled && !WriteMaterial(player, -1, options->appearance, *file, error)) return false;
            return InsertObject(player, definition, name.utf8, result, error, file, styled ? &name : nullptr);
        });
        return ok ? result : -1;
    }
    int marcus_text(MarcusPlayer *player, int object, MarcusText *text)
    {
        return Guard(player, [&](MM::Error &error) {
            MM::PreviewObjectText value;
            if (!text || !player->preview.ObjectText(object, value, error)) return false;
            *text = {}; Copy(text->text, value.text);
            text->font = value.font; text->font_source = value.fontSource == player->retailSource ? -1 : value.fontSource;
            text->shape = value.shape;
            MM::PreviewTextMaterial material;
            if (!player->preview.TextMaterial(object, false, 0, 0, material, error)) return false;
            text->appearance = PublicMaterial(material); return true;
        });
    }
    int marcus_set_text(MarcusPlayer *player, int index, const MarcusText *text)
    {
        return Guard(player, [&](MM::Error &error) {
            MarcusObject object = {}; MM::PreviewObjectText before;
            if (!text || !std::memchr(text->text, 0, sizeof(text->text)) || !marcus_object(player, index, &object) ||
                !player->preview.ObjectText(index, before, error)) return false;
            const auto name = MarcusPrepareTextName(text->text);
            if (text->shape < 0 || text->shape >= MM_TEXT_SHAPE_COUNT)
            { error.message = "Choose a valid 3D text shape."; return false; }
            const auto source = text->font_source == -1 ? player->retailSource : text->font_source;
            const bool fontInRange = text->font <= std::numeric_limits<MMU32>::max();
            if (source < std::numeric_limits<MMI32>::min() || source > std::numeric_limits<MMI32>::max() ||
                (!fontInRange && source != player->retailSource))
            { error.message = "Choose an original 3D font or keep this text's current font."; return false; }
            if (!fontInRange)
            { error.message = "The selected 3D font is unavailable."; return false; }
            const auto fontSource = static_cast<MMI32>(source);
            const MMMovieTextDescription currentText{before.text.data(), before.text.size(), before.fontSource,
                                                     before.shape, before.font};
            const MMMovieTextDescription requestedText{name.utf8, std::strlen(name.utf8), fontSource, text->shape,
                                                       static_cast<MMU32>(text->font)};
            const auto fontChange = mm_movie_text_font_change(&currentText, &requestedText, player->retailSource);
            if (fontChange == MM_MOVIE_TEXT_UNAVAILABLE_FONT)
            { error.message = "Choose an original 3D font or keep this text's current font."; return false; }
            if (fontChange == MM_MOVIE_TEXT_RETAIL_FONT)
            {
                if (!EnsureRetailContent(*player, error)) return false;
                const auto &fonts = player->assets[MARCUS_ASSET_FONT];
                const auto directory = player->timingContent.c_str();
                if (!marcus_asset_catalog_matches(&fonts, directory) &&
                    ReadCatalogue(player, directory, MARCUS_ASSET_FONT) < 0) { error.message = player->error; return false; }
                if (!marcus_asset_catalog_find(&fonts, text->font))
                { error.message = "The selected 3D font is unavailable."; return false; }
            }
            if (!ValidMaterial(text->appearance, error)) return false;
            MM::PreviewTextMaterial current;
            if (!player->preview.TextMaterial(index, false, 0, 0, current, error)) return false;
            const auto currentMaterial = CoreMaterial(current);
            const bool styled = text->appearance.enabled != 0;
            const auto requestedMaterial = styled ? CoreMaterial(NativeMaterial(text->appearance)) : MMMaterialAppearance{};
            MMMovieActorTextEdit change{};
            change.scene = player->sceneInfo.Number(player->selected);
            change.actor = static_cast<MMU32>(object.chunk);
            const auto previousText = mm_movie_text_journal_find(player->edits->texts.get(), change.scene, change.actor);
            const auto flags = mm_movie_text_change(&currentText, &requestedText, &currentMaterial,
                styled ? &requestedMaterial : nullptr, styled && text->appearance.preset, previousText);
            if (!(flags & MM_MOVIE_TEXT_CHANGED)) return true;
            if (!CancelPropPreviews(player, error)) return false;
            if (!mm_movie_source_ids_take(&player->sourceIds, player->retailSource, &change.source))
            { error.message = "No text source IDs are available."; return false; }
            change.name = name;
            change.retail_font = fontSource == player->retailSource;
            change.custom_material = (flags & MM_MOVIE_TEXT_WRITE_MATERIAL) != 0;
            const auto file = MarcusCreateTextTemplate(name, requestedText.font, fontSource, text->shape);
            if (change.custom_material)
            {
                const auto appearance = text->appearance.enabled ? text->appearance : PublicMaterial(current);
                if (!WriteMaterial(player, index, appearance, *file, error)) return false;
            }
            auto edits = std::make_shared<MarcusLiveEdits>(*player->edits);
            auto texts = std::make_shared<MarcusLiveEdits::Texts>(*edits->texts);
            texts->Set(change, file);
            edits->texts = texts; edits->revision = player->nextEditRevision++;
            return CommitActorEdits(*player, {change.actor, MarcusPlayer::ActorEdit::Appearance}, std::move(edits), error);
        });
    }
    unsigned long marcus_document(const MarcusPlayer *player) { return player ? player->document : 0; }
    int marcus_object_shape(MarcusPlayer *player, int object, MarcusObjectShape *shape, float left[9], float right[9])
    {
        return Guard(player, [&](MM::Error &error) {
            MM::PreviewObjectShape value;
            if (!shape || !player->preview.ObjectShape(object, value, left, right, error)) return false;
            std::copy(value.rotation, value.rotation+9, shape->rotation);
            std::copy(value.scale, value.scale+3, shape->scale);
            return true;
        });
    }
    int marcus_preview_object_shape(MarcusPlayer *player, int object, const MarcusObjectShape *shape)
    {
        return Guard(player, [&](MM::Error &error) {
            return PlacementHost{*player, error, {}, {}, {}}.Shape(object, shape, false);
        });
    }
    int marcus_set_object_shape(MarcusPlayer *player, int object, const MarcusObjectShape *shape)
    {
        return Guard(player, [&](MM::Error &error) {
            return PlacementHost{*player, error, {}, {}, {}}.Shape(object, shape, true);
        });
    }
    int marcus_preview_object_position(MarcusPlayer *player, int object, float x, float y, float z)
    {
        return Guard(player, [&](MM::Error &error) {
            const float requested[3] = {x, y, z};
            return PlacementHost{*player, error, {}, {}, {}}.Position(object, requested, false);
        });
    }
    int marcus_move_object(MarcusPlayer *player, int object, float x, float y, float z)
    {
        return Guard(player, [&](MM::Error &error) {
            const float requested[3] = {x, y, z};
            return PlacementHost{*player, error, {}, {}, {}}.Position(object, requested, true);
        });
    }
    // Retain the narrower prop-only C API for existing callers.
    int marcus_preview_prop_position(MarcusPlayer *player, int object, float x, float y, float z)
    {
        return Guard(player, [&](MM::Error &error) {
            MarcusObject prop;
            if (!marcus_object(player, object, &prop) || !prop.prop || prop.text)
            { error.message = "Select a visible prop to move."; return false; }
            if (!marcus_preview_object_position(player, object, x, y, z))
            { error.message = player->error; return false; }
            return true;
        });
    }
    int marcus_move_prop(MarcusPlayer *player, int object, float x, float y, float z)
    {
        return Guard(player, [&](MM::Error &error) {
            MarcusObject prop;
            if (!marcus_object(player, object, &prop) || !prop.prop || prop.text)
            { error.message = "Select a visible prop to move."; return false; }
            if (!marcus_move_object(player, object, x, y, z))
            { error.message = player->error; return false; }
            return true;
        });
    }
    int marcus_set_scene_camera(MarcusPlayer *player, unsigned long camera)
    {
        return Guard(player, [&](MM::Error &error) {
            struct Host
            {
                MarcusPlayer &movie;
                MM::Error &error;
                std::shared_ptr<MarcusLiveEdits> edits;
                std::optional<EditHistory> history;
                std::exception_ptr failure;
            } host{*player, error, {}, {}, {}};
            const MMSceneCameraJournalServices services{
                &host,
                [](void *p, MMI32 *first, MMI32 *frame, MMU32 *count) {
                    const auto &info = static_cast<Host *>(p)->movie.preview.Info();
                    *first = info.firstFrame;
                    *frame = info.currentFrame;
                    *count = info.cameraCount;
                },
                [](void *p, MMI32 key, MMU32 camera) -> int {
                    auto &h = *static_cast<Host *>(p);
                    try
                    {
                        auto &movie = h.movie;
                        h.edits = std::make_shared<MarcusLiveEdits>(*movie.edits);
                        auto cameras = std::make_shared<MarcusLiveEdits::Cameras>(*h.edits->cameras);
                        cameras->Set({movie.sceneInfo.Number(movie.selected), key, camera});
                        h.edits->cameras = std::move(cameras);
                        h.history.emplace(movie);
                        return 1;
                    }
                    catch (...) { h.failure = std::current_exception(); return 0; }
                },
                [](void *p) -> int {
                    auto &h = *static_cast<Host *>(p);
                    try { return ApplyCameras(h.movie, h.movie.selected, *h.edits->cameras, h.error); }
                    catch (...) { h.failure = std::current_exception(); return 0; }
                },
                [](void *p) {
                    auto &h = *static_cast<Host *>(p);
                    auto &movie = h.movie;
                    h.edits->revision = movie.nextEditRevision++;
                    movie.edits = std::move(h.edits);
                    movie.playback.InvalidateMovieFrame();
                    ++movie.document;
                    h.history->Commit();
                }};
            const int status = mm_scene_camera_journal(player->selected, camera, &services);
            if (host.failure)
                std::rethrow_exception(host.failure);
            if (status == MM_SCENE_CAMERA_INVALID)
                error.message = "Camera angle is out of range.";
            return status == 1;
        });
    }
    int marcus_add_frame(MarcusPlayer *player, int direction)
    {
        return Guard(player, [&](MM::Error &error) {
            RangeEditHost host{*player, error};
            auto services = host.Services();
            const int result = mm_movie_scene_extend(direction, &services);
            if (host.failure)
                std::rethrow_exception(host.failure);
            if (result == MM_MOVIE_RANGE_DIRECTION)
                error.message = "Choose the beginning or end of a scene to add a frame.";
            else if (result == MM_MOVIE_RANGE_BOUNDARY)
                error.message = "A frame can only be added at a valid scene boundary.";
            return result == 1;
        });
    }
    int marcus_camera_projection(MarcusPlayer *player, unsigned long camera, MarcusProjection *projection)
    {
        if (projection) *projection = {};
        return Guard(player, [&](MM::Error &error) {
            if (!projection || player->selected < 0) return false;
            MM::PreviewProjection value;
            if (!player->preview.CameraProjection(camera, value, error)) return false;
            *projection = CopyProjection(value);
            return true;
        });
    }
    int marcus_camera_thumbnail(MarcusPlayer *player, unsigned long camera, MarcusImage *image)
    {
        if (image) *image = {};
        return Guard(player, [&](MM::Error &error) {
            if (!image || player->selected < 0 || camera >= player->preview.Info().cameraCount) return false;
            const auto previous = player->preview.Info().currentCamera;
            struct Restore
            {
                MM::Preview &preview;
                std::uint32_t camera;
                ~Restore() { MM::Error ignored; preview.SetCamera(camera, ignored, true); }
            } restore{player->preview, previous};
            if (!player->preview.SetCamera(camera, error, true)) return false;
            MMPreviewView view = {};
            view.width = 160; view.height = 120;
            view.zoom = 1; view.vertical_fov = 45;
            view.authored = true;
            view.output_resolution = true;
            view.object = -1;
            auto &thumbnail = player->cameraThumbnail;
            if (!player->preview.RenderFrame(view, thumbnail, error) ||
                !player->playback.Composite(true, thumbnail.image, error)) return false;
            image->width = thumbnail.image.width;
            image->height = thumbnail.image.height;
            image->pitch = image->width * 4;
            image->rgba = thumbnail.image.rgba;
            image->scene_camera = CopyProjection(thumbnail.image.scene_camera);
            image->scene = player->selected;
            image->frame = player->preview.Info().currentFrame;
            return true;
        });
    }
    int marcus_background_count(MarcusPlayer *player, const char *directory)
    {
        return ReadCatalogue(player, directory, MARCUS_ASSET_BACKGROUND);
    }
    int marcus_background(const MarcusPlayer *player, int index, MarcusBackground *background)
    {
        return CatalogueRow(player, MARCUS_ASSET_BACKGROUND, index, background);
    }
    int marcus_add_scene(MarcusPlayer *player, unsigned long background, const char *resources, const char *directory)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!resources || !directory) return false;
            const auto &backgrounds = player->assets[MARCUS_ASSET_BACKGROUND];
            if (!marcus_asset_catalog_matches(&backgrounds, directory) &&
                marcus_background_count(player, directory) < 0) { error.message = player->error; return false; }
            if (!marcus_asset_catalog_find(&backgrounds, background))
            { error.message = "The selected background is unavailable."; return false; }
            if (!player->resourcesReady) { player->timingResources = resources; player->timingContent = directory; }
            if (!EnsureRetailContent(*player, error)) return false;
            if (player->nextScene > 0xffffffffULL) { error.message = "No scene IDs are available."; return false; }
            auto edits = std::make_shared<MarcusLiveEdits>(*player->edits);
            auto scenes = std::make_shared<MarcusLiveEdits::Scenes>(*edits->scenes);
            scenes->Append(player->baseSceneOrder,
                           {static_cast<MMU32>(player->nextScene++), static_cast<MMU32>(background), player->retailSource});
            edits->scenes = scenes; edits->revision = player->nextEditRevision++;
            return ApplySceneEdit(*player, std::move(edits), static_cast<MMI32>(player->sceneInfo.size()), 1, false, false,
                                  error);
        });
    }
    int marcus_open_input(MarcusPlayer *player, MarcusMovieInput *input, int index, const char *resources,
                          const char *directory)
    {
        if (player)
            player->playback.Stop();
        return Guard(player, [&](MM::Error &error) {
            if (!input || !resources || !directory)
                return false;
            auto materialized = input->Materialize(index);
            auto content = player->snapshotWorker ? nullptr : std::make_shared<MarcusContent>(materialized, directory);
            const auto document = (content ? content->movie : materialized->path).u8string();
            MarcusSceneOrder baseSceneOrder;
            MarcusScenes sceneInfo, baseSceneInfo;
            ActorNames baseNames, names;
            struct MovieOpen : MarcusMovieOpen
            {
                MovieOpen() { marcus_movie_open_init(this); }
                ~MovieOpen() { marcus_movie_open_dispose(this); }
                MovieOpen(const MovieOpen &) = delete;
                MovieOpen &operator=(const MovieOpen &) = delete;
            } movie;
            MarcusSourceRegistry sourceIds;
            if (player->internalOpenDepth)
                mm_movie_source_ids_limit(&sourceIds, player->sourceIds.next);
            std::shared_ptr<MarcusStoryboards> loadedBoards;
            // Stage the authored metadata before transferring the reader to Preview.
            auto prepare = [&](MMArchiveReader *reader, MM::Error &prepareError) {
                const auto openError = MarcusReadMovieOpen(movie, reader, baseSceneOrder, sceneInfo, sourceIds, baseNames);
                if (openError) { prepareError.message = openError; return false; }
                baseSceneInfo = sceneInfo;
                if (!marcus_actor_names_copy(&names, &baseNames))
                    throw std::bad_alloc();
                loadedBoards = std::make_shared<MarcusStoryboards>();
                if (player->snapshotWorker)
                    return true;
                const auto sources = marcus_movie_open_sources(&movie);
                for (MMU32 i = 0; i < movie.source_count; ++i)
                    content->PrepareSource(std::string(sources[i].name, sources[i].name_bytes));
                struct BoardLoad
                {
                    MarcusStoryboards &boards;
                    MMMovieSourceIds &ids;
                    MMI32 retail;
                    const char *resources, *directory;
                    MM::Error &error;
                    std::exception_ptr failure;
                } load{*loadedBoards, sourceIds, movie.retail_source, resources, directory, prepareError, {}};
                const auto boardStatus = marcus_board_read_archive(reader,
                    [](void *p, MMU32 scene, const MarcusBoardWire *board) -> int {
                        auto &load = *static_cast<BoardLoad *>(p);
                        try
                        {
                            MMI32 source;
                            if (!mm_movie_source_ids_take(&load.ids, load.retail, &source))
                            { load.error.message = "No background source IDs are available."; return 0; }
                            // Regenerate from the editable planes to repair older palettes.
                            const auto resource = MarcusBoardContent(*board, load.resources, load.directory);
                            load.boards.Set(scene, source, resource, *board);
                            return 1;
                        }
                        catch (...) { load.failure = std::current_exception(); return 0; }
                    }, &load);
                if (load.failure)
                    std::rethrow_exception(load.failure);
                if (boardStatus != MARCUS_BOARD_WIRE_OK)
                {
                    if (boardStatus != MARCUS_BOARD_READ_STOPPED || prepareError.message.empty())
                        prepareError.message = MarcusBoardReadError(boardStatus);
                    return false;
                }
                return true;
            };
            if (!player->preview.OpenPrepared(document, resources, error, player->preserveEditFraming, &prepare,
                    [](void *p, MMArchiveReader *reader, MM::Error &e) {
                        return (*static_cast<decltype(prepare) *>(p))(reader, e);
                    }))
                return false;
            const auto sources = marcus_movie_open_sources(&movie);
            player->ResetTimingJob();
            player->timingInput = std::move(materialized);
            player->playback.SetFonts(player->timingInput->fonts);
            player->timingResources = resources;
            player->timingContent = directory;
            ++player->document;
            if (!player->preserveEditFraming) player->playback.ResetMix();
            player->asmRenderer.reset();
            player->content = std::move(content);
            player->selected = -1;
            player->sceneInfo.clear();
            player->baseSceneOrder.Clear();
            player->objects.clear();
            mm_movie_placement_clear(&player->placementDrafts);
            player->poses = std::make_shared<MarcusEditedPoses>();
            player->frameRanges = std::make_shared<MarcusPlayer::FrameRanges>();
            auto initialEdits = std::make_shared<MarcusLiveEdits>();
            initialEdits->storyboards = loadedBoards;
            player->edits = initialEdits;
            mm_movie_source_ids_swap(&player->sourceIds, &sourceIds);
            player->asmBoardFile.reset();
            player->materializedEdits.reset();
            player->nextScene = movie.ids.scene_exhausted ? std::uint64_t{1} << 32 : movie.ids.next_scene;
            player->nextObject = movie.ids.actor_chunk_exhausted ? std::uint64_t{1} << 32 : movie.ids.next_actor_chunk;
            player->nextActorId = movie.ids.next_actor_id;
            player->resourcesReady = true;
            player->retailPrepared = movie.retail_prepared != 0;
            player->retailSource = movie.retail_source;
            player->materializedFrameRanges.reset();
            player->materializedPoses.reset();
            player->materializedFile.reset();
            player->animations.clear();
            player->names.Clear();
            player->soundSheet.Clear();
            player->preview.SetSeekScheduleRate(mm_playback_fps(player->playbackRate, player->playbackModifier));
            player->waveforms.Clear();
            mm_preview_owned_frame_clear(&player->frame);
            mm_preview_owned_frame_clear(&player->cameraThumbnail);
            player->playback.ForgetMovieFrame();
            if (!player->preserveEditFraming) player->inspectionMatched = false;
            for (MMU32 i = 0; player->content && i < movie.source_count; ++i)
                for (const auto &path : player->content->files.Files(std::string(sources[i].name, sources[i].name_bytes), ".3cn"))
                {
                    if (!player->preview.AddContent(sources[i].id, path.u8string(), error))
                        return false;
                }
            player->sceneInfo.swap(sceneInfo);
            player->baseSceneInfo.swap(baseSceneInfo);
            player->baseSceneOrder.Swap(baseSceneOrder);
            marcus_actor_names_swap(&player->names, &names);
            marcus_actor_names_swap(&player->baseNames, &baseNames);
            if (player->snapshotWorker)
                return true;
            LiveDocumentHost host{*player, error, {}};
            const auto services = host.Services();
            if (!host.Result(marcus_live_document_mount_boards(player->edits->storyboards.get(), &services)))
                return false;
            unsigned flags = MM_MOVIE_SCENE_INITIAL;
            if (player->preserveEditFraming) flags |= MM_MOVIE_SCENE_KEEP_FRAMING;
            if (!SceneCursorHost{*player, error, {}}.Select(0, flags))
                return false;
            if (!player->internalOpenDepth)
            {
                mm_movie_snapshot_clear(&player->undo.stack, MarcusPlayer::UndoHistory::Release);
                player->modified = false;
            }
            return true;
        });
    }
    int marcus_scene(const MarcusPlayer *player, int index, MarcusScene *scene)
    {
        if (!player || !scene || index < 0 || static_cast<std::size_t>(index) >= player->sceneInfo.size())
            return 0;
        *scene = player->sceneInfo[index];
        return 1;
    }
    MarcusFramePreviews *marcus_frame_previews_create(MarcusPlayer *player)
    {
        MarcusFramePreviews *result = nullptr;
        Guard(player, [&](MM::Error &) {
            if (player->selected < 0) return false;
            result = CreateFramePreviews(*player, false);
            return true;
        });
        return result;
    }
    MarcusFramePreviews *marcus_camera_previews_create(MarcusPlayer *player)
    {
        MarcusFramePreviews *result = nullptr;
        Guard(player, [&](MM::Error &) {
            if (player->selected < 0) return false;
            result = CreateFramePreviews(*player, true);
            return true;
        });
        return result;
    }
    int marcus_scene_thumbnail(MarcusPlayer *player, int index, MarcusImage *image)
    {
        if (!image)
            return 0;
        *image = {};
        return Guard(player, [&](MM::Error &error) {
            if (index < 0 || static_cast<std::size_t>(index) >= player->sceneInfo.size())
                return false;
            if (!marcus_scene_rows_saved_thumbnail(&player->sceneInfo, &player->baseSceneInfo, index,
                    player->poses.get(), player->edits->tracks.get(), player->edits->members.get(),
                    player->edits->cameras.get()))
                return true;
            if (!player->preview.ReadSceneThumbnail(player->sceneInfo.Id(index), player->thumbnail, error))
                return false;
            image->width = player->thumbnail.width;
            image->height = player->thumbnail.height;
            image->pitch = image->width * 4;
            image->rgba = player->thumbnail.rgba.empty() ? nullptr : player->thumbnail.rgba.data();
            return true;
        });
    }
    int marcus_select_scene(MarcusPlayer *player, int index)
    {
        return SelectScene(player, index, false);
    }
    int marcus_select_scene_keep_view(MarcusPlayer *player, int index)
    {
        return SelectScene(player, index, true);
    }
    int marcus_info(const MarcusPlayer *player, MarcusInfo *info)
    {
        if (!player || !info || player->selected < 0)
            return 0;
        const auto &source = player->preview.Info();
        info->scene = player->selected;
        info->scene_count = static_cast<int>(player->sceneInfo.size());
        info->object_count = static_cast<int>(player->objects.size());
        info->first_frame = source.firstFrame;
        info->last_frame = source.lastFrame;
        info->frame = source.currentFrame;
        info->camera = source.currentCamera;
        info->camera_count = source.cameraCount;
        info->sound_count = static_cast<int>(player->soundSheet.model.cue_count);
        info->sound_track_count = static_cast<int>(player->soundSheet.model.track_count);
        return 1;
    }
    int marcus_movie_time_async(MarcusPlayer *player, MarcusMovieTime *time)
    {
        if (time)
            *time = {};
        if (!player || !time || player->selected < 0)
            return -1;
        try
        {
            if (mm_movie_sound_schedule_size(player->preview.SeekSchedule()) == player->sceneInfo.size())
                return marcus_movie_time(player, time) ? 1 : -1;
            if (player->timingFailed)
                return -1;
            if (!player->timingJob)
            {
                player->timingJob = std::make_unique<MarcusTimingJob>(player->timingInput, player->content,
                    player->timingResources, player->preview, player->sourceIds, *player->SceneOrder(), player->edits,
                    player->frameRanges, player->playbackRate, player->playbackModifier);
                return 0;
            }
            std::unique_ptr<MarcusSoundTimeline> timeline;
            std::string failure;
            if (!player->timingJob->Take(timeline, failure))
                return 0;
            player->timingJob.reset();
            if (!timeline)
            {
                player->timingFailed = true;
                Copy(player->error, failure.empty() ? "Invalid movie timing output." : failure);
                return -1;
            }
            if (!timeline->Reframe(*player->SceneOrder(), *player->frameRanges))
                throw std::runtime_error("Invalid live frame ranges.");
            if (timeline->Size() > mm_movie_sound_schedule_size(player->preview.SeekSchedule()))
                player->preview.InstallSeekSchedule(timeline->Release());
            if (mm_movie_sound_schedule_size(player->preview.SeekSchedule()) < player->SceneOrder()->count)
                return 0;
            MM::Error error;
            if (!ReadSoundSheet(player, player->selected, error))
                throw std::runtime_error(error.message);
            return marcus_movie_time(player, time) ? 1 : -1;
        }
        catch (const std::exception &error)
        {
            player->timingJob.reset();
            player->timingFailed = true;
            Copy(player->error, error.what());
            return -1;
        }
    }
    int marcus_movie_time(MarcusPlayer *player, MarcusMovieTime *time)
    {
        if (time)
            *time = {};
        return Guard(player, [&](MM::Error &error) {
            if (!time || player->selected < 0 ||
                !ReadSoundTimeline(player, static_cast<int>(player->sceneInfo.size()) - 1, error))
                return false;
            mm_movie_sound_schedule_movie_time(player->preview.SeekSchedule(), player->selected,
                player->preview.Info().currentFrame, player->playback.FrameSeconds(), player->playback.Cursor().finished,
                &time->duration_seconds, &time->position_seconds);
            return true;
        });
    }
    int marcus_scene_time(MarcusPlayer *player, int index, MarcusSceneTime *time)
    {
        if (time)
            *time = {};
        return Guard(player, [&](MM::Error &error) {
            if (!time || player->selected < 0 || index < 0 ||
                static_cast<std::size_t>(index) >= player->sceneInfo.size() || !ReadSoundTimeline(player, index, error))
                return false;
            mm_movie_sound_schedule_scene_time(player->preview.SeekSchedule(), index, &time->start_seconds, &time->end_seconds);
            return true;
        });
    }
    int marcus_seek_time(MarcusPlayer *player, double seconds)
    {
        return Guard(player, [&](MM::Error &error) {
            if (player->selected < 0 || !std::isfinite(seconds) ||
                !ReadSoundTimeline(player, static_cast<int>(player->sceneInfo.size()) - 1, error))
                return false;
            MMMovieSoundPosition position;
            if (!mm_movie_sound_schedule_locate(player->preview.SeekSchedule(), seconds, &position))
                return false;
            const auto index = static_cast<int>(position.scene);
            if ((index != player->selected && !SelectScene(player, index, true)) || !marcus_seek(player, position.frame))
            {
                error.message = player->error;
                return false;
            }
            player->playback.Cursor().finished = position.finished;
            return true;
        });
    }
    int marcus_sound_track(const MarcusPlayer *player, int index, MarcusSoundTrack *track)
    {
        if (!player || player->selected < 0 || !marcus_sound_sheet_track(&player->soundSheet, index, track))
            return 0;
        player->playback.TrackMix(track->actor_sound != 0, track->actor_id, track->style,
                                  track->muted, track->solo, track->audible);
        return 1;
    }
    int marcus_set_sound_track_mix(MarcusPlayer *player, int index, int muted, int solo)
    {
        return Guard(player, [&](MM::Error &error) {
            MarcusSoundTrack track;
            if ((muted != 0 && muted != 1) || (solo != 0 && solo != 1) ||
                !marcus_sound_track(player, index, &track))
            {
                error.message = "Choose a valid sound layer and mute/solo state.";
                return false;
            }
            player->playback.SetTrackMix(track.actor_sound != 0, track.actor_id, track.style, muted != 0, solo != 0);
            return true;
        });
    }
    void marcus_reset_sound_mix(MarcusPlayer *player)
    {
        if (player)
            player->playback.ResetMix();
    }
    int marcus_sound_mix_active(const MarcusPlayer *player)
    {
        return player && player->playback.MixActive();
    }
    int marcus_sound(const MarcusPlayer *player, int index, MarcusSound *sound)
    {
        return player && player->selected >= 0 && marcus_sound_sheet_sound(&player->soundSheet, index, sound);
    }
    int marcus_add_sound(MarcusPlayer *player, const char *path, const MarcusSoundOptions *options)
    {
        int result = -1;
        Guard(player, [&](MM::Error &error) {
            if (!path || !*path || !options || !SoundChange(player, -1, path, *options, false, error)) return false;
            result = marcus_sound_sheet_last(&player->soundSheet, options->frame, options->style);
            return true;
        });
        return result;
    }
    int marcus_set_sound(MarcusPlayer *player, int index, const MarcusSoundOptions *options)
    {
        return Guard(player, [&](MM::Error &error) { return options && SoundChange(player, index, nullptr, *options, false, error); });
    }
    int marcus_sound_asset_count(MarcusPlayer *player)
    {
        return Guard(player, [&](MM::Error &) {
            MarcusLoadSoundCatalog(player->soundAssets, player->timingContent.c_str());
            return true;
        }) ? player->soundAssets.count : -1;
    }
    int marcus_sound_asset(const MarcusPlayer *player, int index, MarcusSoundAsset *out)
    {
        const auto asset = player ? marcus_sound_catalog_asset(&player->soundAssets, index) : nullptr;
        if (!out || !asset) return 0;
        *out = *asset; return 1;
    }
    int marcus_add_sound_asset(MarcusPlayer *player, int index, const MarcusSoundOptions *options)
    {
        int result = -1;
        Guard(player, [&](MM::Error &error) {
            MarcusLoadSoundCatalog(player->soundAssets, player->timingContent.c_str());
            const auto asset = marcus_sound_catalog_asset(&player->soundAssets, index);
            if (!options || !asset || !SoundChange(player, -1, nullptr, *options, false, error, asset)) return false;
            result = marcus_sound_sheet_last(&player->soundSheet, options->frame, options->style);
            return true;
        });
        return result;
    }
    int marcus_audition_sound_asset(MarcusPlayer *player, int index, long volume)
    {
        return Guard(player, [&](MM::Error &error) {
            MMPreviewCue cue;
            if (volume < 0 || volume > 65536 || !SoundAssetCue(player, index, cue, error)) return false;
            cue.volume = static_cast<MMI32>(volume);
            return player->playback.Audition(cue, error);
        });
    }
    int marcus_sound_asset_waveform(MarcusPlayer *player, int index, int count, MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
    {
        return Guard(player, [&](MM::Error &error) {
            MMPreviewCue cue;
            if (!columns || !info || count < 1 || count > 4096 || !SoundAssetCue(player, index, cue, error)) return false;
            player->waveforms.ReadAsset(player->preview, cue, count, columns, *info);
            return true;
        });
    }
    int marcus_remove_sound(MarcusPlayer *player, int index)
    {
        return Guard(player, [&](MM::Error &error) {
            const auto row = player->soundSheet.Cue(index);
            if (!row) return false;
            const auto &cue = row->source;
            MarcusSoundOptions options = {cue.frame, cue.volume, cue.style,
                (cue.flags & MM_TIMING_LOOP) != 0, (cue.flags & MM_TIMING_QUEUE) != 0};
            return SoundChange(player, index, nullptr, options, true, error);
        });
    }
    int marcus_audition_sound(MarcusPlayer *player, int index, long volume)
    {
        return Guard(player, [&](MM::Error &error) {
            const auto row = player->soundSheet.Cue(index);
            if (!row || volume < 0 || volume > 65536) return false;
            auto cue = mm_preview_timing_native_cue(&row->source);
            cue.volume = static_cast<MMI32>(volume);
            return player->playback.Audition(cue, error);
        });
    }
    int marcus_audition_sound_file(MarcusPlayer *player, const char *path, int style, long volume)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!path || volume < 0 || volume > 65536) return false;
            auto file = MarcusPrepareSound(path, style);
            MMI32 source;
            if (!mm_movie_source_ids_take(&player->sourceIds, player->retailSource, &source))
            { error.message = "No sound source IDs are available."; return false; }
            if (!MountGeneratedSource(*player, source, file, error)) return false;
            MMPreviewCue cue{};
            cue.source = source;
            cue.type = MM_SOUND_TYPE;
            cue.volume = static_cast<MMI32>(volume);
            cue.style = style;
            cue.motion_cel = -1;
            return player->playback.Audition(cue, error);
        });
    }
    void marcus_stop_sound_preview(MarcusPlayer *player) { if (player) player->playback.Stop(); }
    int marcus_sound_preview_playing(const MarcusPlayer *player) { return player && player->playback.Auditioning(); }
    int marcus_sound_waveform(MarcusPlayer *player, int index, double first, double step, int count,
                              MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
    {
        return Guard(player, [&](MM::Error &error) {
            const auto row = player->soundSheet.Cue(index);
            if (player->selected < 0 || !row ||
                !columns || !info || count < 1 || count > 4096 || !std::isfinite(first) || first < 0 ||
                !std::isfinite(step) || step <= 0)
            {
                error.code = MM::ErrorCode::invalid_argument;
                error.message = "Waveforms require a sound cue, output columns and a finite clip-relative range.";
                return false;
            }
            player->waveforms.Read(player->preview, mm_preview_timing_native_cue(&row->source), first, step, count,
                                   columns, *info);
            return true;
        });
    }
    int marcus_sound_waveform_frames(MarcusPlayer *player, int index, double first, double step, int count,
                                     MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
    {
        return Guard(player, [&](MM::Error &error) {
            if (player->selected < 0 || !columns || !info || count < 1 || count > 4096 || !std::isfinite(first) ||
                !std::isfinite(step) || step <= 0)
            {
                error.message = "Timeline waveforms require a sound cue, output columns and a finite frame range.";
                return false;
            }
            if (mm_movie_sound_schedule_size(player->preview.SeekSchedule()) <= static_cast<std::size_t>(player->selected) &&
                !ReadSoundSheet(player, player->selected, error))
                return false;
            if (!player->soundSheet.Cue(index))
            {
                error.message = "Timeline waveforms require a sound cue, output columns and a finite frame range.";
                return false;
            }
            player->waveforms.ReadFrames(player->preview, player->preview.SeekSchedule(), player->selected,
                                         index, first, step, count, columns, *info);
            return true;
        });
    }
    int marcus_object(MarcusPlayer *player, int index, MarcusObject *object)
    {
        return Guard(player, [&](MM::Error &) {
            if (!object || index < 0 || static_cast<std::size_t>(index) >= player->objects.size())
                return false;
            *object = {};
            const auto &source = player->objects[index];
            marcus_actor_display_name(&player->names, source.actor, source.text, source.prop,
                                      object->name, sizeof(object->name));
            object->chunk = source.number;
            object->template_chunk = source.template_number;
            object->actor_id = source.actor;
            object->source_id = source.source;
            object->first_frame = source.first;
            object->last_frame = source.last;
            object->action = source.action;
            object->cel = source.cel;
            object->prop = source.prop;
            object->text = source.text;
            object->visible = source.visible;
            object->has_lifetime = source.has_lifetime;
            float position[3];
            mm_preview_object_position(&source, position);
            object->x = position[0];
            object->y = position[1];
            object->z = position[2];
            return true;
        });
    }
    int marcus_animation_info(MarcusPlayer *player, int object, MarcusAnimationInfo *info)
    {
        if (info)
            *info = {};
        return Guard(player, [&](MM::Error &error) {
            const auto cache = info ? Animation(player, object, error) : nullptr;
            if (!cache)
                return false;
            info->span_count = static_cast<int>(cache->timeline.spans.size());
            info->event_count = static_cast<int>(cache->timeline.events.size());
            return true;
        });
    }
    int marcus_action_span(MarcusPlayer *player, int object, int index, MarcusActionSpan *span)
    {
        if (span)
            *span = {};
        return Guard(player, [&](MM::Error &error) {
            const auto cache = span ? Animation(player, object, error) : nullptr;
            if (!cache || index < 0 || static_cast<std::size_t>(index) >= cache->timeline.spans.size())
                return false;
            const auto &source = cache->timeline.spans[index];
            span->first_frame = static_cast<double>(source.firstFrame);
            span->end_frame = static_cast<double>(source.endFrame);
            span->action = source.action;
            span->frozen = source.frozen;
            Copy(span->name, source.name);
            return true;
        });
    }
    int marcus_animation_event(MarcusPlayer *player, int object, int index, MarcusAnimationEvent *event)
    {
        if (event)
            *event = {};
        return Guard(player, [&](MM::Error &error) {
            const auto cache = event ? Animation(player, object, error) : nullptr;
            if (!cache || index < 0 || static_cast<std::size_t>(index) >= cache->timeline.events.size())
                return false;
            const auto &source = cache->timeline.events[index];
            event->frame = source.frame;
            event->kind = static_cast<int>(source.kind);
            Copy(event->name, source.name);
            Copy(event->detail, source.detail);
            return true;
        });
    }
    int marcus_object_bounds(MarcusPlayer *player, int index, MarcusBounds *bounds)
    {
        if (bounds)
            *bounds = {};
        return Guard(player, [&](MM::Error &error) {
            if (!bounds)
                return false;
            MM::PreviewBounds source;
            if (!player->preview.ObjectBounds(index, source, error))
                return false;
            bounds->valid = source.valid;
            std::memcpy(bounds->corners, source.corners, sizeof(bounds->corners));
            bounds->colour = source.colour;
            return true;
        });
    }
    int marcus_seek(MarcusPlayer *player, long frame)
    {
        return Guard(player, [&](MM::Error &error) {
            return SceneCursorHost{*player, error, {}}.Seek(frame);
        });
    }
    void marcus_stop(MarcusPlayer *player)
    {
        if (player)
        {
            player->playback.Stop();
            player->playback.Cursor().restore_audio = 1;
        }
    }
    int marcus_audio_stats(MarcusPlayer *player, MarcusAudioStats *stats)
    {
        return Guard(player, [&](MM::Error &) {
            if (!stats)
                return false;
            player->playback.Statistics(*stats);
            return true;
        });
    }
    void marcus_set_muted(MarcusPlayer *player, int muted)
    {
        if (player)
            player->playback.Mute(muted != 0);
    }
    int marcus_set_playback_rate(MarcusPlayer *player, int rate, int modifier)
    {
        return Guard(player, [&](MM::Error &error) {
            if (rate < 0 || rate > 4 || modifier < 0 || modifier > 2)
            {
                error.message = "Invalid playback frame rate or compatibility modifier.";
                return false;
            }
            if (player->playbackRate == rate && player->playbackModifier == modifier)
                return true;
            player->ResetTimingJob();
            player->playbackRate = rate;
            player->playbackModifier = modifier;
            const double fps = mm_playback_fps(rate, modifier);
            player->playback.SetRate(fps);
            player->preview.SetSeekScheduleRate(fps);
            if (player->selected < 0)
            {
                player->soundSheet.Clear();
                return true;
            }
            return ReadSoundSheet(player, player->selected, error);
        });
    }
    int marcus_update(MarcusPlayer *player, int playing, int loop, double elapsed, int click,
                      MarcusPlaybackState *state)
    {
        const int success = Guard(player, [&](MM::Error &error) {
            struct Host
            {
                MarcusPlayer &movie;
                MM::Error &error;
                std::exception_ptr failure;
            } context{*player, error, {}};
            const MMPolledMovieServices services{
                &context,
                [](void *p, int playing, double elapsed, int click, int *advance) -> int {
                    auto &h = *static_cast<Host *>(p);
                    try
                    {
                        return h.movie.playback.PollFrame(playing, elapsed, click, *advance, h.error);
                    }
                    catch (...) { h.failure = std::current_exception(); return 0; }
                },
                [](void *p, MMPlaybackPosition *out, MMI32 *firstFrame) {
                    auto &movie = static_cast<Host *>(p)->movie;
                    const auto &info = movie.preview.Info();
                    *out = {movie.selected, static_cast<MMI32>(movie.SceneOrder()->count), info.currentFrame, info.lastFrame,
                            movie.playback.Transition()};
                    *firstFrame = info.firstFrame;
                },
                [](void *p, MMPolledMovieEffect effect, MMI32 value) -> int {
                    auto &h = *static_cast<Host *>(p);
                    auto &movie = h.movie;
                    try
                    {
                        switch (effect)
                        {
                        case MM_POLLED_MOVIE_CANCEL_PREVIEWS:
                            return CancelPropPreviews(&movie, h.error);
                        case MM_POLLED_MOVIE_RESTORE_AUDIO:
                            return ReadSoundTimeline(&movie, movie.selected, h.error) &&
                                   movie.playback.RestoreAudio(movie.selected, h.error);
                        case MM_POLLED_MOVIE_SET_FRAME:
                            if (!movie.preview.SetFrame(value, h.error))
                                return 0;
                            movie.objects.Capture(movie.preview);
                            break;
                        case MM_POLLED_MOVIE_REWIND:
                            if (!marcus_seek(&movie, value))
                            {
                                h.error.message = movie.error;
                                return 0;
                            }
                            break;
                        case MM_POLLED_MOVIE_SELECT_SCENE:
                            if (!SelectScene(&movie, value, true, true))
                            {
                                h.error.message = movie.error;
                                return 0;
                            }
                            break;
                        case MM_POLLED_MOVIE_STOP:
                            movie.playback.Stop();
                            break;
                        default:
                            return 0;
                        }
                        return 1;
                    }
                    catch (...)
                    {
                        if (!h.failure)
                            h.failure = std::current_exception();
                        return 0;
                    }
                }};
            MMPolledMovieResult result;
            const int status = player->playback.PollMovie(player->selected, playing, loop, elapsed,
                                                           click, services, state ? &result : nullptr);
            if (context.failure)
                std::rethrow_exception(context.failure);
            if (status == MM_POLLED_MOVIE_INVALID)
                error.message = "Playback requires a loaded movie and a finite, nonnegative elapsed time.";
            if (status != 1)
                return false;
            *state = {result.playing, result.changed, result.scene_changed, result.wait, result.scrolling,
                      result.transition};
            return true;
        });
        if (!success && state)
            *state = {};
        return success;
    }
    void marcus_reset_framing(MarcusPlayer *player)
    {
        if (player)
        {
            player->preview.ResetOrbitFraming();
            player->inspectionMatched = false;
        }
    }
    int marcus_set_orbit_target(MarcusPlayer *player, int object)
    {
        return Guard(player, [&](MM::Error &error) {
            if (object < -1 || (object >= 0 && static_cast<std::size_t>(object) >= player->objects.size()))
            {
                error.message = "Select a scene object before orbiting the selection.";
                return false;
            }
            if (player->orbitObject != object)
            {
                player->orbitObject = object;
                marcus_reset_framing(player);
            }
            return true;
        });
    }
    int marcus_match_camera(MarcusPlayer *player, int width, int height, MarcusCamera *camera)
    {
        return Guard(player, [&](MM::Error &error) {
            if (!camera || width < 64 || height < 64 || width > MM::PreviewMaxDimension ||
                height > MM::PreviewMaxDimension)
                return false;
            MM::PreviewCamera matched;
            if (!player->preview.MatchSceneCamera(float(width) / height, matched, error))
                return false;
            *camera = {matched.x, matched.y, matched.z, matched.yaw, matched.pitch, matched.moveSpeed};
            player->inspectionRoll = matched.roll;
            player->inspectionFov = matched.verticalFov;
            player->inspectionMatched = true;
            return true;
        });
    }
    int marcus_pan_orbit(MarcusPlayer *player, float right, float up, float yaw, float pitch, float zoom)
    {
        return Guard(player, [&](MM::Error &error) {
            MM::PreviewView view;
            view.width = player->frame.image.width;
            view.height = player->frame.image.height;
            view.yaw = yaw;
            view.pitch = pitch;
            view.zoom = zoom;
            view.orthographic = player->renderOptions.orthographic != 0;
            if (player->inspectionMatched)
            {
                view.roll = player->inspectionRoll;
                view.verticalFov = player->inspectionFov;
                view.nearClip = .1f;
            }
            return player->preview.PanOrbit(view, right, up, error);
        });
    }
    int marcus_render(MarcusPlayer *player, int width, int height, int authored, float yaw, float pitch, float zoom,
                      MarcusImage *image)
    {
        if (image)
            *image = {};
        return Guard(player, [&](MM::Error &error) {
            if (!image || player->selected < 0)
                return false;
            MMPreviewView view = {};
            view.width = width;
            view.height = height;
            view.authored = authored != 0;
            view.frame_camera = !view.authored;
            view.stable_orbit = !view.authored;
            view.object = player->orbitObject;
            view.yaw = yaw;
            view.pitch = pitch;
            view.zoom = zoom;
            view.vertical_fov = 45;
            if (!view.authored && player->inspectionMatched)
            {
                view.roll = player->inspectionRoll;
                view.vertical_fov = player->inspectionFov;
                view.near_clip = .1f;
            }
            return Render(player, view, image, error);
        });
    }
    int marcus_pick(MarcusPlayer *player, const MarcusImage *image, int x, int y, int *object_index)
    {
        if (object_index)
            *object_index = -1;
        return Guard(player, [&](MM::Error &error) {
            if (!image || !object_index || player->selected < 0 || image->scene != player->selected ||
                image->frame != player->preview.Info().currentFrame || image->document != player->document)
            {
                error.code = MM::ErrorCode::invalid_argument;
                error.message = "Pick requires an image of the current scene and frame.";
                return false;
            }
            // A dissolve can show two scenes. Avoid selecting incoming actors
            // through the outgoing image; the independent work view still picks.
            if (image->authored_camera && player->playback.Transitioning())
                return true;
            float distance;
            const auto projection = ReadProjection(image->projection);
            if (!player->preview.PickFrame(projection, image->authored_camera != 0, image->width, image->height, x, y,
                                           *object_index, distance, error, true))
                return false;
            if (*object_index < 0)
                return true;
            // Composite only captions over a transparent canvas, with this hit
            // as its depth sample. Opaque lettering must block selection too.
            MarcusPreviewFrame canvas;
            if (!mm_preview_owned_frame_allocate(&canvas, image->width, image->height, !image->authored_camera))
                throw std::bad_alloc();
            auto &captions = canvas.image;
            captions.projection = projection;
            captions.scene_camera = ReadProjection(image->scene_camera);
            const auto pixel = std::size_t(y) * image->width + x;
            if (captions.depth)
                captions.depth[pixel] = distance;
            if (!player->playback.Composite(image->authored_camera != 0, captions, error))
            {
                *object_index = -1;
                return false;
            }
            if (captions.rgba[pixel * 4 + 3])
                *object_index = -1;
            return true;
        });
    }
    int marcus_render_fly(MarcusPlayer *player, int width, int height, const MarcusCamera *camera, MarcusImage *image)
    {
        // Allow a caller to reuse the camera record returned in this image.
        const MarcusCamera pose = camera ? *camera : MarcusCamera{};
        if (image)
            *image = {};
        return Guard(player, [&](MM::Error &error) {
            if (!camera)
                return false;
            MMPreviewView view = {};
            view.width = width;
            view.height = height;
            view.free_camera = true;
            view.frame_camera = true;
            view.stable_orbit = true;
            view.object = -1;
            view.zoom = 1;
            view.vertical_fov = 45;
            view.position[0] = pose.x;
            view.position[1] = pose.y;
            view.position[2] = pose.z;
            view.yaw = pose.yaw;
            view.pitch = pose.pitch;
            if (player->inspectionMatched)
            {
                view.roll = player->inspectionRoll;
                view.vertical_fov = player->inspectionFov;
                view.near_clip = .1f;
            }
            return Render(player, view, image, error);
        });
    }
}
