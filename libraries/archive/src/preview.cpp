/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/preview.h"
#include "mm/preview_rasterizer.h"
#include "archive_input.h"
#include "scene_renderer.h"
#include "model_renderer.h"
#include "preview_depth_range.h"
#include "mm/preview_frame.h"
#include "diagnostics.h"
#include "resource_archive_host.h"
#include <algorithm>
#include <cstring>
#include <exception>
#include <limits>
#include <map>
#include <utility>
#include "soc_core.h"
#include "engine_movie_graph.h"
#include "engine_actor_timeline.h"
#include "mm/archive_reader.h"
#include "mm/actor_animation.h"
#include "mm/movie_sound_archive.h"
#include "mm/scene_reframe.h"
#include "mm/background_preview.h"
#include "mm/movie_placement_batch.h"
#include "mm/scene_runtime.h"
#include "mm/preview_pick.h"
#include "mm/preview_camera.h"
#include "mm/preview_live.h"
#include "mm/preview_objects.h"
#include "mm/preview_admission.h"
#include "mm/preview_session.h"
#include "mm/preview_media.h"
#include "mm/scene_data.h"
#include "mm/chunk_copy.h"
#include "mm/string_value.h"
#include "preview_actor.h"
#include "preview_draft_host.h"
#include "mm/movie_scene_journal.h"
#include "preview_presentation.h"
#include "preview_audio_output.h"
#undef size
#include "preview_cue_view.h"
ASSERTNAME

namespace MM
{
namespace
{
bool Fail(Error &error, ErrorCode code, const char *message)
{
    error.code = code;
    error.message = message;
    if (code == ErrorCode::decode_failed && Internal::AssertionFailed())
        error.message += std::string(" ") + Internal::DiagnosticMessage();
    return false;
}
MMPreviewView CoreView(const PreviewView &view)
{
    MMPreviewView v = {};
    v.width = view.width;
    v.height = view.height;
    v.yaw = view.yaw;
    v.pitch = view.pitch;
    v.roll = view.roll;
    v.zoom = view.zoom;
    v.vertical_fov = view.verticalFov;
    v.near_clip = view.nearClip;
    v.position[0] = view.cameraX;
    v.position[1] = view.cameraY;
    v.position[2] = view.cameraZ;
    v.authored = view.authoredCamera;
    v.output_resolution = view.renderAtOutputResolution;
    v.free_camera = view.freeCamera;
    v.frame_camera = view.frameSceneCamera;
    v.stable_orbit = view.stableOrbit;
    v.object = view.orbitObject;
    v.depth = view.includeDepth;
    v.fit_depth = view.fitSceneDepth;
    v.display = view.displayMode;
    v.orthographic = view.orthographic;
    v.axis = view.axisView;
    v.rasterizer = view.rasterizer != nullptr;
    return v;
}
} // namespace
struct Preview::Impl
{
    struct RenderHost;
    struct IsolatedActorHost;
    struct TextDraftHost;
    struct LiveHost;
    struct AdmissionHost;
    struct SessionHost;
    PreviewInfo info;
    MMPreviewSession session = {};
    MMPreviewOrbit &orbit = session.orbit;
    MMPreviewLive &live = session.live;
    struct ActorView
    {
        Impl *owner;
        std::size_t size() const { return owner->live.actors.count; }
        Internal::PreviewActorView operator[](std::size_t i) const
        {
            auto *actor = static_cast<MMPreviewActor *>(mm_preview_live_actor(&owner->live, static_cast<MMU32>(i)));
            return {*actor, owner->ActorBinding(), owner->session};
        }
    } actors = {this};
    static const MMPreviewActor *ActorCore(const void *actor) { return static_cast<const MMPreviewActor *>(actor); }
    const bool storedArchives;
    explicit Impl(bool stored) : storedArchives(stored)
    {
        if (!mm_preview_session_init(&session, nullptr))
            throw std::bad_alloc();
        live.actor_view = ActorCore;
        live.model_faces = mm_brender_model_faces;
    }
    bool SyncActors(Error &error);
    template <class Output> bool ReadScenePresentation(Id, const Output &, Error &);
    template <class Output> bool ReadSceneTiming(Id, const Output &, Error &);
    Id Asset() const
    {
        return {live.status.asset_type, live.status.asset_number};
    }
    void PublishInfo()
    {
        const auto &s = live.status;
        info.asset = Asset();
        info.prop = s.prop != 0;
        info.scene = s.scene != 0;
        info.timeline = s.timeline != 0;
        info.firstFrame = s.first;
        info.lastFrame = s.last;
        info.currentFrame = s.frame;
        info.actors = s.reported_actors;
        info.cameraCount = s.camera_count;
        info.currentCamera = s.current_camera;
    }
    void PublishAction(MMU32 action, const MMPreviewLiveAction &entry)
    {
        const auto name = entry.has_chunk ? Internal::ArchiveChunkName(session.assets.reader, kctgActn, entry.chunk_number)
                                          : std::string();
        PreviewAction row;
        row.name = name.empty() ? "Action " + std::to_string(action) : std::to_string(action) + ": " + name;
        row.celCount = entry.cels;
        info.actions.push_back(std::move(row));
    }
    MMStorageAllocator actorAllocator = Group::CollectionAllocator();
    const MMBRenderPreviewActorResources legacyActorResources = mm_brender_preview_kauai_resources();
    bool UsesFileActors() const { return live.actor_view == mm_preview_frame_file_actor_view; }
    const MMBRenderPreviewActorResources &ActorResources() const
    {
        return UsesFileActors() ? *mm_brender_preview_file_resources() : legacyActorResources;
    }
    const MMTemplateFontProvider fonts = {this, [](void *p, const MMTag *tag) {
        auto &host = *static_cast<Impl *>(p);
        return static_cast<MMFontOwner *>(mm_preview_session_fetch_resource(
            &host.session, tag, host.ActorResources().read_font, mm_font_owner_services()));
    }};
    MMBRenderPreviewActor ActorBinding()
    {
        const bool file = UsesFileActors();
        return {nullptr, nullptr, file ? nullptr : &actorAllocator, file ? 0 : DebugShip(1, 0), &session,
                mm_preview_session_tag_services(&session), &fonts, nullptr, EngineActorTimeline::Diagnostic,
                &ActorResources(), nullptr};
    }
    int LoadStoredActor(const MMMovieSessionGraph &graph, MMU32 number, void **out)
    {
        auto binding = ActorBinding();
        binding.graph = &graph;
        MMPreviewActor *actor = nullptr;
        const int result = mm_brender_preview_actor_open(&actor, number, &live.draw_clock, &binding);
        *out = actor;
        return result;
    }
    const unsigned char *Palette() const
    {
        const auto *background = live.assets.background;
        return background ? mm_background_preview_palette(background) : session.palette;
    }
    int SetSceneBackground(const MMTag *tag, bool replace)
    {
        const int result = mm_preview_frame_background(&session, tag, replace);
        if (result == MM_PREVIEW_LIVE_OK)
            PublishInfo();
        return result;
    }
    std::string MissingResource(const char *fallback = "") const;
    void PublishGeometry()
    {
        info.parts = live.status.parts;
        info.triangles = live.status.triangles;
    }
    void ClearAsset(bool preserveFraming = false)
    {
        MMPreviewLiveServices services = {};
        services.actor_release = mm_brender_preview_actor_release;
        mm_preview_session_clear(&session, preserveFraming, &services);
        info = {};
    }
    ~Impl();
};
struct Preview::OpenStage
{
    Preview &preview;
    void *context;
    bool (*admit)(void *, Error &);
};
#include "preview_render_host.h"
#include "preview_live_host.h"
#include "preview_admission_host.h"
#include "preview_session_host.h"
Preview::Preview(bool storedArchives) : _impl(new Impl(storedArchives))
{
}
Preview::~Preview() = default;
void Preview::Close()
{
    _impl.reset(new Impl(_impl->storedArchives));
}
const PreviewInfo &Preview::Info() const
{
    return _impl->info;
}
void Preview::ResetOrbitFraming()
{
    mm_preview_orbit_reset(&_impl->orbit);
}
bool Preview::MatchSceneCamera(float outputAspect, PreviewCamera &camera, Error &error)
{
    error = {};
    MMPreviewCameraPose pose;
    const int result = mm_preview_frame_match_camera(&_impl->session, outputAspect, &pose);
    camera = {};
    camera.x = pose.position[0]; camera.y = pose.position[1]; camera.z = pose.position[2];
    camera.yaw = pose.yaw; camera.pitch = pose.pitch; camera.roll = pose.roll;
    camera.moveSpeed = pose.move_speed; camera.verticalFov = pose.vertical_fov;
    if (result != MM_PREVIEW_CAMERA_OK)
        return Fail(error, ErrorCode::invalid_argument, "Select a scene before matching its camera.");
    return true;
}
bool Preview::PanOrbit(const PreviewView &view, float right, float up, Error &error)
{
    error = {};
    const auto native = CoreView(view);
    const int result = mm_preview_frame_pan(&_impl->session, &native, right, up);
    if (result == MM_PREVIEW_CAMERA_PAN_RANGE)
        return Fail(error, ErrorCode::invalid_argument, "Orbit pan exceeds the camera range.");
    if (result != MM_PREVIEW_CAMERA_OK)
        return Fail(error, ErrorCode::invalid_argument,
                    "Render an orbit view with valid camera values before panning.");
    return true;
}
namespace
{
PreviewObject PublicObject(const MMPreviewActorInfo &info)
{
    PreviewObject object;
    object.asset = {kctgActr, info.number};
    object.templateAsset = {info.template_type, info.template_number};
    object.actorId = info.actor;
    object.sourceId = info.source;
    object.hasLifetime = info.has_lifetime;
    object.firstFrame = info.first;
    object.lastFrame = info.last;
    object.prop = info.prop;
    object.text = info.text;
    object.visible = info.visible;
    object.action = info.action;
    object.cel = info.cel;
    float position[3];
    mm_preview_object_position(&info, position);
    object.x = position[0];
    object.y = position[1];
    object.z = position[2];
    return object;
}
} // namespace
std::vector<PreviewObject> Preview::Objects() const
{
    const auto count = mm_preview_object_count(&_impl->live);
    std::vector<PreviewObject> objects;
    objects.reserve(count);
    for (MMU32 index = 0; index < count; ++index)
    {
        MMPreviewActorInfo info;
        if (!ReadObjectState(static_cast<MMI32>(index), info))
            return {};
        objects.push_back(PublicObject(info));
    }
    return objects;
}
bool Preview::ObjectAt(int index, PreviewObject &out) const
{
    MMPreviewActorInfo info;
    if (!ReadObjectState(index, info))
        return false;
    out = PublicObject(info);
    return true;
}
bool Preview::ReadObjectState(int index, MMPreviewActorInfo &out) const
{
    return mm_preview_object_at(&_impl->live, index, &out) != 0;
}
int Preview::CaptureObjectStates(MMPreviewObjectRows &rows) const
{
    return mm_preview_object_rows_capture(&rows, &_impl->live);
}
int Preview::CollectWorkerPlacements(MMMovieWorkerPlacements &batch, const MMPreviewObjectRows &rows,
                                     const MMMoviePlacementDrafts &drafts, const MMMoviePoseJournal &poses,
                                     std::uint32_t scene) const
{
    return mm_movie_worker_placements_collect(&batch, &rows, &_impl->live, &drafts, &poses, scene);
}
bool Preview::ObjectText(int object, PreviewObjectText &text, Error &error) const
{
    error = {};
    return (_impl->live.status.ready && object >= 0 && std::size_t(object) < _impl->actors.size() && _impl->actors[object].Text(text)) ||
        Fail(error, ErrorCode::invalid_argument, "Select a 3D text object first.");
}
bool Preview::SoundName(const PreviewSoundCue &cue, std::string &out) const
{
    return SoundCueName(cue.Native(), out);
}
bool Preview::SoundCueName(const MMPreviewCue &cue, std::string &out) const
{
    out.clear();
    String name;
    const MMStringValue value{name.Pst(), sizeof(achar)};
    if (!mm_preview_session_sound_name(&_impl->session, &cue, &value))
        return false;
    out.assign(name.Psz(), name.Cch());
    return true;
}
bool Preview::ObjectCostumes(int object, std::vector<PreviewCostume> &out, Error &error) const
{
    error = {}; out.clear();
    return (_impl->live.status.ready && object >= 0 && std::size_t(object) < _impl->actors.size() && _impl->actors[object].Costumes(out)) ||
        Fail(error, ErrorCode::invalid_argument, "Select an actor or prop with costumes.");
}
bool Preview::ObjectActions(int object, std::vector<PreviewAction> &out, Error &error) const
{
    error = {}; out.clear();
    return (_impl->live.status.ready && object >= 0 && std::size_t(object) < _impl->actors.size() &&
            _impl->actors[object].Actions(out)) ||
        Fail(error, ErrorCode::invalid_argument, "Select an actor, prop or 3D text object with actions.");
}
bool Preview::WriteObjectAnimation(int object, const PreviewAnimationEdit &edit, const std::string &path,
                                   int &lastActorFrame, int &lastEditedFrame, Error &error)
{
    static_assert(int(PreviewAnimationEdit::Kind::action) == MM_ACTOR_ANIMATION_ACTION &&
                  int(PreviewAnimationEdit::Kind::record) == MM_ACTOR_ANIMATION_RECORD &&
                  int(PreviewAnimationEdit::Kind::tweak) == MM_ACTOR_ANIMATION_TWEAK, "animation edit kinds");
    const MMActorAnimation request{int(edit.kind), edit.freeze, edit.replace, edit.action, edit.cel,
                                   edit.points.data(), edit.points.size(),
                                   [](const void *points, std::size_t index, MMActorAnimationPoint *out) {
                                       const auto &point = static_cast<const PreviewPathPoint *>(points)[index];
                                       *out = {point.x, point.y, point.z};
                                   }};
    return WriteObjectAnimationRequest(object, request, path, lastActorFrame, lastEditedFrame, error);
}
bool Preview::WriteObjectAnimationRequest(int object, const MMActorAnimation &edit, const std::string &path,
                                          int &lastActorFrame, int &lastEditedFrame, Error &error)
{
    error = {};
    return (_impl->live.status.ready && object >= 0 && std::size_t(object) < _impl->actors.size() &&
            _impl->actors[object].WriteAnimation(edit, path, lastActorFrame, lastEditedFrame)) ||
        Fail(error, ErrorCode::decode_failed, "Cannot apply the animation edit. Check the action and path bounds.");
}
std::uint32_t Preview::SceneActorCount() const
{
    return _impl->live.status.ready && _impl->live.status.scene ? _impl->live.original_actors : 0;
}
int Preview::WriteReframedActor(std::uint32_t object, const MMSceneReframeTransform &change, const std::string &path)
{
    if (object >= SceneActorCount() || object >= _impl->actors.size())
        return MM_SCENE_REFRAME_ACTOR;
    _impl->session.has_missing_resource = 0;
    return _impl->actors[object].WriteReframed(_impl->live.status.frame, change, path);
}
int Preview::WriteActorSoundDraft(std::uint32_t scene, const MMMovieSoundArchiveEdit &edit, const MMMovieTimingCue &cue,
                                  std::size_t occurrence, const std::string &path, MMPreviewActorSoundDraft &out)
{
    String nativePath;
    if (!PreviewDraftPath(path, nativePath))
        return MM_SOUND_ARCHIVE_WRITE_TRACK;
    const auto profile = KauaiPrivateArchiveProfile();
    return mm_preview_store_actor_sound_draft(reinterpret_cast<const MMNativePathChar *>(nativePath.Psz()),
                                               &profile, kctgSoc, &_impl->session, scene, &edit, &cue, occurrence, &out);
}
bool Preview::WriteObjectCostumes(int object, const std::vector<PreviewCostume> &values, const std::string &path,
                                 Error &error, bool withRoute)
{
    error = {};
    return (_impl->live.status.ready && object >= 0 && std::size_t(object) < _impl->actors.size() &&
            _impl->actors[object].WriteCostumes(values, path, withRoute)) ||
        Fail(error, ErrorCode::decode_failed, "Cannot write this costume change.");
}
bool Preview::SetObjectEventTrack(int object, std::int32_t source, Error &error)
{
    error = {};
    return (_impl->live.status.ready && object >= 0 && std::size_t(object) < _impl->actors.size() && _impl->actors[object].SetEventTrack(source)) ||
        Fail(error, ErrorCode::decode_failed, "Cannot apply this costume change.");
}
struct Preview::Impl::IsolatedActorHost
{
    Preview &preview;
    int object;
    const PreviewView &view;
    PreviewImage &image;
    Error &error;
    std::exception_ptr failure;

    MMPreviewIsolatedView Services()
    {
        return {this, &preview._impl->ActorResources().body->geometry, mm_brender_body_model_bounds,
            [](void *p, const float *corners, int crop) -> int {
                auto &host = *static_cast<IsolatedActorHost *>(p);
                try
                {
                    return host.preview.RenderView(host.view, host.image, host.error, host.object, corners, crop != 0);
                }
                catch (...)
                {
                    host.failure = std::current_exception();
                    return 0;
                }
            }};
    }
};

bool Preview::RenderObjectCostumes(int object, const std::vector<PreviewCostume> &values,
    const PreviewView &view, PreviewImage &image, Error &error, int bodySet)
{
    error = {}; image = {};
    if (!_impl->live.status.ready || object < 0 || std::size_t(object) >= _impl->actors.size() || !_impl->actors[object].Visible())
        return Fail(error, ErrorCode::invalid_argument, "Select a visible actor or prop.");
    Impl::IsolatedActorHost host = {*this, object, view, image, error};
    const auto result = _impl->actors[object].RenderCostumes(values, bodySet, host.Services());
    if (host.failure)
        std::rethrow_exception(host.failure);
    if (result == MM_PREVIEW_COSTUME_PREPARE)
        return Fail(error, ErrorCode::decode_failed, "Cannot prepare costume preview.");
    if (result == MM_PREVIEW_COSTUME_APPLY)
        return Fail(error, ErrorCode::decode_failed, "Cannot preview this costume.");
    if (result == MM_PREVIEW_COSTUME_NO_SET)
        return Fail(error, ErrorCode::invalid_argument, "This object has no such costume body part.");
    return result == MM_PREVIEW_COSTUME_OK;
}
bool Preview::RenderObjectAction(int object, int action, int cel, const PreviewView &view,
                                 PreviewImage &image, Error &error, PreviewBounds *clipBounds)
{
    image = {}; error = {};
    if (!_impl->live.status.ready || object < 0 || std::size_t(object) >= _impl->actors.size() ||
        !_impl->actors[object].Visible())
        return Fail(error, ErrorCode::invalid_argument, "Select an on-stage object.");
    Impl::IsolatedActorHost host = {*this, object, view, image, error};
    int clipValid = clipBounds && clipBounds->valid;
    const int result = _impl->actors[object].RenderAction(action, cel, clipBounds ? clipBounds->corners : nullptr,
                                                          &clipValid, host.Services());
    if (clipBounds)
        clipBounds->valid = clipValid != 0;
    if (host.failure)
        std::rethrow_exception(host.failure);
    if (result == MM_PREVIEW_ACTION_RANGE)
        return Fail(error, ErrorCode::invalid_argument, "Choose an available action and cel.");
    if (result == MM_PREVIEW_ACTION_MEMORY)
        return Fail(error, ErrorCode::out_of_memory, "Cannot allocate the action preview model.");
    if (result == MM_PREVIEW_ACTION_POSE)
        return Fail(error, ErrorCode::decode_failed, "Cannot display this action cel.");
    if (result == MM_PREVIEW_ACTION_FRAME)
        return Fail(error, ErrorCode::decode_failed, "Cannot frame this action preview.");
    return result == MM_PREVIEW_ACTION_OK;
}
bool Preview::SetObjectTextTemplate(int object, std::int32_t source, std::uint32_t number, Error &error)
{
    error = {};
    return (_impl->live.status.ready && object >= 0 && std::size_t(object) < _impl->actors.size() &&
        _impl->actors[object].SetTextTemplate(source, number)) ||
        Fail(error, ErrorCode::decode_failed, "Cannot change this 3D text template.");
}

struct Preview::Impl::TextDraftHost
{
    Impl &owner;
    const std::string *path;
    String nativePath;
    const MMPrivateArchiveProfile profile = KauaiPrivateArchiveProfile();
    std::exception_ptr exception;

    explicit TextDraftHost(Impl &owner, const std::string *path = nullptr) : owner(owner), path(path) {}

    MMPreviewDraftServices Services()
    {
        return {this, &profile, kctgSoc,
            [](void *p) -> const MMNativePathChar * {
                auto &host = *static_cast<TextDraftHost *>(p);
                try
                {
                    if (host.path && PreviewDraftPath(*host.path, host.nativePath))
                        return reinterpret_cast<const MMNativePathChar *>(host.nativePath.Psz());
                }
                catch (...) { host.exception = std::current_exception(); }
                return nullptr;
            },
            [](void *p, const MMTag *tag) -> MMResourceCache * {
                auto &host = *static_cast<TextDraftHost *>(p);
                return mm_preview_session_resolve_cache(&host.owner.session, tag->sid, tag->type, tag->number);
            }, &owner.ActorResources()};
    }

    bool Result(int status, Error &error) const
    {
        if (exception) std::rethrow_exception(exception);
        switch (status)
        {
        case MM_PREVIEW_DRAFT_OK: return true;
        case MM_PREVIEW_DRAFT_MATERIAL_READ: return Fail(error, ErrorCode::decode_failed, "Cannot read the text material.");
        case MM_PREVIEW_DRAFT_MATERIAL_INVALID: return Fail(error, ErrorCode::invalid_argument, "Material lighting or texture placement is out of range.");
        case MM_PREVIEW_DRAFT_MATERIAL_FETCH: return Fail(error, ErrorCode::decode_failed, "Cannot copy the text material.");
        case MM_PREVIEW_DRAFT_MATERIAL_PATH: return Fail(error, ErrorCode::invalid_argument, "Invalid text material path.");
        case MM_PREVIEW_DRAFT_MATERIAL_WRITE: return Fail(error, ErrorCode::decode_failed, "Cannot write the text material.");
        case MM_PREVIEW_DRAFT_MATERIAL_SAVE: return Fail(error, ErrorCode::decode_failed, "Cannot save the text material.");
        case MM_PREVIEW_DRAFT_FONT_SOURCE: return Fail(error, ErrorCode::decode_failed, "Cannot copy the preview font.");
        case MM_PREVIEW_DRAFT_FONT_MISSING:
            Bug("chunk not found");
            return Fail(error, ErrorCode::decode_failed, "Cannot prepare the preview font.");
        case MM_PREVIEW_DRAFT_FONT_WRITE: return Fail(error, ErrorCode::decode_failed, "Cannot prepare the preview font.");
        case MM_PREVIEW_DRAFT_FONT_SAVE: return Fail(error, ErrorCode::decode_failed, "Cannot link the preview font.");
        default: return false;
        }
    }
};

static MMMaterialAppearance NativeTextAppearance(const PreviewTextMaterial &value)
{
    MMMaterialAppearance appearance = {value.colour, value.indexBase, value.indexRange, value.ambient, value.diffuse,
                                      value.specular, value.shininess, {}, value.textured};
    std::copy_n(value.mapping, 6, appearance.mapping);
    return appearance;
}

bool Preview::TextMaterial(int object, bool preset, std::int32_t source, std::uint32_t number, PreviewTextMaterial &out, Error &error)
{
    error = {};
    Impl::TextDraftHost host(*_impl);
    const auto services = host.Services();
    const MMPreviewMaterialSource selection{object, source, number, preset};
    MMMaterialAppearance appearance;
    if (!host.Result(mm_preview_read_text_material(&_impl->live, &selection, &appearance, &services), error))
        return false;
    out.textured = appearance.textured != 0;
    out.colour = appearance.colour;
    out.indexBase = appearance.index_base;
    out.indexRange = appearance.index_range;
    out.ambient = appearance.ambient;
    out.diffuse = appearance.diffuse;
    out.specular = appearance.specular;
    out.shininess = appearance.shininess;
    std::copy_n(appearance.mapping, 6, out.mapping);
    return true;
}
bool Preview::WriteTextMaterial(int object, bool preset, std::int32_t source, std::uint32_t number,
    const PreviewTextMaterial &value, const std::string &path, Error &error)
{
    error = {};
    Impl::TextDraftHost host(*_impl, &path);
    const auto services = host.Services();
    const MMPreviewMaterialSource selection{object, source, number, preset};
    const auto appearance = NativeTextAppearance(value);
    return host.Result(mm_preview_store_text_material(&_impl->live, &selection, &appearance, &services), error);
}
bool Preview::SetObjectTextMaterial(int object, std::int32_t source, std::uint32_t number, Error &error)
{
    return (object >= 0 && std::size_t(object) < _impl->actors.size() && _impl->actors[object].SetTextMaterial(source, number)) ||
        Fail(error, ErrorCode::decode_failed, "Cannot apply the text material.");
}
bool Preview::PrepareTextPreview(const std::string &path, std::int32_t fontSource, std::uint32_t font, Error &error)
{
    Impl::TextDraftHost host(*_impl, &path);
    const auto services = host.Services();
    return host.Result(mm_preview_bind_text_font(fontSource, font, &services), error);
}

bool Preview::WriteTextPreview(int object, bool preset, std::int32_t source, std::uint32_t number,
                              const PreviewTextMaterial *value, const std::string &path,
                              std::int32_t fontSource, std::uint32_t font, Error &error)
{
    error = {};
    Impl::TextDraftHost host(*_impl, &path);
    const auto services = host.Services();
    const MMPreviewMaterialSource selection{object, source, number, preset && value};
    MMMaterialAppearance appearance;
    if (value)
        appearance = NativeTextAppearance(*value);
    return host.Result(mm_preview_store_text_preview(&_impl->live, &selection, value ? &appearance : nullptr,
                                                     fontSource, font, &services), error);
}

bool Preview::UseTextPreviewMaterial(Error &error)
{
    if (_impl->UsesFileActors())
    {
        const int status = mm_preview_frame_text_preview_material(&_impl->session);
        if (status < 0)
            return Fail(error, ErrorCode::decode_failed, "Cannot load the preview material.");
        return status > 0;
    }
    const int status = mm_preview_use_text_material(&_impl->live.assets, _impl->session.cache);
    if (status == MM_PREVIEW_DRAFT_MATERIAL_LOAD)
        return Fail(error, ErrorCode::decode_failed, "Cannot load the preview material.");
    return status == MM_PREVIEW_DRAFT_OK;
}
bool Preview::ReadAnimationTimeline(int object, PreviewAnimationTimeline &timeline, Error &error)
try
{
    timeline = {};
    error = {};
    if (!_impl->live.status.ready || !_impl->live.status.scene || object < 0 || static_cast<std::size_t>(object) >= _impl->actors.size())
        return Fail(error, ErrorCode::invalid_argument, "Select a scene object before reading animation events.");
    if (!_impl->actors[object].ReadTimeline(_impl->live.status.first, _impl->live.status.last, timeline))
    {
        timeline = {};
        return Fail(error, ErrorCode::decode_failed,
                    "Cannot evaluate this actor's animation events within the preview budget.");
    }
    return true;
}
catch (const std::bad_alloc &)
{
    timeline = {};
    return Fail(error, ErrorCode::out_of_memory, "Cannot allocate animation events.");
}
bool Preview::TranslateObject(int object, const float delta[3], Error &error)
{
    error = {};
    if (!_impl->live.status.ready || !_impl->live.status.scene || object < 0 || static_cast<std::size_t>(object) >= _impl->actors.size() ||
        !delta)
        return Fail(error, ErrorCode::invalid_argument, "Select a visible object and a position within +/-32700 world units.");
    if (!_impl->actors[object].Translate(delta, _impl->orbit, object))
        return Fail(error, ErrorCode::invalid_argument, "Select a visible object and a position within +/-32700 world units.");
    return true;
}
bool Preview::SetObjectOffset(int object, const float offset[3], Error &error)
{
    error = {};
    if (!_impl->live.status.ready || !_impl->live.status.scene || object < 0 || static_cast<std::size_t>(object) >= _impl->actors.size() ||
        !offset)
        return Fail(error, ErrorCode::invalid_argument, "The object placement is out of range.");
    if (!_impl->actors[object].SetOffset(offset, _impl->orbit, object))
        return Fail(error, ErrorCode::invalid_argument, "The object placement is out of range.");
    return true;
}
bool Preview::ObjectShape(int object, PreviewObjectShape &shape, float left[9], float right[9], Error &error) const
{
    error = {};
    if (!_impl->live.status.ready || object < 0 || static_cast<std::size_t>(object) >= _impl->actors.size() ||
        !_impl->actors[object].Pbody()) return Fail(error, ErrorCode::invalid_argument, "Select a scene object first.");
    _impl->actors[object].Shape(shape, left, right);
    return true;
}
bool Preview::ObjectTrackPose(int object, PreviewTrackPose &pose) const
{
    return object >= 0 && static_cast<std::size_t>(object) < _impl->actors.size() &&
        _impl->actors[object].TrackPose(pose);
}
bool Preview::SetObjectShape(int object, const PreviewObjectShape &shape, Error &error)
{
    error = {};
    if (!_impl->live.status.ready || object < 0 || static_cast<std::size_t>(object) >= _impl->actors.size() ||
        !_impl->actors[object].Pbody()) return Fail(error, ErrorCode::invalid_argument, "Select a scene object first.");
    switch (_impl->actors[object].SetShape(shape, _impl->orbit, object))
    {
    case MM_PREVIEW_SHAPE_OK: return true;
    case MM_PREVIEW_SHAPE_SCALE:
        return Fail(error, ErrorCode::invalid_argument, "Size must be between 1% and 1000%.");
    case MM_PREVIEW_SHAPE_ROTATION:
        return Fail(error, ErrorCode::invalid_argument, "Invalid object rotation.");
    case MM_PREVIEW_SHAPE_REFLECTION:
        return Fail(error, ErrorCode::invalid_argument, "Object rotation cannot mirror or collapse an axis.");
    case MM_PREVIEW_SHAPE_AXES:
        return Fail(error, ErrorCode::invalid_argument, "Rotation must be orthonormal.");
    default:
        return Fail(error, ErrorCode::decode_failed, "Cannot transform the selected object.");
    }
}
namespace
{
struct ActorReplayHost
{
    Preview &preview;
    Error &error;
    void *nameContext;
    PreviewActorNamePublish publishName;
    std::exception_ptr failure;

    template <class Effect> static int Run(void *context, Effect effect)
    {
        auto &host = *static_cast<ActorReplayHost *>(context);
        try { return effect(host); }
        catch (...) { host.failure = std::current_exception(); return 0; }
    }

    static int Name(void *context, MMI32 actor, const char *name)
    {
        return Run(context, [&](ActorReplayHost &h) { return h.publishName(h.nameContext, actor, name); });
    }

    MMMovieActorReplayServices Services()
    {
        return {this,
            [](void *p, MMI32 object, MMI32 source) {
                return Run(p, [&](ActorReplayHost &h) { return h.preview.SetObjectEventTrack(object, source, h.error); });
            },
            [](void *p, MMI32 object, MMI32 source) {
                return Run(p, [&](ActorReplayHost &h) { return h.preview.SetObjectTextTemplate(object, source, 0, h.error); });
            },
            Name,
            [](void *p, MMI32 object, MMI32 source) {
                return Run(p, [&](ActorReplayHost &h) { return h.preview.SetObjectTextMaterial(object, source, 0, h.error); });
            },
            [](void *p, MMI32 object, const float value[3]) {
                return Run(p, [&](ActorReplayHost &h) { return h.preview.SetObjectOffset(object, value, h.error); });
            },
            [](void *p, MMI32 object, const MMPreviewActorShape *shape) {
                return Run(p, [&](ActorReplayHost &h) {
                    PreviewObjectShape value;
                    std::copy_n(shape->rotation, 9, value.rotation);
                    std::copy_n(shape->scale, 3, value.scale);
                    return h.preview.SetObjectShape(object, value, h.error);
                });
            }};
    }

    bool Result(int status)
    {
        if (failure)
            std::rethrow_exception(failure);
        if (status == MM_MOVIE_REPLAY_BAD_PLACEMENTS)
            return Fail(error, ErrorCode::invalid_argument, "Invalid ASM object placement.");
        return status == MM_MOVIE_REPLAY_OK;
    }
};
}

bool Preview::ReplayActorEdits(const MMMovieActorEdits &edits, void *context, PreviewActorNamePublish name, Error &error)
{
    ActorReplayHost host{*this, error, context, name, {}};
    const auto services = host.Services();
    return host.Result(mm_movie_actor_replay(&_impl->live, &edits, &services));
}
bool Preview::ReplayActorNames(const MMMovieTextJournal &texts, void *context, PreviewActorNamePublish name, Error &error)
{
    ActorReplayHost host{*this, error, context, name, {}};
    return host.Result(mm_movie_actor_replay_names(&_impl->live, &texts, &host, ActorReplayHost::Name));
}
bool Preview::ReplayActorPlacements(const MMMovieActorPlacement *placements, std::size_t count, Error &error)
{
    ActorReplayHost host{*this, error, nullptr, nullptr, {}};
    const auto services = host.Services();
    return host.Result(mm_movie_actor_replay_placements(&_impl->live, placements, count, &services));
}

bool Preview::ObjectBounds(int object, PreviewBounds &bounds, Error &error)
{
    bounds = {};
    error = {};
    if (!_impl->live.status.ready || object < 0 || static_cast<std::size_t>(object) >= _impl->actors.size())
        return Fail(error, ErrorCode::invalid_argument, "Select a scene object before reading its bounds.");
    const auto actor = mm_preview_live_actor_view(&_impl->live, object);
    bounds.valid = mm_preview_actor_bounds(actor, bounds.corners, &_impl->ActorResources().body->geometry,
                                           [](MMI32 x) { return BrScalarToFloat(x); }) != 0;
    if (bounds.valid)
        // Palette entry 108 is kiclrNormalHilite in the original actor UI.
        bounds.colour = mm_pixel_rgb(_impl->Palette() + 108 * 4);
    return true;
}
bool Preview::Pick(const PreviewProjection &projection, bool authoredCamera, std::uint32_t width, std::uint32_t height,
                   int x, int y, int &object, float &distance, Error &error, bool renderAtOutputResolution)
{
    MMPreviewProjection p = {};
    p.valid = projection.valid;
    p.orthographic = projection.orthographic;
    std::copy(projection.transform, projection.transform + 12, p.transform);
    p.vertical_fov = projection.verticalFov;
    p.aspect = projection.aspect;
    p.near_clip = projection.nearClip;
    p.far_clip = projection.farClip;
    p.ortho_height = projection.orthoHeight;
    return PickFrame(p, authoredCamera, width, height, x, y, object, distance, error, renderAtOutputResolution);
}
bool Preview::PickFrame(const MMPreviewProjection &projection, bool authoredCamera,
                        std::uint32_t width, std::uint32_t height, int x, int y, int &object,
                        float &distance, Error &error, bool renderAtOutputResolution)
try
{
    error = {};
    object = -1;
    distance = std::numeric_limits<float>::infinity();
    Internal::ClearDiagnostic();
    MMI32 selected;
    const int result = mm_preview_frame_pick(&_impl->session, &projection, authoredCamera, renderAtOutputResolution,
                                             width, height, x, y, &selected, &distance, nullptr,
                                             [](void *) -> int { return !Internal::AssertionFailed(); });
    switch (result)
    {
    case MM_PREVIEW_PICK_OK: object = selected; break;
    case MM_PREVIEW_PICK_INVALID:
        return Fail(error, ErrorCode::invalid_argument, "Pick requires a rendered scene projection.");
    case MM_PREVIEW_PICK_RANGE:
        return Fail(error, ErrorCode::invalid_argument, "Pick camera exceeds the renderer range.");
    case MM_PREVIEW_PICK_SPAN:
        return Fail(error, ErrorCode::invalid_argument, "Invalid orthographic pick span.");
    case MM_PREVIEW_PICK_CAMERA:
        return Fail(error, ErrorCode::out_of_memory, "Cannot allocate pick camera.");
    case MM_PREVIEW_PICK_SINGULAR:
        return Fail(error, ErrorCode::invalid_argument, "Pick camera is singular.");
    case MM_PREVIEW_PICK_MODELS:
        return Fail(error, ErrorCode::out_of_memory, "Cannot prepare scene picking.");
    case MM_PREVIEW_PICK_RENDERER:
        return Fail(error, ErrorCode::decode_failed, "The renderer rejected scene picking.");
    default: return Fail(error, ErrorCode::out_of_memory, "Cannot allocate scene picking.");
    }
    return true;
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Cannot allocate scene picking.");
}
bool Preview::ReadPresentation(PreviewPresentation &presentation, Error &error)
{
    return ReadPresentation(_impl->Asset(), presentation, error);
}
bool Preview::ReadPresentation(Id scene, PreviewPresentation &presentation, Error &error)
{
    return _impl->ReadScenePresentation(scene, Internal::PresentationCollector(presentation), error);
}
bool Preview::ReadPresentation(const PreviewPresentationOutput &output, Error &error)
{
    return _impl->ReadScenePresentation(_impl->Asset(), output, error);
}
bool Preview::ReadPresentation(const MMPreviewOwnedPresentationOutput &output, Error &error)
{
    return _impl->ReadScenePresentation(_impl->Asset(), output, error);
}
bool Preview::LoadPlaybackPresentation(Error &error)
{
    error = {};
    const int status = Internal::LoadSessionPlaybackPresentation(_impl->session);
    if (status == -1)
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for movie presentation.");
    return status > 0 || Fail(error, ErrorCode::decode_failed, "Cannot read the movie's captions, sound cues or pauses.");
}
MMCaptionScene &Preview::PlaybackCaptions()
{
    return _impl->session.captions;
}
void Preview::ClearCaptionRasters()
{
    mm_caption_raster_clear(&_impl->session.caption_rasters);
}
int Preview::PaintCaptions(MMPreviewImage &image, bool authored, const std::uint32_t *hidden, bool editDraft,
                           const MMCaptionFonts &fonts)
{
    return mm_preview_frame_paint_captions(&_impl->session, &image, authored, hidden, editDraft, &fonts);
}
MMPreviewPlayback &Preview::PlaybackState()
{
    return _impl->session.playback.presentation;
}
std::int32_t &Preview::PlaybackScene()
{
    return _impl->session.playback.selected;
}
std::int32_t Preview::PlaybackScene() const
{
    return _impl->session.playback.selected;
}
void Preview::BindPlaybackAudio(const MMPreviewPlaybackAudio *audio)
{
    mm_preview_session_playback_audio(&_impl->session, audio);
}
bool Preview::AuditionPlaybackSound(const MMPreviewCue &cue)
{
    return mm_preview_session_audition_sound(&_impl->session, &cue) != 0;
}
void Preview::SelectPlaybackView(bool keepAudio)
{
    mm_preview_session_select_playback_view(&_impl->session, keepAudio);
}
void Preview::SeekPlayback()
{
    mm_preview_session_seek_playback(&_impl->session);
}
void Preview::StopPlayback()
{
    mm_preview_session_stop_playback(&_impl->session);
}
int Preview::PresentPlaybackFrame(MMPreviewOwnedFrame &frame)
{
    return mm_preview_frame_present_movie(&_impl->session, &frame.image, frame.indices);
}
int Preview::PollPlayback(int playing, int loop, double elapsed, int click, const MMPreviewPlaybackHost &host,
                          MMPolledMovieResult *result)
{
    auto services = host;
    services.palette = mm_preview_frame_movie_palette(&_impl->session);
    return mm_preview_session_playback_update(&_impl->session, playing, loop, elapsed, click, &services, result);
}
int Preview::PlaybackTransition() const
{
    return _impl->session.playback.sound.transition;
}
int Preview::EnterPlaybackFrame(std::int32_t frame, int restoreMusic, double fps, void *context,
                                MMPreviewSoundPlay *play, MMPolledFrameWait &wait)
{
    return mm_preview_session_enter_playback_frame(&_impl->session, frame, restoreMusic, fps, context, play, &wait);
}
const MMMovieSoundSchedule *Preview::SeekSchedule() const
{
    return mm_preview_session_seek_schedule(&_impl->session);
}
void Preview::SetSeekScheduleRate(double fps)
{
    mm_preview_session_seek_schedule_rate(&_impl->session, fps);
}
void Preview::InstallSeekSchedule(MMMovieSoundSchedule *schedule)
{
    mm_preview_session_install_seek_schedule(&_impl->session, schedule);
}
MMPreviewSession &Preview::NativeSession()
{
    return _impl->session;
}
int Preview::StageSeekSchedule(const MMMovieSceneOrder &order, const MMMovieRangeJournal &ranges,
                               MMMovieSoundSchedule **out) const
{
    return mm_preview_session_stage_seek_schedule(&_impl->session, &order, &ranges, out);
}
int Preview::UpdateSeekSchedule(const MMMovieSceneOrder &order, const MMMovieRangeJournal &ranges)
{
    return mm_preview_session_update_seek_schedule(&_impl->session, &order, &ranges);
}
bool Preview::SetTimingActorEdits(const MMMovieActorMembershipJournal &members, const MMMovieActorTrackJournal &tracks,
                                  bool &changed, Error &error)
{
    const int status = mm_preview_session_timing_actors(&_impl->session, &members, &tracks);
    changed = status == 2;
    if (status == -1)
        throw std::bad_alloc();
    return status > 0 || Fail(error, ErrorCode::decode_failed, "Cannot read the edited actor events for movie timing.");
}

bool Preview::SetSceneSoundEdits(const MMMovieSceneArchiveJournal &sounds, bool &changed, Error &error)
{
    const int status = mm_preview_session_scene_sounds(&_impl->session, &sounds);
    changed = status == 2;
    if (status < 0)
        throw std::bad_alloc();
    return status > 0 || Fail(error, ErrorCode::decode_failed, "Cannot read the edited scene sound events.");
}

bool Preview::SetSceneCaptionEdits(const MMMovieSceneArchiveJournal &captions, bool &changed, Error &error)
{
    const int status = mm_preview_session_scene_captions(&_impl->session, &captions);
    changed = status == 2;
    if (status < 0)
        throw std::bad_alloc();
    return status > 0 || Fail(error, ErrorCode::decode_failed, "Cannot read the edited scene captions.");
}
template <class Output>
bool Preview::Impl::ReadScenePresentation(Id scene, const Output &output, Error &error)
try
{
    error = {};
    if (Internal::ReadSessionPresentation(session, scene, MM_PREVIEW_PRESENTATION_SCENE, output))
        return true;
    return Fail(error, ErrorCode::decode_failed, "Cannot read the movie's captions, sound cues or pauses.");
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for movie presentation.");
}
std::vector<PreviewSoundCue> Preview::FrameSounds() const
{
    std::vector<PreviewSoundCue> result;
    VisitFrameSounds(&result, [](void *p, const MMPreviewCue *cue) {
        static_cast<std::vector<PreviewSoundCue> *>(p)->push_back(Internal::PreviewCue(*cue));
        return 1;
    });
    return result;
}
bool Preview::VisitFrameSounds(void *context, int (*visit)(void *, const MMPreviewCue *)) const
{
    struct Visitor
    {
        void *context;
        MMPreviewFrameCueVisitor *visit;
        std::exception_ptr failure;
    } visitor{context, visit, {}};
    const int result = mm_preview_live_visit_cues(&_impl->live, &visitor, [](void *p, const MMPreviewCue *cue) -> int {
        auto &visitor = *static_cast<Visitor *>(p);
        try { return visitor.visit(visitor.context, cue); }
        catch (...) { visitor.failure = std::current_exception(); return 0; }
    });
    if (visitor.failure)
        std::rethrow_exception(visitor.failure);
    return result != 0;
}
bool Preview::ReadSoundCues(std::vector<PreviewSoundCue> &cues, Error &error)
{
    return ReadSoundCues(_impl->Asset(), cues, error);
}
template <class Output>
bool Preview::Impl::ReadSceneTiming(Id scene, const Output &output, Error &error)
try
{
    error = {};
    if (!Internal::ReadSessionPresentation(session, scene, MM_PREVIEW_PRESENTATION_TIMING, output))
        return Fail(error, ErrorCode::decode_failed, "Cannot read scene timing.");
    return true;
}
catch (const std::bad_alloc &)
{
    output.reset(output.context);
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for scene timing.");
}
bool Preview::ReadTimingPresentation(Id scene, PreviewPresentation &presentation, Error &error)
{
    if (!_impl->ReadSceneTiming(scene, Internal::PresentationCollector(presentation), error))
        return false;
    Internal::OrderPreviewCues(presentation.sounds, scene);
    return true;
}
bool Preview::ReadTimingPresentation(Id scene, const MMPreviewOwnedPresentationOutput &output, Error &error)
{
    return _impl->ReadSceneTiming(scene, output, error);
}
bool Preview::ReadSoundCues(Id scene, std::vector<PreviewSoundCue> &cues, Error &error)
try
{
    error = {};
    cues.clear();
    PreviewPresentation presentation;
    if (!Internal::ReadSessionPresentation(_impl->session, scene, MM_PREVIEW_PRESENTATION_SOUNDS,
                                           Internal::PresentationCollector(presentation)))
        return Fail(error, ErrorCode::decode_failed, "Cannot read the scene's sound events.");
    cues = std::move(presentation.sounds);
    Internal::OrderPreviewCues(cues, scene);
    return true;
}
catch (const std::bad_alloc &)
{
    cues.clear();
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for movie sound cues.");
}
std::uint32_t Preview::PresentationColour(std::uint32_t colour) const
{
    return mm_preview_frame_presentation_colour(&_impl->session, colour);
}
bool Preview::CopyPresentationPalette(unsigned char bgrx[1024]) const
{
    const auto palette = mm_preview_frame_movie_palette(&_impl->session);
    return palette.read(palette.context, bgrx) != 0;
}
void Preview::OverlayTransitionPalette(unsigned char bgrx[1024]) const
{
    const auto palette = mm_preview_frame_movie_palette(&_impl->session);
    palette.overlay(palette.context, bgrx);
}
PreviewSoundCue PreviewSoundCue::FromNative(const MMPreviewCue &cue)
{
    return Internal::PreviewCue(cue);
}
MMPreviewCue PreviewSoundCue::Native() const
{
    return Internal::PreviewCueCore(*this);
}
bool Preview::ReadSound(const PreviewSoundCue &cue, PreviewAudio &audio, Error &error)
{
    return ReadSoundCue(cue.Native(), audio, error);
}
bool Preview::ReadSoundCue(const MMPreviewCue &cue, PreviewAudio &audio, Error &error)
try
{
    Internal::AudioOutput output{audio, {}};
    const bool ok = ReadSoundCueCore(cue, output.Services(), [](void *p, MMI32 sid) {
        static_cast<Internal::AudioOutput *>(p)->output.source = sid;
    }, error);
    if (output.exception) std::rethrow_exception(output.exception);
    return ok;
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to decode movie audio.");
}

bool Preview::ReadSoundCueCore(const MMPreviewCue &cue, const MMPreviewAudioServices &audio,
                               void (*publishSource)(void *, std::int32_t), Error &error)
{
    error = {};
    Internal::ClearDiagnostic();
    MMU32 number = cue.number;
    const int result = mm_preview_session_sound(&_impl->session, &cue, &audio, publishSource, &number);
    return result > 0 || ReportSoundCueFailure(result, {cue.type, number}, error);
}
bool Preview::ReportSoundCueFailure(int status, Id sound, Error &error) const
{
    if (status == -1)
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to decode movie audio.");
    if (status == MM_PREVIEW_SOUND_NOT_READY)
        return Fail(error, ErrorCode::invalid_argument, "Select a scene before reading its sounds.");
    if (status == MM_PREVIEW_SOUND_MISSING)
        return Fail(error, ErrorCode::decode_failed, _impl->MissingResource().c_str());
    return Fail(error, ErrorCode::decode_failed, ("Cannot decode sound " + Identity(sound) + ".").c_str());
}
bool Preview::Open(const std::string &archivePath, const std::string &resourcesPath, Error &error)
{
    return OpenPrepared(archivePath, resourcesPath, error, false, nullptr, nullptr);
}
bool Preview::OpenPrepared(const std::string &archivePath, const std::string &resourcesPath, Error &error,
                           bool preserveFraming, void *context, PrepareArchive prepare)
{
    return OpenFile(archivePath, resourcesPath, error, preserveFraming, context, prepare, nullptr);
}
bool Preview::OpenStaged(const std::string &archivePath, const std::string &resourcesPath, Error &error,
                         bool preserveFraming, void *context, PrepareArchive prepare, Preview &staging,
                         bool (*admit)(void *, Error &))
{
    if (&staging == this || !admit)
        return Fail(error, ErrorCode::invalid_argument, "A preview candidate needs its own staging preview.");
    const OpenStage stage{staging, context, admit};
    return archivePath.empty() ? OpenCore(nullptr, nullptr, resourcesPath, error, preserveFraming, false, &stage) :
        OpenFile(archivePath, resourcesPath, error, preserveFraming, context, prepare, &stage);
}
bool Preview::OpenFile(const std::string &archivePath, const std::string &resourcesPath, Error &error,
                       bool preserveFraming, void *context, PrepareArchive prepare, const OpenStage *stage)
{
    error = {};
    Internal::ClearDiagnostic();
    Impl::SessionHost host = {this, nullptr, nullptr, &error};
    const auto archives = host.Archives();
    MMNativeArchiveInput archive = {};
    const std::unique_ptr<MMNativeArchiveInput, decltype(&mm_native_archive_input_close)>
        owner(&archive, mm_native_archive_input_close);
    const int result = mm_preview_archive_open(&archives, archivePath.data(), archivePath.size(), &archive);
    if (result != MM_PREVIEW_SESSION_OK)
    {
        host.Report(result, nullptr);
        return host.Result(result);
    }
    if (prepare && !prepare(context, archive.reader, error))
        return false;
    return OpenCore(&archive, [](void *p, MMNativeArchiveInput &output) noexcept {
        output = std::exchange(*static_cast<MMNativeArchiveInput *>(p), MMNativeArchiveInput{});
    }, resourcesPath, error, preserveFraming, true, stage);
}
bool Preview::OpenEmpty(const std::string &resourcesPath, Error &error)
{
    return OpenCore(nullptr, nullptr, resourcesPath, error, false, false);
}
void Preview::ClearScene() { _impl->ClearAsset(); }
bool Preview::OpenCore(void *input, TakeArchive take, const std::string &resourcesPath,
                       Error &error, bool preserveFraming, bool requireAsset, const OpenStage *stage)
try
{
    Impl::SessionHost host = {this, input, take, &error, stage};
    auto services = host.Services();
    return host.Result(mm_preview_session_open(&_impl->session, resourcesPath.data(), resourcesPath.size(),
                                               requireAsset, preserveFraming, &services));
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to open preview resources.");
}
bool Preview::ReadSceneThumbnail(Id scene, PreviewImage &image, Error &error)
try
{
    image = {};
    error = {};
    const int result = mm_preview_session_thumbnail(&_impl->session, scene.type, scene.number,
                                                     Internal::ClearDiagnostic, &image,
        [](void *out, MMU32 width, MMU32 height) -> unsigned char * {
            auto &result = *static_cast<PreviewImage *>(out);
            try { result.rgba.resize(static_cast<std::size_t>(width) * height * 4); }
            catch (const std::bad_alloc &) { return nullptr; }
            result.width = width;
            result.height = height;
            return result.rgba.data();
        });
    switch (result)
    {
    case MM_SCENE_THUMBNAIL_OK:
        return true;
    case MM_SCENE_THUMBNAIL_ARGUMENT:
        return Fail(error, ErrorCode::invalid_argument, "Open a movie before reading scene thumbnails.");
    case MM_SCENE_THUMBNAIL_READ:
        return Fail(error, ErrorCode::decode_failed, "Cannot read the saved scene thumbnail.");
    case MM_SCENE_THUMBNAIL_DIMENSIONS:
        return Fail(error, ErrorCode::decode_failed, "Invalid saved scene thumbnail dimensions.");
    case MM_SCENE_THUMBNAIL_MEMORY:
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for the saved scene thumbnail.");
    default:
        return Fail(error, ErrorCode::decode_failed, "Cannot decode the saved scene thumbnail.");
    }
}
catch (const std::bad_alloc &)
{
    image = {};
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for the saved scene thumbnail.");
}
bool Preview::AddContent(std::int32_t sourceId, const std::string &path, Error &error, bool *added)
try
{
    Impl::SessionHost host = {this, nullptr, nullptr, &error};
    auto services = host.Services();
    const auto before = _impl->session.mount_count;
    const int result = mm_preview_session_add(&_impl->session, sourceId, path.data(), path.size(), &services);
    if (added) *added = before != _impl->session.mount_count;
    return host.Result(result, true);
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to load content archive.");
}
bool Preview::ContentArchive(std::uint32_t index, std::int32_t &sourceId, std::string &path) const
{
    const char *bytes;
    std::size_t count;
    if (!mm_preview_session_content_at(&_impl->session, index, &sourceId, &bytes, &count))
        return false;
    path.assign(bytes, count);
    return true;
}
bool Preview::Select(Id asset, Error &error, bool preserveFraming)
try
{
    error = {};
    Impl::AdmissionHost host = {this, _impl.get(), &error};
    const bool scene = asset.type == kctgScen;
    if (_impl->storedArchives && !_impl->session.assets.live && (scene || asset.type == kctgTmpl || asset.type == kctgBmdl))
    {
        Internal::ClearDiagnostic();
        _impl->info = {};
        MMPreviewAdmission diagnostic{};
        const int result = scene ? mm_preview_frame_admit_scene(&_impl->session, asset.number, preserveFraming, nullptr,
                                                               nullptr, nullptr, &diagnostic) :
                                   mm_preview_frame_select_asset(&_impl->session, asset.type, asset.number,
                                                                 preserveFraming, &diagnostic);
        _impl->PublishInfo();
        _impl->PublishGeometry();
        for (MMU32 i = 0; i < _impl->live.actions.count; ++i)
            _impl->PublishAction(i, *mm_preview_live_action(&_impl->live, i));
        if (scene)
        {
            host.ReadSceneDiagnostics(result);
            if (result == MM_PREVIEW_ADMIT_EXTERNAL && diagnostic.seek_status == MM_PREVIEW_LIVE_OK)
                return Fail(error, ErrorCode::decode_failed, "Cannot create the selected object and its pose dependencies.");
        }
        return host.Result(diagnostic, result);
    }
    _impl->live.actor_view = Impl::ActorCore;
    auto state = host.State(asset);
    auto services = host.Services();
    return host.Result(state, mm_preview_admit(&state, preserveFraming, &services));
}
catch (const std::bad_alloc &)
{
    _impl->ClearAsset();
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to load preview asset.");
}
bool Preview::SelectMovieScene(std::uint32_t scene, const MMMovieSceneJournal &journal, const MMTag *backgroundOverride,
                               Error &error, bool preserveFraming)
try
{
    error = {};
    _impl->info = {};
    Impl::AdmissionHost resultHost{this, _impl.get(), &error};
    auto diagnostic = resultHost.State({MM_SCENE_CHUNK, scene});
    auto selection = journal;
    // The session already decoded the mounted actor events for seek timing.
    selection.actor_tracks = _impl->session.scene_edits.journal.actor_tracks;
    int result;
    if (_impl->storedArchives)
    {
        // Standalone actor inspection can leave an actor loaded with the legacy renderer.
        if (_impl->live.actors.count && !_impl->UsesFileActors() && mm_movie_scene_order_has(&selection.order, scene))
            _impl->ClearAsset(preserveFraming);
        result = mm_preview_frame_admit_scene(&_impl->session, scene, preserveFraming, &selection, backgroundOverride,
                                              &Internal::SessionPresentationHost(), &diagnostic);
    }
    else
    {
        Impl::LiveHost liveHost{this, _impl.get(), &error};
        const auto live = liveHost.Services();
        MMBackgroundPreviewServices background{};
        mm_brender_preview_background_services(&background);
        MMPreviewAdmissionTag replacement{};
        MMPreviewSceneHost host{};
        host.live = &live;
        host.background = &background;
        host.actor_view = Impl::ActorCore;
        host.model_faces = mm_brender_model_faces;
        host.load_actor = Impl::LiveHost::LoadSceneActor;
        if (backgroundOverride)
        {
            replacement = {backgroundOverride->sid, backgroundOverride->type, backgroundOverride->number};
            host.background_override = &replacement;
        }
        host.diagnostic = &diagnostic;
        host.presentation = &Internal::SessionPresentationHost();
        result = mm_preview_session_admit_scene(&_impl->session, scene, preserveFraming, &selection, &host);
        resultHost.exception = liveHost.exception;
    }
    _impl->PublishInfo();
    _impl->PublishGeometry();
    resultHost.ReadSceneDiagnostics(result);
    return resultHost.Result(diagnostic, result);
}
catch (const std::bad_alloc &)
{
    _impl->ClearAsset();
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to load preview asset.");
}
bool Preview::EditMovieActors(std::uint32_t scene, const std::uint32_t *actor, const MMMovieSceneJournal &journal,
                              bool replace, Error &error)
{
    error = {};
    _impl->session.has_missing_resource = 0;
    Impl::LiveHost liveHost{this, _impl.get(), &error};
    const auto live = liveHost.Services();
    MMPreviewSceneHost host{};
    host.live = &live;
    host.actor_view = _impl->live.actor_view;
    host.load_actor = Impl::LiveHost::LoadSceneActor;
    host.pose_actor = Impl::LiveHost::PoseSceneActor;
    auto selection = journal;
    selection.actor_tracks = _impl->session.scene_edits.journal.actor_tracks;
    const int status = actor ? mm_preview_session_edit_actor(&_impl->session, scene, *actor, &selection, replace, &host) :
                               mm_preview_session_replace_scene_actors(&_impl->session, scene, &selection, &host);
    _impl->PublishInfo();
    _impl->PublishGeometry();
    if (liveHost.exception)
        std::rethrow_exception(liveHost.exception);
    if (status == -1)
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to edit the actor.");
    return status > 0 || (!error &&
        Fail(error, ErrorCode::decode_failed, _impl->MissingResource("Cannot apply the actor edit.").c_str()));
}
bool Preview::ApplyMovieActorMembership(const MMMovieSceneJournal &journal, const MMMovieActorTrackJournal &tracks,
                                        int &target, bool &timingChanged, Error &error)
{
    error = {};
    _impl->session.has_missing_resource = 0;
    Impl::LiveHost liveHost{this, _impl.get(), &error};
    const auto live = liveHost.Services();
    MMPreviewSceneHost host{};
    host.live = &live;
    host.actor_view = _impl->live.actor_view;
    host.load_actor = Impl::LiveHost::LoadSceneActor;
    MMI32 updated = target;
    const int status = mm_preview_session_apply_actor_membership(&_impl->session, &journal, &tracks, &updated, &host);
    if (status == -1)
        throw std::bad_alloc();
    if (status <= 0)
        return Fail(error, ErrorCode::decode_failed, _impl->MissingResource("Cannot load the scene's actors.").c_str());
    target = updated;
    timingChanged = status == 2;
    _impl->PublishInfo();
    _impl->PublishGeometry();
    return true;
}
bool Preview::SetPose(std::uint32_t action, std::uint32_t cel, Error &error)
{
    error = {};
    Impl::AdmissionHost host = {this, _impl.get(), &error};
    auto state = host.State(_impl->Asset());
    if (_impl->UsesFileActors())
    {
        Internal::ClearDiagnostic();
        const int result = mm_preview_frame_pose_asset(&_impl->session, action, cel);
        _impl->PublishInfo();
        _impl->PublishGeometry();
        return host.Result(state, result);
    }
    auto services = host.Services();
    const int result = mm_preview_admission_pose(&state, action, cel, &services);
    if (host.exception) std::rethrow_exception(host.exception);
    return host.Result(state, result);
}
bool Preview::SetDefinitions(const std::vector<PreviewSceneDefinition> &scenes,
                             const std::vector<PreviewPropDefinition> &props, Error &error)
{
    struct Definitions
    {
        const std::vector<PreviewSceneDefinition> &scenes;
        const std::vector<PreviewPropDefinition> &props;
    } definitions = {scenes, props};
    MMPreviewLiveDefinitions input = {};
    input.context = &definitions;
    input.scene_count = static_cast<MMU32>(scenes.size()); input.prop_count = static_cast<MMU32>(props.size());
    input.scene = [](void *v, MMU32 i, MMPreviewLiveScene *out) {
        const auto &d = static_cast<Definitions *>(v)->scenes[i];
        out->number = d.number; out->background = d.background; out->source = d.source;
    };
    input.prop = [](void *v, MMU32 i, MMPreviewLiveProp *out) {
        const auto &d = static_cast<Definitions *>(v)->props[i];
        out->scene = d.scene; out->number = d.number; out->template_number = d.templateNumber;
        out->source = d.source; out->actor_id = d.actorId; out->first = d.first; out->last = d.last;
        std::copy(d.point, d.point + 3, out->point);
    };
    return SetLiveDefinitions(input, error);
}
bool Preview::SetLiveDefinitions(const MMPreviewLiveDefinitions &input, Error &error)
{
    error = {};
    Impl::LiveHost host = {this, _impl.get(), &error};
    auto services = host.Services();
    const auto result = mm_preview_live_definitions(&_impl->live, &input, &services);
    _impl->PublishInfo();
    host.Rethrow(result);
    return result == MM_PREVIEW_LIVE_OK ||
        Fail(error, ErrorCode::decode_failed, "Cannot create the selected object and its pose dependencies.");
}
bool Preview::SetBackground(std::int32_t source, std::uint32_t background, Error &error)
{
    error = {};
    Internal::ClearDiagnostic();
    const MMTag tag = {source, nullptr, kctgBkgd, background};
    const int result = _impl->SetSceneBackground(&tag, true);
    if (result == MM_PREVIEW_LIVE_MEMORY)
        throw std::bad_alloc();
    if (result == MM_PREVIEW_LIVE_SCENE)
        return Fail(error, ErrorCode::invalid_argument, "Select a scene before replacing its background.");
    if (result == MM_PREVIEW_LIVE_CAMERA)
        return Fail(error, ErrorCode::decode_failed, "Cannot load the replacement camera image.");
    return result == MM_PREVIEW_LIVE_OK ||
           Fail(error, ErrorCode::decode_failed, "Cannot load the replacement scene background.");
}
bool Preview::RenderWithLights(const PreviewView &view, const std::vector<PreviewLight> &lights, PreviewImage &image, Error &error)
{
    MMPreviewLightValues values[MM_BACKGROUND_LIGHT_RIG_LIMIT];
    const auto copied = std::min(lights.size(), std::size_t(MM_BACKGROUND_LIGHT_RIG_LIMIT));
    for (std::size_t i = 0; i < copied; ++i)
    {
        const auto &light = lights[i];
        values[i] = {light.x, light.y, light.z, light.yaw, light.pitch, light.intensity, light.point};
    }
    return RenderWithLightValues(view, values, lights.size(), image, error);
}
bool Preview::RenderWithLightValues(const PreviewView &view, const MMPreviewLightValues *values, std::size_t count,
                                    PreviewImage &image, Error &error)
{
    const LightInput input = {values, count};
    return RenderView(view, image, error, -1, nullptr, false, &input);
}
bool Preview::SetCameraEdits(const std::vector<PreviewCameraEdit> &edits, Error &error)
{
    MMPreviewLiveCameraEdits input = {};
    input.context = const_cast<std::vector<PreviewCameraEdit> *>(&edits);
    input.count = static_cast<MMU32>(edits.size());
    input.get = [](void *v, MMU32 i, MMPreviewLiveCamera *out) {
        const auto &edit = (*static_cast<const std::vector<PreviewCameraEdit> *>(v))[i];
        out->frame = edit.frame; out->camera = edit.camera;
    };
    return SetLiveCameraEdits(input, error);
}
bool Preview::SetLiveCameraEdits(const MMPreviewLiveCameraEdits &input, Error &error)
{
    error = {};
    Impl::LiveHost host = {this, _impl.get(), &error};
    int result;
    if (_impl->UsesFileActors())
    {
        Internal::ClearDiagnostic();
        result = mm_preview_frame_apply_camera_edits(&_impl->session, &input);
    }
    else
    {
        Error ignored;
        Impl::LiveHost recovery = {this, _impl.get(), &ignored};
        const auto services = host.Services();
        const auto recoveryServices = recovery.Services();
        result = mm_preview_session_apply_camera_edits(&_impl->session, &input, &services, &recoveryServices);
    }
    _impl->PublishInfo();
    _impl->PublishGeometry();
    if (result != MM_PREVIEW_LIVE_SEEK_MEMORY) host.Rethrow(result);
    if (result == MM_PREVIEW_LIVE_SCENE)
        return Fail(error, ErrorCode::invalid_argument, "Select a scene before editing its cameras.");
    if (result == MM_PREVIEW_LIVE_CAMERA_INDEX)
        return Fail(error, ErrorCode::invalid_argument, "The camera index is out of range.");
    if (result == MM_PREVIEW_LIVE_RANGE)
        return Fail(error, ErrorCode::invalid_argument, "The scene range must retain the original frames.");
    return host.FrameResult(result);
}
bool Preview::SetSceneRange(std::int32_t first, std::int32_t last, Error &error)
{
    error = {};
    const auto result = mm_preview_live_range(&_impl->live, first, last);
    _impl->PublishInfo();
    return result == MM_PREVIEW_LIVE_OK ||
        Fail(error, ErrorCode::invalid_argument, "The scene range must retain the original frames.");
}
bool Preview::SetFrame(std::int32_t frame, Error &error)
try
{
    error = {};
    Impl::LiveHost host = {this, _impl.get(), &error};
    int result;
    if (_impl->UsesFileActors())
    {
        Internal::ClearDiagnostic();
        result = mm_preview_frame_evaluate(&_impl->session, frame);
    }
    else
    {
        const auto services = host.Services();
        result = mm_preview_session_seek_frame(&_impl->session, frame, &services);
    }
    _impl->PublishInfo();
    _impl->PublishGeometry();
    return host.FrameResult(result);
}
catch (const std::bad_alloc &)
{
    _impl->live.status.ready = false;
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to evaluate scene frame.");
}
bool Preview::PlacementPoint(float point[3]) const
{
    return mm_preview_frame_placement(&_impl->session, point) != 0;
}
bool Preview::CameraProjection(std::uint32_t camera, PreviewProjection &projection, Error &error)
try
{
    projection = {};
    error = {};
    Internal::ClearDiagnostic();
    const auto &status = _impl->live.status;
    if (!mm_preview_camera_admit(status.ready, status.background, status.camera_count, camera))
        return Fail(error, ErrorCode::invalid_argument, "Background camera is out of range.");
    MMPreviewProjection native;
    const int result = mm_background_preview_projection(_impl->live.assets.background, camera, &native);
    if (result == MM_PREVIEW_CAMERA_MEMORY)
        throw std::bad_alloc();
    projection = Impl::RenderHost::Projection(native);
    if (result != MM_PREVIEW_CAMERA_OK)
        return Fail(error, ErrorCode::decode_failed, "Cannot read the background camera projection.");
    return true;
}
catch (const std::bad_alloc &)
{
    projection = {};
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to read camera guides.");
}
bool Preview::NextPlacementPoint(float point[3])
{
    auto *background = _impl->live.assets.background;
    return _impl->live.status.ready && background && mm_background_preview_next_place(background, point);
}
void Preview::ReusePlacementPoint()
{
    if (_impl->live.assets.background)
        mm_background_preview_reuse_placement(_impl->live.assets.background);
}
bool Preview::SetCamera(std::uint32_t camera, Error &error, bool temporary)
try
{
    error = {};
    Internal::ClearDiagnostic();
    const int result = _impl->UsesFileActors() ? mm_preview_frame_select_camera(&_impl->session, camera, temporary) :
        mm_preview_live_select_camera(&_impl->live, camera, temporary, nullptr,
                                      [](void *) -> int { return !Internal::AssertionFailed(); });
    _impl->PublishInfo();
    if (result == MM_PREVIEW_CAMERA_INVALID)
        return Fail(error, ErrorCode::invalid_argument, "Background camera is out of range.");
    if (result == MM_PREVIEW_CAMERA_MEMORY)
        throw std::bad_alloc();
    if (result != MM_PREVIEW_CAMERA_OK)
        return Fail(error, ErrorCode::decode_failed, "Cannot load the background camera and depth image.");
    return true;
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to load the background camera.");
}
bool Preview::Render(const PreviewView &view, PreviewImage &image, Error &error)
{
    return RenderView(view, image, error, -1, nullptr, false);
}

namespace
{
bool RenderResult(int result, bool background, Error &error)
{
    switch (result)
    {
    case MM_PREVIEW_OK:
        return true;
    case MM_PREVIEW_LIGHT_RIG_INVALID:
        return Fail(error, ErrorCode::invalid_argument, "A background and at most sixteen lights are required.");
    case MM_PREVIEW_LIGHT_VALUE_INVALID:
        return Fail(error, ErrorCode::invalid_argument, "Invalid preview light settings.");
    case MM_PREVIEW_NOT_READY:
        return Fail(error, ErrorCode::invalid_argument, "Select an asset to render.");
    case MM_PREVIEW_INVALID:
        return Fail(error, ErrorCode::invalid_argument, "Preview dimensions or camera values are out of range.");
    case MM_PREVIEW_ISOLATED_INVALID:
        return Fail(error, ErrorCode::invalid_argument, "Invalid object preview size or zoom.");
    case MM_PREVIEW_ISOLATED_FIT:
        return Fail(error, ErrorCode::invalid_argument, "Cannot fit this object preview.");
    case MM_PREVIEW_OBJECT_INDEX:
        return Fail(error, ErrorCode::invalid_argument, "Select a scene object before reading its bounds.");
    case MM_PREVIEW_BUFFERS:
        return Fail(error, ErrorCode::out_of_memory, "Cannot allocate preview buffers.");
    case MM_PREVIEW_ASSET_RANGE:
        return Fail(error, ErrorCode::unsupported_format, "Asset exceeds the fixed-point preview camera range.");
    case MM_PREVIEW_CAMERA_RANGE:
        return Fail(error, ErrorCode::unsupported_format, "Camera position exceeds the fixed-point renderer range.");
    case MM_PREVIEW_CAMERA:
        return Fail(error, ErrorCode::out_of_memory, "Cannot allocate preview camera.");
    case MM_PREVIEW_LIGHTS:
        return Fail(error, ErrorCode::out_of_memory,
                    background ? "Cannot allocate scene lighting." : "Cannot allocate preview lighting.");
    case MM_PREVIEW_MODELS:
        return Fail(error, ErrorCode::out_of_memory, "Cannot allocate preview model instance.");
    case MM_PREVIEW_MESH:
        return Fail(error, ErrorCode::out_of_memory, "Cannot prepare background scenery models.");
    case MM_PREVIEW_RENDERER:
        return Fail(error, ErrorCode::decode_failed, "The renderer rejected this asset.");
    case MM_PREVIEW_HOST:
        return false;
    default:
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for the preview image.");
    }
}
} // namespace

bool Preview::RenderFrame(const MMPreviewView &view, MMPreviewOwnedFrame &frame, Error &error,
                          bool includeIndices, PreviewRasterizer *rasterizer)
try
{
    Impl::RenderHost host = {rasterizer, &error};
    const auto callbacks = host.Host();
    auto native = view;
    native.rasterizer = rasterizer != nullptr;
    const int result = mm_preview_frame_render_owned(&_impl->session, &native, &frame, includeIndices, &callbacks);
    if (host.exception)
        std::rethrow_exception(host.exception);
    return RenderResult(result, _impl->live.assets.background != nullptr, error);
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for the preview image.");
}

bool Preview::RenderView(const PreviewView &view, PreviewImage &image, Error &error, int object,
                         const float bounds[24], bool crop, const LightInput *lights)
try
{
    Impl::RenderHost host = {view.rasterizer, &error, &image};
    const auto callbacks = host.Host();
    const auto output = host.Output(callbacks, view.includePaletteIndices);
    const auto native = CoreView(view);
    MMPreviewFrameLights rig = {};
    if (lights)
        rig = {lights->values, lights->count};
    const MMPreviewFrameOptions options = {
        view.onlyObject, view.orbitBounds ? view.orbitBounds->corners : nullptr,
        view.orbitBounds && view.orbitBounds->valid, object, bounds, crop, host.image.contentRect,
        lights ? &rig : nullptr
    };
    MMPreviewImage rendered = {};
    const int result = mm_preview_frame_render(&_impl->session, &native, &options, &rendered, &output);
    if (host.exception)
        std::rethrow_exception(host.exception);
    if (!RenderResult(result, _impl->live.assets.background != nullptr, error))
        return false;
    auto &out = host.image;
    out.width = rendered.width;
    out.height = rendered.height;
    out.coveredPixels = rendered.covered;
    out.camera.x = rendered.position[0];
    out.camera.y = rendered.position[1];
    out.camera.z = rendered.position[2];
    out.camera.yaw = rendered.yaw;
    out.camera.pitch = rendered.pitch;
    out.camera.roll = rendered.roll;
    out.camera.moveSpeed = rendered.move_speed;
    out.camera.verticalFov = rendered.vertical_fov;
    out.projection = Impl::RenderHost::Projection(rendered.projection);
    out.sceneCamera = Impl::RenderHost::Projection(rendered.scene_camera);
    image = std::move(out);
    return true;
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for the preview image.");
}
} // namespace MM
