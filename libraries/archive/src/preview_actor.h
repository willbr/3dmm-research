/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_PREVIEW_ACTOR_H
#define MM_PREVIEW_ACTOR_H
#include "mm/preview.h"
#include "soc_core.h"
#include "preview_actor_renderer.h"

struct MMPreviewSession;

namespace MM
{
namespace Internal
{
MMPreviewCostumeEdits CostumeEdits(const std::vector<PreviewCostume> &);

// Borrow a C actor while marshaling preview queries and edit commands.
class PreviewActorView
{
    struct Host;
    struct TimelineHost;
    struct DraftHost;
    MMPreviewActor &core;
    MMBRenderPreviewActor binding;
    MMPreviewSession &session;
    MMActorTrack Track() const { return mm_preview_actor_track(&core); }
    PTemplate Ptmpl() const { return static_cast<PTemplate>(core.tmpl); }
    std::string ActionName(LegacyLong action) const;

  public:
    PreviewActorView(MMPreviewActor &actor, const MMBRenderPreviewActor &renderer, MMPreviewSession &owner)
        : core(actor), binding(renderer), session(owner)
    {
        binding.actor = &actor;
    }
    PBody Pbody() const { return static_cast<PBody>(core.body); }
    bool Translate(const float delta[3], MMPreviewOrbit &, MMI32 object);
    bool SetOffset(const float offset[3], MMPreviewOrbit &, MMI32 object);
    int SetShape(const PreviewObjectShape &, MMPreviewOrbit &, MMI32 object);
    void Shape(PreviewObjectShape &, float left[9], float right[9]) const;
    bool TrackPose(PreviewTrackPose &) const;
    bool Text(PreviewObjectText &) const;
    bool Costumes(std::vector<PreviewCostume> &) const;
    bool Actions(std::vector<PreviewAction> &) const;
    LegacyLong ActionCelCount(LegacyLong action) const;
    int RenderAction(LegacyLong action, LegacyLong cel, float *clip, int *clipValid, const MMPreviewIsolatedView &);
    int RenderCostumes(const MMPreviewCostumeEdits &, MMI32 set, const MMPreviewIsolatedView &);
    bool WriteAnimation(const MMActorAnimation &, const std::string &path, int &lastActorFrame,
                        int &lastEditedFrame);
    int WriteReframed(MMI32 frame, const MMSceneReframeTransform &, const std::string &path);
    bool WriteCostumes(const MMPreviewCostumeEdits &, const std::string &path, bool withRoute);
    bool SetEventTrack(std::int32_t source);
    bool SetTextMaterial(std::int32_t source, std::uint32_t number);
    bool SetTextTemplate(std::int32_t source, std::uint32_t number);
    bool ReadTimeline(LegacyLong first, LegacyLong last, PreviewAnimationTimeline &timeline) const;
    bool Visible() const
    {
        return core.state.onStage != 0;
    }
};
} // namespace Internal
} // namespace MM
#endif
