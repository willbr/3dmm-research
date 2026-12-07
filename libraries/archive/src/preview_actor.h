/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_PREVIEW_ACTOR_H
#define MM_PREVIEW_ACTOR_H
#include "mm/preview.h"
#include "soc_core.h"
#include "preview_actor_renderer.h"

namespace MM
{
namespace Internal
{
MMPreviewCostumeEdits CostumeEdits(const std::vector<PreviewCostume> &);
std::string PreviewActionName(const MMPreviewActor &, LegacyLong action);

// Borrow a C actor while marshaling preview queries and edit commands.
class PreviewActorView
{
    struct Host;
    MMPreviewActor &core;
    MMBRenderPreviewActor binding;

  public:
    PreviewActorView(MMPreviewActor &actor, const MMBRenderPreviewActor &renderer)
        : core(actor), binding(renderer)
    {
        binding.actor = &actor;
    }
    bool Text(PreviewObjectText &) const;
    bool Costumes(std::vector<PreviewCostume> &) const;
    bool Actions(std::vector<PreviewAction> &) const;
    LegacyLong ActionCelCount(LegacyLong action) const;
    bool SetEventTrack(std::int32_t source);
    bool SetTextMaterial(std::int32_t source, std::uint32_t number);
    bool SetTextTemplate(std::int32_t source, std::uint32_t number);
};
} // namespace Internal
} // namespace MM
#endif
