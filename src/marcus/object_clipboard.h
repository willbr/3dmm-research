#ifndef MARCUS_OBJECT_CLIPBOARD_H
#define MARCUS_OBJECT_CLIPBOARD_H

#include "actor_membership.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MarcusFileLease;

typedef struct MarcusActorCopyRequest
{
    MarcusActorEditScene scene;
    const char *content_directory;
    const struct MarcusFileLease *archive;
    const struct MMMovieActorMembershipJournal *members;
    const struct MMMoviePoseJournal *poses;
    const struct MMMovieTextJournal *texts;
    const struct MMMovieActorTrackJournal *tracks;
} MarcusActorCopyRequest;

typedef struct MarcusActorPasteRequest
{
    MarcusActorEditScene scene;
    struct MMArchiveMovieIds *ids;
    struct MMMovieSourceIds *sources;
    /* Preparing the destination can mount retail and change its source ID. */
    const MMI32 *retail_source;
} MarcusActorPasteRequest;

typedef struct MarcusActorPasteHost
{
    MarcusActorEditHost edit;
    void *context;
    int (*cancel_previews)(void *);
} MarcusActorPasteHost;

enum
{
    MARCUS_ACTOR_CLIPBOARD_FAILED, MARCUS_ACTOR_CLIPBOARD_OK,
    MARCUS_ACTOR_CLIPBOARD_MEMORY = -1
};

/* The object reader reports success with a positive result. A failed copy
 * returns a borrowed diagnostic or null for a memory error. */
MarcusObjectClipboard *marcus_actor_clipboard_copy(const MarcusActorCopyRequest *, int object, void *context,
    int (*read_object)(void *, int, MarcusObject *), const char **diagnostic);

/* The clipboard remains reusable. The controller owns the staged file
 * through publication. On failure it can report a borrowed diagnostic. */
int marcus_actor_clipboard_paste(const MarcusActorPasteRequest *, const MarcusObjectClipboard *, int *object,
                                const MarcusActorPasteHost *, const char **diagnostic);

#ifdef __cplusplus
}
#endif
#endif
