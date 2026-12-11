#ifndef MARCUS_MEDIA_PACK_H
#define MARCUS_MEDIA_PACK_H

#include "mm/stock_content.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MarcusMediaPackDirectory
{
    MARCUS_MEDIA_PACK_TARGET, MARCUS_MEDIA_PACK_STAGE
} MarcusMediaPackDirectory;

typedef void (*MarcusMediaPackVisit)(void *, const char *name);

typedef struct MarcusMediaPackServices
{
    void *context;
    /* Visit all nonempty regular files in a real directory. Return positive
     * after visiting, zero for absence or another file type, negative on error. */
    int (*scan)(void *, MarcusMediaPackDirectory, MarcusMediaPackVisit, void *);
    int (*names_equal)(const char *, const char *);
    /* Reserve returns positive for ownership, zero for a name collision and
     * negative on error. The stage is private until publication succeeds. */
    int (*reserve)(void *);
    int (*populate)(void *);
    /* Return positive for a completed rename, zero for a filesystem rename
     * error stored by the host, or negative for an operation failure. */
    int (*publish)(void *);
    int (*target_exists)(void *);
    void (*wait)(void *, unsigned milliseconds);
    /* Remove only the private stage. Preserve any earlier failure. */
    void (*cleanup)(void *);
} MarcusMediaPackServices;

typedef enum MarcusMediaPackResult
{
    MARCUS_MEDIA_PACK_OK, MARCUS_MEDIA_PACK_MEMORY, MARCUS_MEDIA_PACK_HOST_ERROR,
    MARCUS_MEDIA_PACK_NO_STAGE, MARCUS_MEDIA_PACK_INCOMPLETE, MARCUS_MEDIA_PACK_PUBLISH_ERROR
} MarcusMediaPackResult;

MarcusMediaPackResult marcus_prepare_media_pack(const MMStockExpansionDefinition *, const MarcusMediaPackServices *);

#ifdef __cplusplus
}
#endif
#endif
