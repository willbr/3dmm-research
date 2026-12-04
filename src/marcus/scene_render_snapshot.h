#ifndef MARCUS_SCENE_RENDER_SNAPSHOT_H
#define MARCUS_SCENE_RENDER_SNAPSHOT_H

#include "preview_mounts.h"

class MarcusContent;
struct MarcusPlayer;
struct MarcusSceneRenderSnapshot
{
    std::shared_ptr<const MarcusContent> content;
    std::shared_ptr<const MarcusMovieFile> movie;
    std::shared_ptr<MarcusMovieFile> request;
    MarcusPreviewMounts mounts;
    std::string base;
};

bool MarcusOpenSceneSnapshotBase(MarcusPlayer *, const char *base, const char *resources, const char *fonts);
bool MarcusApplySceneSnapshot(MarcusPlayer *, const char *request, MMI32 scene = -1);

#endif
