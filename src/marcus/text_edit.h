#ifndef MARCUS_TEXT_EDIT_H
#define MARCUS_TEXT_EDIT_H

#include "actor_membership.h"
#include "mm/material_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMMovieTextDescription;
struct MMPreviewObjectRows;

typedef struct MarcusTextReadHost
{
    void *context;
    int (*describe)(void *, int object, struct MMMovieTextDescription *);
    int (*appearance)(void *, int object, const MMTag *preset, MMMaterialAppearance *);
    int (*mount_retail)(void *);
} MarcusTextReadHost;

int marcus_read_live_text(int object, MMI32 retail_source, MarcusText *, const MarcusTextReadHost *);
int marcus_read_text_preset(unsigned long chunk, const MMI32 *retail_source, MarcusTextMaterial *,
                            const MarcusTextReadHost *);

typedef struct MarcusTextEdit
{
    MarcusActorEditScene scene;
    const struct MMPreviewObjectRows *objects;
    const struct MMMovieTextJournal *texts;
    struct MMMovieSourceIds *sources;
    const MMI32 *retail_source;
    MarcusAssetCatalog *fonts;
    const char *content;
} MarcusTextEdit;

typedef struct MarcusTextEditHost
{
    void *context;
    MarcusTextReadHost read;
    MarcusAssetCatalogAccess *catalogue;
    int (*cancel_previews)(void *);
    const struct MarcusTextTemplateFiles *files;
    int (*write_material)(void *, int object, const char *path, const MMMaterialAppearance *, const MMTag *);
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

const MMMaterialAppearance *marcus_text_request_appearance(const MarcusTextMaterial *, MMI32 retail,
                                                            MMMaterialAppearance *, MMTag *preset);
/* Synchronous effects borrow the edit. The host owns the private archive
 * lease and journal until publication. */
int marcus_replace_live_text(const MarcusTextEdit *, int object, const MarcusText *,
                             const MarcusTextEditHost *, int *name_status);

typedef struct MarcusTextPreviewHost
{
    void *context;
    int (*mount_retail)(void *);
    const struct MarcusTextTemplateFiles *files;
    int (*finish)(void *, int object, const char *path, const MMTag *font, const MMMaterialAppearance *, const MMTag *);
} MarcusTextPreviewHost;

/* Complete the isolated template before the caller leases it to the worker. */
int marcus_prepare_text_preview(int object, const MarcusText *, const MMI32 *retail_source,
                                const MarcusTextPreviewHost *, int *name_status);

#ifdef __cplusplus
}
#endif
#endif
