#ifndef MARCUS_SCENE_RENDER_SNAPSHOT_H
#define MARCUS_SCENE_RENDER_SNAPSHOT_H

#include "preview_mounts.h"

class MarcusContent;
struct MarcusSceneRenderSnapshot
{
    std::shared_ptr<const MarcusContent> content;
    std::shared_ptr<const MarcusMovieFile> movie;
    std::shared_ptr<MarcusMovieFile> request;
    MarcusPreviewMounts mounts;
    std::string base;
};

#endif
