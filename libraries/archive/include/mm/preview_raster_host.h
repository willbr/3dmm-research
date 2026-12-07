#ifndef MM_PREVIEW_RASTER_HOST_H
#define MM_PREVIEW_RASTER_HOST_H

#include <exception>

struct MMPreviewFrameHost;
struct MMPreviewProjection;

namespace MM
{
struct Error;
struct PreviewProjection;
class PreviewRasterizer;

// Adapt an optional C++ rasterizer and legacy diagnostics to the C frame API.
// Keep this context alive through rendering and check the result before use.
struct PreviewRasterHost
{
    PreviewRasterizer *rasterizer;
    Error *error;
    std::exception_ptr exception;

    MMPreviewFrameHost Services();
    bool CheckResult(int status, bool background) const;
    static PreviewProjection Projection(const MMPreviewProjection &);
};
} // namespace MM
#endif
