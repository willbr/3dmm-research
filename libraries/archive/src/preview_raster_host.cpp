#include "mm/preview_raster_host.h"
#include "mm/preview_diagnostics.h"
#include "mm/preview_frame.h"
#include "mm/preview_rasterizer.h"
#include "mm/native_diagnostics.h"
#include <algorithm>

namespace MM
{
PreviewProjection PreviewRasterHost::Projection(const MMPreviewProjection &p)
{
    PreviewProjection out;
    out.valid = p.valid != 0;
    out.orthographic = p.orthographic != 0;
    std::copy(p.transform, p.transform + 12, out.transform);
    out.verticalFov = p.vertical_fov;
    out.aspect = p.aspect;
    out.nearClip = p.near_clip;
    out.farClip = p.far_clip;
    out.displayDepth = p.display_depth;
    out.orthoHeight = p.ortho_height;
    return out;
}

MMPreviewFrameHost PreviewRasterHost::Services()
{
    MMPreviewFrameHost host = {};
    host.context = this;
    host.begin = [](void *v) {
        *static_cast<PreviewRasterHost *>(v)->error = {};
        mm_native_diagnostics_clear_assertion();
    };
    host.healthy = [](void *v) -> int {
        return !mm_native_diagnostics_assertion() && !static_cast<PreviewRasterHost *>(v)->exception;
    };
    if (rasterizer)
    {
        host.raster_begin = [](void *v, const MMPreviewProjection *p, const unsigned char *palette, int opaque,
                               MMU32 w, MMU32 height) -> int {
            auto &h = *static_cast<PreviewRasterHost *>(v);
            try
            {
                h.rasterizer->Frame(Projection(*p), palette, opaque != 0);
                return h.rasterizer->Begin(w, height, *h.error);
            }
            catch (...)
            {
                h.exception = std::current_exception();
                return 0;
            }
        };
        host.triangle = [](void *v, const BrRasterTriangle *triangle) {
            auto &h = *static_cast<PreviewRasterHost *>(v);
            if (!h.exception)
                h.rasterizer->Triangle(*triangle);
        };
        host.raster_end = [](void *v, const MMPreviewBuffer *b) -> int {
            auto &h = *static_cast<PreviewRasterHost *>(v);
            try
            {
                return h.rasterizer->End(b->colour, b->colour_stride, b->depth, b->depth_stride, *h.error);
            }
            catch (...)
            {
                h.exception = std::current_exception();
                return 0;
            }
        };
        host.raster_rgba = [](void *v) -> const unsigned char * {
            auto &h = *static_cast<PreviewRasterHost *>(v);
            try
            {
                return h.rasterizer->RGBA();
            }
            catch (...)
            {
                h.exception = std::current_exception();
                return nullptr;
            }
        };
    }
    return host;
}

bool PreviewRasterHost::CheckResult(int status, bool background) const
try
{
    if (exception)
        std::rethrow_exception(exception);
    return PreviewDiagnostics::CheckRenderResult(status, background, *error);
}
catch (const std::bad_alloc &)
{
    return PreviewDiagnostics::CheckRenderResult(MM_PREVIEW_MEMORY, background, *error);
}
} // namespace MM
