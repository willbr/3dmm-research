#ifndef MARCUS_COSTUME_EDIT_H
#define MARCUS_COSTUME_EDIT_H

#include "actor_membership.h"
#include "actor_track_edit.h"
#include "mm/preview_actor.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewObjectRows;
struct MMPreviewSession;

typedef struct MarcusCostumeEdit
{
    MarcusActorEditScene scene;
    struct MMPreviewSession *session;
    const struct MMPreviewObjectRows *objects;
    struct MMMovieSourceIds *sources;
    MMI32 retail_source;
} MarcusCostumeEdit;

enum
{
    MARCUS_COSTUME_SELECTION = -1, MARCUS_COSTUME_CATALOGUE = -2, MARCUS_COSTUME_CHOICE = -3,
    MARCUS_COSTUME_ROW = -6
};

/* Counts and optionally reads one row. Each call validates the whole catalogue. */
int marcus_costume_catalogue(const struct MMPreviewSession *, int object, int row, MarcusCostume *);
int marcus_costume_choice_view(const MarcusCostume *, int count, MMPreviewCostumeEdits *);
/* Callbacks are synchronous. The controller retains the working file and
 * draft journal through publication. */
int marcus_apply_costume_edit(const MarcusCostumeEdit *, int object, const MarcusCostume *, int count,
                              const MarcusActorTrackHost *, int *write_status);

#ifdef __cplusplus
}
#endif
#endif
