#ifndef MARCUS_GPU_RENDERER_H
#define MARCUS_GPU_RENDERER_H
#include "mm/preview_frame.h"
#include "mm/preview_rasterizer.h"
#include "player.h"
#include <exception>
#include <memory>
// Creates and validates a complete backend before the live renderer is replaced.
std::unique_ptr<MM::PreviewRasterizer> MarcusCreateGPURenderer(bool compute, MM::Error &error);
void MarcusConfigureGPURenderer(MM::PreviewRasterizer *renderer, const MarcusRenderOptions &options);

// Bind a Marcus GPU device to a single synchronous native frame request.
// A null device selects software rendering with the same diagnostics.
struct MarcusRasterHost
{
    MM::PreviewRasterizer *renderer;
    MM::Error &error;
    std::exception_ptr exception;

    MMPreviewFrameHost Services();
    bool CheckResult(int status, bool background) const;
};
#endif
