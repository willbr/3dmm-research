#ifndef MM_PREVIEW_RENDER_HOST_H
#define MM_PREVIEW_RENDER_HOST_H
// Marshal image buffers and the optional C++ rasterizer.
struct Preview::Impl::RenderHost
{
    const PreviewView *view;
    PreviewImage *destination;
    Error *error;
    PreviewImage image;
    std::exception_ptr exception;
    static PreviewProjection Projection(const MMPreviewProjection &p)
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
    MMPreviewFrameOutput Output()
    {
        MMPreviewFrameOutput output = {};
        output.context = this;
        output.begin = [](void *v) {
            auto &h = *static_cast<RenderHost *>(v);
            *h.destination = {};
            *h.error = {};
            Internal::ClearDiagnostic();
        };
        output.healthy = [](void *v) -> int {
            return !Internal::AssertionFailed() && !static_cast<RenderHost *>(v)->exception;
        };
        output.raster_begin = [](void *v, const MMPreviewProjection *p, const unsigned char *palette, int opaque,
                                 MMU32 w, MMU32 height) -> int {
            auto &h = *static_cast<RenderHost *>(v);
            try
            {
                h.view->rasterizer->Frame(Projection(*p), palette, opaque != 0);
                return h.view->rasterizer->Begin(w, height, *h.error);
            }
            catch (...)
            {
                h.exception = std::current_exception();
                return 0;
            }
        };
        output.triangle = [](void *v, const BrRasterTriangle *triangle) {
            auto &h = *static_cast<RenderHost *>(v);
            if (h.exception)
                return;
            try
            {
                h.view->rasterizer->Triangle(*triangle);
            }
            catch (...)
            {
                h.exception = std::current_exception();
            }
        };
        output.raster_end = [](void *v, const MMPreviewBuffer *b) -> int {
            auto &h = *static_cast<RenderHost *>(v);
            try
            {
                return h.view->rasterizer->End(b->colour, b->colour_stride, b->depth, b->depth_stride, *h.error);
            }
            catch (...)
            {
                h.exception = std::current_exception();
                return 0;
            }
        };
        output.raster_rgba = [](void *v) -> const unsigned char * {
            auto &h = *static_cast<RenderHost *>(v);
            try
            {
                return h.view->rasterizer->RGBA();
            }
            catch (...)
            {
                h.exception = std::current_exception();
                return nullptr;
            }
        };
        output.pixels = [](void *v, MMU32 w, MMU32 height, int depth, unsigned char **rgba,
                      float **distances) -> int {
            auto &h = *static_cast<RenderHost *>(v);
            try
            {
                h.image.rgba.resize(std::size_t(w) * height * 4);
                if (depth)
                    h.image.depth.assign(std::size_t(w) * height, std::numeric_limits<float>::infinity());
                *rgba = h.image.rgba.data();
                *distances = h.image.depth.data();
                return 1;
            }
            catch (...)
            {
                h.exception = std::current_exception();
                return 0;
            }
        };
        if (view->includePaletteIndices)
            output.indices = [](void *v, MMU32 w, MMU32 height) -> unsigned char * {
                auto &indices = static_cast<RenderHost *>(v)->image.paletteIndices;
                try
                {
                    indices.resize(std::size_t(w) * height);
                    return indices.data();
                }
                catch (const std::bad_alloc &)
                {
                    return nullptr;
                }
            };
        return output;
    }
};

#endif
