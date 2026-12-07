#ifndef MM_PREVIEW_RENDER_HOST_H
#define MM_PREVIEW_RENDER_HOST_H
// Marshal image buffers for legacy C++ Preview callers.
struct Preview::Impl::RenderHost : PreviewRasterHost
{
    PreviewImage *destination;
    PreviewImage image;

    RenderHost(PreviewRasterizer *rasterizer, Error &error, PreviewImage &destination)
        : PreviewRasterHost{rasterizer, &error, {}}, destination(&destination)
    {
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
        : host(request.rasterizer, error, image), view(CoreView(request)), callbacks(host.Services()),
          output(host.Output(callbacks, request.includePaletteIndices)),
          options{request.onlyObject, request.orbitBounds ? request.orbitBounds->corners : nullptr,
                  request.orbitBounds && request.orbitBounds->valid, -1, nullptr, 0, host.image.contentRect, nullptr}
    {
        callbacks.defer_presentation = 1;
    }

    MMPreviewIsolatedFrame Isolated()
    {
        return {&view, &options, &rendered, &output, MM_PREVIEW_OK};
    }

    bool Finish(int status, bool background);
};

#endif
