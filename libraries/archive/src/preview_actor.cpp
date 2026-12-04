/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "archive_input.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include "preview_actor.h"
#include "engine_actor_timeline.h"
#include "mm/preview_session.h"
#include "mm/preview_live.h"
#include "preview_actor_renderer.h"
#include "preview_draft_host.h"
#undef size
ASSERTNAME
using namespace ActorEvent;

namespace MM
{
namespace Internal
{
// Bind renderer services for one synchronous actor operation.
struct PreviewActorView::Host
{
    const PreviewActorView *actor;
    MMBRenderPreviewActor binding = actor->binding;

    static bool Result(int result)
    {
        if (result == -1)
            throw std::bad_alloc();
        return result > 0;
    }
    MMPreviewActorServices Services()
    {
        MMPreviewActorServices services;
        mm_brender_preview_actor_services(&binding, &services);
        return services;
    }
};

#include "preview_timeline_host.h"

bool PreviewActorView::Text(PreviewObjectText &out) const
{
    MMPreviewActorText descriptor;
    if (!mm_preview_actor_text(&core, &descriptor)) return false;
    if (!ArchiveTextUtf8(descriptor.name, out.text)) return false;
    out.shape = descriptor.shape;
    out.fontSource = descriptor.font_source;
    out.font = descriptor.font_number;
    return true;
}
bool PreviewActorView::SetTextMaterial(std::int32_t source, std::uint32_t number)
{
    Host host = {this};
    const auto services = host.Services();
    return host.Result(mm_preview_actor_set_material(&core, source, number, &services));
}
bool PreviewActorView::SetTextTemplate(std::int32_t source, std::uint32_t number)
{
    Host host = {this};
    const auto services = host.Services();
    return host.Result(mm_preview_actor_replace_template(&core, source, number, &services));
}

static MMPreviewCostumeEdits CostumeEdits(const std::vector<PreviewCostume> &values)
{
    return {&values, values.size(), [](const void *context, std::size_t i, MMPreviewCostumeChoice *out) {
        const auto &value = (*static_cast<const std::vector<PreviewCostume> *>(context))[i];
        *out = {value.bodySet, value.costume};
    }};
}

bool PreviewActorView::Costumes(std::vector<PreviewCostume> &out) const
{
    struct Host
    {
        std::vector<PreviewCostume> &out;
        std::exception_ptr exception;
    } host = {out, {}};
    out.clear();
    const auto catalog = mm_brender_preview_actor_costumes(binding.resources);
    const int result = mm_preview_actor_costumes(&core, &catalog, &host,
        [](void *context, const MMPreviewCostumeEntry *entry) -> int {
            auto &h = *static_cast<Host *>(context);
            try
            {
                h.out.push_back({entry->choice.set, entry->choice.id, entry->selected != 0, entry->accessory != 0});
                return 1;
            }
            catch (...)
            {
                h.exception = std::current_exception();
                return 0;
            }
        });
    if (host.exception)
        std::rethrow_exception(host.exception);
    return result != 0;
}
std::string PreviewActorView::ActionName(LegacyLong action) const
{
    if (action < 0 || action >= mm_preview_actor_action_count(&core))
        return "Action " + std::to_string(action);
    STZ name;
    const MMStringValue counted = {name, sizeof(achar)};
    std::string text;
    const auto readName = mm_template_owner_is_text(Ptmpl()) ? mm_brender_template_action_name :
        binding.resources->action_name;
    if (readName(Ptmpl(), action, &counted) && ArchiveTextUtf8(counted, text) && !text.empty())
        return text;
    return "Action " + std::to_string(action);
}
bool PreviewActorView::Actions(std::vector<PreviewAction> &out) const
{
    out.clear();
    if (!Ptmpl()) return false;
    for (LegacyLong i = 0; i < mm_preview_actor_action_count(&core); ++i)
        out.push_back({ActionName(i), static_cast<std::uint32_t>(ActionCelCount(i))});
    return true;
}
LegacyLong PreviewActorView::ActionCelCount(LegacyLong action) const
{
    return mm_preview_actor_action_cels(&core, action, binding.resources->renderer.cel_count);
}
int PreviewActorView::RenderAction(LegacyLong action, LegacyLong cel, float *clip, int *clipValid,
                               const MMPreviewIsolatedView &view)
{
    Host host = {this};
    const auto services = host.Services();
    return mm_preview_actor_action_render(&core, action, cel, ActionCelCount(action), clip, clipValid,
                                          &services, &view);
}
int PreviewActorView::RenderCostumes(const std::vector<PreviewCostume> &values, MMI32 set,
                                 const MMPreviewIsolatedView &view)
{
    Host host = {this};
    const auto services = host.Services();
    const auto catalog = mm_brender_preview_actor_costumes(binding.resources);
    const auto edits = CostumeEdits(values);
    return mm_preview_actor_costume_render(&core, set, &edits, &catalog, &services, &view);
}
struct PreviewActorView::DraftHost : PreviewActorView::Host
{
    const std::string &path;
    bool readSound, keepRoute = false;
    std::exception_ptr exception;

    DraftHost(PreviewActorView *actor, const std::string &path, bool readSound = false)
        : Host{actor}, path(path), readSound(readSound) {}

    template <class F> int Guard(F f)
    {
        try
        {
            return f();
        }
        catch (const std::bad_alloc &)
        {
            exception = std::current_exception();
            return -1;
        }
        catch (...)
        {
            exception = std::current_exception();
            return -2;
        }
    }
    bool Result(int result)
    {
        if (exception)
            std::rethrow_exception(exception);
        return Host::Result(result);
    }

    MMPreviewActorEditServices EditServices(const MMPreviewActorServices &playback)
    {
        MMPreviewActorEditServices s = {};
        s.context = this;
        s.playback = &playback;
        s.write = [](void *p, const MMActorTrack *track, int withRoute) -> int {
            auto &h = *static_cast<DraftHost *>(p);
            return h.Guard([&] {
                String nativePath;
                if (!PreviewDraftPath(h.path, nativePath))
                    return false;
                const auto profile = KauaiPrivateArchiveProfile();
                return mm_preview_store_actor_tracks(reinterpret_cast<const MMNativePathChar *>(nativePath.Psz()),
                                                     &profile, kctgSoc, track, withRoute || h.keepRoute) != 0;
            });
        };
        if (readSound)
            s.sound_graph = [](void *p, const MMTag *tag, MMMovieSessionGraph *out) -> int {
                auto &h = *static_cast<DraftHost *>(p);
                return mm_preview_session_resolve_graph(&h.actor->session, tag->sid, tag->type, tag->number, out);
            };
        mm_brender_preview_actor_edit_services(&s, binding.resources);
        return s;
    }
};

bool PreviewActorView::WriteCostumes(const std::vector<PreviewCostume> &values, const std::string &path, bool withRoute)
{
    DraftHost host(this, path);
    host.keepRoute = withRoute;
    const auto playback = host.Services();
    const auto services = host.EditServices(playback);
    const auto catalog = mm_brender_preview_actor_costumes(binding.resources);
    const auto edits = CostumeEdits(values);
    return host.Result(mm_preview_actor_write_costumes(&core, &edits, &catalog, &services));
}

bool PreviewActorView::WriteAnimation(const MMActorAnimation &edit, const std::string &path,
                                  int &lastActorFrame, int &lastEditedFrame)
{
    DraftHost host(this, path, true);
    const auto playback = host.Services();
    const auto services = host.EditServices(playback);
    MMActorAnimationRange range;
    if (!host.Result(mm_preview_actor_write_animation(&core, &edit, &range, &services)))
        return false;
    lastActorFrame = range.actor_last;
    lastEditedFrame = range.edited_last;
    return true;
}
int PreviewActorView::WriteReframed(MMI32 frame, const MMSceneReframeTransform &change, const std::string &path)
{
    DraftHost host(this, path);
    const auto playback = host.Services();
    const auto services = host.EditServices(playback);
    const int result = mm_preview_actor_write_reframed(&core, frame, &change, &services);
    if (host.exception)
        std::rethrow_exception(host.exception);
    return result;
}
bool PreviewActorView::SetEventTrack(std::int32_t source)
{
    Host host = {this};
    const auto services = host.Services();
    return host.Result(mm_brender_preview_actor_replace_events(&core, source, nullptr, &services));
}
bool PreviewActorView::ReadTimeline(LegacyLong first, LegacyLong last, PreviewAnimationTimeline &timeline) const
{
    TimelineHost host = {this, &timeline};
    auto services = host.Services();
    const auto track = Track();
    const int result = mm_preview_actor_timeline(&core, &track, first, last, &services);
    if (host.exception) std::rethrow_exception(host.exception);
    return result > 0;
}
bool PreviewActorView::Translate(const float delta[3], MMPreviewOrbit &orbit, MMI32 object)
{
    Host host = {this};
    auto services = host.Services();
    return host.Result(mm_preview_actor_translate(&core, delta, &orbit, object, &services));
}
bool PreviewActorView::SetOffset(const float offset[3], MMPreviewOrbit &orbit, MMI32 object)
{
    Host host = {this};
    auto services = host.Services();
    return host.Result(mm_preview_actor_apply_pose(&core, offset, nullptr, &orbit, object, nullptr, &services));
}
int PreviewActorView::SetShape(const PreviewObjectShape &value, MMPreviewOrbit &orbit, MMI32 object)
{
    MMPreviewActorShape shape;
    static_assert(sizeof(shape) == sizeof(value), "Preview shape layout");
    std::memcpy(&shape, &value, sizeof(shape));
    Host host = {this};
    auto services = host.Services();
    const auto result = mm_preview_actor_apply_pose(&core, nullptr, &shape, &orbit, object,
                                                    &binding.resources->body->geometry, &services);
    return host.Result(result) ? result : MM_PREVIEW_SHAPE_FAILED;
}
void PreviewActorView::Shape(PreviewObjectShape &value, float left[9], float right[9]) const
{
    MMPreviewActorShape shape;
    Host host = {this};
    auto services = host.Services();
    mm_preview_actor_shape(&core, &shape, left, right, &services);
    std::memcpy(&value, &shape, sizeof(shape));
}
bool PreviewActorView::TrackPose(PreviewTrackPose &pose) const
{
    MMPreviewTrackPose nativePose;
    static_assert(sizeof(nativePose) == sizeof(pose), "Preview track pose layout");
    std::memcpy(&nativePose, &pose, sizeof(nativePose));
    Host host = {this};
    const auto services = host.Services();
    const auto result = mm_preview_actor_track_pose(&core, &nativePose, &services);
    std::memcpy(&pose, &nativePose, sizeof(pose));
    return host.Result(result);
}
} // namespace Internal
} // namespace MM
