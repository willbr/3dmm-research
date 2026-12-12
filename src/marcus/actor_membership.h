#ifndef MARCUS_ACTOR_MEMBERSHIP_H
#define MARCUS_ACTOR_MEMBERSHIP_H

#include "asset_catalog.h"
#include "mm/preview_live.h"
#include "mm/text_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMArchiveMovieIds;
struct MMMovieSourceIds;
struct MMMovieActorMembershipJournal;
struct MMMovieTextJournal;
struct MarcusMembershipJournalOwner;
struct MarcusTextJournalOwner;
struct MMPreviewSession;

typedef struct MarcusActorEditScene
{
    const MarcusScene *rows;
    size_t count;
    MMI32 selected, frame, first, last;
} MarcusActorEditScene;

/* Publication borrows completed journals for the duration of the call.
 * Callbacks return positive on success. */
typedef struct MarcusActorEditHost
{
    void *context;
    const struct MMMovieActorMembershipJournal *members;
    const struct MMMovieTextJournal *texts;
    int (*mount_retail)(void *);
    int (*publish)(void *, const MMPreviewLiveProp *, struct MarcusMembershipJournalOwner *,
        struct MarcusTextJournalOwner *, int *object);
} MarcusActorEditHost;

int marcus_actor_edit_scene(const MarcusActorEditScene *, MMU32 *number);
int marcus_actor_edit_publish(struct MMArchiveMovieIds *, const MMPreviewLiveProp *, struct MarcusMembershipJournalOwner *,
                              struct MarcusTextJournalOwner *, int *, const MarcusActorEditHost *);

typedef struct MarcusActorInsertRequest
{
    MarcusActorEditScene scene;
    struct MMArchiveMovieIds *ids;
    struct MMMovieSourceIds *sources;
    struct MMPreviewSession *session;
    const MMI32 *retail_source;
    MarcusAssetCatalog *catalogues;
    const char *content;
} MarcusActorInsertRequest;

typedef struct MarcusActorInsertHost
{
    MarcusActorEditHost edit;
    MarcusAssetCatalogAccess *catalogue;
    int (*next_point)(void *, float point[3]);
    void (*reuse_point)(void *);
} MarcusActorInsertHost;

enum
{
    MARCUS_ACTOR_INSERT_FAILED, MARCUS_ACTOR_INSERT_OK,
    MARCUS_ACTOR_INSERT_SCENE = -1, MARCUS_ACTOR_INSERT_ASSET = -2,
    MARCUS_ACTOR_INSERT_IDS = -3, MARCUS_ACTOR_INSERT_SOURCE = -4,
    MARCUS_ACTOR_INSERT_NO_POINT = -5, MARCUS_ACTOR_INSERT_POINT_RANGE = -6,
    MARCUS_ACTOR_INSERT_MEMORY = -7, MARCUS_ACTOR_INSERT_TEXT_NAME = -8,
    MARCUS_ACTOR_INSERT_TEXT_SHAPE = -9, MARCUS_ACTOR_INSERT_TEXT_TEMPLATE = -10,
    MARCUS_ACTOR_INSERT_TEXT_MATERIAL = -11
};

int marcus_actor_insert_template(const MarcusActorInsertRequest *, unsigned long chunk, int actor,
                                 int *object, const MarcusActorInsertHost *);
int marcus_actor_insert_text(const MarcusActorInsertRequest *, const MarcusText *, int *object,
                             const MarcusActorInsertHost *, int *name_status, int *draft_status);

#ifdef __cplusplus
}
#endif
#endif
