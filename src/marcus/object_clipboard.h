#ifndef MARCUS_OBJECT_CLIPBOARD_H
#define MARCUS_OBJECT_CLIPBOARD_H

#include "actor_membership.h"
#include "archive_file.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMMovieGeneratedSources;

typedef struct MarcusActorCopyRequest
{
    MarcusActorEditScene scene;
    const struct MMMovieActorMembershipJournal *members;
    const struct MMMoviePoseJournal *poses;
    const struct MMMovieTextJournal *texts;
    const struct MMMovieActorTrackJournal *tracks;
} MarcusActorCopyRequest;

typedef struct MarcusActorCopyHost
{
    void *context;
    int (*object)(void *, int index, MarcusObject *);
    int (*archive)(void *, const MarcusArchiveActorCopy *);
} MarcusActorCopyHost;

typedef struct MarcusActorPasteRequest
{
    MarcusActorEditScene scene;
    struct MMArchiveMovieIds *ids;
    struct MMMovieSourceIds *sources;
    /* Preparing the destination can mount retail and change its source ID. */
    const MMI32 *retail_source;
} MarcusActorPasteRequest;

typedef struct MarcusActorPasteArchive
{
    const char *track, *candidate;
    struct MMMovieGeneratedSources *generated;
    MMPrivateArchiveProfile profile;
    const struct MMTextHost *text;
    MMU32 creator;
} MarcusActorPasteArchive;

typedef struct MarcusActorPasteHost
{
    MarcusActorEditHost edit;
    void *context;
    int (*cancel_previews)(void *);
    int (*archive)(void *, MarcusActorPasteArchive *);
} MarcusActorPasteHost;

enum
{
    MARCUS_ACTOR_CLIPBOARD_FAILED, MARCUS_ACTOR_CLIPBOARD_OK,
    MARCUS_ACTOR_CLIPBOARD_SELECTION = -1, MARCUS_ACTOR_CLIPBOARD_DESTINATION = -2,
    MARCUS_ACTOR_CLIPBOARD_IDS = -3, MARCUS_ACTOR_CLIPBOARD_SOURCES = -4,
    MARCUS_ACTOR_CLIPBOARD_MEMORY = -5, MARCUS_ACTOR_CLIPBOARD_ARCHIVE = -6
};

/* Callbacks are synchronous, report success with a positive result, and do
 * not unwind through this code. The host owns drafts and temporary leases. */
int marcus_actor_clipboard_copy(const MarcusActorCopyRequest *, int object, const MarcusActorCopyHost *);
int marcus_actor_clipboard_paste(const MarcusActorPasteRequest *, const MarcusArchiveClipboard *, int *object,
                                const MarcusActorPasteHost *, MarcusClipboardError *);

#ifdef __cplusplus
}
#endif
#endif
