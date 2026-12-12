#ifndef MARCUS_GPU_DEVICE_H
#define MARCUS_GPU_DEVICE_H

#include "mm/preview_frame.h"
#include "player.h"
#include "zb_capture.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct MarcusGPUDevice MarcusGPUDevice;

typedef struct MarcusGPUError
{
    int code;
    char message[512];
} MarcusGPUError;

enum { MARCUS_GPU_FAILURE = 1, MARCUS_GPU_UNSUPPORTED, MARCUS_GPU_GEOMETRY, MARCUS_GPU_MEMORY };

MarcusGPUDevice *marcus_gpu_create(int compute, MarcusGPUError *error);
void marcus_gpu_destroy(MarcusGPUDevice *gpu);
void marcus_gpu_configure(MarcusGPUDevice *gpu, const MarcusRenderOptions *options);
void marcus_gpu_frame(MarcusGPUDevice *gpu, const MMPreviewProjection *projection,
                      const unsigned char *palette, int opaque);
int marcus_gpu_begin(MarcusGPUDevice *gpu, MMU32 width, MMU32 height, MarcusGPUError *error);
void marcus_gpu_triangle(MarcusGPUDevice *gpu, const BrRasterTriangle *triangle);
int marcus_gpu_end(MarcusGPUDevice *gpu, const MMPreviewBuffer *buffer, MarcusGPUError *error);
const unsigned char *marcus_gpu_rgba(const MarcusGPUDevice *gpu);

/* Borrows one GPU device for a synchronous native frame. A null device
 * uses the software rasterizer with the same actor diagnostics. */
typedef struct MarcusRasterHost
{
    MarcusGPUDevice *gpu;
    MarcusGPUError error;
    int begun;
} MarcusRasterHost;

MMPreviewFrameHost marcus_raster_host(MarcusRasterHost *host, MarcusGPUDevice *gpu);

#ifdef __cplusplus
}
#endif
#endif
