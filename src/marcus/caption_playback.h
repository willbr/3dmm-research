#ifndef MARCUS_CAPTION_PLAYBACK_H
#define MARCUS_CAPTION_PLAYBACK_H

#include "mm/types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMCaptionFontHost;
struct MMCaptionScene;
struct MMPreviewImage;
struct MMPreviewOwnedCaption;
struct MMPreviewSession;

/* Return the underlying caption layout or raster status. */
int marcus_caption_install_draft(struct MMCaptionScene *, struct MMPreviewOwnedCaption *, struct MMCaptionFontHost *);
int marcus_caption_paint_frame(struct MMPreviewSession *, struct MMPreviewImage *, int authored,
                               const MMU32 *hidden, int editing, struct MMCaptionFontHost *);
const char *marcus_caption_playback_error(int status);

#ifdef __cplusplus
}
#endif
#endif
