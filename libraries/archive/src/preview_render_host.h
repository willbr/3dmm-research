#ifndef MM_PREVIEW_RENDER_HOST_H
#define MM_PREVIEW_RENDER_HOST_H
// Marshal image buffers and the optional C++ rasterizer.
struct Preview::Impl::RenderHost
{
    PreviewRasterizer *rasterizer;
    Error *error;
    PreviewImage *destination;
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
    MMPreviewFrameHost Host()
    {
        MMPreviewFrameHost host = {};
        host.defer_presentation = 1;
        host.context = this;
        host.begin = [](void *v) {
            *static_cast<RenderHost *>(v)->error = {};
            Internal::ClearDiagnostic();
        };
        host.healthy = [](void *v) -> int {
            return !Internal::AssertionFailed() && !static_cast<RenderHost *>(v)->exception;
        };
        host.raster_begin = [](void *v, const MMPreviewProjection *p, const unsigned char *palette, int opaque,
                               MMU32 w, MMU32 height) -> int {
            auto &h = *static_cast<RenderHost *>(v);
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
            auto &h = *static_cast<RenderHost *>(v);
            if (h.exception)
                return;
            try
            {
                h.rasterizer->Triangle(*triangle);
            }
            catch (...)
            {
                h.exception = std::current_exception();
            }
        };
        host.raster_end = [](void *v, const MMPreviewBuffer *b) -> int {
            auto &h = *static_cast<RenderHost *>(v);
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
            auto &h = *static_cast<RenderHost *>(v);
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
        return host;
    }
    MMPreviewFrameOutput Output(const MMPreviewFrameHost &host, bool includeIndices)
    {
        MMPreviewFrameOutput output = {};
        output.host = &host;
        output.context = this;
        output.begin = [](void *v) { *static_cast<RenderHost *>(v)->destination = {}; };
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
        if (includeIndices)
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

struct Preview::Impl::ImageRender
{
    RenderHost host;
    MMPreviewView view;
    MMPreviewFrameHost callbacks;
    MMPreviewFrameOutput output;
    MMPreviewFrameOptions options;
    MMPreviewImage rendered = {};

    ImageRender(const PreviewView &request, PreviewImage &image, Error &error)
        : host{request.rasterizer, &error, &image}, view(CoreView(request)), callbacks(host.Host()),
          output(host.Output(callbacks, request.includePaletteIndices)),
          options{request.onlyObject, request.orbitBounds ? request.orbitBounds->corners : nullptr,
                  request.orbitBounds && request.orbitBounds->valid, -1, nullptr, 0, host.image.contentRect, nullptr}
    {
    }

    MMPreviewIsolatedFrame Isolated()
    {
        return {&view, &options, &rendered, &output, MM_PREVIEW_OK};
    }

    bool Finish(int status, bool background);
};

#endif
