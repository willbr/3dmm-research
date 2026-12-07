#ifndef MM_ENGINE_STUDIO_EASEL_H
#define MM_ENGINE_STUDIO_EASEL_H

#include "collections.h"
#include "tag.h"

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

typedef enum MMStudioEaselLaunch
{
    MM_STUDIO_EASEL_LAUNCH_NEW_TEXT,
    MM_STUDIO_EASEL_LAUNCH_ACTOR,
    MM_STUDIO_EASEL_LAUNCH_RECORDER,
    MM_STUDIO_EASEL_LAUNCH_LISTENER
} MMStudioEaselLaunch;

typedef enum MMStudioEaselLaunchEffect
{
    MM_STUDIO_EASEL_READ_SELECTION,
    MM_STUDIO_EASEL_BEGIN_BUSY,
    MM_STUDIO_EASEL_END_BUSY,
    MM_STUDIO_EASEL_OPEN_FONTS,
    MM_STUDIO_EASEL_CLOSE_FONTS,
    MM_STUDIO_EASEL_CACHE_FONT,
    MM_STUDIO_EASEL_OPEN_NEW_TEXT,
    MM_STUDIO_EASEL_OPEN_TEXT_ACTOR,
    MM_STUDIO_EASEL_OPEN_COSTUME,
    MM_STUDIO_EASEL_OPEN_RECORDER,
    MM_STUDIO_EASEL_OPEN_LISTENER
} MMStudioEaselLaunchEffect;

struct MMTemplateOwner;
typedef struct MMStudioEaselLaunchRequest
{
    void *actor;
    const struct MMTemplateOwner *actor_template;
    MMArray fonts;
    MMTag font;
    MMU32 font_thumbnail_type;
    MMI32 shape;
    int speech;
} MMStudioEaselLaunchRequest;

typedef struct MMStudioEaselLaunchServices
{
    void *context;
    /* OPEN_FONTS borrows MMBrowserThumbnailRow entries until CLOSE_FONTS.
     * CLOSE_FONTS also handles an empty or partially opened catalog. */
    int (*effect)(void *, MMStudioEaselLaunchEffect, MMStudioEaselLaunchRequest *);
} MMStudioEaselLaunchServices;

/* The argument selects speech (nonzero) or effects recording (zero). */
int mm_studio_easel_launch(MMStudioEaselLaunch, long argument, const MMStudioEaselLaunchServices *);

#ifdef __cplusplus
}
#endif

#endif
