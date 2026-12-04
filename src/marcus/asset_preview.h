#ifndef MARCUS_ASSET_PREVIEW_H
#define MARCUS_ASSET_PREVIEW_H

#include "preview_commands.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusAssetPreview MarcusAssetPreview;
/* The resource path is borrowed while the renderer is open. Reply pixels are
 * borrowed until the next render or destruction. */
MarcusAssetPreview *marcus_asset_preview_create(const char *resources);
void marcus_asset_preview_destroy(MarcusAssetPreview *);
int marcus_asset_preview_open(MarcusAssetPreview *, const char *archive, int text);
int marcus_asset_preview_model(MarcusAssetPreview *, MMU32 template_chunk, const MarcusThumbnailView *, MarcusPreviewPacket *);
int marcus_asset_preview_render(MarcusAssetPreview *, const MarcusThumbnailView *, MarcusPreviewPacket *);
const char *marcus_asset_preview_error(const MarcusAssetPreview *);

#ifdef __cplusplus
}
#endif
#endif
