#ifndef MARCUS_TEXT_EDIT_H
#define MARCUS_TEXT_EDIT_H

#include "actor_membership.h"
#include "mm/material_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MarcusEventFiles;
struct MMMovieTextDescription;
struct MMPreviewSession;
struct MMPreviewObjectRows;

typedef struct MarcusTextMount
{
    void *context;
    int (*mount_retail)(void *);
} MarcusTextMount;

typedef struct MarcusTextStatus
{
    int name, description, draft;
} MarcusTextStatus;

int marcus_read_live_text(struct MMPreviewSession *, int object, MMI32 retail_source, MarcusText *, MarcusTextStatus *);
int marcus_read_text_preset(struct MMPreviewSession *, unsigned long chunk, const MMI32 *retail_source,
                            MarcusTextMaterial *, const MarcusTextMount *, MarcusTextStatus *);
/* Publish the counted description as a complete UTF-8 prefix. */
void marcus_publish_text_description(const struct MMMovieTextDescription *, MMI32 retail_source, MarcusText *);

typedef struct MarcusTextEdit
{
    MarcusActorEditScene scene;
    const struct MMPreviewObjectRows *objects;
    const struct MMMovieTextJournal *texts;
    struct MMPreviewSession *session;
    struct MMMovieSourceIds *sources;
    const MMI32 *retail_source;
    MarcusAssetCatalog *fonts;
    const char *content;
} MarcusTextEdit;

typedef struct MarcusTextEditHost
{
    void *context;
    MarcusTextMount mount;
    MarcusAssetCatalogAccess *catalogue;
    int (*cancel_previews)(void *);
    const struct MarcusEventFiles *files;
    struct MMMovieTextJournal *(*begin)(void *);
    int (*publish)(void *, MMU32 actor);
} MarcusTextEditHost;

enum
{
    MARCUS_TEXT_EDIT_FAILED, MARCUS_TEXT_EDIT_OK, MARCUS_TEXT_EDIT_NAME = -1,
    MARCUS_TEXT_EDIT_SHAPE = -2, MARCUS_TEXT_EDIT_FONT_SOURCE = -3, MARCUS_TEXT_EDIT_FONT = -4,
    MARCUS_TEXT_EDIT_MATERIAL = -5, MARCUS_TEXT_EDIT_SOURCE = -6, MARCUS_TEXT_EDIT_MEMORY = -7,
    MARCUS_TEXT_EDIT_TEMPLATE = -8
};

const char *marcus_text_edit_error(int status, int name_status);
const MMMaterialAppearance *marcus_text_request_appearance(const MarcusTextMaterial *, MMI32 retail,
                                                            MMMaterialAppearance *, MMTag *preset);
int marcus_store_text_material(struct MMPreviewSession *, const struct MarcusEventFiles *, const char *path,
                                int object, const MMMaterialAppearance *, const MMTag *preset);
/* Synchronous effects borrow the edit. The host owns the private archive
 * lease and journal until publication. */
int marcus_replace_live_text(const MarcusTextEdit *, int object, const MarcusText *,
                             const MarcusTextEditHost *, MarcusTextStatus *);

/* Complete the isolated template before the caller leases it to the worker. */
int marcus_prepare_text_preview(struct MMPreviewSession *, int object, const MarcusText *, const MMI32 *retail_source,
                                const MarcusTextMount *, const struct MarcusEventFiles *, MarcusTextStatus *);

#ifdef __cplusplus
}
#endif
#endif
