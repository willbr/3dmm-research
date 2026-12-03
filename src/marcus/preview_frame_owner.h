#ifndef MARCUS_PREVIEW_FRAME_OWNER_H
#define MARCUS_PREVIEW_FRAME_OWNER_H

#include "mm/preview_frame.h"

struct MarcusPreviewFrame : MMPreviewOwnedFrame
{
    MarcusPreviewFrame() : MMPreviewOwnedFrame{} {}
    ~MarcusPreviewFrame() { mm_preview_owned_frame_clear(this); }
    MarcusPreviewFrame(const MarcusPreviewFrame &) = delete;
    MarcusPreviewFrame &operator=(const MarcusPreviewFrame &) = delete;
};

#endif
