#ifndef MARCUS_FRAME_PREVIEW_SNAPSHOT_H
#define MARCUS_FRAME_PREVIEW_SNAPSHOT_H

#include "preview_mounts.h"

class MarcusContent;
struct MarcusFramePreviewSnapshot
{
    std::shared_ptr<const MarcusContent> content;
    std::shared_ptr<MarcusMovieFile> request;
    MarcusPreviewMounts mounts;
    std::string base;
};

#endif
