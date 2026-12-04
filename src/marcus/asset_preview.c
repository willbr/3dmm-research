#include "asset_preview.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"
#include "mm/template_create.h"
#include <stdlib.h>

struct MarcusAssetPreview
{
    const char *resources, *error;
    MMPreviewSession *session;
    MMPreviewOwnedFrame frame;
};

MarcusAssetPreview *marcus_asset_preview_create(const char *resources)
{
    MarcusAssetPreview *preview = calloc(1, sizeof(*preview));
    if (preview)
    {
        preview->resources = resources;
        preview->error = "";
    }
    return preview;
}

void marcus_asset_preview_destroy(MarcusAssetPreview *preview)
{
    if (!preview)
        return;
    mm_preview_owned_frame_clear(&preview->frame);
    mm_preview_frame_file_close(preview->session);
    free(preview);
}

static int fail(MarcusAssetPreview *preview, const char *message)
{
    preview->error = message;
    return 0;
}

static int select_template(MarcusAssetPreview *preview, MMU32 number)
{
    if (mm_preview_frame_select_asset(preview->session, MM_TMPL, number, 0, NULL) == MM_PREVIEW_ADMIT_OK)
        return 1;
    return fail(preview, "Cannot load this template and its pose dependencies.");
}

int marcus_asset_preview_open(MarcusAssetPreview *preview, const char *archive, int text)
{
    preview->error = "";
    if (mm_preview_frame_file_replace(&preview->session, archive, preview->resources) != MM_PREVIEW_SESSION_OK)
        return fail(preview, "Cannot open the preview asset or its common resources.");
    if (!text)
        return 1;
    if (!select_template(preview, 0))
        return 0;
    if (mm_preview_frame_text_preview_material(preview->session) != 1)
        return fail(preview, "Cannot load the preview material.");
    return 1;
}

int marcus_asset_preview_render(MarcusAssetPreview *preview, const MarcusThumbnailView *camera, MarcusPreviewPacket *packet)
{
    const MMPreviewImage *image = &preview->frame.image;
    MMPreviewView view = {0};
    preview->error = "";
    view.width = camera->width;
    view.height = camera->height;
    view.yaw = camera->yaw;
    view.pitch = camera->pitch;
    view.zoom = camera->zoom;
    view.vertical_fov = 45;
    view.object = -1;
    if (!preview->session || mm_preview_frame_render_owned(preview->session, &view, &preview->frame, 0, NULL) != MM_PREVIEW_OK)
        return fail(preview, "Cannot render the preview asset.");
    packet->width = image->width;
    packet->height = image->height;
    packet->pitch = (size_t)image->width * 4;
    packet->rgba.data = image->rgba;
    packet->rgba.size = packet->pitch * image->height;
    return 1;
}

int marcus_asset_preview_model(MarcusAssetPreview *preview, MMU32 number, const MarcusThumbnailView *view,
                               MarcusPreviewPacket *packet)
{
    return select_template(preview, number) && marcus_asset_preview_render(preview, view, packet);
}

const char *marcus_asset_preview_error(const MarcusAssetPreview *preview) { return preview->error; }
