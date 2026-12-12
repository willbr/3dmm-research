#ifndef MARCUS_ASM_WIRE_H
#define MARCUS_ASM_WIRE_H

#include "mm/movie_scene_journal.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ASM7 records are exchanged between little-endian x86 and x64 processes. */
enum { MARCUS_ASM_MAGIC = 0x374d5341, MARCUS_ASM_SNAPSHOT_PATH_LIMIT = 128 * 1024,
       MARCUS_ASM_PLACEMENT_LIMIT = 100000, MARCUS_ASM_ERROR_LIMIT = 65536 };
enum
{
    MARCUS_ASM_AUTHORED = 1, MARCUS_ASM_OUTPUT_RESOLUTION = 2, MARCUS_ASM_FREE_CAMERA = 4,
    MARCUS_ASM_FRAME_CAMERA = 8, MARCUS_ASM_STABLE_ORBIT = 16, MARCUS_ASM_DEPTH = 32,
    MARCUS_ASM_FIT_DEPTH = 64, MARCUS_ASM_ORTHOGRAPHIC = 128, MARCUS_ASM_RESET_ORBIT = 256
};

typedef struct MarcusASMRequest
{
    MMU32 magic;
    MMI32 scene, frame;
    MMU32 width, height, flags;
    float yaw, pitch, zoom, roll, fov, near_clip, x, y, z;
    MMI32 orbit_object, display_mode, axis_view;
    MMU32 placement_count;
    MMU32 snapshot_bytes; /* Optional UTF-8 path following the placement rows. */
} MarcusASMRequest;

typedef struct MarcusASMCamera
{
    float x, y, z, yaw, pitch, move_speed, roll, vertical_fov;
} MarcusASMCamera;

typedef struct MarcusASMProjection
{
    unsigned char valid, reserved[3];
    float transform[12], vertical_fov, aspect, near_clip, far_clip, display_depth;
    unsigned char orthographic, reserved_ortho[3];
    float ortho_height;
} MarcusASMProjection;

typedef struct MarcusASMReply
{
    MMU32 magic, error_bytes, width, height, covered, depth;
    MarcusASMCamera camera;
    MarcusASMProjection projection, scene_camera;
} MarcusASMReply;

typedef struct MarcusASMOutput
{
    MarcusASMReply reply;
    const unsigned char *rgba;
    const float *depth;
    size_t rgba_bytes, depth_bytes;
} MarcusASMOutput;

typedef struct MarcusASMWorkerServices
{
    void *context;
    void (*begin)(void *);
    int (*snapshot)(void *, const char *path, MMI32 scene);
    int (*position)(void *, MMI32 scene, MMI32 frame, int reset_orbit);
    int (*placements)(void *, const MMMovieActorPlacement *, MMU32 count);
    int (*render)(void *, const MarcusASMRequest *, MarcusASMOutput *);
    const char *(*error)(void *, size_t *bytes);
} MarcusASMWorkerServices;

/* Streams are binary. Services borrow the packet for the current request and
 * keep image data valid through the reply. Callbacks must not unwind through C. */
int marcus_asm_worker_run(FILE *input, FILE *output, const MarcusASMWorkerServices *);

struct MMPreviewView;
struct MMPreviewProjection;
void marcus_asm_write_view(MarcusASMRequest *, MMI32 scene, MMI32 frame, const struct MMPreviewView *);
void marcus_asm_read_view(const MarcusASMRequest *, struct MMPreviewView *);
void marcus_asm_write_projection(MarcusASMProjection *, const struct MMPreviewProjection *);
void marcus_asm_read_projection(const MarcusASMProjection *, struct MMPreviewProjection *);

#ifdef __cplusplus
}
#endif
#endif
