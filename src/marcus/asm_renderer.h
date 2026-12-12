#ifndef MARCUS_ASM_RENDERER_H
#define MARCUS_ASM_RENDERER_H
#include "mm/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusASMRenderer MarcusASMRenderer;
struct MarcusSceneRenderSnapshot;
struct MMMovieActorPlacement;
struct MMPreviewView;
struct MMPreviewOwnedFrame;

typedef struct MarcusASMError
{
    const char *message;
    char *owned;
} MarcusASMError;

typedef struct MarcusASMFrame
{
    MMI32 scene, frame;
    const struct MMPreviewView *view;
    const struct MMMovieActorPlacement *placements;
    MMU32 placement_count;
    struct MarcusSceneRenderSnapshot *snapshot;
    int reset_orbit;
} MarcusASMFrame;

/* Null when the 32-bit worker is available, otherwise a static diagnostic. */
const char *marcus_asm_renderer_unavailable(void);
/* Retain the launch snapshot until a new snapshot is installed or the worker
 * exits. The resource path is borrowed only through launch. */
MarcusASMRenderer *marcus_asm_renderer_open(struct MarcusSceneRenderSnapshot *, const char *resources, MarcusASMError *);
void marcus_asm_renderer_close(MarcusASMRenderer *);
/* A successful geometry reply replaces output. Failure leaves it untouched.
 * Close and reopen the renderer after a failed exchange. Both operations
 * publish a diagnostic on failure. Release error->owned with free(). */
int marcus_asm_renderer_draw(MarcusASMRenderer *, const MarcusASMFrame *, struct MMPreviewOwnedFrame *output,
                            MarcusASMError *error);

#ifdef __cplusplus
}
#endif
#endif
