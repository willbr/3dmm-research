#ifndef MM_ENGINE_STUDIO_EASEL_H
#define MM_ENGINE_STUDIO_EASEL_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStudioEaselEffect
{
    MM_STUDIO_EASEL_PREPARE_GRAPHICS,
    MM_STUDIO_EASEL_ALLOCATE,
    MM_STUDIO_EASEL_INITIALIZE,
    MM_STUDIO_EASEL_VISIBLE,
    MM_STUDIO_EASEL_BIND_GRAPHICS,
    MM_STUDIO_EASEL_ENTER_INITIAL_STATE,
    MM_STUDIO_EASEL_DISABLE_ACCELERATORS,
    MM_STUDIO_EASEL_PAUSE_ACTION,
    MM_STUDIO_EASEL_ENABLE_ACCELERATORS,
    MM_STUDIO_EASEL_RESUME_ACTION,
    MM_STUDIO_EASEL_ACCEPT,
    MM_STUDIO_EASEL_RELEASE
} MMStudioEaselEffect;

typedef struct MMStudioEaselServices
{
    void *context;
    /* Positive on success, zero on refusal, negative on a host error.
     * ACCEPT reports whether the draft should close. RELEASE can destroy the easel. */
    int (*effect)(void *context, MMStudioEaselEffect effect);
} MMStudioEaselServices;

typedef struct MMStudioEaselActivation
{
    int accelerators_disabled;
    int action_paused;
} MMStudioEaselActivation;

int mm_studio_easel_open(const MMStudioEaselServices *services);
int mm_studio_easel_initialize(MMStudioEaselActivation *activation, const MMStudioEaselServices *services);
int mm_studio_easel_dispose(MMStudioEaselActivation *activation, const MMStudioEaselServices *services);
int mm_studio_easel_dismiss(int accept, const MMStudioEaselServices *services);

#ifdef __cplusplus
}
#endif

#endif
