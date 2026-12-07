#include "player.h"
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
#include "mm/preview_camera.h"
#include "mm/preview_render.h"
#include "mm/preview_session.h"
#include "mm/preview_objects.h"
#include "mm/text_resource.h"
#include "mm/vmm_dependencies.h"
#include "content.h"
#include "movie_input.h"
#include "movie_open.h"
#include "playback.h"
#include "playback_audio.h"
#include "playback_scene.h"
#include "render_plan.h"
#include "view_camera.h"
#include "camera_reframe.h"
#include "actor_membership.h"
#include "actor_track_edit.h"
#include "object_clipboard.h"
#include "costume_edit.h"
#include "text_edit.h"
#include "gpu_renderer.h"
#include "preview_frame_owner.h"
#include "asm_renderer.h"
#include "waveform_core.h"
#include "sound_timeline.h"
#include "timing_job.h"
#include "timing_result.h"
#include "frame_previews.h"
#include "scene_render_snapshot.h"
#include "timing_analysis.h"
#include "scene_edit.h"
#include "sound_catalog.h"
#include "sound_edit_core.h"
#include "caption_edit.h"
#include "caption_playback.h"
#include "live_document.h"
#include "live_edits.h"
#include "animation_request.h"
#include "action_catalog.h"
#include "asset_catalog.h"
#include "mm/preview.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <optional>
#include <map>
#include <cctype>
#include <tuple>
#include <exception>
#include <stdexcept>
#include <cmath>

static bool CheckAssetCatalogue(int status, MM::Error &);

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
    MarcusSourceRegistry() { mm_movie_source_ids_init(this, nullptr); }
    MarcusSourceRegistry(const MarcusSourceRegistry &) = delete;
    MarcusSourceRegistry &operator=(const MarcusSourceRegistry &) = delete;
    ~MarcusSourceRegistry() { mm_movie_source_ids_clear(this, MarcusEditFile::Services()->release); }
};
struct MarcusScenes : MarcusSceneRows
{
    MarcusScenes() { marcus_scene_rows_init(this, nullptr); }
    ~MarcusScenes() { marcus_scene_rows_dispose(this); }
    MarcusScenes(const MarcusScenes &) = delete;
    MarcusScenes &operator=(const MarcusScenes &other)
    {
        if (!marcus_scene_rows_copy(this, &other)) throw std::bad_alloc();
        return *this;
    }
    std::size_t size() const { return count; }
    bool empty() const { return count == 0; }
    void clear() { count = 0; }
    void swap(MarcusScenes &other) { std::swap(static_cast<MarcusSceneRows &>(*this), static_cast<MarcusSceneRows &>(other)); }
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
struct MarcusPlayer : MarcusMovieState
{
    MarcusPlayer() { marcus_movie_state_init(this); }
    // Destroy the renderer before deleting any private VMM working files.
    std::shared_ptr<MarcusContent> content;
    MarcusSourceRegistry sourceIds;
    std::shared_ptr<const MarcusLiveEdits> asmEdits;
    std::shared_ptr<const MarcusEditedRanges> asmRanges;
    std::unique_ptr<MarcusASMRenderer> asmRenderer;
    bool asmResetOrbit = false;
    void ResetASMRenderer()
    {
        asmRenderer.reset();
        asmEdits.reset();
        asmRanges.reset();
    }
    MM::Preview preview{true};
    // Keep devices alive when movie and work cameras use different backends.
    std::unique_ptr<MM::PreviewRasterizer> rasterizers[MARCUS_RENDERER_COUNT];
    int renderer = MARCUS_RENDERER_BRENDER;
    MarcusRenderOptions renderOptions = {};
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
    struct ActionCatalog : MarcusActionCatalog
    {
        ActionCatalog() : MarcusActionCatalog{} {}
        ~ActionCatalog() { marcus_action_catalog_clear(this); }
        ActionCatalog(const ActionCatalog &) = delete;
        ActionCatalog &operator=(const ActionCatalog &) = delete;
    } objectActions;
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
    struct WaveformCache : MarcusWaveformCacheState
    {
        WaveformCache() : MarcusWaveformCacheState{} {}
        ~WaveformCache() { marcus_waveform_cache_clear(this); }
    } waveforms;
    MarcusPlaybackRate rateSettings{};
    bool preserveEditFraming = false;
    std::shared_ptr<const MarcusEditedPoses> poses = std::make_shared<MarcusEditedPoses>();
    using FrameRanges = MarcusEditedRanges;
    std::shared_ptr<const FrameRanges> frameRanges = std::make_shared<FrameRanges>();
    std::shared_ptr<const MarcusLiveEdits> edits = std::make_shared<MarcusLiveEdits>();
    const MMMovieSceneOrder *SceneOrder() const { return mm_movie_scene_order_view(&edits->scenes->order, &baseSceneOrder); }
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
    ActorNames names, baseNames;
    char error[1024] = {};
    MMI32 &Selected() { return preview.PlaybackScene(); }
    MMI32 Selected() const { return preview.PlaybackScene(); }
    MarcusCaptionTarget captionTarget{};
    std::shared_ptr<MarcusMovieFile> timingInput;
    std::string timingResources, timingContent;
    int timingFailed = 0;
    MarcusBoardPalette paintPalette = {};
    MarcusBoardInks paintInks = {};
    MarcusBoardPaintColours paintTargets;
    bool paintReady = false;
    // Cancel/join before releasing movie/content leases and the live preview.
    std::unique_ptr<MarcusTimingJob> timingJob;
    void ResetTimingJob()
    {
        timingJob.reset();
        timingFailed = 0;
    }
};
namespace
{
MarcusPlayer::UndoState CurrentSnapshot(const MarcusPlayer &movie)
{
    return {movie.edits, movie.poses, movie.frameRanges, movie.Selected(),
            movie.Selected() < 0 ? 0 : movie.preview.Info().currentFrame, movie.modified != 0, movie.timingInput};
}
struct EditHistory
{
    MarcusPlayer &player;
    std::unique_ptr<MarcusPlayer::UndoState> record;
    const MarcusPlayer::UndoState &before;
    explicit EditHistory(MarcusPlayer &movie) : player(movie),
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
                                    movie.sceneInfo.Number(movie.Selected()), entry->number, current, requested, &services)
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
                                    movie.sceneInfo.Number(movie.Selected()), entry->number, &current, &desired, &services)
                             : mm_movie_placement_preview_shape(&movie.placementDrafts, object,
                                    &current, &desired, &services));
    }
};
void UpdateSceneRanges(MarcusPlayer &player)
{
    if (!marcus_scene_rows_rebuild(&player.sceneInfo, &player.baseSceneInfo, &player.baseSceneOrder, &player.edits->scenes->order,
                                  player.frameRanges.get()))
        throw std::bad_alloc();
}
struct MovieContentHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::exception_ptr failure;

    template<class Effect> static int Run(void *p, Effect effect)
    {
        auto &host = *static_cast<MovieContentHost *>(p);
        try { return effect(host); }
        catch (...) { host.failure = std::current_exception(); return 0; }
    }
    static int OpenResources(void *p)
    {
        return Run(p, [](auto &h) {
            auto &movie = h.movie;
            auto lease = std::make_shared<MarcusMovieFile>(std::filesystem::path{});
            auto content = std::make_shared<MarcusContent>(lease, movie.timingContent);
            if (!movie.preview.OpenEmpty(movie.timingResources, h.error)) return false;
            marcus_playback_apply_rate(&movie.preview.NativeSession(), &movie.rateSettings);
            movie.content = std::move(content);
            return true;
        });
    }
    bool MountPath(MMI32 source, const std::string &path, int *added)
    {
        bool mounted;
        if (!movie.preview.AddContent(source, path, error, &mounted)) return false;
        *added = mounted;
        return true;
    }
    static int Mount(void *p, MMI32 source, const char *path, int *added)
    {
        return Run(p, [&](auto &h) { return h.MountPath(source, path, added); });
    }
    static void RetireTiming(void *p)
    {
        static_cast<MovieContentHost *>(p)->movie.ResetTimingJob();
    }
    bool Check(MMMovieMountResult result) const
    {
        if (failure) std::rethrow_exception(failure);
        if (result == MM_MOVIE_MOUNT_MEMORY) throw std::bad_alloc();
        return result == MM_MOVIE_MOUNT_OK || result == MM_MOVIE_MOUNT_EMPTY;
    }
    bool MountSource(MMI32 source, const char *name)
    {
        return Check(mm_movie_content_mount_source(movie.content->files.Handle(), name, source, Mount, this, nullptr));
    }
};
bool EnsureResources(MarcusPlayer &player, MM::Error &error)
{
    MovieContentHost host{player, error, {}};
    const bool ready = marcus_movie_ensure_resources(&player, MovieContentHost::OpenResources, &host) != 0;
    if (host.failure) std::rethrow_exception(host.failure);
    return ready;
}
bool EnsureRetailContent(MarcusPlayer &player, MM::Error &error)
{
    MovieContentHost host{player, error, {}};
    const MarcusRetailServices services{&host, MovieContentHost::OpenResources,
        [](void *p) -> const MMVfs * { return static_cast<MovieContentHost *>(p)->movie.content->files.Handle(); },
        MovieContentHost::Mount, MovieContentHost::RetireTiming, &player.waveforms};
    const auto result = marcus_movie_ensure_retail(&player, &services);
    if (result == MM_MOVIE_MOUNT_EMPTY)
        error.message = "The original 3DMM content files are unavailable.";
    return host.Check(result) && result != MM_MOVIE_MOUNT_EMPTY;
}
bool MountGeneratedSource(MarcusPlayer &player, MMI32 id, void *lease, MM::Error &error)
{
    MovieContentHost host{player, error, {}};
    const MMMovieGeneratedMount services{&host,
        [](const void *left, const void *right) -> int {
            return MarcusEditFile::File(left)->path == MarcusEditFile::File(right)->path;
        },
        MarcusEditFile::Services()->retain,
        [](void *p, MMI32 source, const void *file, int *added) {
            return MovieContentHost::Run(p, [&](auto &h) {
                return h.MountPath(source, MarcusEditFile::File(file)->path.u8string(), added);
            });
        },
        [](void *p, const char *name, const MMVfs **vfs) {
            return MovieContentHost::Run(p, [&](auto &h) {
                h.movie.content->PrepareSource(name);
                *vfs = h.movie.content->files.Handle();
                return true;
            });
        },
        MovieContentHost::Mount,
        [](void *p) {
            MovieContentHost::RetireTiming(p);
            marcus_waveform_cache_clear(&static_cast<MovieContentHost *>(p)->movie.waveforms);
        }};
    const auto result = mm_movie_content_mount_generated(&player.sourceIds, id, lease,
                                                         &MarcusEditFile::File(lease)->actorSources, &services);
    if (result == MM_MOVIE_MOUNT_COLLISION)
        error.message = "The generated content source ID already belongs to another archive.";
    return host.Check(result);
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
            [](void *p, MMI32 source, void *file) {
                return Run(p, [&](auto &h) { return MountGeneratedSource(h.movie, source, file, h.error); });
            },
            [](void *p) {
                return Run(p, [](auto &h) {
                    auto &movie = h.movie;
                    return movie.preview.ApplyMovieActorMembership(SceneJournal(movie), *movie.edits->tracks,
                               movie.orbit_object, h.actorTimingChanged, h.error) &&
                           movie.preview.SetSceneSoundEdits(*movie.edits->sounds, h.soundTimingChanged, h.error) &&
                           movie.preview.SetSceneCaptionEdits(*movie.edits->captions, h.captionTimingChanged, h.error);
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

bool ApplyDefinitions(MarcusPlayer &player, MM::Error &error)
{
    const auto &edits = *player.edits;
    const MarcusLiveDocument input{player.retail_source, {edits.scenes.get(), edits.members.get()},
        &edits.scenes->order, edits.storyboards.get(), edits.texts.get(), edits.tracks.get(), player.frameRanges.get(),
        edits.sounds.get(), edits.captions.get()};
    LiveDocumentHost host{player, error, {}};
    const auto services = host.Services();
    const auto cached = mm_movie_sound_schedule_size(player.preview.SeekSchedule());
    if (!host.Result(marcus_live_document_apply(&input, &services, &player.preview.NativeSession().live,
                                               &player.sceneInfo, &player.baseSceneInfo, &player.baseSceneOrder,
                                               &player.names, &player.baseNames)) ||
        !UpdateSeekSchedule(player))
        return false;
    if (host.actorTimingChanged || host.soundTimingChanged || host.captionTimingChanged)
        player.ResetTimingJob();
    const auto selected = static_cast<std::size_t>(player.Selected());
    if ((host.soundTimingChanged || host.captionTimingChanged || selected < cached) && selected < player.sceneInfo.size() &&
        player.preview.Info().asset.number == player.sceneInfo.Number(selected) &&
        mm_movie_sound_schedule_size(player.preview.SeekSchedule()) <= selected)
        return ReadSoundSheet(&player, player.Selected(), error, false);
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
    const auto scene = movie.sceneInfo.Number(movie.Selected());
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

}
bool MarcusWriteTiming(MarcusPlayer *player, std::ostream &output)
{
    const auto *schedule = player ? player->preview.SeekSchedule() : nullptr;
    return schedule && mm_movie_sound_schedule_size(schedule) == player->sceneInfo.size() &&
           MarcusSoundTimeline::Write(output, schedule);
}
namespace
{
bool CheckWaveform(int status, MM::Error &error)
{
    if (status > 0)
        return true;
    if (status == MARCUS_WAVEFORM_CLIP_REQUEST)
    {
        error.code = MM::ErrorCode::invalid_argument;
        error.message = "Waveforms require a sound cue, output columns and a finite clip-relative range.";
        return false;
    }
    if (status == MARCUS_WAVEFORM_FRAME_REQUEST)
    {
        error.message = "Timeline waveforms require a sound cue, output columns and a finite frame range.";
        return false;
    }
    if (status == MARCUS_WAVEFORM_SHEET_FAILURE)
        return false;
    if (status == MARCUS_WAVEFORM_OUT_OF_RANGE)
    {
        error.code = MM::ErrorCode::invalid_argument;
        error.message = "Movie sound cue is outside the schedule.";
        return false;
    }
    if (status == MARCUS_WAVEFORM_SOURCE_FAILURE)
    {
        error.code = MM::ErrorCode::decode_failed;
        error.message = "Cannot read the movie sound source.";
        return false;
    }
    throw std::bad_alloc();
}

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
struct SoundSheetHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::string title;
    std::exception_ptr failure;

    template <class Effect> static int Run(void *p, Effect effect)
    {
        auto &host = *static_cast<SoundSheetHost *>(p);
        try { return effect(host); }
        catch (...) { host.failure = std::current_exception(); return 0; }
    }

    MarcusSoundScheduleRead View(const MMMovieRangeJournal &ranges, MMMovieSoundSchedule *staged) const
    {
        return {&movie.preview.NativeSession(), movie.SceneOrder(), &ranges, staged};
    }

    MarcusPlaybackSceneView SceneView() const
    {
        return {&movie.preview.NativeSession(), movie.SceneOrder(), movie.frameRanges.get()};
    }

    MarcusPlaybackTimeView TimeView() const
    {
        return {SceneView(), movie.sceneInfo.size(), &movie.preview.Info().currentFrame};
    }

    static int Extend(void *p, MMMovieSoundSchedule *staged, const MMMovieSceneOrder *order,
                      const MMMovieRangeJournal *ranges, size_t count)
    {
        return Run(p, [&](auto &h) {
            const auto fonts = h.movie.timingInput ? h.movie.timingInput->fonts.get() : nullptr;
            const MarcusTimingAnalysis analysis{order, ranges, nullptr, fonts};
            int layoutStatus;
            const int status = marcus_timing_analyze(&h.movie.preview.NativeSession(), staged, count, &analysis,
                                                     &layoutStatus);
            return MarcusPlayback::CheckTiming(status, layoutStatus, h.error);
        });
    }

    MarcusSoundSheetNames Names()
    {
        return {this,
            [](void *p, MMI32 actor) -> const char * {
                return marcus_actor_names_get(&static_cast<SoundSheetHost *>(p)->movie.names, actor, nullptr);
            },
            [](void *p, const MMPreviewCue *cue, const char **out) -> int {
                auto &h = *static_cast<SoundSheetHost *>(p);
                try
                {
                    *out = h.movie.preview.SoundCueName(*cue, h.title) ? h.title.c_str() : nullptr;
                    return 1;
                }
                catch (...) { h.failure = std::current_exception(); return 0; }
            }};
    }

    bool Result(int status) const
    {
        if (failure)
            std::rethrow_exception(failure);
        if (status == MARCUS_SOUND_SHEET_MEMORY)
            throw std::bad_alloc();
        return status == MARCUS_SOUND_SHEET_OK;
    }
};
bool ReadSoundSheet(MarcusPlayer *player, int index, const MMMovieRangeJournal &ranges,
                    MMMovieSoundSchedule *staged, SoundSheet &sheet, MM::Error &error, bool deferNewScene = true)
{
    SoundSheetHost host{*player, error, {}, {}};
    const auto &edits = *player->edits;
    const MarcusSoundSheetRead read{host.View(ranges, staged), player->baseSceneInfo.size(), edits.sounds.get(),
        edits.captions.get(), edits.tracks.get(), edits.members.get(), deferNewScene};
    const auto names = host.Names();
    return host.Result(marcus_sound_sheet_prepare(&sheet, &read, index, SoundSheetHost::Extend, &names));
}
bool ReadSoundSheet(MarcusPlayer *player, int index, MM::Error &error, bool deferNewScene)
{
    return ReadSoundSheet(player, index, *player->frameRanges, nullptr, player->soundSheet, error, deferNewScene);
}

MarcusPlaybackRateHost PlaybackRateServices(SoundSheetHost &host)
{
    return {&host,
        [](void *p) { static_cast<SoundSheetHost *>(p)->movie.ResetTimingJob(); },
        [](void *p, MMI32 scene) {
            return SoundSheetHost::Run(p, [=](auto &h) { return ReadSoundSheet(&h.movie, scene, h.error); });
        }};
}

struct TimingResultHost
{
    MarcusPlayer &movie;

    template <class Effect> static int Run(void *p, Effect effect)
    {
        auto &movie = static_cast<TimingResultHost *>(p)->movie;
        try { return effect(movie); }
        catch (const std::exception &error) { Copy(movie.error, error.what()); }
        catch (...) { Copy(movie.error, "Cannot read movie timing."); }
        return MARCUS_TIMING_RESULT_FAILED;
    }

    MarcusTimingResultHost Services()
    {
        return {this,
            [](void *p) -> int {
                return Run(p, [](auto &movie) {
                    movie.timingJob = std::make_unique<MarcusTimingJob>(movie.timingInput, movie.content,
                        movie.timingResources, movie.preview, movie.sourceIds, movie.baseSceneOrder, movie.edits,
                        movie.frameRanges, movie.rateSettings.rate, movie.rateSettings.modifier);
                    return MARCUS_TIMING_RESULT_READY;
                }) > 0;
            },
            [](void *p, MMMovieSoundSchedule **schedule) {
                return Run(p, [&](auto &movie) {
                    std::string failure;
                    if (!movie.timingJob->Take(*schedule, failure))
                        return MARCUS_TIMING_RESULT_PENDING;
                    if (*schedule)
                        return MARCUS_TIMING_RESULT_READY;
                    Copy(movie.error, failure.empty() ? "Invalid movie timing output." : failure.c_str());
                    return MARCUS_TIMING_RESULT_FAILED;
                });
            },
            [](void *p) { static_cast<TimingResultHost *>(p)->movie.timingJob.reset(); },
            [](void *p, MMI32 scene) -> int {
                return Run(p, [&](auto &movie) {
                    MM::Error error;
                    if (ReadSoundSheet(&movie, scene, error))
                        return MARCUS_TIMING_RESULT_READY;
                    Copy(movie.error, error.message);
                    return MARCUS_TIMING_RESULT_FAILED;
                }) > 0;
            },
            [](void *p, MarcusMovieTime *time) -> int {
                return Run(p, [&](auto &movie) { return marcus_movie_time(&movie, time); }) > 0;
            }};
    }
};

MarcusWaveformLive WaveformView(MarcusPlayer &movie)
{
    return {&movie.waveforms, &movie.preview.NativeSession(), &movie.soundSheet, movie.Selected()};
}

struct WaveformSheetHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::exception_ptr failure;

    static int Refresh(void *p, int scene)
    {
        auto &host = *static_cast<WaveformSheetHost *>(p);
        try { return ReadSoundSheet(&host.movie, scene, host.error); }
        catch (...) { host.failure = std::current_exception(); return 0; }
    }
};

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
    return marcus_render_projection(&source);
}
std::shared_ptr<MarcusSceneRenderSnapshot> CaptureSceneSnapshot(const MarcusPlayer &, bool geometryOnly);

bool RenderWorker(MarcusPlayer &player, const MMPreviewView &view, MMPreviewOwnedFrame &frame, MM::Error &error)
{
    auto &batch = player.workerPlacements;
    const auto status = player.preview.CollectWorkerPlacements(batch, player.objects, player.placementDrafts,
        *player.poses, player.sceneInfo.Number(player.Selected()));
    if (status == MM_MOVIE_PLACEMENT_MEMORY) throw std::bad_alloc();
    if (status != MM_MOVIE_PLACEMENT_OK)
    {
        error.message = "Select a scene object first.";
        return false;
    }
    const auto geometry = [](const MarcusLiveEdits &edits) {
        return std::tie(edits.scenes, edits.members, edits.cameras, edits.tracks, edits.texts, edits.storyboards);
    };
    std::shared_ptr<const MarcusSceneRenderSnapshot> snapshot;
    if (!player.asmRenderer || player.asmRanges != player.frameRanges ||
        geometry(*player.asmEdits) != geometry(*player.edits))
        snapshot = CaptureSceneSnapshot(player, true);
    if (!player.asmRenderer)
        player.asmRenderer = std::make_unique<MarcusASMRenderer>(*snapshot, player.timingResources);
    if (!player.asmRenderer->Render(player.Selected(), player.preview.Info().currentFrame, view, frame, error,
                                    mm_movie_worker_placements_data(&batch), batch.count, snapshot, player.asmResetOrbit))
    {
        player.ResetASMRenderer();
        return false;
    }
    player.asmResetOrbit = false;
    if (snapshot)
    {
        player.asmEdits = player.edits;
        player.asmRanges = player.frameRanges;
    }
    return true;
}

struct FrameHost
{
    MarcusPlayer &player;
    MM::Error &error;
    MM::PreviewRasterizer *rasterizer;
    std::exception_ptr failure;

    template <class Effect> static int Run(void *context, Effect effect)
    {
        auto &host = *static_cast<FrameHost *>(context);
        try { return effect(host); }
        catch (...) { host.failure = std::current_exception(); return -1; }
    }
};

bool Render(MarcusPlayer *player, const MMPreviewView &view, MarcusImage *image, MM::Error &error)
{
    FrameHost host{*player, error, player->rasterizers[player->renderer].get(), {}};
    const MarcusFrameRender render{&player->preview.NativeSession(), &player->frame, &player->renderOptions,
        &player->captionTarget, player->renderer, &player->preview.Info().currentFrame, player->document};
    const MarcusFrameRenderHost services{&host,
        [](void *p) {
            return FrameHost::Run(p, [](auto &h) {
                if (h.rasterizer) MarcusConfigureGPURenderer(h.rasterizer, h.player.renderOptions);
                return 1;
            });
        },
        [](void *p, const MMPreviewView *view, int palette, MMPreviewOwnedFrame *frame) {
            return FrameHost::Run(p, [&](auto &h) {
                return h.player.preview.RenderFrame(*view, *frame, h.error, palette != 0, h.rasterizer);
            });
        },
        [](void *p, const MMPreviewView *view, MMPreviewOwnedFrame *frame) {
            return FrameHost::Run(p, [&](auto &h) { return RenderWorker(h.player, *view, *frame, h.error); });
        },
        player->playback.CaptionFonts()};
    int captionStatus;
    const int result = marcus_render_frame(&render, &view, image, &services, &captionStatus);
    if (host.failure) std::rethrow_exception(host.failure);
    if (captionStatus) return MarcusPlayback::CheckCaptions(captionStatus, error);
    if (result == MARCUS_FRAME_MEMORY) throw std::bad_alloc();
    if (result == MARCUS_FRAME_SIZE)
        error.message = "Supersampling exceeds the 4096-pixel render limit. Choose a smaller resolution or turn AA off.";
    if (result == MARCUS_FRAME_REDUCTION)
        error.message = "Renderer returned an invalid supersampled frame.";
    return result == MARCUS_FRAME_OK;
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
        const MMMovieSceneRange range{movie.sceneInfo.Number(movie.Selected()), edit.first, edit.last};
        if (!mm_movie_range_journal_set(next.get(), &range)) throw std::bad_alloc();
        ranges = std::move(next);
        history.emplace(movie);
        scenes = movie.sceneInfo;
        scenes[movie.Selected()].first_frame = edit.first;
        scenes[movie.Selected()].last_frame = edit.last;
        MMMovieSoundSchedule *staged;
        const int status = movie.preview.StageSeekSchedule(*movie.SceneOrder(), *ranges, &staged);
        if (status == MM_SOUND_REFRAME_MEMORY) throw std::bad_alloc();
        if (status != MM_SOUND_REFRAME_OK) return false;
        timeline.reset(staged);
        return ReadSoundSheet(&movie, movie.Selected(), *ranges, timeline.get(), sheet, error);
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
                mm_preview_session_seek_playback(&movie.preview.NativeSession());
                break;
            case MM_MOVIE_RANGE_ABANDON:
                movie.objects.clear();
                movie.animations.clear();
                movie.soundSheet.Clear();
                movie.playback.InvalidateMovieFrame();
                movie.preview.ClearScene();
                mm_preview_session_stop_playback(&movie.preview.NativeSession());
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
        return {this, &movie.Selected(), &movie.preview.NativeSession().playback.presentation.cursor,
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
    bool polling = false;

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
                if (!movie.preserveEditFraming) movie.orbit_object = -1;
                movie.animations.clear();
                movie.soundSheet.Clear();
                break;
            case MM_MOVIE_SCENE_STOP_PLAYBACK:
                mm_preview_session_stop_playback(&movie.preview.NativeSession());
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
                if (!movie.preview.SelectMovieScene(scene.number, journal, background.type ? &background : nullptr,
                                                    host.error, request->keep_framing != 0))
                    return 0;
                const auto status = marcus_live_document_text_names(&movie.preview.NativeSession().live,
                                                                   &journal.texts, &movie.names);
                if (status == MARCUS_LIVE_DOCUMENT_MEMORY)
                    throw std::bad_alloc();
                return status == MARCUS_LIVE_DOCUMENT_OK;
            }
            case MM_MOVIE_SCENE_SET_FRAME:
                return movie.preview.SetFrame(request->frame, host.error);
            case MM_MOVIE_SCENE_RESET_FRAMING:
                movie.inspection_lens.matched = 0;
                movie.asmResetOrbit = true;
                break;
            case MM_MOVIE_SCENE_SET_PLAYBACK:
                if (!host.polling)
                    mm_preview_session_select_playback_view(&movie.preview.NativeSession(), request->keep_audio != 0);
                break;
            case MM_MOVIE_SCENE_SYNC_OBJECTS:
                movie.objects.Capture(movie.preview);
                break;
            case MM_MOVIE_SCENE_READ_SOUNDS:
                return ReadSoundSheet(&movie, request->scene, host.error);
            case MM_MOVIE_SCENE_CANCEL_PREVIEWS:
                return CancelPropPreviews(&movie, host.error);
            case MM_MOVIE_SCENE_SEEK_PLAYBACK:
                mm_preview_session_seek_playback(&movie.preview.NativeSession());
                break;
            }
            return 1;
        }
        catch (...) { host.failure = std::current_exception(); return -1; }
    }

    MMMovieSceneCursorServices Services()
    {
        return {this, &movie.Selected(), &movie.preview.NativeSession().playback.presentation.cursor, Effect};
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

MarcusPlaybackPollHost PlaybackPollServices(SoundSheetHost &host)
{
    return {&host,
        [](void *p, MMI32 frame) {
            return SoundSheetHost::Run(p, [=](auto &h) {
                if (!h.movie.preview.SetFrame(frame, h.error))
                    return false;
                h.movie.objects.Capture(h.movie.preview);
                return true;
            });
        },
        [](void *p, MMI32 scene, unsigned flags) {
            return SoundSheetHost::Run(p, [=](auto &h) {
                return SceneCursorHost{h.movie, h.error, {}, true}.Select(scene, flags);
            });
        },
        [](void *p) {
            return SoundSheetHost::Run(p, [](auto &h) { return CancelPropPreviews(&h.movie, h.error); });
        },
        SoundSheetHost::Extend,
        [](void *p) { mm_sdl_movie_audio_suspend(static_cast<SoundSheetHost *>(p)->movie.playback.AudioOutput(), 1); },
        [](void *p, int status, int captionStatus) {
            return SoundSheetHost::Run(p, [=](auto &h) {
                h.movie.playback.CheckPollDiagnostics(status, captionStatus, h.error);
                return true;
            });
        }, nullptr, nullptr};
}

int SelectScene(MarcusPlayer *player, int index, bool preserveFraming, bool preserveAudio = false)
{
    return Guard(player, [&](MM::Error &error) {
        unsigned flags = 0;
        if (preserveFraming) flags |= MM_MOVIE_SCENE_KEEP_FRAMING;
        if (preserveAudio) flags |= MM_MOVIE_SCENE_KEEP_AUDIO;
        return SceneCursorHost{*player, error, {}}.Select(index, flags);
    });
}

MarcusPlaybackTimeHost PlaybackTimeServices(SoundSheetHost &host)
{
    return {&host, SoundSheetHost::Extend,
        [](void *p, MMI32 scene) { return SelectScene(&static_cast<SoundSheetHost *>(p)->movie, scene, true); },
        [](void *p, MMI32 frame) { return marcus_seek(&static_cast<SoundSheetHost *>(p)->movie, frame); }};
}

struct MovieOpening
{
    MarcusPlayer &live;
    MarcusPlayer staged;
    struct Metadata : MarcusMovieOpen
    {
        Metadata() { marcus_movie_open_init(this); }
        ~Metadata() { marcus_movie_open_dispose(this); }
        Metadata(const Metadata &) = delete;
        Metadata &operator=(const Metadata &) = delete;
    } metadata;
    MarcusMovieOpenMode mode;

    struct PreparationHost
    {
        MarcusPlayer &movie;
        std::shared_ptr<MarcusStoryboards> boards;
        std::exception_ptr failure;

        template <class Effect> static int Run(void *p, Effect effect)
        {
            auto &h = *static_cast<PreparationHost *>(p);
            try { effect(h); return 1; }
            catch (...) { h.failure = std::current_exception(); return 0; }
        }
    };

    MovieOpening(MarcusPlayer &player, std::shared_ptr<MarcusMovieFile> file, const char *resources,
                 const char *directory, MarcusMovieOpenMode kind)
        : live(player), mode(kind)
    {
        staged.timingInput = std::move(file);
        staged.timingResources = resources;
        staged.timingContent = directory;
        staged.content = std::make_shared<MarcusContent>(staged.timingInput ? staged.timingInput :
            std::make_shared<MarcusMovieFile>(std::filesystem::path{}), directory);
        const auto document = DocumentView(staged);
        staged.preserveEditFraming = marcus_movie_open_begin(mode, &live.edit_ids, live.sourceIds.next, &document,
            this, [](void *p) noexcept {
                auto &opening = *static_cast<MovieOpening *>(p);
                opening.staged.edits = opening.live.edits;
                opening.staged.poses = opening.live.poses;
                opening.staged.frameRanges = opening.live.frameRanges;
            }) != 0;
        if (staged.timingInput)
            staged.playback.SetFonts(staged.timingInput->fonts);
    }

    bool Read(MMArchiveReader *reader, MM::Error &error)
    {
        PreparationHost host{staged, {}, {}};
        const MarcusMoviePreparation services{&host,
            [](void *p, const MarcusMovieSource *source) {
                return PreparationHost::Run(p, [&](auto &h) {
                    h.movie.content->PrepareSource({source->name, source->name_bytes});
                });
            },
            [](void *p, MMU32 scene, MMI32 source, const MarcusBoardWire *board) {
                return PreparationHost::Run(p, [&](auto &h) {
                    if (!h.boards)
                        h.boards = std::make_shared<MarcusStoryboards>();
                    const auto resource = MarcusBoardContent(*board, h.movie.timingResources, h.movie.timingContent);
                    h.boards->Set(scene, source, resource, *board);
                });
            },
            [](void *p) {
                return PreparationHost::Run(p, [](auto &h) {
                    auto edits = std::make_shared<MarcusLiveEdits>(*h.movie.edits);
                    edits->storyboards = std::move(h.boards);
                    h.movie.edits = std::move(edits);
                });
            }};
        const auto problem = MarcusPrepareMovieOpen(metadata, reader, mode, DocumentView(staged), services);
        if (host.failure)
            std::rethrow_exception(host.failure);
        if (problem) { error.message = problem; return false; }
        return true;
    }

    bool Admit(MM::Error &error)
    {
        marcus_playback_apply_rate(&staged.preview.NativeSession(), &live.rateSettings);
        LiveDocumentHost host{staged, error, {}};
        const MarcusMovieAdmission services{&host,
            [](void *p, const MarcusMovieSource *source) {
                return LiveDocumentHost::Run(p, [&](auto &h) {
                    return MovieContentHost{h.movie, h.error, {}}.MountSource(source->id, source->name);
                });
            },
            [](void *p) {
                return LiveDocumentHost::Run(p, [](auto &h) {
                    const auto services = h.Services();
                    return marcus_live_document_mount_boards(h.movie.edits->storyboards.get(), &services) != 0;
                });
            },
            [](void *p) { return LiveDocumentHost::Run(p, [](auto &h) { return ApplyDefinitions(h.movie, h.error); }); },
            [](void *p, MMI32 scene, unsigned flags) {
                return LiveDocumentHost::Run(p, [&](auto &h) {
                    return SceneCursorHost{h.movie, h.error, {}}.Select(scene, flags);
                });
            }};
        const int admitted = marcus_movie_open_admit(&metadata, &staged, mode, live.Selected(), bool(staged.timingInput), &services);
        if (host.failure) std::rethrow_exception(host.failure);
        if (!admitted && error.message.empty()) error.message = "Cannot admit the selected movie scene.";
        return admitted != 0;
    }

    static MarcusMovieDocumentView DocumentView(MarcusPlayer &movie) noexcept
    {
        return {&movie, &movie.sourceIds, &movie.sceneInfo, &movie.baseSceneInfo, &movie.baseSceneOrder,
                &movie.objects, &movie.names, &movie.baseNames, &movie.soundSheet};
    }

    void SwapHostDocument() noexcept
    {
        live.content.swap(staged.content);
        live.timingInput.swap(staged.timingInput);
        live.timingResources.swap(staged.timingResources);
        live.timingContent.swap(staged.timingContent);
        live.edits.swap(staged.edits);
        live.poses.swap(staged.poses);
        live.frameRanges.swap(staged.frameRanges);
    }

    void Publish()
    {
        const auto current = DocumentView(live);
        const auto replacement = DocumentView(staged);
        const MarcusMoviePublication host{this,
            [](void *p) noexcept {
                auto &movie = static_cast<MovieOpening *>(p)->live;
                movie.ResetTimingJob();
                movie.ResetASMRenderer();
            },
            [](void *p) noexcept { static_cast<MovieOpening *>(p)->SwapHostDocument(); },
            [](void *p) noexcept { static_cast<MovieOpening *>(p)->live.animations.clear(); },
            [](void *p) noexcept {
                auto &movie = static_cast<MovieOpening *>(p)->live;
                movie.playback.SetFonts(movie.timingInput ? movie.timingInput->fonts : nullptr);
            },
            [](void *p) noexcept { marcus_reset_sound_mix(&static_cast<MovieOpening *>(p)->live); },
            &live.preview.NativeSession(), &live.waveforms, &live.placementDrafts, &live.frame, &live.cameraThumbnail,
            &live.undo.stack, MarcusPlayer::UndoHistory::Release};
        marcus_movie_open_publish(mode, &current, &replacement, &host);
    }
};

bool OpenMovieSession(MarcusPlayer &player, std::shared_ptr<MarcusMovieFile> file, const char *resources,
                      const char *directory, MarcusMovieOpenMode mode, MM::Error &error)
{
    MovieOpening opening(player, std::move(file), resources, directory, mode);
    auto &staged = opening.staged;
    const auto path = (staged.content ? staged.content->movie :
        staged.timingInput ? staged.timingInput->path : std::filesystem::path{}).u8string();
    if (!player.preview.OpenStaged(path, staged.timingResources, error, staged.preserveEditFraming,
        &opening, [](void *p, MMArchiveReader *reader, MM::Error &error) {
            return static_cast<MovieOpening *>(p)->Read(reader, error);
        }, staged.preview, [](void *p, MM::Error &error) {
            return static_cast<MovieOpening *>(p)->Admit(error);
        }))
        return false;
    opening.Publish();
    return true;
}

bool OpenEditedBase(MarcusPlayer *player, const std::shared_ptr<MarcusMovieFile> &file, MM::Error &error)
{
    return OpenMovieSession(*player, file, player->timingResources.c_str(), player->timingContent.c_str(),
                            MARCUS_RESTORE_BASE, error);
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
                movie.Selected() = -1;
                movie.playback.InvalidateMovieFrame();
                movie.objects.clear();
                movie.soundSheet.Clear();
                movie.preview.ClearScene();
                mm_preview_session_stop_playback(&movie.preview.NativeSession());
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
                        snapshot ? snapshot->scene : movie.Selected(), snapshot && snapshot->actorEdit ? 1 : 0,
                        edits.sounds.get(), edits.captions.get()};
            },
            [](const void *left, const void *right) {
                return int(static_cast<const MarcusMovieFile *>(left)->path ==
                           static_cast<const MarcusMovieFile *>(right)->path);
            },
            [](void *p, MMI32 scene) {
                const auto &movie = static_cast<SnapshotHost *>(p)->movie;
                return int(movie.Selected() == scene && static_cast<std::size_t>(scene) < movie.sceneInfo.size() &&
                           movie.preview.Info().scene && movie.preview.Info().asset.number == movie.sceneInfo.Number(scene));
            },
            Apply,
            [](void *p, const void *record) {
                auto &movie = static_cast<SnapshotHost *>(p)->movie;
                ++movie.document;
                movie.playback.InvalidateMovieFrame();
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
                      MM::Error &error, std::shared_ptr<const MarcusEditedRanges> ranges = {},
                      std::shared_ptr<const MarcusEditedPoses> poses = {})
{
    EditHistory history(movie);
    history.record->actorEdit = edit;
    auto replacement = history.before;
    replacement.edits = std::move(edits);
    if (poses)
        replacement.poses = std::move(poses);
    if (ranges)
        replacement.frameRanges = std::move(ranges);
    replacement.modified = true;
    SnapshotHost host{movie, error, {}};
    const auto services = host.Services();
    const auto applied = mm_movie_snapshot_edit_live(&movie.undo.stack, history.record.release(), &replacement,
                                                       MarcusPlayer::UndoHistory::Release, &services);
    if (host.failure)
        std::rethrow_exception(host.failure);
    return applied != 0;
}

struct CameraReframeHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::shared_ptr<MarcusLiveEdits> edits;
    std::shared_ptr<MarcusEditedTracks> tracks;
    std::shared_ptr<MarcusEditedPoses> poses;
    std::exception_ptr failure;

    template <class Effect> static int Run(void *p, Effect effect)
    {
        auto &host = *static_cast<CameraReframeHost *>(p);
        try { return effect(host); }
        catch (...) { host.failure = std::current_exception(); return -1; }
    }

    MarcusReframeHost Services()
    {
        return {this,
            [](void *p, MMU32 index, MarcusProjection *camera) {
                return marcus_camera_projection(&static_cast<CameraReframeHost *>(p)->movie, index, camera);
            },
            [](void *p) {
                return Run(p, [](auto &h) { return CancelPropPreviews(&h.movie, h.error); });
            },
            [](void *p, MarcusReframeDraft *draft) {
                return Run(p, [&](auto &h) {
                    h.edits = std::make_shared<MarcusLiveEdits>(*h.movie.edits);
                    h.tracks = std::make_shared<MarcusEditedTracks>(*h.edits->tracks);
                    h.poses = std::make_shared<MarcusEditedPoses>(*h.movie.poses);
                    *draft = {h.tracks.get(), h.poses.get()};
                    return 1;
                });
            },
            [](void *p, MMU32 index, const MMSceneReframeTransform *transform, void **lease) {
                return Run(p, [&](auto &h) {
                    const auto file = MarcusCreateEventFile();
                    const int status = h.movie.preview.WriteReframedActor(index, *transform, file->path.u8string());
                    if (status == MM_SCENE_REFRAME_OK)
                        *lease = MarcusEditFile::Hold(file).release();
                    return status;
                });
            },
            [](void *p, MMU32 scene) {
                return Run(p, [&](auto &h) {
                    h.edits->tracks = h.tracks;
                    return CommitActorEdits(h.movie, {0, MarcusPlayer::ActorEdit::SceneTracks},
                                             std::move(h.edits), h.error, {}, std::move(h.poses));
                });
            }};
    }
};

struct ActorTrackHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::shared_ptr<MarcusLiveEdits> edits;
    std::shared_ptr<MarcusEditedRanges> ranges;
    std::unique_ptr<MarcusEditFile, decltype(&MarcusEditFile::Release)> lease{nullptr, MarcusEditFile::Release};
    std::exception_ptr failure;

    ActorTrackHost(MarcusPlayer &movie, MM::Error &error) : movie(movie), error(error) {}

    template <class Effect> static int Run(void *p, Effect effect)
    {
        auto &h = *static_cast<ActorTrackHost *>(p);
        try { return effect(h); }
        catch (...) { h.failure = std::current_exception(); return 0; }
    }

    void *Hold(const std::shared_ptr<MarcusMovieFile> &file)
    {
        lease = MarcusEditFile::Hold(file);
        return lease.get();
    }

    template <class Writer> bool Write(void **file, Writer writer)
    {
        const auto draft = MarcusCreateEventFile();
        if (!writer(draft->path.u8string()))
            return false;
        *file = Hold(draft);
        return true;
    }

    MarcusActorTrackHost Services()
    {
        return {this,
            [](void *p) { return Run(p, [](auto &h) { return CancelPropPreviews(&h.movie, h.error); }); },
            [](void *p, int withRange, MarcusActorTrackDraft *draft) {
                return Run(p, [&](auto &h) {
                    h.edits = std::make_shared<MarcusLiveEdits>(*h.movie.edits);
                    auto tracks = std::make_shared<MarcusEditedTracks>(*h.edits->tracks);
                    if (withRange)
                        h.ranges = std::make_shared<MarcusEditedRanges>(*h.movie.frameRanges);
                    *draft = {tracks.get(), h.ranges.get()};
                    h.edits->tracks = std::move(tracks);
                    return true;
                });
            },
            [](void *p, MMU32 scene, MMU32 actor) {
                return Run(p, [&](auto &h) {
                    return CommitActorEdits(h.movie, {actor, MarcusPlayer::ActorEdit::Appearance, scene},
                                            std::move(h.edits), h.error, std::move(h.ranges));
                });
            }};
    }

    bool Check(int status)
    {
        if (failure)
            std::rethrow_exception(failure);
        if (status == MARCUS_TRACK_SOURCE)
            error.message = "No actor track source IDs are available.";
        if (status == MARCUS_TRACK_MEMORY)
            throw std::bad_alloc();
        return status == MARCUS_TRACK_OK;
    }
};

static MarcusCostumeEditHost CostumeEditServices(ActorTrackHost &host)
{
    return {host.Services(), [](void *p, int object, const MMPreviewCostumeEdits *edits, int withRoute, void **file) {
        return ActorTrackHost::Run(p, [&](auto &h) {
            return h.Write(file, [&](const std::string &path) {
                return h.movie.preview.WriteObjectCostumeEdits(object, *edits, path, h.error, withRoute != 0);
            });
        });
    }};
}

static MarcusAnimationEditHost AnimationEditServices(ActorTrackHost &host)
{
    return {host.Services(), [](void *p, int object, const MMActorAnimation *edit, void **file, MMActorAnimationRange *range) {
        return ActorTrackHost::Run(p, [&](auto &h) {
            return h.Write(file, [&](const std::string &path) {
                int lastActorFrame, lastEditedFrame;
                if (!h.movie.preview.WriteObjectAnimationRequest(object, *edit, path, lastActorFrame, lastEditedFrame, h.error))
                    return false;
                *range = {lastActorFrame, lastEditedFrame};
                return true;
            });
        });
    }};
}

static bool CheckCostumeCatalogue(int result, MM::Error &error)
{
    if (result == MARCUS_COSTUME_CATALOGUE)
        error.message = "Select an actor or prop with costumes.";
    return result >= 0;
}

bool PublishPresentationEdit(MarcusPlayer &movie, std::shared_ptr<const MarcusLiveEdits> edits, MM::Error &error)
{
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
    return installed != 0;
}

struct SceneArchiveEditHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    bool caption;
    std::shared_ptr<MarcusLiveEdits> edits;
    std::exception_ptr failure;
    MMPrivateArchiveProfile profile{};
    std::unique_ptr<MarcusEditFile, decltype(&MarcusEditFile::Release)> file{nullptr, MarcusEditFile::Release};
    std::string sourcePath, stagedPath;

    SceneArchiveEditHost(MarcusPlayer &owner, MM::Error &diagnostic, bool captions)
        : movie(owner), error(diagnostic), caption(captions) {}

    template <class Effect> static auto Run(void *p, Effect effect)
    {
        auto &h = *static_cast<SceneArchiveEditHost *>(p);
        try { return effect(h); }
        catch (...) { h.failure = std::current_exception(); return decltype(effect(h)){}; }
    }

    MarcusSceneArchiveFiles Files()
    {
        profile = MarcusArchiveProfile();
        return {this,
            [](void *p, const void *source) {
                return Run(p, [&](auto &h) {
                    if (source)
                        h.sourcePath = MarcusEditFile::File(source)->path.u8string();
                    else if (h.movie.content)
                        h.sourcePath = h.movie.content->movie.u8string();
                    else
                        h.sourcePath.clear();
                    return h.sourcePath.c_str();
                });
            },
            [](void *p, const void *copy, void **file) {
                return Run(p, [&](auto &h) {
                    const auto staged = copy ? MarcusCopyMovie(MarcusEditFile::File(copy)->path, nullptr) : MarcusCreateEventFile();
                    h.stagedPath = staged->path.u8string();
                    h.file = MarcusEditFile::Hold(staged);
                    *file = h.file.get();
                    return h.stagedPath.c_str();
                });
            }, &profile};
    }

    MarcusSceneArchiveHost Services()
    {
        return {this,
            [](void *p) {
                return Run(p, [](auto &h) -> MMMovieSceneArchiveJournal * {
                    h.edits = std::make_shared<MarcusLiveEdits>(*h.movie.edits);
                    auto &journal = h.caption ? h.edits->captions : h.edits->sounds;
                    auto draft = std::make_shared<MarcusEditedSceneArchives>(*journal);
                    auto *result = draft.get();
                    journal = std::move(draft);
                    return result;
                });
            },
            [](void *p) {
                return Run(p, [](auto &h) -> int {
                    return PublishPresentationEdit(h.movie, std::move(h.edits), h.error);
                });
            },
            [](void *p) {
                return Run(p, [](auto &h) { mm_preview_session_seek_playback(&h.movie.preview.NativeSession()); return 1; });
            }};
    }

    void Check() const
    {
        if (failure)
            std::rethrow_exception(failure);
    }
};

MarcusCaptionLive CaptionLiveView(MarcusPlayer &movie)
{
    return {&movie.sceneInfo, movie.document, movie.Selected(), movie.retail_source, &movie.captionTarget,
            movie.edits->captions.get(), movie.edits->scenes.get(), &movie.sourceIds};
}

MarcusCaptionQuery CaptionQueryView(const MarcusPlayer &movie)
{
    return {&movie.preview.NativeSession().captions, &movie.sceneInfo, &movie.captionTarget,
            movie.document, movie.Selected()};
}

struct CaptionEditHost
{
    SceneArchiveEditHost edit;
    CaptionEditHost(MarcusPlayer &movie, MM::Error &error) : edit(movie, error, true) {}

    MarcusCaptionLiveHost Services()
    {
        MarcusCaptionArchiveHost files{edit.Files()};
        MarcusConfigureCaptionArchive(files);
        return {&edit,
            [](void *p) -> int {
                return SceneArchiveEditHost::Run(p, [](auto &h) { return CancelPropPreviews(&h.movie, h.error); });
            },
            files, edit.Services(), &edit.movie.preview.NativeSession().captions, edit.movie.playback.CaptionFonts()};
    }

    bool Result(int status, int detail) const
    {
        edit.Check();
        return MarcusCheckCaptionCatalog(status, detail);
    }
};

std::shared_ptr<MarcusSceneRenderSnapshot> CaptureSceneSnapshot(const MarcusPlayer &player, bool geometryOnly)
{
    auto snapshot = std::make_shared<MarcusSceneRenderSnapshot>();
    snapshot->content = player.content;
    snapshot->movie = player.timingInput;
    snapshot->base = player.timingInput ? player.content->movie.u8string() : std::string{};
    snapshot->mounts.Capture(player.preview, player.sourceIds);
    snapshot->request = MarcusCreateWorkingFile(MARCUS_WORKING_PREVIEW);
    const auto scene = player.edits->WorkerScene(player.baseSceneOrder, player.frameRanges.get(), player.poses.get());
    if (!marcus_preview_scene_request_write(snapshot->request->path.u8string().c_str(), &scene,
                                            &snapshot->mounts.View(), geometryOnly))
        throw std::runtime_error("Cannot prepare the scene snapshot for rendering.");
    return snapshot;
}
MarcusFramePreviews *CreateFramePreviews(const MarcusPlayer &player, bool cameras)
{
    return MarcusStartFramePreviews(player.timingInput, player.timingResources, player.timingContent, player.Selected(),
                                   cameras, false, {}, CaptureSceneSnapshot(player, false));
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

struct SceneEditHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::shared_ptr<MarcusLiveEdits> edits;
    std::unique_ptr<MarcusEditFile, decltype(&MarcusEditFile::Release)> file{nullptr, MarcusEditFile::Release};
    std::exception_ptr failure;
    MarcusAssetCatalogAccess catalogue{MarcusArchiveProfile(), MM_ARCHIVE_READ_OK};

    SceneEditHost(MarcusPlayer &movie, MM::Error &error) : movie(movie), error(error) {}

    template <class Effect> static int Run(void *p, Effect effect)
    {
        auto &h = *static_cast<SceneEditHost *>(p);
        try { return effect(h); }
        catch (...) { h.failure = std::current_exception(); return 0; }
    }

    MarcusSceneEditRequest Request() const
    {
        const auto &info = movie.preview.Info();
        return {movie.sceneInfo.Data(), movie.sceneInfo.size(), movie.Selected(), info.firstFrame, info.currentFrame,
                &movie.baseSceneOrder, &movie.assets[MARCUS_ASSET_BACKGROUND], movie.edits->storyboards.get(),
                &movie.edit_ids, &movie.sourceIds, &movie.retail_source};
    }

    MarcusSceneEditHost Services()
    {
        return {this, &catalogue,
            [](void *p, const char *resources, const char *content, int retail) {
                return Run(p, [&](auto &h) {
                    if (!h.movie.resources_ready)
                    {
                        h.movie.timingResources = resources;
                        h.movie.timingContent = content;
                    }
                    return retail ? EnsureRetailContent(h.movie, h.error) : EnsureResources(h.movie, h.error);
                });
            },
            [](void *p, const MarcusBoardWire *wire, MMU32 *background, void **file) {
                return Run(p, [&](auto &h) {
                    const auto archive = MarcusBoardContent(*wire, h.movie.timingResources, h.movie.timingContent);
                    h.file = MarcusEditFile::Hold(archive.file);
                    *background = archive.background;
                    *file = h.file.get();
                    return true;
                });
            },
            [](void *p, int storyboard, MarcusSceneEditDraft *draft) {
                return Run(p, [&](auto &h) {
                    h.edits = std::make_shared<MarcusLiveEdits>(*h.movie.edits);
                    auto scenes = std::make_shared<MarcusLiveEdits::Scenes>(*h.edits->scenes);
                    *draft = {&scenes->order, scenes.get(), nullptr, nullptr};
                    h.edits->scenes = std::move(scenes);
                    if (storyboard)
                    {
                        auto boards = std::make_shared<MarcusStoryboards>(*h.edits->storyboards);
                        auto cameras = std::make_shared<MarcusLiveEdits::Cameras>(*h.edits->cameras);
                        draft->storyboards = boards.get();
                        draft->cameras = cameras.get();
                        h.edits->storyboards = std::move(boards);
                        h.edits->cameras = std::move(cameras);
                    }
                    return true;
                });
            },
            [](void *p, MMI32 scene, MMI32 frame, int keepFraming, int seekFrame) {
                return Run(p, [&](auto &h) {
                    return ApplySceneEdit(h.movie, std::move(h.edits), scene, frame, keepFraming != 0, seekFrame != 0, h.error);
                });
            }};
    }

    bool Result(int status) const
    {
        if (failure)
            std::rethrow_exception(failure);
        if (!CheckAssetCatalogue(catalogue.status, error))
            return false;
        switch (status)
        {
        case MARCUS_SCENE_EDIT_OK: return true;
        case MARCUS_SCENE_EDIT_BACKGROUND: error.message = "The selected background is unavailable."; break;
        case MARCUS_SCENE_EDIT_BOARD: error.message = "Select a storyboard scene and valid camera settings."; break;
        case MARCUS_SCENE_EDIT_ID: error.message = "No scene IDs are available."; break;
        case MARCUS_SCENE_EDIT_SOURCE: error.message = "No background source IDs are available."; break;
        case MARCUS_SCENE_EDIT_ORDER: error.message = "Cannot add the scene to the movie order."; break;
        case MARCUS_SCENE_EDIT_MEMORY: throw std::bad_alloc();
        }
        return false;
    }
};

bool CheckSoundCatalogue(int status, MM::Error &error)
{
    if (status == MARCUS_SOUND_CATALOG_MEMORY)
        throw std::bad_alloc();
    if (status == MARCUS_SOUND_CATALOG_OK)
        return true;
    error.message = "Cannot open the built-in sound library (snds.3cn). Check the content directory.";
    return false;
}

struct SoundPreviewHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::unique_ptr<MarcusEditFile, decltype(&MarcusEditFile::Release)> lease{nullptr, MarcusEditFile::Release};
    std::exception_ptr failure;
    MMPrivateArchiveProfile profile = MarcusArchiveProfile();
    std::string candidatePath;

    SoundPreviewHost(MarcusPlayer &movie, MM::Error &error) : movie(movie), error(error) {}

    template <class Effect> static auto Run(void *p, Effect effect)
    {
        auto &host = *static_cast<SoundPreviewHost *>(p);
        try { return effect(host); }
        catch (...) { host.failure = std::current_exception(); return decltype(effect(host)){}; }
    }

    MarcusSoundPreviewHost Services()
    {
        return {this,
            movie.timingContent.c_str(),
            [](void *p) { return Run(p, [](auto &h) -> int { return EnsureRetailContent(h.movie, h.error); }); },
            [](void *p, void **file) {
                return Run(p, [&](auto &h) {
                    const auto candidate = MarcusCreateEventFile();
                    h.candidatePath = candidate->path.u8string();
                    h.lease = MarcusEditFile::Hold(candidate);
                    *file = h.lease.get();
                    return h.candidatePath.c_str();
                });
            },
            &profile,
            [](void *p, MMI32 source, void *file) {
                return Run(p, [&](auto &h) -> int { return MountGeneratedSource(h.movie, source, file, h.error); });
            },
            [](void *p, const MMPreviewCue *cue) {
                return Run(p, [&](auto &h) -> int { return h.movie.playback.Audition(*cue, h.error); });
            }};
    }

    bool Result(int status) const
    {
        if (failure)
            std::rethrow_exception(failure);
        if (status == MARCUS_SOUND_PREVIEW_CATALOG_MEMORY)
            return CheckSoundCatalogue(MARCUS_SOUND_CATALOG_MEMORY, error);
        if (status == MARCUS_SOUND_PREVIEW_CATALOG_OPEN)
            return CheckSoundCatalogue(MARCUS_SOUND_CATALOG_OPEN, error);
        if (status == MARCUS_SOUND_PREVIEW_ASSET)
            error.message = "Choose a built-in sound from the library.";
        if (status == MARCUS_SOUND_PREVIEW_SOURCE)
            error.message = "No sound source IDs are available.";
        return status == MARCUS_SOUND_PREVIEW_OK;
    }
};

bool SoundChange(MarcusPlayer &player, const MarcusSoundChange &change, MM::Error &error, int *added = nullptr)
{
    ActorTrackHost track(player, error);
    SceneArchiveEditHost archive(player, error, false);
    const MarcusSoundEditLive live{player.sceneInfo.Data(), player.sceneInfo.size(), player.Selected(),
        &player.soundSheet, player.preview.SeekSchedule(), player.edits->sounds.get(), player.edits->scenes.get(),
        &player.sourceIds, player.retail_source};
    const MarcusSceneSoundFiles files{archive.Files(), player.soundAssets.library};
    const MarcusSoundEditHost host{&track,
        [](void *p, MMU32 scene, const MMMovieSoundArchiveEdit *edit, const MMMovieTimingCue *cue, size_t occurrence,
           MMPreviewActorSoundDraft *draft, void **file) {
            return ActorTrackHost::Run(p, [&](auto &h) {
                return h.Write(file, [&](const std::string &path) {
                    const auto result = h.movie.preview.WriteActorSoundDraft(scene, *edit, *cue, occurrence, path, *draft);
                    if (const auto failure = marcus_sound_edit_error(result))
                    {
                        h.error.message = failure;
                        return false;
                    }
                    return true;
                });
            });
        },
        files, track.Services(), archive.Services()};
    const char *message;
    const int status = marcus_apply_sound_edit(&live, &change, &host, added, &message);
    if (track.failure)
        std::rethrow_exception(track.failure);
    archive.Check();
    if (message)
        error.message = message;
    if (status == MARCUS_SOUND_EDIT_MEMORY)
        throw std::bad_alloc();
    return status == MARCUS_SOUND_EDIT_APPLIED || status == MARCUS_SOUND_EDIT_UNCHANGED;
}
} // namespace

const MarcusBoardWire *MarcusGetStoryboardView(const MarcusPlayer *player)
{
    if (!player || player->Selected() < 0) return nullptr;
    const auto board = marcus_board_store_find(player->edits->storyboards.get(), player->sceneInfo.Number(player->Selected()));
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
        SceneEditHost host(*player, error);
        const auto request = host.Request();
        const auto services = host.Services();
        return host.Result(marcus_scene_apply_board(&request, &wire, newScene, camera, resources, content, &services));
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
        if (player->Selected() < 0 || !marcus_board_wire_size(&board) || camera >= static_cast<unsigned>(values.angle_count)) return false;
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
    if (!player || player->Selected() < 0) return false;
    for (unsigned i = 0; i < palette.size(); ++i) palette[i] = player->preview.PresentationColour(0xfe000000 | i) & 0xffffff;
    return true;
}
bool MarcusRenderLocalWorld(MarcusPlayer *player, const MMPreviewView &view,
                            MMPreviewOwnedFrame &frame, MM::Error &error)
{
    return player && player->preview.RenderFrame(view, frame, error);
}
static bool CheckTextEdit(int status, int nameStatus, MM::Error &error)
{
    switch (status)
    {
    case MARCUS_TEXT_EDIT_OK: return true;
    case MARCUS_TEXT_EDIT_NAME: MarcusCheckTextName(nameStatus); break;
    case MARCUS_TEXT_EDIT_SHAPE: error.message = "Choose a valid 3D text shape."; break;
    case MARCUS_TEXT_EDIT_FONT_SOURCE:
        error.message = "Choose an original 3D font or keep this text's current font.";
        break;
    case MARCUS_TEXT_EDIT_FONT: error.message = "The selected 3D font is unavailable."; break;
    case MARCUS_TEXT_EDIT_MATERIAL: error.message = "Material lighting or texture placement is out of range."; break;
    case MARCUS_TEXT_EDIT_SOURCE: error.message = "No text source IDs are available."; break;
    case MARCUS_TEXT_EDIT_MEMORY: throw std::bad_alloc();
    case MARCUS_TEXT_EDIT_TEMPLATE: error.message = "Cannot create the 3D text template."; break;
    }
    return false;
}

struct TextTemplateStage
{
    MMPrivateArchiveProfile profile = MarcusArchiveProfile();
    std::shared_ptr<MarcusMovieFile> file;
    std::unique_ptr<MarcusEditFile, decltype(&MarcusEditFile::Release)> lease{nullptr, MarcusEditFile::Release};
    std::string path;
    std::exception_ptr failure;

    MarcusTextTemplateFiles Services()
    {
        return {this, &profile, [](void *p, void **lease) -> const char * {
            auto &stage = *static_cast<TextTemplateStage *>(p);
            try
            {
                stage.file = MarcusCreateEventFile();
                stage.path = stage.file->path.u8string();
                if (lease)
                {
                    stage.lease = MarcusEditFile::Hold(stage.file);
                    *lease = stage.lease.get();
                }
                return stage.path.c_str();
            }
            catch (...) { stage.failure = std::current_exception(); return nullptr; }
        }};
    }

    void Check() const
    {
        if (failure)
            std::rethrow_exception(failure);
    }
};

struct TextPreviewHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    TextTemplateStage stage;
    std::exception_ptr failure;

    template<class Effect> static int Run(void *p, Effect effect)
    {
        auto &host = *static_cast<TextPreviewHost *>(p);
        try { return effect(host); }
        catch (...) { host.failure = std::current_exception(); return 0; }
    }

    MarcusTextPreviewHost Services(const MarcusTextTemplateFiles &files)
    {
        return {this,
            [](void *p) { return Run(p, [](auto &h) { return EnsureRetailContent(h.movie, h.error); }); },
            &files,
            [](void *p, int object, const char *path, const MMTag *font, const MMMaterialAppearance *appearance, const MMTag *preset) {
                return Run(p, [&](auto &h) {
                    return h.movie.preview.WriteTextPreviewAppearance(object, preset != nullptr,
                        preset ? preset->sid : 0, preset ? preset->number : 0, appearance,
                        path, font->sid, font->number, h.error);
                });
            }};
    }
};

std::shared_ptr<MarcusMovieFile> MarcusPrepareTextPreview(MarcusPlayer *player, int object, const MarcusText &text)
{
    std::shared_ptr<MarcusMovieFile> result;
    Guard(player, [&](MM::Error &error) {
        TextPreviewHost host{*player, error, {}, {}};
        const auto files = host.stage.Services();
        const auto services = host.Services(files);
        int nameStatus = MM_TEXT_NAME_OK;
        const int status = marcus_prepare_text_preview(object, &text, &player->retail_source, &services, &nameStatus);
        host.stage.Check();
        if (host.failure)
            std::rethrow_exception(host.failure);
        if (!CheckTextEdit(status, nameStatus, error))
            return false;
        result = std::move(host.stage.file);
        return true;
    });
    return result;
}
static bool PublishActorMembership(MarcusPlayer *player, const MMPreviewLiveProp &actor,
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
    player->animations.clear();
    result = host.matchedObject;
    return true;
}

static MarcusActorEditScene ActorEditScene(const MarcusPlayer &movie)
{
    const auto &frame = movie.preview.Info();
    return {movie.sceneInfo.Data(), movie.sceneInfo.size(), movie.Selected(),
            frame.currentFrame, frame.firstFrame, frame.lastFrame};
}

struct ActorMembershipHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    std::shared_ptr<MarcusMovieFile> file;
    std::shared_ptr<MarcusLiveEdits> edits;
    std::unique_ptr<MarcusEditFile, decltype(&MarcusEditFile::Release)> lease{nullptr, MarcusEditFile::Release};
    std::exception_ptr failure;

    ActorMembershipHost(MarcusPlayer &movie, MM::Error &error) : movie(movie), error(error) {}

    template <class Effect> int Run(Effect effect)
    {
        try { return effect(); }
        catch (...) { failure = std::current_exception(); return 0; }
    }

    MarcusActorEditHost Services()
    {
        return {this,
            [](void *p) {
                auto &h = *static_cast<ActorMembershipHost *>(p);
                return h.Run([&] { return EnsureRetailContent(h.movie, h.error); });
            },
            [](void *p, int withText, MarcusActorEditDraft *draft) {
                auto &h = *static_cast<ActorMembershipHost *>(p);
                return h.Run([&] {
                    h.edits = std::make_shared<MarcusLiveEdits>(*h.movie.edits);
                    auto members = std::make_shared<MarcusEditedActors>(*h.edits->members);
                    h.lease = MarcusEditFile::Hold(h.file);
                    *draft = {members.get(), nullptr, h.lease.get()};
                    h.edits->members = std::move(members);
                    if (withText)
                    {
                        auto texts = std::make_shared<MarcusEditedTexts>(*h.edits->texts);
                        draft->texts = texts.get();
                        h.edits->texts = std::move(texts);
                    }
                    return 1;
                });
            },
            [](void *p, const MMPreviewLiveProp *actor, int *object) {
                auto &h = *static_cast<ActorMembershipHost *>(p);
                return h.Run([&] {
                    return PublishActorMembership(&h.movie, *actor, std::move(h.edits), *object, h.error);
                });
            }};
    }

    void Check() const
    {
        if (failure)
            std::rethrow_exception(failure);
    }
};

struct ActorCopyHost
{
    MarcusPlayer &movie;
    std::unique_ptr<MarcusObjectClipboard> copy;
    std::exception_ptr failure;

    MarcusActorCopyHost Services()
    {
        return {this,
            [](void *p, int index, MarcusObject *object) {
                return marcus_object(&static_cast<ActorCopyHost *>(p)->movie, index, object);
            },
            [](void *p, const MarcusArchiveActorCopy *source) -> int {
                auto &host = *static_cast<ActorCopyHost *>(p);
                try
                {
                    const auto movie = host.movie.content->movie.u8string();
                    const auto templates = (std::filesystem::u8path(host.movie.timingContent) / "tmpls.3cn").u8string();
                    auto request = *source;
                    request.movie = movie.c_str();
                    request.templates = templates.c_str();
                    host.copy = MarcusCopyObject(request);
                    return bool(host.copy);
                }
                catch (...) { host.failure = std::current_exception(); return 0; }
            }};
    }
};

struct ActorPasteHost
{
    ActorMembershipHost edit;
    const MarcusObjectClipboard *clipboard;
    std::string trackPath, candidatePath;

    ActorPasteHost(MarcusPlayer &movie, MM::Error &error, const MarcusObjectClipboard *clipboard)
        : edit(movie, error), clipboard(clipboard) {}

    MarcusActorPasteHost Services()
    {
        return {edit.Services(), this,
            [](void *p) {
                auto &h = static_cast<ActorPasteHost *>(p)->edit;
                return h.Run([&] { return CancelPropPreviews(&h.movie, h.error); });
            },
            [](void *p, MarcusActorPasteArchive *archive) {
                auto &h = *static_cast<ActorPasteHost *>(p);
                return h.edit.Run([&] {
                    h.edit.file = MarcusCreateEventFile();
                    h.trackPath = h.clipboard->file->path.u8string();
                    h.candidatePath = h.edit.file->path.u8string();
                    archive->track = h.trackPath.c_str();
                    archive->candidate = h.candidatePath.c_str();
                    archive->generated = &h.edit.file->actorSources;
                    MarcusPasteArchiveServices(*archive);
                    return 1;
                });
            }};
    }
};

static bool CheckAssetCatalogue(int status, MM::Error &error)
{
    switch (status)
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
}

static int ReadCatalogue(MarcusPlayer *player, const char *directory, MarcusAssetKind kind)
{
    const bool ok = Guard(player, [&](MM::Error &error) {
        if (!directory) return false;
        const auto profile = MarcusArchiveProfile();
        return CheckAssetCatalogue(marcus_asset_catalog_load(&player->assets[kind], kind, directory, &profile), error);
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

static MarcusActorInsertRequest ActorInsertRequest(MarcusPlayer &movie)
{
    return {ActorEditScene(movie), &movie.edit_ids, &movie.sourceIds, &movie.retail_source,
            movie.assets, movie.timingContent.c_str()};
}

static MarcusActorInsertHost ActorInsertServices(ActorMembershipHost &host, MarcusAssetCatalogAccess &catalogue,
                                                const MarcusTextTemplateFiles *files = nullptr)
{
    return {host.Services(), &catalogue,
        [](void *p, float point[3]) {
            auto &h = *static_cast<ActorMembershipHost *>(p);
            return h.Run([&] { return h.movie.preview.NextPlacementPoint(point); });
        },
        [](void *p) { static_cast<ActorMembershipHost *>(p)->movie.preview.ReusePlacementPoint(); },
        files,
        [](void *p, const char *path, const MMMaterialAppearance *appearance, const MMTag *preset) {
            auto &h = *static_cast<ActorMembershipHost *>(p);
            return h.Run([&] {
                return h.movie.preview.WriteTextAppearance(-1, preset != nullptr,
                    preset ? preset->sid : 0, preset ? preset->number : 0, *appearance, path, h.error);
            });
        }};
}

struct TextReadHost
{
    MarcusPlayer &movie;
    MM::Error &error;
    MM::PreviewObjectText before;
    std::exception_ptr failure;

    TextReadHost(MarcusPlayer &movie, MM::Error &error) : movie(movie), error(error) {}

    template <class Host, class Effect> static int Run(void *p, Effect effect)
    {
        auto &h = *static_cast<Host *>(p);
        try { return effect(h); }
        catch (...) { h.failure = std::current_exception(); return 0; }
    }

    void Check() const
    {
        if (failure)
            std::rethrow_exception(failure);
    }

    MarcusTextReadHost ReadServices()
    {
        return {this,
            [](void *p, int object, MMMovieTextDescription *value) {
                return Run<TextReadHost>(p, [&](auto &h) {
                    if (!h.movie.preview.ObjectText(object, h.before, h.error))
                        return false;
                    const auto &text = h.before;
                    *value = {text.text.data(), text.text.size(), text.fontSource, text.shape, text.font};
                    return true;
                });
            },
            [](void *p, int object, const MMTag *preset, MMMaterialAppearance *value) {
                return Run<TextReadHost>(p, [&](auto &h) {
                    return h.movie.preview.ReadTextAppearance(object, preset != nullptr, preset ? preset->sid : 0,
                        preset ? preset->number : 0, *value, h.error);
                });
            },
            [](void *p) { return Run<TextReadHost>(p, [](auto &h) { return EnsureRetailContent(h.movie, h.error); }); }};
    }
};

struct TextEditHost : TextReadHost
{
    using TextReadHost::TextReadHost;
    std::shared_ptr<MarcusLiveEdits> edits;
    TextTemplateStage stage;
    MarcusAssetCatalogAccess catalogue{MarcusArchiveProfile(), MM_ARCHIVE_READ_OK};

    MarcusTextEditHost Services(const MarcusTextTemplateFiles &files)
    {
        return {this, ReadServices(), &catalogue,
            [](void *p) { return Run<TextEditHost>(p, [](auto &h) { return CancelPropPreviews(&h.movie, h.error); }); },
            &files,
            [](void *p, int object, const char *path, const MMMaterialAppearance *appearance, const MMTag *preset) {
                return Run<TextEditHost>(p, [&](auto &h) {
                    return h.movie.preview.WriteTextAppearance(object, preset != nullptr,
                        preset ? preset->sid : 0, preset ? preset->number : 0, *appearance, path, h.error);
                });
            },
            [](void *p) -> MMMovieTextJournal * {
                MMMovieTextJournal *draft = nullptr;
                Run<TextEditHost>(p, [&](auto &h) {
                    h.edits = std::make_shared<MarcusLiveEdits>(*h.movie.edits);
                    auto texts = std::make_shared<MarcusEditedTexts>(*h.edits->texts);
                    draft = texts.get();
                    h.edits->texts = std::move(texts);
                    return true;
                });
                return draft;
            },
            [](void *p, MMU32 actor) {
                return Run<TextEditHost>(p, [&](auto &h) {
                    return CommitActorEdits(h.movie, {actor, MarcusPlayer::ActorEdit::Appearance}, std::move(h.edits), h.error);
                });
            }};
    }
};

static bool CheckActorInsert(int status, bool text, MM::Error &error)
{
    switch (status)
    {
    case MARCUS_ACTOR_INSERT_OK: return true;
    case MARCUS_ACTOR_INSERT_SCENE:
        error.message = text ? "Create or open a scene before adding 3D text."
                             : "Create or open a scene before inserting an object.";
        break;
    case MARCUS_ACTOR_INSERT_ASSET:
        error.message = text ? "The selected 3D font is unavailable." : "The selected object is unavailable.";
        break;
    case MARCUS_ACTOR_INSERT_IDS: error.message = "No object IDs are available."; break;
    case MARCUS_ACTOR_INSERT_SOURCE: error.message = "No text source IDs are available."; break;
    case MARCUS_ACTOR_INSERT_NO_POINT: error.message = "This scene has no background placement point."; break;
    case MARCUS_ACTOR_INSERT_POINT_RANGE: error.message = "The placement point is out of range."; break;
    case MARCUS_ACTOR_INSERT_MEMORY: throw std::bad_alloc();
    case MARCUS_ACTOR_INSERT_TEXT_SHAPE: error.message = "Choose a valid 3D text shape."; break;
    case MARCUS_ACTOR_INSERT_TEXT_TEMPLATE: error.message = "Cannot create the 3D text template."; break;
    case MARCUS_ACTOR_INSERT_TEXT_MATERIAL: error.message = "Material lighting or texture placement is out of range."; break;
    }
    return false;
}

static int InsertTemplate(MarcusPlayer *player, unsigned long chunk, bool actor)
{
    int result = -1;
    const bool ok = Guard(player, [&](MM::Error &error) {
        ActorMembershipHost host(*player, error);
        const auto request = ActorInsertRequest(*player);
        MarcusAssetCatalogAccess catalogue{MarcusArchiveProfile(), MM_ARCHIVE_READ_OK};
        const auto services = ActorInsertServices(host, catalogue);
        const int status = marcus_actor_insert_template(&request, chunk, actor, &result, &services);
        host.Check();
        return CheckAssetCatalogue(catalogue.status, error) && CheckActorInsert(status, false, error);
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
            if (!work || work->scene != player->Selected() || work->frame != info.currentFrame ||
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
            const auto source = player->content ? player->content->movie : std::filesystem::path{};
            if (!source.empty() && std::filesystem::equivalent(source, destination, sameSourceError))
            { error.message = "Choose a different filename for Save copy; the current movie is open."; return false; }
            MarcusSaveMovieCopy(source, destination, format, *player->poses, *player->frameRanges, *player->edits,
                std::filesystem::u8path(player->timingContent) / "tmpls.3cn",
                [&](const std::filesystem::path &movie, const std::filesystem::path &candidate) {
                    const auto dependencies = player->content ? player->content->Dependencies()
                        : std::vector<MM::V3dmm::Dependency>{{mm_vmm_library_name(MM_VMM_BASE_LIBRARY), {}}};
                    if (!player->edits->storyboards->count)
                        MM::V3dmm::WriteBundle(MM::V3dmm::WholeFile(movie), dependencies, candidate);
                    else
                        MarcusWriteStoryboardBundle(movie, *player->edits->storyboards, player->timingResources, player->timingContent,
                            dependencies,
                            player->content ? player->content->files.Files("v3dmm", ".3cn") : std::vector<std::filesystem::path>{},
                            candidate);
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
            return resources && directory && OpenMovieSession(*player, player->timingInput, resources, directory,
                                                              MARCUS_RELOAD_MOVIE, error);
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
            TextReadHost host(*player, error);
            const auto services = host.ReadServices();
            const int ok = marcus_read_text_preset(chunk, &player->retail_source, material, &services);
            host.Check();
            return ok != 0;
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
            ActorCopyHost host{*player, {}, {}};
            const auto &edits = *player->edits;
            const MarcusActorCopyRequest request{ActorEditScene(*player),
                edits.members.get(), player->poses.get(), edits.texts.get(), edits.tracks.get()};
            const auto services = host.Services();
            const int status = marcus_actor_clipboard_copy(&request, object, &services);
            if (host.failure)
                std::rethrow_exception(host.failure);
            if (status == MARCUS_ACTOR_CLIPBOARD_SELECTION)
                error.message = "Select an object to copy.";
            copy = std::move(host.copy);
            return status == MARCUS_ACTOR_CLIPBOARD_OK;
        });
        return copy.release();
    }
    void marcus_object_clipboard_destroy(MarcusObjectClipboard *clipboard) { delete clipboard; }
    int marcus_paste_object(MarcusPlayer *player, const MarcusObjectClipboard *clipboard)
    {
        int object = -1;
        Guard(player, [&](MM::Error &error) {
            const MarcusActorPasteRequest request{ActorEditScene(*player), &player->edit_ids,
                                                   &player->sourceIds, &player->retail_source};
            ActorPasteHost host{*player, error, clipboard};
            const auto services = host.Services();
            MarcusClipboardError archiveError{};
            const int status = marcus_actor_clipboard_paste(&request, clipboard ? clipboard->track.get() : nullptr,
                                                            &object, &services, &archiveError);
            host.edit.Check();
            switch (status)
            {
            case MARCUS_ACTOR_CLIPBOARD_OK: return true;
            case MARCUS_ACTOR_CLIPBOARD_DESTINATION:
                error.message = "Copy an object and open a destination scene first.";
                break;
            case MARCUS_ACTOR_CLIPBOARD_IDS: error.message = "No object IDs are available."; break;
            case MARCUS_ACTOR_CLIPBOARD_SOURCES: error.message = "No pasted actor source IDs are available."; break;
            case MARCUS_ACTOR_CLIPBOARD_MEMORY: throw std::bad_alloc();
            case MARCUS_ACTOR_CLIPBOARD_ARCHIVE: MarcusCheckClipboard(archiveError); break;
            }
            return false;
        });
        return object;
    }
    int marcus_copy_to_camera(MarcusPlayer *player, const MarcusImage *work)
    {
        return Guard(player, [&](MM::Error &error) {
            const auto &info = player->preview.Info();
            const MarcusReframeRequest request{&player->preview.NativeSession(), &player->sourceIds,
                player->sceneInfo.Data(), player->sceneInfo.size(), player->document,
                info.currentFrame, player->retail_source, info.currentCamera};
            CameraReframeHost host{*player, error, {}, {}, {}, {}};
            const auto services = host.Services();
            const int status = marcus_reframe_scene(&request, work, &services);
            if (host.failure)
                std::rethrow_exception(host.failure);
            if (status >= 0)
            {
                MarcusCheckReframe(status);
                return true;
            }
            if (status == MARCUS_REFRAME_MEMORY) throw std::bad_alloc();
            if (status == MARCUS_REFRAME_VIEW) error.message = "Use the current perspective work view.";
            if (status == MARCUS_REFRAME_CAMERA) error.message = "This scene does not have a perspective movie camera.";
            if (status == MARCUS_REFRAME_SOURCE) error.message = "No actor track source IDs are available.";
            return false;
        });
    }
    MarcusCaptionList *marcus_captions(MarcusPlayer *player)
    {
        MarcusCaptionList *result = nullptr;
        Guard(player, [&](MM::Error &error) {
            CaptionEditHost host(*player, error);
            const auto live = CaptionLiveView(*player);
            const auto services = host.Services();
            int detail;
            const int status = marcus_caption_live_catalog(&live, &player->preview.NativeSession(), &services, &result, &detail);
            return host.Result(status, detail);
        });
        return result;
    }
    int marcus_caption_font_count(MarcusPlayer *player, MarcusCaptionList *list)
    {
        if (!Guard(player, [&](MM::Error &) {
            if (!marcus_caption_catalog_current(list, player->document, &player->sceneInfo, player->Selected()))
                return false;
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
            const auto view = CaptionQueryView(*player);
            const auto *name = marcus_caption_query_font(&view, list, index);
            return name && player->playback.CaptionFontSample(name, *image);
        });
    }
    void marcus_caption_preview(MarcusPlayer *player, const MarcusCaptionList *list, int index)
    {
        if (!player) return;
        const auto live = CaptionLiveView(*player);
        marcus_caption_live_select(&live, &player->preview.NativeSession().captions, list, index);
    }
    int marcus_caption_draft(MarcusPlayer *player, const MarcusCaptionList *list, int index,
                             const MarcusCaptionOptions *options, const char *text)
    {
        return Guard(player, [&](MM::Error &error) {
            CaptionEditHost host(*player, error);
            const auto live = CaptionLiveView(*player);
            const auto services = host.Services();
            int layoutStatus, detail;
            const int result = marcus_caption_live_draft(&live, list, index, options, text, &services, &layoutStatus, &detail);
            if (layoutStatus) return MarcusPlayback::CheckCaptions(layoutStatus, error);
            return host.Result(result, detail);
        });
    }
    const MarcusCaptionStop *marcus_caption_positions(const MarcusPlayer *player, int *count, int *scroll)
    {
        return marcus_caption_query_positions(player ? &player->preview.NativeSession().captions : nullptr, count, scroll);
    }
    int marcus_caption_caret(MarcusPlayer *player, int offset)
    {
        return player && mm_caption_scene_caret(&player->preview.NativeSession().captions, offset);
    }
    int marcus_caption_at(const MarcusPlayer *player, const MarcusCaptionList *list, int x, int y)
    {
        if (!player) return -1;
        const auto view = CaptionQueryView(*player);
        return marcus_caption_query_hit(&view, list, x, y);
    }
    int marcus_edit_caption(MarcusPlayer *player, const MarcusCaptionList *list, int index,
                            const MarcusCaptionOptions *options, const char *text)
    {
        return Guard(player, [&](MM::Error &error) {
            CaptionEditHost host(*player, error);
            const auto live = CaptionLiveView(*player);
            const auto services = host.Services();
            int detail;
            const int status = marcus_caption_live_edit(&live, list, index, options, text, &services, &detail);
            return host.Result(status, detail);
        });
    }
    int marcus_costume_count(MarcusPlayer *player, int object)
    {
        int count = -1;
        return Guard(player, [&](MM::Error &error) {
            count = marcus_costume_catalogue(&player->preview.NativeSession(), object, -1, nullptr);
            return CheckCostumeCatalogue(count, error);
        }) ? count : -1;
    }
    int marcus_costume(MarcusPlayer *player, int object, int index, MarcusCostume *costume)
    {
        return Guard(player, [&](MM::Error &error) {
            return costume && CheckCostumeCatalogue(
                marcus_costume_catalogue(&player->preview.NativeSession(), object, index, costume), error);
        });
    }
    static int CostumePreview(MarcusPlayer *player, int object, int bodySet, const MarcusCostume *choices, int count,
        float yaw, float pitch, float zoom, int width, int height, MarcusImage *image)
    {
        if (!image) return 0;
        *image = {};
        return Guard(player, [&](MM::Error &error) {
            MMPreviewCostumeEdits edits{};
            if (!marcus_costume_choice_view(choices, count, &edits) || width < 64 || height < 64 ||
                width > 1024 || height > 1024)
                return false;
            MM::PreviewView view;
            view.width = width; view.height = height; view.yaw = yaw; view.pitch = pitch; view.zoom = zoom;
            if (!player->preview.RenderObjectCostumeEdits(object, edits, view, player->costumeImage, error, bodySet))
                return false;
            image->width = int(player->costumeImage.width); image->height = int(player->costumeImage.height);
            image->pitch = image->width * 4; image->rgba = player->costumeImage.rgba.data();
            image->projection = CopyProjection(player->costumeImage.projection);
            std::copy(player->costumeImage.contentRect, player->costumeImage.contentRect + 4, image->content_rect);
            image->scene = player->Selected(); image->frame = player->preview.Info().currentFrame; image->document = player->document;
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
            const MarcusCostumeEdit request{ActorEditScene(*player), &player->preview.NativeSession(),
                &player->objects, player->edits->tracks.get(), &player->sourceIds, player->retail_source};
            ActorTrackHost host(*player, error);
            const auto services = CostumeEditServices(host);
            const int status = marcus_apply_costume_edit(&request, object, choices, count, &services);
            switch (status)
            {
            case MARCUS_COSTUME_SELECTION: error.message = "Select a visible actor or prop."; break;
            case MARCUS_COSTUME_CATALOGUE: error.message = "Select an actor or prop with costumes."; break;
            case MARCUS_COSTUME_CHOICE: error.message = "Choose one available costume per body part."; break;
            }
            return host.Check(status);
        });
    }
    int marcus_object_action_count(MarcusPlayer *player, int object)
    {
        int count = 0;
        return Guard(player, [&](MM::Error &error) {
            count = marcus_action_catalog_load(&player->objectActions, &player->preview.NativeSession(), object,
                                                MarcusArchiveProfile().unit);
            switch (count)
            {
            case MARCUS_ACTION_CATALOG_SELECTION:
                error.message = "Select an actor, prop or 3D text object with actions.";
                break;
            case MARCUS_ACTION_CATALOG_TEXT:
                error.message = "Archive text cannot be decoded.";
                break;
            case MARCUS_ACTION_CATALOG_MEMORY:
                error.message = "Insufficient memory for actor actions.";
                break;
            }
            return count >= 0;
        }) ? count : 0;
    }
    int marcus_object_action(const MarcusPlayer *player, int index, MarcusObjectAction *action)
    {
        return player && marcus_action_catalog_get(&player->objectActions, index, action);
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
                const auto key = std::make_tuple(player->document, player->Selected(), frame, object, action);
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
            image->scene = player->Selected(); image->frame = frame; image->document = player->document;
            return true;
        });
    }
    int marcus_edit_animation(MarcusPlayer *player, int object, const MMActorAnimation *edit)
    {
        return Guard(player, [&](MM::Error &error) {
            const MarcusAnimationEdit request{ActorEditScene(*player), &player->preview.NativeSession(),
                                               &player->objects, &player->sourceIds, player->retail_source};
            ActorTrackHost host(*player, error);
            const auto services = AnimationEditServices(host);
            const int status = marcus_apply_animation_edit(&request, object, edit, &services);
            if (status == MARCUS_ANIMATION_SELECTION)
                error.message = "Select an on-stage object.";
            return host.Check(status);
        });
    }
    int marcus_add_text_options(MarcusPlayer *player, const MarcusText *options)
    {
        if (!options || !std::memchr(options->text, 0, sizeof(options->text))) return -1;
        int result = -1;
        const bool ok = Guard(player, [&](MM::Error &error) {
            ActorMembershipHost host(*player, error);
            const auto request = ActorInsertRequest(*player);
            MarcusAssetCatalogAccess catalogue{MarcusArchiveProfile(), MM_ARCHIVE_READ_OK};
            TextTemplateStage stage;
            const auto files = stage.Services();
            const auto services = ActorInsertServices(host, catalogue, &files);
            int nameStatus = MM_TEXT_NAME_OK;
            const int status = marcus_actor_insert_text(&request, options, &result, &services, &nameStatus);
            stage.Check();
            host.Check();
            if (status == MARCUS_ACTOR_INSERT_TEXT_NAME)
                MarcusCheckTextName(nameStatus);
            return CheckAssetCatalogue(catalogue.status, error) && CheckActorInsert(status, true, error);
        });
        return ok ? result : -1;
    }
    int marcus_text(MarcusPlayer *player, int object, MarcusText *text)
    {
        return Guard(player, [&](MM::Error &error) {
            TextReadHost host(*player, error);
            const auto services = host.ReadServices();
            const int ok = marcus_read_live_text(object, player->retail_source, text, &services);
            host.Check();
            return ok != 0;
        });
    }
    int marcus_set_text(MarcusPlayer *player, int index, const MarcusText *text)
    {
        return Guard(player, [&](MM::Error &error) {
            const MarcusTextEdit request{ActorEditScene(*player), &player->objects, player->edits->texts.get(),
                &player->sourceIds, &player->retail_source, &player->assets[MARCUS_ASSET_FONT], player->timingContent.c_str()};
            TextEditHost host(*player, error);
            const auto files = host.stage.Services();
            const auto services = host.Services(files);
            int nameStatus = MM_TEXT_NAME_OK;
            const int status = marcus_replace_live_text(&request, index, text, &services, &nameStatus);
            host.stage.Check();
            host.Check();
            return CheckAssetCatalogue(host.catalogue.status, error) && CheckTextEdit(status, nameStatus, error);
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
                        cameras->Set({movie.sceneInfo.Number(movie.Selected()), key, camera});
                        h.edits->cameras = std::move(cameras);
                        h.history.emplace(movie);
                        return 1;
                    }
                    catch (...) { h.failure = std::current_exception(); return 0; }
                },
                [](void *p) -> int {
                    auto &h = *static_cast<Host *>(p);
                    try { return ApplyCameras(h.movie, h.movie.Selected(), *h.edits->cameras, h.error); }
                    catch (...) { h.failure = std::current_exception(); return 0; }
                },
                [](void *p) {
                    auto &h = *static_cast<Host *>(p);
                    auto &movie = h.movie;
                    movie.edits = std::move(h.edits);
                    movie.playback.InvalidateMovieFrame();
                    ++movie.document;
                    h.history->Commit();
                }};
            const int status = mm_scene_camera_journal(player->Selected(), camera, &services);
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
            if (!projection || player->Selected() < 0) return false;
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
            if (!image || player->Selected() < 0 || camera >= player->preview.Info().cameraCount) return false;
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
            if (!player->preview.RenderFrame(view, thumbnail, error)) return false;
            const int captionStatus = marcus_caption_paint_frame(&player->preview.NativeSession(), &thumbnail.image, 1,
                                                               nullptr, 0, player->playback.CaptionFonts());
            if (captionStatus) return MarcusPlayback::CheckCaptions(captionStatus, error);
            image->width = thumbnail.image.width;
            image->height = thumbnail.image.height;
            image->pitch = image->width * 4;
            image->rgba = thumbnail.image.rgba;
            image->scene_camera = CopyProjection(thumbnail.image.scene_camera);
            image->scene = player->Selected();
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
            SceneEditHost host(*player, error);
            const auto request = host.Request();
            const auto services = host.Services();
            return host.Result(marcus_scene_add_background(&request, background, resources, directory, &services));
        });
    }
    int marcus_open_input(MarcusPlayer *player, MarcusMovieInput *input, int index, const char *resources,
                          const char *directory)
    {
        return Guard(player, [&](MM::Error &error) {
            return input && resources && directory &&
                OpenMovieSession(*player, input->Materialize(index), resources, directory, MARCUS_OPEN_MOVIE, error);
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
            if (player->Selected() < 0) return false;
            result = CreateFramePreviews(*player, false);
            return true;
        });
        return result;
    }
    MarcusFramePreviews *marcus_camera_previews_create(MarcusPlayer *player)
    {
        MarcusFramePreviews *result = nullptr;
        Guard(player, [&](MM::Error &) {
            if (player->Selected() < 0) return false;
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
        if (!player || !info || player->Selected() < 0)
            return 0;
        const auto &source = player->preview.Info();
        info->scene = player->Selected();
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
        if (!player)
            return marcus_timing_result_poll(nullptr, time, nullptr);
        TimingResultHost host{*player};
        const auto services = host.Services();
        const MarcusTimingLive live{&player->preview.NativeSession(), player->SceneOrder(), player->frameRanges.get(),
            player->sceneInfo.size(), player->Selected(), player->timingJob != nullptr, &player->timingFailed};
        const int status = marcus_timing_result_poll(&live, time, &services);
        if (status == MARCUS_TIMING_RESULT_MEMORY)
            Copy(player->error, std::bad_alloc().what());
        if (status == MARCUS_TIMING_RESULT_RANGES)
            Copy(player->error, "Invalid live frame ranges.");
        return status < 0 ? -1 : status;
    }
    int marcus_movie_time(MarcusPlayer *player, MarcusMovieTime *time)
    {
        if (!player)
            return marcus_playback_movie_time(nullptr, time, nullptr);
        return Guard(player, [&](MM::Error &error) {
            SoundSheetHost host{*player, error, {}, {}};
            const auto view = host.TimeView();
            const auto services = PlaybackTimeServices(host);
            return host.Result(marcus_playback_movie_time(&view, time, &services));
        });
    }
    int marcus_scene_time(MarcusPlayer *player, int index, MarcusSceneTime *time)
    {
        if (!player)
            return marcus_playback_scene_time(nullptr, index, time, nullptr);
        return Guard(player, [&](MM::Error &error) {
            SoundSheetHost host{*player, error, {}, {}};
            const auto view = host.TimeView();
            const auto services = PlaybackTimeServices(host);
            return host.Result(marcus_playback_scene_time(&view, index, time, &services));
        });
    }
    int marcus_seek_time(MarcusPlayer *player, double seconds)
    {
        return Guard(player, [&](MM::Error &error) {
            SoundSheetHost host{*player, error, {}, {}};
            const auto view = host.TimeView();
            const auto services = PlaybackTimeServices(host);
            const int status = marcus_playback_seek_time(&view, seconds, &services);
            if (status == MARCUS_PLAYBACK_TIME_SEEK_FAILED)
                error.message = player->error;
            return host.Result(status);
        });
    }
    int marcus_sound_track(const MarcusPlayer *player, int index, MarcusSoundTrack *track)
    {
        return player && marcus_sound_mix_track(&player->soundSheet, player->Selected(), index,
                                               player->playback.AudioOutput(), track);
    }
    int marcus_set_sound_track_mix(MarcusPlayer *player, int index, int muted, int solo)
    {
        return Guard(player, [&](MM::Error &error) {
            const int status = marcus_sound_mix_set(&player->soundSheet, player->Selected(), index,
                                                    player->playback.AudioOutput(), muted, solo);
            if (status == MARCUS_SOUND_MIX_MEMORY)
                throw std::bad_alloc();
            if (status == MARCUS_SOUND_MIX_INVALID)
                error.message = "Choose a valid sound layer and mute/solo state.";
            return status == MARCUS_SOUND_MIX_OK;
        });
    }
    void marcus_reset_sound_mix(MarcusPlayer *player)
    {
        if (player)
            mm_sdl_movie_audio_reset_mix(player->playback.AudioOutput());
    }
    int marcus_sound_mix_active(const MarcusPlayer *player)
    {
        return player && mm_sdl_movie_audio_mix_active(player->playback.AudioOutput());
    }
    int marcus_sound(const MarcusPlayer *player, int index, MarcusSound *sound)
    {
        return player && player->Selected() >= 0 && marcus_sound_sheet_sound(&player->soundSheet, index, sound);
    }
    int marcus_add_sound(MarcusPlayer *player, const char *path, const MarcusSoundOptions *options)
    {
        int result = -1;
        Guard(player, [&](MM::Error &error) {
            return path && *path && SoundChange(*player, {options, path, nullptr, -1, 0}, error, &result);
        });
        return result;
    }
    int marcus_set_sound(MarcusPlayer *player, int index, const MarcusSoundOptions *options)
    {
        return Guard(player, [&](MM::Error &error) { return SoundChange(*player, {options, nullptr, nullptr, index, 0}, error); });
    }
    int marcus_sound_asset_count(MarcusPlayer *player)
    {
        return Guard(player, [&](MM::Error &error) {
            const auto profile = MarcusArchiveProfile();
            return CheckSoundCatalogue(marcus_sound_catalog_load(&player->soundAssets, player->timingContent.c_str(), &profile),
                                       error);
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
            const auto profile = MarcusArchiveProfile();
            if (!CheckSoundCatalogue(marcus_sound_catalog_load(&player->soundAssets, player->timingContent.c_str(), &profile),
                                     error))
                return false;
            const auto asset = marcus_sound_catalog_asset(&player->soundAssets, index);
            return asset && SoundChange(*player, {options, nullptr, asset, -1, 0}, error, &result);
        });
        return result;
    }
    int marcus_audition_sound_asset(MarcusPlayer *player, int index, long volume)
    {
        return Guard(player, [&](MM::Error &error) {
            SoundPreviewHost host(*player, error);
            const auto services = host.Services();
            return host.Result(marcus_sound_preview_asset(&player->soundAssets, index, volume, &player->retail_source,
                                                          &services));
        });
    }
    int marcus_sound_asset_waveform(MarcusPlayer *player, int index, int count, MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
    {
        return Guard(player, [&](MM::Error &error) {
            MMPreviewCue cue;
            if (!columns || !info || count < 1 || count > 4096) return false;
            SoundPreviewHost host(*player, error);
            const auto services = host.Services();
            if (!host.Result(marcus_sound_asset_cue(&player->soundAssets, index, 65536, &player->retail_source,
                                                    &cue, &services)))
                return false;
            return CheckWaveform(marcus_waveform_read_asset(&player->waveforms, &player->preview.NativeSession(),
                                                           &cue, count, columns, info), error);
        });
    }
    int marcus_remove_sound(MarcusPlayer *player, int index)
    {
        return Guard(player, [&](MM::Error &error) { return SoundChange(*player, {nullptr, nullptr, nullptr, index, 1}, error); });
    }
    int marcus_audition_sound(MarcusPlayer *player, int index, long volume)
    {
        return Guard(player, [&](MM::Error &error) {
            SoundPreviewHost host(*player, error);
            const auto services = host.Services();
            return host.Result(marcus_sound_preview_row(&player->soundSheet, index, volume, &services));
        });
    }
    int marcus_audition_sound_file(MarcusPlayer *player, const char *path, int style, long volume)
    {
        return Guard(player, [&](MM::Error &error) {
            SoundPreviewHost host(*player, error);
            const auto services = host.Services();
            const char *message;
            const int status = marcus_sound_preview_file(path, style, volume, &player->sourceIds, player->retail_source,
                                                        &services, &message);
            if (message)
                error.message = message;
            return host.Result(status);
        });
    }
    void marcus_stop_sound_preview(MarcusPlayer *player)
    {
        if (player)
            mm_preview_session_stop_playback(&player->preview.NativeSession());
    }
    int marcus_sound_preview_playing(const MarcusPlayer *player)
    {
        return player && mm_sdl_movie_audio_auditioning(player->playback.AudioOutput());
    }
    int marcus_sound_waveform(MarcusPlayer *player, int index, double first, double step, int count,
                              MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
    {
        return Guard(player, [&](MM::Error &error) {
            const auto live = WaveformView(*player);
            const MarcusWaveformRequest request{index, first, step, count, columns, info};
            return CheckWaveform(marcus_waveform_query_clip(&live, &request), error);
        });
    }
    int marcus_sound_waveform_frames(MarcusPlayer *player, int index, double first, double step, int count,
                                     MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
    {
        return Guard(player, [&](MM::Error &error) {
            const auto live = WaveformView(*player);
            const MarcusWaveformRequest request{index, first, step, count, columns, info};
            WaveformSheetHost host{*player, error, {}};
            const int status = marcus_waveform_query_frames(&live, &request, WaveformSheetHost::Refresh, &host);
            if (host.failure)
                std::rethrow_exception(host.failure);
            return CheckWaveform(status, error);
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
            marcus_playback_stop(&player->preview.NativeSession());
    }
    int marcus_audio_stats(MarcusPlayer *player, MarcusAudioStats *stats)
    {
        return Guard(player, [&](MM::Error &) {
            return marcus_playback_audio_stats(player->playback.AudioOutput(), stats) != 0;
        });
    }
    void marcus_set_muted(MarcusPlayer *player, int muted)
    {
        if (player)
            mm_sdl_movie_audio_mute(player->playback.AudioOutput(), muted);
    }
    int marcus_set_playback_rate(MarcusPlayer *player, int rate, int modifier)
    {
        return Guard(player, [&](MM::Error &error) {
            SoundSheetHost host{*player, error, {}, {}};
            const auto services = PlaybackRateServices(host);
            const int status = marcus_playback_set_rate(&player->preview.NativeSession(), &player->soundSheet,
                                                       &player->rateSettings, {rate, modifier}, &services);
            if (host.failure)
                std::rethrow_exception(host.failure);
            if (status == MARCUS_PLAYBACK_RATE_INVALID)
                error.message = "Invalid playback frame rate or compatibility modifier.";
            return status == MARCUS_PLAYBACK_RATE_OK;
        });
    }
    int marcus_update(MarcusPlayer *player, int playing, int loop, double elapsed, int click,
                      MarcusPlaybackState *state)
    {
        if (!player)
            return marcus_playback_poll(nullptr, playing, loop, elapsed, click, nullptr, state) == 1;
        return Guard(player, [&](MM::Error &error) {
            SoundSheetHost host{*player, error, {}, {}};
            const int status = player->playback.PollMovie(host.SceneView(), playing, loop, elapsed, click,
                                                           PlaybackPollServices(host), state);
            if (host.failure)
                std::rethrow_exception(host.failure);
            if (status == MM_POLLED_MOVIE_INVALID)
                error.message = "Playback requires a loaded movie and a finite, nonnegative elapsed time.";
            return status == 1;
        });
    }
    void marcus_reset_framing(MarcusPlayer *player)
    {
        if (player)
        {
            marcus_view_reset(&player->preview.NativeSession(), &player->inspection_lens);
            player->asmResetOrbit = true;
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
            if (player->orbit_object != object)
            {
                player->orbit_object = object;
                marcus_reset_framing(player);
            }
            return true;
        });
    }
    int marcus_match_camera(MarcusPlayer *player, int width, int height, MarcusCamera *camera)
    {
        return Guard(player, [&](MM::Error &error) {
            const int status = marcus_view_match_camera(&player->preview.NativeSession(), width, height,
                                                        &player->inspection_lens, camera);
            if (status == MARCUS_MATCH_UNAVAILABLE)
            {
                error.code = MM::ErrorCode::invalid_argument;
                error.message = "Select a scene before matching its camera.";
            }
            return status == MARCUS_MATCH_OK;
        });
    }
    int marcus_pan_orbit(MarcusPlayer *player, float right, float up, float yaw, float pitch, float zoom)
    {
        return Guard(player, [&](MM::Error &error) {
            const MarcusOrbitView orbit{player->frame.image.width, player->frame.image.height, yaw, pitch, zoom};
            const int status = marcus_view_pan_orbit(&player->preview.NativeSession(), &orbit,
                player->renderOptions.orthographic, &player->inspection_lens, right, up);
            if (status != MM_PREVIEW_CAMERA_OK)
            {
                error.code = MM::ErrorCode::invalid_argument;
                error.message = status == MM_PREVIEW_CAMERA_PAN_RANGE ? "Orbit pan exceeds the camera range."
                    : "Render an orbit view with valid camera values before panning.";
            }
            return status == MM_PREVIEW_CAMERA_OK;
        });
    }
    int marcus_render(MarcusPlayer *player, int width, int height, int authored, float yaw, float pitch, float zoom,
                      MarcusImage *image)
    {
        if (image)
            *image = {};
        return Guard(player, [&](MM::Error &error) {
            if (!image || player->Selected() < 0)
                return false;
            const MarcusOrbitView orbit{static_cast<MMU32>(width), static_cast<MMU32>(height), yaw, pitch, zoom};
            MMPreviewView view;
            marcus_view_movie_or_orbit(&view, &orbit, authored, player->orbit_object, &player->inspection_lens);
            return Render(player, view, image, error);
        });
    }
    int marcus_pick(MarcusPlayer *player, const MarcusImage *image, int x, int y, int *object_index)
    {
        if (!player && object_index)
            *object_index = -1;
        return Guard(player, [&](MM::Error &error) {
            FrameHost host{*player, error, nullptr, {}};
            const MarcusFramePickHost services{&host,
                [](void *p, const MMPreviewProjection *projection, int authored, MMU32 width, MMU32 height,
                   int x, int y, int *object, float *distance) {
                    return FrameHost::Run(p, [&](auto &h) {
                        return h.player.preview.PickFrame(*projection, authored != 0, width, height, x, y, *object,
                                                          *distance, h.error, true);
                    });
                },
                player->playback.CaptionFonts()};
            int captionStatus;
            const int result = marcus_pick_frame(&player->preview.NativeSession(), player->preview.Info().currentFrame,
                                                 player->document, image, x, y, object_index, &services, &captionStatus);
            if (host.failure) std::rethrow_exception(host.failure);
            if (captionStatus) return MarcusPlayback::CheckCaptions(captionStatus, error);
            if (result == MARCUS_PICK_MEMORY) throw std::bad_alloc();
            if (result == MARCUS_PICK_STALE)
            {
                error.code = MM::ErrorCode::invalid_argument;
                error.message = "Pick requires an image of the current scene and frame.";
            }
            return result == MARCUS_PICK_OK;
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
            MMPreviewView view;
            marcus_view_fly(&view, width, height, &pose, &player->inspection_lens);
            return Render(player, view, image, error);
        });
    }
}
