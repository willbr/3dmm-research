/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/preview.h"
#include "mm/preview_raster_host.h"
#include "archive_input.h"
#include "scene_renderer.h"
#include "model_renderer.h"
#include "preview_depth_range.h"
#include "mm/preview_frame.h"
#include "mm/preview_timeline.h"
#include "diagnostics.h"
#include "resource_archive_host.h"
#include <algorithm>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <utility>
#include "soc_core.h"
#include "engine_movie_graph.h"
#include "engine_actor_timeline.h"
#include "mm/archive_reader.h"
#include "mm/actor_animation.h"
#include "mm/movie_sound_archive.h"
#include "mm/native_text.h"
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
#include "mm/preview_metadata.h"
#include "mm/scene_data.h"
#include "mm/chunk_copy.h"
#include "mm/string_value.h"
#include "preview_actor_renderer.h"
#include "mm/preview_draft.h"
#include "private_archive_host.h"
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
const MMPreviewFrameActorDiagnostics actorDiagnostics{
    [](void *) { Internal::ClearDiagnostic(); },
    [](void *) -> int { return !Internal::AssertionFailed(); },
    EngineActorTimeline::Diagnostic};

bool Fail(Error &error, ErrorCode code, const char *message)
{
    error.code = code;
    error.message = message;
    if (code == ErrorCode::decode_failed && Internal::AssertionFailed())
        error.message += std::string(" ") + Internal::DiagnosticMessage();
    return false;
}

std::string MissingFrameResource(const MMPreviewSession &session, const char *fallback)
{
    if (!session.has_missing_resource)
        return fallback;
    const auto &tag = session.missing_resource;
    return "Missing source " + std::to_string(tag.sid) + ": " + Identity({tag.type, tag.number}) +
           ". Add the content archive for this source.";
}

bool FrameResult(const MMPreviewSession &session, int result, Error &error)
{
    switch (result)
    {
    case MM_PREVIEW_LIVE_OK:
        return true;
    case MM_PREVIEW_LIVE_MEMORY:
        throw std::bad_alloc();
    case MM_PREVIEW_LIVE_SEEK_MEMORY:
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to evaluate scene frame.");
    case MM_PREVIEW_LIVE_FRAME:
        return Fail(error, ErrorCode::invalid_argument, "Scene frame is out of range.");
    case MM_PREVIEW_LIVE_CAMERA_INDEX:
        return Fail(error, ErrorCode::invalid_argument, "Background camera is out of range.");
    case MM_PREVIEW_LIVE_CAMERA:
        return !error && Fail(error, ErrorCode::decode_failed, "Cannot load the background camera and depth image.");
    default:
        return Fail(error, ErrorCode::decode_failed, MissingFrameResource(session, "Cannot evaluate this scene frame.").c_str());
    }
}

struct ActionListOutput
{
    std::vector<PreviewAction> &rows;
    std::exception_ptr exception;

    static int Visit(void *p, const char *name, std::size_t bytes, MMI32 cels)
    {
        auto &out = *static_cast<ActionListOutput *>(p);
        try
        {
            out.rows.push_back({std::string(name, bytes), static_cast<std::uint32_t>(cels)});
            return 1;
        }
        catch (...)
        {
            out.exception = std::current_exception();
            return 0;
        }
    }

    void Check(int result) const
    {
        if (exception)
            std::rethrow_exception(exception);
        if (result < 0)
            throw std::range_error("Archive text cannot be decoded.");
    }
};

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
    struct ImageRender;
    struct SessionHost;
    PreviewInfo info;
    std::unique_ptr<MMPreviewSession, decltype(&mm_preview_frame_file_close)> owner;
    MMPreviewSession &session;
    MMPreviewOrbit &orbit = session.orbit;
    MMPreviewLive &live = session.live;
    const bool storedArchives;
    static MMPreviewSession *CreateSession()
    {
        const auto session = mm_preview_session_create();
        if (!session)
            throw std::bad_alloc();
        return session;
    }
    explicit Impl(bool stored, MMPreviewSession *borrowed = nullptr)
        : owner(borrowed ? nullptr : CreateSession(), mm_preview_frame_file_close),
          session(borrowed ? *borrowed : *owner), storedArchives(stored)
    {
        live.actor_view = mm_preview_frame_file_actor_view;
        live.model_faces = mm_brender_model_faces;
    }
    template <class Output> bool ReadScenePresentation(Id, const Output &, Error &);
    template <class Output> bool ReadSceneTiming(Id, const Output &, Error &);
    Id Asset() const
    {
        const auto &status = *mm_preview_frame_asset_status(&session);
        return {status.asset_type, status.asset_number};
    }
    void PublishInfo(bool geometry = false)
    {
        const auto &s = *mm_preview_frame_asset_status(&session);
        info.asset = {s.asset_type, s.asset_number};
        info.prop = s.prop != 0;
        info.scene = s.scene != 0;
        info.timeline = s.timeline != 0;
        info.firstFrame = s.first;
        info.lastFrame = s.last;
        info.currentFrame = s.frame;
        info.actors = s.reported_actors;
        info.cameraCount = s.camera_count;
        info.currentCamera = s.current_camera;
        if (geometry)
        {
            info.parts = s.parts;
            info.triangles = s.triangles;
        }
    }
    int SetSceneBackground(const MMTag *tag, bool replace)
    {
        const int result = mm_preview_frame_background(&session, tag, replace);
        if (result == MM_PREVIEW_LIVE_OK)
            PublishInfo();
        return result;
    }
    void ClearAsset(bool preserveFraming = false)
    {
        mm_preview_frame_clear_asset(&session, preserveFraming);
        info = {};
    }
};
struct Preview::OpenStage
{
    Preview &preview;
    void *context;
    bool (*admit)(void *, Error &);
};
#include "preview_render_host.h"
#include "preview_admission_host.h"
#include "preview_session_host.h"

Preview::Preview(bool storedArchives) : _impl(new Impl(storedArchives))
{
}
Preview::~Preview() = default;
void Preview::Close()
{
    if (_impl->owner)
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
    char utf8[MM_STRING_UTF8_MAX];
    MMMovieTextDescription descriptor;
    if (!CheckActorTextResult(mm_preview_frame_actor_text_utf8(&_impl->session, object, utf8, sizeof(utf8),
                                                             &descriptor), error))
        return false;
    text.text.assign(descriptor.utf8, descriptor.bytes);
    text.shape = descriptor.shape;
    text.fontSource = descriptor.font_source;
    text.font = descriptor.font;
    return true;
}
bool Preview::CheckActorTextResult(int status, Error &error)
{
    if (status < 0)
        throw std::range_error("Archive text cannot be decoded.");
    return status > 0 || Fail(error, ErrorCode::invalid_argument, "Select a 3D text object first.");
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
    if (!_impl->live.status.ready || object < 0)
        return Fail(error, ErrorCode::invalid_argument, "Select an actor or prop with costumes.");
    struct Output
    {
        std::vector<PreviewCostume> &rows;
        std::exception_ptr exception;
    } output{out, {}};
    const int result = mm_preview_frame_actor_costumes(&_impl->session, object, &output,
        [](void *p, const MMPreviewCostumeEntry *entry) -> int {
            auto &out = *static_cast<Output *>(p);
            try
            {
                out.rows.push_back({entry->choice.set, entry->choice.id, entry->selected != 0, entry->accessory != 0});
                return 1;
            }
            catch (...)
            {
                out.exception = std::current_exception();
                return 0;
            }
        });
    if (output.exception)
        std::rethrow_exception(output.exception);
    return result != 0 || Fail(error, ErrorCode::invalid_argument, "Select an actor or prop with costumes.");
}
bool Preview::ObjectActions(int object, std::vector<PreviewAction> &out, Error &error) const
{
    error = {}; out.clear();
    ActionListOutput output{out, {}};
    const int result = mm_preview_frame_actor_actions(&_impl->session, object, sizeof(achar), &output,
                                                       ActionListOutput::Visit);
    output.Check(result);
    return result > 0 || Fail(error, ErrorCode::invalid_argument, "Select an actor, prop or 3D text object with actions.");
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
    const auto profile = KauaiPrivateArchiveProfile();
    const MMPreviewTrackDraftArchive archive{path.c_str(), &profile, kctgSoc};
    MMActorAnimationRange range;
    const int result = object < 0 ? 0 : mm_preview_frame_write_actor_animation(&_impl->session, object, &edit, &archive,
                                                                               &range, EngineActorTimeline::Diagnostic);
    if (!CheckActorAnimationDraft(result, error))
        return false;
    lastActorFrame = range.actor_last;
    lastEditedFrame = range.edited_last;
    return true;
}
bool Preview::CheckActorAnimationDraft(int status, Error &error)
{
    if (status == -1)
        throw std::bad_alloc();
    return status > 0 ||
        Fail(error, ErrorCode::decode_failed, "Cannot apply the animation edit. Check the action and path bounds.");
}
std::uint32_t Preview::SceneActorCount() const
{
    return _impl->live.status.ready && _impl->live.status.scene ? _impl->live.original_actors : 0;
}
int Preview::WriteReframedActor(std::uint32_t object, const MMSceneReframeTransform &change, const std::string &path)
{
    const auto profile = KauaiPrivateArchiveProfile();
    const MMPreviewTrackDraftArchive archive{path.c_str(), &profile, kctgSoc};
    return mm_preview_frame_write_reframed_actor(&_impl->session, object, &change, &archive,
                                                 EngineActorTimeline::Diagnostic);
}
int Preview::WriteActorSoundDraft(std::uint32_t scene, const MMMovieSoundArchiveEdit &edit, const MMMovieTimingCue &cue,
                                  std::size_t occurrence, const std::string &path, MMPreviewActorSoundDraft &out)
{
    const auto profile = KauaiPrivateArchiveProfile();
    return mm_preview_store_actor_sound_draft(path.c_str(), &profile, kctgSoc, &_impl->session, scene, &edit, &cue,
                                               occurrence, &out);
}
static MMPreviewCostumeEdits CostumeEdits(const std::vector<PreviewCostume> &values)
{
    return {&values, values.size(), [](const void *context, std::size_t i, MMPreviewCostumeChoice *out) {
        const auto &value = (*static_cast<const std::vector<PreviewCostume> *>(context))[i];
        *out = {value.bodySet, value.costume};
    }};
}

bool Preview::WriteObjectCostumes(int object, const std::vector<PreviewCostume> &values, const std::string &path,
                                 Error &error, bool withRoute)
{
    return WriteObjectCostumeEdits(object, CostumeEdits(values), path, error, withRoute);
}
bool Preview::WriteObjectCostumeEdits(int object, const MMPreviewCostumeEdits &edits, const std::string &path,
                                     Error &error, bool withRoute)
{
    error = {};
    const auto profile = KauaiPrivateArchiveProfile();
    const MMPreviewTrackDraftArchive archive{path.c_str(), &profile, kctgSoc};
    const int result = object < 0 ? 0 : mm_preview_frame_write_actor_costumes(&_impl->session, object, &edits, &archive,
                                                                              withRoute, EngineActorTimeline::Diagnostic);
    return CheckActorCostumeDraft(result, error);
}
bool Preview::CheckActorCostumeDraft(int status, Error &error)
{
    if (status == -1)
        throw std::bad_alloc();
    return status > 0 ||
        Fail(error, ErrorCode::decode_failed, "Cannot write this costume change.");
}
bool Preview::SetObjectEventTrack(int object, std::int32_t source, Error &error)
{
    error = {};
    const int result = mm_preview_frame_actor_event_track(&_impl->session, object, source, EngineActorTimeline::Diagnostic);
    if (result == -1)
        throw std::bad_alloc();
    return result > 0 ||
        Fail(error, ErrorCode::decode_failed, "Cannot apply this costume change.");
}
bool Preview::RenderObjectCostumes(int object, const std::vector<PreviewCostume> &values,
    const PreviewView &view, PreviewImage &image, Error &error, int bodySet)
{
    return RenderObjectCostumeEdits(object, CostumeEdits(values), view, image, error, bodySet);
}
bool Preview::RenderObjectCostumeEdits(int object, const MMPreviewCostumeEdits &edits,
    const PreviewView &view, PreviewImage &image, Error &error, int bodySet)
{
    error = {}; image = {};
    Impl::ImageRender render(view, image, error);
    auto frame = render.Isolated();
    const int result = mm_preview_frame_render_actor_costumes(&_impl->session, object, bodySet, &edits, &frame,
                                                              EngineActorTimeline::Diagnostic);
    if (result != MM_PREVIEW_ISOLATED_NO_ACTOR &&
        (result == MM_PREVIEW_COSTUME_OK || frame.render_status != MM_PREVIEW_OK || render.host.exception))
        return render.Finish(frame.render_status, _impl->live.assets.background != nullptr);
    return CheckCostumePreviewResult(result, error);
}
bool Preview::CheckCostumePreviewResult(int result, Error &error)
{
    if (result == MM_PREVIEW_ISOLATED_NO_ACTOR)
        return Fail(error, ErrorCode::invalid_argument, "Select a visible actor or prop.");
    if (result == MM_PREVIEW_COSTUME_PREPARE)
        return Fail(error, ErrorCode::decode_failed, "Cannot prepare costume preview.");
    if (result == MM_PREVIEW_COSTUME_APPLY)
        return Fail(error, ErrorCode::decode_failed, "Cannot preview this costume.");
    if (result == MM_PREVIEW_COSTUME_NO_SET)
        return Fail(error, ErrorCode::invalid_argument, "This object has no such costume body part.");
    return false;
}
bool Preview::RenderObjectAction(int object, int action, int cel, const PreviewView &view,
                                 PreviewImage &image, Error &error, PreviewBounds *clipBounds)
{
    image = {}; error = {};
    Impl::ImageRender render(view, image, error);
    auto frame = render.Isolated();
    int clipValid = clipBounds && clipBounds->valid;
    const int result = mm_preview_frame_render_actor_action(&_impl->session, object, action, cel,
                                                            clipBounds ? clipBounds->corners : nullptr, &clipValid,
                                                            &frame, EngineActorTimeline::Diagnostic);
    if (clipBounds && result != MM_PREVIEW_ISOLATED_NO_ACTOR)
        clipBounds->valid = clipValid != 0;
    if (result != MM_PREVIEW_ISOLATED_NO_ACTOR &&
        (result == MM_PREVIEW_ACTION_OK || frame.render_status != MM_PREVIEW_OK || render.host.exception))
        return render.Finish(frame.render_status, _impl->live.assets.background != nullptr);
    return CheckActionPreviewResult(result, error);
}
bool Preview::CheckActionPreviewResult(int result, Error &error)
{
    if (result == MM_PREVIEW_ISOLATED_NO_ACTOR)
        return Fail(error, ErrorCode::invalid_argument, "Select an on-stage object.");
    if (result == MM_PREVIEW_ACTION_RANGE)
        return Fail(error, ErrorCode::invalid_argument, "Choose an available action and cel.");
    if (result == MM_PREVIEW_ACTION_MEMORY)
        return Fail(error, ErrorCode::out_of_memory, "Cannot allocate the action preview model.");
    if (result == MM_PREVIEW_ACTION_POSE)
        return Fail(error, ErrorCode::decode_failed, "Cannot display this action cel.");
    if (result == MM_PREVIEW_ACTION_FRAME)
        return Fail(error, ErrorCode::decode_failed, "Cannot frame this action preview.");
    return false;
}
bool Preview::SetObjectTextTemplate(int object, std::int32_t source, std::uint32_t number, Error &error)
{
    error = {};
    const int result = mm_preview_frame_actor_text_template(&_impl->session, object, source, number,
                                                             EngineActorTimeline::Diagnostic);
    if (result == -1)
        throw std::bad_alloc();
    return result > 0 ||
        Fail(error, ErrorCode::decode_failed, "Cannot change this 3D text template.");
}

bool Preview::CheckTextDraftResult(int status, Error &error)
{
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

static MMMaterialAppearance NativeTextAppearance(const PreviewTextMaterial &value)
{
    MMMaterialAppearance appearance = {value.colour, value.indexBase, value.indexRange, value.ambient, value.diffuse,
                                      value.specular, value.shininess, {}, value.textured};
    std::copy_n(value.mapping, 6, appearance.mapping);
    return appearance;
}

bool Preview::TextMaterial(int object, bool preset, std::int32_t source, std::uint32_t number, PreviewTextMaterial &out, Error &error)
{
    MMMaterialAppearance appearance;
    if (!ReadTextAppearance(object, preset, source, number, appearance, error))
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
bool Preview::ReadTextAppearance(int object, bool preset, std::int32_t source, std::uint32_t number,
                                 MMMaterialAppearance &out, Error &error)
{
    error = {};
    const MMPreviewMaterialSource selection{object, source, number, preset};
    return CheckTextDraftResult(mm_preview_read_text_material(&_impl->session, &selection, &out), error);
}
bool Preview::WriteTextMaterial(int object, bool preset, std::int32_t source, std::uint32_t number,
    const PreviewTextMaterial &value, const std::string &path, Error &error)
{
    return WriteTextAppearance(object, preset, source, number, NativeTextAppearance(value), path, error);
}
bool Preview::WriteTextAppearance(int object, bool preset, std::int32_t source, std::uint32_t number,
    const MMMaterialAppearance &appearance, const std::string &path, Error &error)
{
    error = {};
    const auto profile = KauaiPrivateArchiveProfile();
    const MMPreviewTextDraft draft{&_impl->session, path.c_str(), &profile, kctgSoc};
    const MMPreviewMaterialSource selection{object, source, number, preset};
    return CheckTextDraftResult(mm_preview_store_text_material(&draft, &selection, &appearance), error);
}
bool Preview::SetObjectTextMaterial(int object, std::int32_t source, std::uint32_t number, Error &error)
{
    const int result = mm_preview_frame_actor_text_material(&_impl->session, object, source, number,
                                                             EngineActorTimeline::Diagnostic);
    if (result == -1)
        throw std::bad_alloc();
    return result > 0 ||
        Fail(error, ErrorCode::decode_failed, "Cannot apply the text material.");
}
bool Preview::PrepareTextPreview(const std::string &path, std::int32_t fontSource, std::uint32_t font, Error &error)
{
    const auto profile = KauaiPrivateArchiveProfile();
    const MMPreviewTextDraft draft{&_impl->session, path.c_str(), &profile, kctgSoc};
    return CheckTextDraftResult(mm_preview_bind_text_font(&draft, fontSource, font), error);
}

bool Preview::WriteTextPreview(int object, bool preset, std::int32_t source, std::uint32_t number,
                              const PreviewTextMaterial *value, const std::string &path,
                              std::int32_t fontSource, std::uint32_t font, Error &error)
{
    MMMaterialAppearance appearance;
    if (value)
        appearance = NativeTextAppearance(*value);
    return WriteTextPreviewAppearance(object, preset, source, number, value ? &appearance : nullptr,
                                      path, fontSource, font, error);
}

bool Preview::WriteTextPreviewAppearance(int object, bool preset, std::int32_t source, std::uint32_t number,
                                        const MMMaterialAppearance *appearance, const std::string &path,
                                        std::int32_t fontSource, std::uint32_t font, Error &error)
{
    error = {};
    const auto profile = KauaiPrivateArchiveProfile();
    const MMPreviewTextDraft draft{&_impl->session, path.c_str(), &profile, kctgSoc};
    const MMPreviewMaterialSource selection{object, source, number, preset && appearance};
    return CheckTextDraftResult(mm_preview_store_text_preview(&draft, &selection, appearance, fontSource, font), error);
}

bool Preview::UseTextPreviewMaterial(Error &error)
{
    const int status = mm_preview_frame_text_preview_material(&_impl->session);
    if (status < 0)
        return Fail(error, ErrorCode::decode_failed, "Cannot load the preview material.");
    return status > 0;
}
int Preview::ReadAnimationRows(int object, MMPreviewFrameTimeline *&timeline, Error &error)
{
    return ReadAnimationRows(_impl->session, object, timeline, error);
}
int Preview::ReadAnimationRows(MMPreviewSession &session, int object, MMPreviewFrameTimeline *&timeline, Error &error)
{
    error = {};
    const int status = mm_preview_frame_timeline_read(&session, object, sizeof(achar), &timeline,
                                                       EngineActorTimeline::Diagnostic);
    if (status == MM_PREVIEW_FRAME_TIMELINE_NO_OBJECT)
        Fail(error, ErrorCode::invalid_argument, "Select a scene object before reading animation events.");
    else if (status == MM_PREVIEW_FRAME_TIMELINE_MEMORY)
        Fail(error, ErrorCode::out_of_memory, "Cannot allocate animation events.");
    else if (status < 1 && status != MM_PREVIEW_FRAME_TIMELINE_TEXT)
        Fail(error, ErrorCode::decode_failed, "Cannot evaluate this actor's animation events within the preview budget.");
    return status;
}

bool Preview::ReadAnimationTimeline(int object, PreviewAnimationTimeline &timeline, Error &error)
try
{
    timeline = {};
    MMPreviewFrameTimeline *data = nullptr;
    const int result = ReadAnimationRows(object, data, error);
    const std::unique_ptr<MMPreviewFrameTimeline, decltype(&mm_preview_frame_timeline_dispose)>
        rows(data, mm_preview_frame_timeline_dispose);
    if (result <= 0 && result != MM_PREVIEW_FRAME_TIMELINE_TEXT)
        return false;
    static_assert(int(PreviewAnimationKind::Entrance) == MM_PREVIEW_MARK_ENTRANCE &&
                  int(PreviewAnimationKind::Freeze) == MM_PREVIEW_MARK_FREEZE, "Preview marker kinds");
    auto frame = [](MMWide value) { return std::int64_t(value.high) * 4294967296LL + value.low; };
    const auto spans = mm_preview_frame_timeline_spans(rows.get());
    const auto markers = mm_preview_frame_timeline_markers(rows.get());
    timeline.spans.reserve(spans);
    timeline.events.reserve(markers);
    for (MMU32 index = 0; index < spans; ++index)
    {
        MMPreviewFrameSpanRow row{};
        mm_preview_frame_timeline_span(rows.get(), index, &row);
        timeline.spans.push_back({frame(row.span.first), frame(row.span.end), row.span.action,
                                  row.span.frozen != 0, std::string(row.name, row.name_bytes)});
    }
    for (MMU32 index = 0; index < markers; ++index)
    {
        MMPreviewFrameMarkerRow row{};
        mm_preview_frame_timeline_marker(rows.get(), index, &row);
        timeline.events.push_back({row.frame, static_cast<PreviewAnimationKind>(row.kind),
                                   std::string(row.name, row.name_bytes), row.detail});
    }
    if (result == MM_PREVIEW_FRAME_TIMELINE_TEXT)
        throw std::range_error("Archive text cannot be decoded.");
    return true;
}
catch (const std::bad_alloc &)
{
    timeline = {};
    return Fail(error, ErrorCode::out_of_memory, "Cannot allocate animation events.");
}
bool Preview::TranslateObject(int object, const float delta[3], Error &error)
{
    return CheckActorMove(mm_preview_frame_move_actor(&_impl->session, object, delta, 0, actorDiagnostics.timeline),
                          false, error);
}
bool Preview::SetObjectOffset(int object, const float offset[3], Error &error)
{
    return CheckActorMove(mm_preview_frame_move_actor(&_impl->session, object, offset, 1, actorDiagnostics.timeline),
                          true, error);
}
bool Preview::CheckActorMove(int result, bool absolute, Error &error)
{
    error = {};
    if (result == -1)
        throw std::bad_alloc();
    return result > 0 || Fail(error, ErrorCode::invalid_argument,
                             absolute ? "The object placement is out of range." :
                                        "Select a visible object and a position within +/-32700 world units.");
}
bool Preview::ObjectShape(int object, PreviewObjectShape &shape, float left[9], float right[9], Error &error) const
{
    MMPreviewActorShape native;
    static_assert(sizeof(native) == sizeof(shape), "Preview shape layout");
    if (!CheckActorShapeRead(mm_preview_frame_actor_shape(&_impl->session, object, &native, left, right,
                                                         actorDiagnostics.timeline), error))
        return false;
    std::memcpy(&shape, &native, sizeof(shape));
    return true;
}
bool Preview::CheckActorShapeRead(int result, Error &error)
{
    error = {};
    return result || Fail(error, ErrorCode::invalid_argument, "Select a scene object first.");
}
bool Preview::ObjectTrackPose(int object, PreviewTrackPose &pose) const
{
    MMPreviewTrackPose native;
    static_assert(sizeof(native) == sizeof(pose), "Preview track pose layout");
    std::memcpy(&native, &pose, sizeof(native));
    const int result = mm_preview_frame_actor_track_pose(&_impl->session, object, &native, EngineActorTimeline::Diagnostic);
    std::memcpy(&pose, &native, sizeof(pose));
    if (result == -1)
        throw std::bad_alloc();
    return result > 0;
}
bool Preview::SetObjectShape(int object, const PreviewObjectShape &shape, Error &error)
{
    MMPreviewActorShape native;
    static_assert(sizeof(native) == sizeof(shape), "Preview shape layout");
    std::memcpy(&native, &shape, sizeof(native));
    return CheckActorShapeEdit(mm_preview_frame_set_actor_shape(&_impl->session, object, &native,
                                                              actorDiagnostics.timeline), error);
}
bool Preview::CheckActorShapeEdit(int result, Error &error)
{
    error = {};
    switch (result)
    {
    case MM_PREVIEW_SHAPE_OK: return true;
    case -1:
        throw std::bad_alloc();
    case MM_PREVIEW_FRAME_SHAPE_NO_OBJECT:
        return Fail(error, ErrorCode::invalid_argument, "Select a scene object first.");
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
    MMPreviewFrameBounds native;
    if (!mm_preview_frame_actor_bounds(&_impl->session, object, &native))
        return Fail(error, ErrorCode::invalid_argument, "Select a scene object before reading its bounds.");
    bounds.valid = native.valid != 0;
    std::memcpy(bounds.corners, native.corners, sizeof(bounds.corners));
    bounds.colour = native.colour;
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
{
    actorDiagnostics.begin(nullptr);
    MMI32 selected;
    const int result = mm_preview_frame_pick(&_impl->session, &projection, authoredCamera, renderAtOutputResolution,
                                             width, height, x, y, &selected, &distance, nullptr,
                                             actorDiagnostics.healthy);
    object = selected;
    return CheckPickResult(result, error);
}

const MMPreviewFrameActorDiagnostics &Preview::ActorDiagnostics() { return actorDiagnostics; }
const MMPreviewSessionPresentationHost &Preview::PresentationDiagnostics() { return Internal::SessionPresentationHost(); }

bool Preview::CheckPickResult(int result, Error &error)
try
{
    error = {};
    switch (result)
    {
    case MM_PREVIEW_PICK_OK: return true;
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
const MMPreviewSession &Preview::NativeSession() const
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
    return CheckSceneSoundEdit(status, error);
}
bool Preview::CheckSceneSoundEdit(int status, Error &error)
{
    if (status < 0)
        throw std::bad_alloc();
    return status > 0 || Fail(error, ErrorCode::decode_failed, "Cannot read the edited scene sound events.");
}

bool Preview::SetSceneCaptionEdits(const MMMovieSceneArchiveJournal &captions, bool &changed, Error &error)
{
    const int status = mm_preview_session_scene_captions(&_impl->session, &captions);
    changed = status == 2;
    return CheckSceneCaptionEdit(status, error);
}
bool Preview::CheckSceneCaptionEdit(int status, Error &error)
{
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
    return ReportSoundCueFailure(_impl->session, status, sound, error);
}
bool Preview::ReportSoundCueFailure(const MMPreviewSession &session, int status, Id sound, Error &error)
{
    if (status == -1)
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to decode movie audio.");
    if (status == MM_PREVIEW_SOUND_NOT_READY)
        return Fail(error, ErrorCode::invalid_argument, "Select a scene before reading its sounds.");
    if (status == MM_PREVIEW_SOUND_MISSING)
        return Fail(error, ErrorCode::decode_failed, MissingFrameResource(session, "").c_str());
    return Fail(error, ErrorCode::decode_failed, ("Cannot decode sound " + Identity(sound) + ".").c_str());
}
bool Preview::Open(const std::string &archivePath, const std::string &resourcesPath, Error &error)
{
    return OpenPrepared(archivePath, resourcesPath, error, false, nullptr, nullptr);
}
bool Preview::OpenPrepared(const std::string &archivePath, const std::string &resourcesPath, Error &error,
                           bool preserveFraming, void *context, PrepareArchive prepare)
{
    return OpenCore({&archivePath, nullptr, context, prepare}, resourcesPath, error, preserveFraming);
}
bool Preview::OpenStaged(const std::string &archivePath, const std::string &resourcesPath, Error &error,
                         bool preserveFraming, void *context, PrepareArchive prepare, Preview &staging,
                         bool (*admit)(void *, Error &))
{
    if (&staging == this || !admit)
        return Fail(error, ErrorCode::invalid_argument, "A preview candidate needs its own staging preview.");
    const OpenStage stage{staging, context, admit};
    const OpenSource source{archivePath.empty() ? nullptr : &archivePath, nullptr, context, prepare};
    return OpenCore(source, resourcesPath, error, preserveFraming, &stage);
}
bool Preview::OpenEmpty(const std::string &resourcesPath, Error &error)
{
    return OpenCore({}, resourcesPath, error, false);
}
void Preview::ClearScene() { _impl->ClearAsset(); }
bool Preview::OpenCore(const OpenSource &source, const std::string &resourcesPath, Error &error,
                       bool preserveFraming, const OpenStage *stage)
{
    if (!_impl->owner)
        return Fail(error, ErrorCode::invalid_argument, "This preview is already staging an open.");
    Impl::SessionHost host = {this, &error, stage, &source};
    const auto services = host.Services();
    // C owns the slot during replacement. Adopt its session into the facade
    // that supplied the staged scene and any callback contexts.
    auto session = _impl->owner.release();
    const int result = source.path
        ? mm_preview_session_open_file(&session, source.path->data(), source.path->size(), resourcesPath.data(),
                                        resourcesPath.size(), preserveFraming, &services)
        : mm_preview_session_open(&session, source.archive ? source.archive->PreviewInput() : nullptr,
                                   resourcesPath.data(), resourcesPath.size(), source.archive != nullptr,
                                   preserveFraming, &services);
    if (result == MM_PREVIEW_SESSION_OK)
    {
        host.candidate->owner.reset(session);
        _impl = std::move(host.candidate);
    }
    else
        _impl->owner.reset(session);
    if (host.preparationThrew)
        std::rethrow_exception(host.exception);
    try
    {
        return host.Result(result);
    }
    catch (const std::bad_alloc &)
    {
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to open preview resources.");
    }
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
    return CheckSceneThumbnailResult(result, error);
}
catch (const std::bad_alloc &)
{
    image = {};
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory for the saved scene thumbnail.");
}
bool Preview::CheckSceneThumbnailResult(int status, Error &error)
{
    switch (status)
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
bool Preview::AddContent(std::int32_t sourceId, const std::string &path, Error &error, bool *added)
try
{
    Impl::SessionHost host = {this, &error};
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
    Internal::ClearDiagnostic();
    _impl->info = {};
    MMPreviewAdmission diagnostic{};
    const int result = mm_preview_frame_select_asset(&_impl->session, asset.type, asset.number, preserveFraming,
                                                     &diagnostic);
    _impl->PublishInfo(true);
    const auto titles = KauaiChunkTitleIO();
    const MMArchiveNameProfile names{&titles, mm_native_text_host(), sizeof(achar), 0};
    ActionListOutput actions{_impl->info.actions, {}};
    actions.Check(mm_preview_frame_asset_actions(&_impl->session, &names, &actions, ActionListOutput::Visit));
    if (result == MM_PREVIEW_ADMIT_EXTERNAL && diagnostic.seek_status == MM_PREVIEW_LIVE_OK)
        return Fail(error, ErrorCode::decode_failed, "Cannot create the selected object and its pose dependencies.");
    return CheckAssetAdmission(_impl->session, diagnostic, result, error);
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
    MMPreviewAdmission diagnostic{};
    const int result = mm_preview_frame_admit_document_scene(&_impl->session, scene, preserveFraming, &journal,
                                                              backgroundOverride, &PresentationDiagnostics(), &diagnostic);
    _impl->PublishInfo(true);
    return CheckAssetAdmission(_impl->session, diagnostic, result, error);
}
catch (const std::bad_alloc &)
{
    _impl->ClearAsset();
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to load preview asset.");
}

bool Preview::CheckCameraSelection(int status, Error &error)
{
    if (status == MM_PREVIEW_CAMERA_INVALID)
        return Fail(error, ErrorCode::invalid_argument, "Background camera is out of range.");
    if (status == MM_PREVIEW_CAMERA_MEMORY)
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to load the background camera.");
    return status == MM_PREVIEW_CAMERA_OK ||
           Fail(error, ErrorCode::decode_failed, "Cannot load the background camera and depth image.");
}

bool Preview::EditMovieActors(std::uint32_t scene, const std::uint32_t *actor, const MMMovieSceneJournal &journal,
                              bool replace, Error &error)
{
    int camera;
    const int status = mm_preview_frame_edit_movie_actors(&_impl->session, scene, actor, &journal, replace,
                                                        &actorDiagnostics, &camera);
    _impl->PublishInfo(true);
    return CheckActorReplay(_impl->session, status, camera, error);
}
bool Preview::CheckActorReplay(const MMPreviewSession &session, int status, int camera, Error &error)
{
    error = {};
    if (status > 0)
        return true;
    if (camera != MM_PREVIEW_CAMERA_OK)
        return CheckCameraSelection(camera, error);
    if (status == -1)
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to edit the actor.");
    return Fail(error, ErrorCode::decode_failed, MissingFrameResource(session, "Cannot apply the actor edit.").c_str());
}
bool Preview::ApplyMovieActorMembership(const MMMovieSceneJournal &journal, const MMMovieActorTrackJournal &tracks,
                                        int &target, bool &timingChanged, Error &error)
{
    error = {};
    MMI32 updated = target;
    const int status = mm_preview_frame_apply_actor_membership(&_impl->session, &journal, &tracks, &updated,
                                                              &actorDiagnostics);
    if (!CheckActorMembershipResult(_impl->session, status, error))
        return false;
    target = updated;
    timingChanged = status == 2;
    _impl->PublishInfo(true);
    return true;
}
bool Preview::CheckActorMembershipResult(const MMPreviewSession &session, int status, Error &error)
{
    if (status == -1)
        throw std::bad_alloc();
    return status > 0 || Fail(error, ErrorCode::decode_failed, MissingFrameResource(session, "Cannot load the scene's actors.").c_str());
}
bool Preview::SetPose(std::uint32_t action, std::uint32_t cel, Error &error)
{
    error = {};
    Internal::ClearDiagnostic();
    MMPreviewAdmission diagnostic{};
    const int result = mm_preview_frame_pose_asset(&_impl->session, action, cel);
    _impl->PublishInfo(true);
    return CheckAssetAdmission(_impl->session, diagnostic, result, error);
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
    int cleared;
    const int result = mm_preview_frame_set_definitions(&_impl->session, &input, &actorDiagnostics, &cleared);
    if (cleared)
        _impl->info = {};
    _impl->PublishInfo();
    if (result == MM_PREVIEW_LIVE_MEMORY)
        throw std::bad_alloc();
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
    return RenderView(view, image, error, &input);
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
    Internal::ClearDiagnostic();
    const int result = mm_preview_frame_apply_camera_edits(&_impl->session, &input);
    _impl->PublishInfo(true);
    return CheckCameraEditResult(_impl->session, result, error);
}
bool Preview::CheckCameraEditResult(const MMPreviewSession &session, int result, Error &error)
{
    if (result == MM_PREVIEW_LIVE_SCENE)
        return Fail(error, ErrorCode::invalid_argument, "Select a scene before editing its cameras.");
    if (result == MM_PREVIEW_LIVE_CAMERA_INDEX)
        return Fail(error, ErrorCode::invalid_argument, "The camera index is out of range.");
    if (result == MM_PREVIEW_LIVE_RANGE)
        return Fail(error, ErrorCode::invalid_argument, "The scene range must retain the original frames.");
    return FrameResult(session, result, error);
}
bool Preview::SetSceneRange(std::int32_t first, std::int32_t last, Error &error)
{
    error = {};
    const auto result = mm_preview_frame_stage_range(&_impl->session, first, last);
    _impl->PublishInfo();
    return CheckSceneRange(result, error);
}
bool Preview::CheckSceneRange(int result, Error &error)
{
    return result == MM_PREVIEW_LIVE_OK ||
        Fail(error, ErrorCode::invalid_argument, "The scene range must retain the original frames.");
}
bool Preview::SetFrame(std::int32_t frame, Error &error)
{
    error = {};
    Internal::ClearDiagnostic();
    const int result = mm_preview_frame_evaluate(&_impl->session, frame);
    _impl->PublishInfo(true);
    return CheckFrameEvaluation(_impl->session, result, error);
}
bool Preview::CheckFrameEvaluation(MMPreviewSession &session, int result, Error &error)
try
{
    return FrameResult(session, result, error);
}
catch (const std::bad_alloc &)
{
    session.live.status.ready = false;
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
    MMPreviewProjection native;
    const int result = mm_preview_frame_camera_projection(&_impl->session, camera, &native);
    projection = Impl::RenderHost::Projection(native);
    return CheckCameraProjection(result, error);
}
catch (const std::bad_alloc &)
{
    projection = {};
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to read camera guides.");
}
bool Preview::CheckCameraProjection(int status, Error &error)
{
    if (status == MM_PREVIEW_CAMERA_INVALID)
        return Fail(error, ErrorCode::invalid_argument, "Background camera is out of range.");
    if (status == MM_PREVIEW_CAMERA_MEMORY)
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to read camera guides.");
    return status == MM_PREVIEW_CAMERA_OK ||
           Fail(error, ErrorCode::decode_failed, "Cannot read the background camera projection.");
}
bool Preview::NextPlacementPoint(float point[3])
{
    return mm_preview_frame_next_placement(&_impl->session, point) != 0;
}
void Preview::ReusePlacementPoint()
{
    mm_preview_frame_reuse_placement(&_impl->session);
}
bool Preview::SetCamera(std::uint32_t camera, Error &error, bool temporary)
try
{
    error = {};
    Internal::ClearDiagnostic();
    const int result = mm_preview_frame_select_camera(&_impl->session, camera, temporary);
    _impl->PublishInfo();
    return CheckCameraSelection(result, error);
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to load the background camera.");
}
bool Preview::Render(const PreviewView &view, PreviewImage &image, Error &error)
{
    return RenderView(view, image, error);
}

bool Preview::CheckRenderResult(int result, bool background, Error &error)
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
bool Preview::RenderFrame(const MMPreviewView &view, MMPreviewOwnedFrame &frame, Error &error,
                          bool includeIndices, PreviewRasterizer *rasterizer)
{
    PreviewRasterHost host{rasterizer, &error, {}};
    auto callbacks = host.Services();
    callbacks.defer_presentation = 1;
    auto native = view;
    native.rasterizer = rasterizer != nullptr;
    const int result = mm_preview_frame_render_owned(&_impl->session, &native, &frame, includeIndices, &callbacks);
    return host.CheckResult(result, _impl->live.assets.background != nullptr);
}

bool Preview::Impl::ImageRender::Finish(int result, bool background)
try
{
    if (host.exception)
        std::rethrow_exception(host.exception);
    if (!CheckRenderResult(result, background, *host.error))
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
    *host.destination = std::move(out);
    return true;
}
catch (const std::bad_alloc &)
{
    return Fail(*host.error, ErrorCode::out_of_memory, "Insufficient memory for the preview image.");
}

bool Preview::RenderView(const PreviewView &view, PreviewImage &image, Error &error, const LightInput *lights)
{
    Impl::ImageRender render(view, image, error);
    MMPreviewFrameLights rig = {};
    if (lights)
    {
        rig = {lights->values, lights->count};
        render.options.lights = &rig;
    }
    const int result = mm_preview_frame_render(&_impl->session, &render.view, &render.options, &render.rendered,
                                               &render.output);
    return render.Finish(result, _impl->live.assets.background != nullptr);
}
} // namespace MM
