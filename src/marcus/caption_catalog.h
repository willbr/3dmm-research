#ifndef MARCUS_CAPTION_CATALOG_H
#define MARCUS_CAPTION_CATALOG_H

#include "player.h"
#include "live_document.h"
#include "mm/caption_edit.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusCaptionEntry
{
    MMU32 slot, chunk;
    MarcusCaptionOptions options;
    char *text;
} MarcusCaptionEntry;

struct MarcusCaptionList
{
    MarcusCaptionEntry *entries;
    char **font_names;
    int count, font_count;
    MarcusCaptionOptions defaults;
    unsigned long document;
    MMU32 scene;
    MMI32 first_frame, last_frame;
};

enum
{
    MARCUS_CAPTION_CATALOG_OK, MARCUS_CAPTION_CATALOG_ARCHIVE, MARCUS_CAPTION_CATALOG_BOX,
    MARCUS_CAPTION_CATALOG_EDIT, MARCUS_CAPTION_CATALOG_MEMORY, MARCUS_CAPTION_CATALOG_UTF8,
    MARCUS_CAPTION_CATALOG_TEXT_LIMIT, MARCUS_CAPTION_CATALOG_FONT_LIMIT,
    MARCUS_CAPTION_CATALOG_INPUT, MARCUS_CAPTION_CATALOG_NO_CHANGE, MARCUS_CAPTION_CATALOG_OPEN,
    MARCUS_CAPTION_CATALOG_SAVE, MARCUS_CAPTION_CATALOG_NO_SCENE, MARCUS_CAPTION_CATALOG_RANGE,
    MARCUS_CAPTION_CATALOG_CANCELLED
};

MarcusCaptionList *marcus_caption_catalog_create(unsigned long document, MMU32 scene, MMI32 first, MMI32 last,
                                                 MMI32 current);
const MarcusCaptionEntry *marcus_caption_catalog_entry(const MarcusCaptionList *, int index);

struct MarcusSceneRows;
struct MMCaptionPresentation;
int marcus_caption_catalog_current(const MarcusCaptionList *, unsigned long document, const struct MarcusSceneRows *,
                                    MMI32 selected);
int marcus_caption_catalog_hit(const MarcusCaptionList *, const struct MMCaptionPresentation *, MMI32 x, MMI32 y,
                               const MMU32 *hidden);

typedef struct MarcusCaptionTarget
{
    unsigned long document;
    MMI32 scene;
    MMU32 chunk;
    int kind;
} MarcusCaptionTarget;

/* Select an authored box, or publish the target of a prepared draft. A new
 * draft applies to the scene without hiding a box. Invalid selection clears
 * the target. The target copies the row identity and can outlive the list. */
void marcus_caption_target_set(MarcusCaptionTarget *, const MarcusCaptionList *, int index, unsigned long document,
                               const struct MarcusSceneRows *, MMI32 selected, int prepared_draft);
/* Return the authored box to hide and optionally report whether the target
 * is active. Chunk zero is a valid target. */
const MMU32 *marcus_caption_target_resolve(const MarcusCaptionTarget *, unsigned long document, MMI32 selected,
                                         int *editing);

struct MMCaptionScene;
typedef struct MarcusCaptionQuery
{
    const struct MMCaptionScene *captions;
    const struct MarcusSceneRows *scenes;
    const MarcusCaptionTarget *target;
    unsigned long document;
    MMI32 selected;
} MarcusCaptionQuery;

int marcus_caption_query_hit(const MarcusCaptionQuery *, const MarcusCaptionList *, MMI32 x, MMI32 y);
const char *marcus_caption_query_font(const MarcusCaptionQuery *, const MarcusCaptionList *, int index);
const MarcusCaptionStop *marcus_caption_query_positions(const struct MMCaptionScene *, int *count, int *scroll);

int marcus_caption_catalog_valid_edit(const MarcusCaptionList *, int index, const MarcusCaptionOptions *,
                                      const char *text, int allow_delete);

struct MMPrivateArchiveProfile;
typedef struct MarcusCaptionDraftHost
{
    const char *path;
    const struct MMPrivateArchiveProfile *profile;
    const MMTextHost *encoding;
    void (*bad_string)(void *);
} MarcusCaptionDraftHost;

/* Open the source for reading when drafting an existing caption. A new
 * caption needs only the host text format. Success transfers the record. */
int marcus_caption_catalog_draft(const MarcusCaptionList *, int index, const MarcusCaptionOptions *,
                                 const char *text, const MarcusCaptionDraftHost *, struct MMPreviewOwnedCaption *,
                                 int *detail);

typedef struct MarcusCaptionSaveHost
{
    void *context;
    struct MMPrivateArchive *(*open)(void *);
    const char *base;
    const struct MMPrivateArchiveProfile *profile;
    const MMU32 *prior_scene;
    const MMTextHost *encoding;
    MMU32 creator;
} MarcusCaptionSaveHost;

/* Validate the edit, then update a private scene containing only captions.
 * The host owns the draft file and publishes it only after this returns OK. */
int marcus_caption_catalog_save(const MarcusCaptionList *, int index, const MarcusCaptionOptions *,
                                const char *text, const MarcusCaptionSaveHost *, MMU32 *draft_scene, int *detail);

typedef struct MarcusCaptionLive
{
    const MarcusSceneRows *scenes;
    unsigned long document;
    MMI32 selected, retail_source;
    MarcusCaptionTarget *target;
    const MMMovieSceneArchiveJournal *archives;
    struct MMMovieSourceIds *sources;
} MarcusCaptionLive;

struct MMPreviewSession;
typedef struct MarcusCaptionReadHost
{
    void *context;
    int (*cancel_previews)(void *);
    /* A null draft requests the authored movie. The path is borrowed for the
     * call. An empty path has no stored captions. Null reports a failure. */
    const char *(*path)(void *, const void *draft);
    const struct MMPrivateArchiveProfile *profile;
    const MMTextHost *encoding;
} MarcusCaptionReadHost;

/* Publish an owned list from the selected scene's current archive. A newly
 * added scene has only defaults until its first edit. Failure leaves out null. */
int marcus_caption_live_catalog(const MarcusCaptionLive *, const MMMovieSceneDefinitions *,
                                const struct MMPreviewSession *, const MarcusCaptionReadHost *,
                                MarcusCaptionList **out, int *detail);

struct MMCaptionFontHost;
typedef struct MarcusCaptionLiveHost
{
    void *context;
    int (*cancel_previews)(void *);
    int (*prepare_draft)(void *, const MMMovieSceneArchiveEdit *, const MarcusCaptionList *, int index,
                         const MarcusCaptionOptions *, const char *text, struct MMPreviewOwnedCaption *);
    /* A successful write can leave the file null for an unchanged caption. */
    int (*write)(void *, const MMMovieSceneArchiveEdit *, const MarcusCaptionList *, int index,
                 const MarcusCaptionOptions *, const char *text, MMU32 *chunk, void **file);
    MarcusSceneArchiveHost archive;
    struct MMCaptionScene *draft_scene;
    struct MMCaptionFontHost *fonts;
} MarcusCaptionLiveHost;

enum
{
    MARCUS_CAPTION_LIVE_FAILED, MARCUS_CAPTION_LIVE_OK, MARCUS_CAPTION_LIVE_TARGET,
    MARCUS_CAPTION_LIVE_STALE, MARCUS_CAPTION_LIVE_SOURCE, MARCUS_CAPTION_LIVE_MEMORY
};

void marcus_caption_live_select(const MarcusCaptionLive *, struct MMCaptionScene *, const MarcusCaptionList *, int index);
int marcus_caption_live_draft(const MarcusCaptionLive *, const MarcusCaptionList *, int index,
                              const MarcusCaptionOptions *, const char *text, const MarcusCaptionLiveHost *, int *layout_status);
int marcus_caption_live_edit(const MarcusCaptionLive *, const MarcusCaptionList *, int index,
                             const MarcusCaptionOptions *, const char *text, const MarcusCaptionLiveHost *);

struct MMFileFontHost;
struct MMFontSources;
/* Borrow both catalogues during the load. Bundled spelling wins for valid
 * ASCII case-insensitive duplicates. Publish only a complete list. */
int marcus_caption_catalog_fonts(MarcusCaptionList *, const struct MMFileFontHost *, const struct MMFontSources *,
                                 const MMTextHost *, unsigned native_unit);

#ifdef __cplusplus
}
#endif
#endif
