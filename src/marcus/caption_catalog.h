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
    MARCUS_CAPTION_CATALOG_CANCELLED, MARCUS_CAPTION_CATALOG_STALE, MARCUS_CAPTION_CATALOG_SOURCE,
    MARCUS_CAPTION_CATALOG_FAILED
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
typedef struct MarcusCaptionSource
{
    const MMMovieSceneArchiveEdit *mounted;
    int authored;
} MarcusCaptionSource;

typedef struct MarcusCaptionArchiveHost
{
    void *context;
    /* A null file requests the authored movie. Empty means no stored
     * captions and null reports a failure. */
    const char *(*path)(void *, const void *file);
    /* Stage a copy of the supplied file or a fresh file if copy is null.
     * The host retains the candidate. Both paths are borrowed for the call. */
    const char *(*stage)(void *, const void *copy, void **file);
    const struct MMPrivateArchiveProfile *profile;
    const MMTextHost *encoding;
    void (*bad_string)(void *);
    MMU32 creator;
} MarcusCaptionArchiveHost;

/* Validate the edit, then update a private scene containing only captions.
 * Publish the staged file and scene only after the archive has been saved. */
int marcus_caption_catalog_save(const MarcusCaptionList *, int index, const MarcusCaptionOptions *,
                                const char *text, const MarcusCaptionSource *, const MarcusCaptionArchiveHost *,
                                MMU32 *draft_scene, void **draft_file, int *detail);

typedef struct MarcusCaptionLive
{
    const MarcusSceneRows *scenes;
    unsigned long document;
    MMI32 selected, retail_source;
    MarcusCaptionTarget *target;
    const MMMovieSceneArchiveJournal *archives;
    const MMMovieSceneDefinitions *added;
    struct MMMovieSourceIds *sources;
} MarcusCaptionLive;

struct MMPreviewSession;
struct MMCaptionFontHost;
typedef struct MarcusCaptionLiveHost
{
    void *context;
    int (*cancel_previews)(void *);
    MarcusCaptionArchiveHost files;
    MarcusSceneArchiveHost archive;
    struct MMCaptionScene *draft_scene;
    struct MMCaptionFontHost *fonts;
} MarcusCaptionLiveHost;

/* Publish an owned list from the selected scene's current archive. A newly
 * added scene has only defaults until its first edit. Failure leaves out null. */
int marcus_caption_live_catalog(const MarcusCaptionLive *, const struct MMPreviewSession *,
                                const MarcusCaptionLiveHost *, MarcusCaptionList **out, int *detail);
void marcus_caption_live_select(const MarcusCaptionLive *, struct MMCaptionScene *, const MarcusCaptionList *, int index);
int marcus_caption_live_draft(const MarcusCaptionLive *, const MarcusCaptionList *, int index,
                              const MarcusCaptionOptions *, const char *text, const MarcusCaptionLiveHost *,
                              int *layout_status, int *detail);
int marcus_caption_live_edit(const MarcusCaptionLive *, const MarcusCaptionList *, int index,
                             const MarcusCaptionOptions *, const char *text, const MarcusCaptionLiveHost *, int *detail);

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
