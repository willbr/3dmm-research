#ifndef MARCUS_ANIMATION_REQUEST_H
#define MARCUS_ANIMATION_REQUEST_H

#include "actor_membership.h"
#include "actor_track_edit.h"
#include "mm/actor_animation.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Apply a borrowed request. NULL reports a rejected request through the player. */
int marcus_edit_animation(MarcusPlayer *, int object, const MMActorAnimation *);

struct MMPreviewSession;
struct MMPreviewObjectRows;

typedef struct MarcusAnimationEdit
{
    MarcusActorEditScene scene;
    struct MMPreviewSession *session;
    const struct MMPreviewObjectRows *objects;
    struct MMMovieSourceIds *sources;
    MMI32 retail_source;
} MarcusAnimationEdit;

typedef struct MarcusAnimationEditHost
{
    MarcusActorTrackHost track;
    int (*write)(void *, int object, const MMActorAnimation *, void **file, MMActorAnimationRange *);
} MarcusAnimationEditHost;

enum { MARCUS_ANIMATION_SELECTION = -1 };

int marcus_apply_animation_edit(const MarcusAnimationEdit *, int object, const MMActorAnimation *,
                                const MarcusAnimationEditHost *);

#ifdef __cplusplus
}
#endif
#endif
