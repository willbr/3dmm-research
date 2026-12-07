#ifndef MM_PREVIEW_RASTERIZER_H
#define MM_PREVIEW_RASTERIZER_H
#include "archive_types.h"
struct BrRasterTriangle;
namespace MM
{
struct PreviewProjection
{
    bool valid = false;
    float transform[12] = {}; // Camera-to-world: right, up, backward, position rows.
    float verticalFov = 0, aspect = 0, nearClip = 0, farClip = 0;
    float displayDepth = 0; // Camera marker length, independent of the clip distances above.
    bool orthographic = false;
    float orthoHeight = 0;
};
// Optional rasterization service. BRender still evaluates, lights and clips
// geometry. Buffers contain indexed colour and unsigned 16-bit projected depth.
// Use on the Preview's owning thread. Triangle must not throw across C frames.
class PreviewRasterizer
{
  public:
    virtual ~PreviewRasterizer() = default;
    virtual void Frame(const PreviewProjection &, const unsigned char *, bool) {}
    virtual const unsigned char *RGBA() const { return nullptr; }
    virtual bool Begin(unsigned width, unsigned height, Error &error) = 0;
    virtual void Triangle(const BrRasterTriangle &triangle) noexcept = 0;
    virtual bool End(unsigned char *colour, int colourStride, unsigned char *depth, int depthStride, Error &error) = 0;
};
} // namespace MM
#endif
