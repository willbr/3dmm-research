#ifndef MARCUS_MEDIA_PACK_H
#define MARCUS_MEDIA_PACK_H

#include "media_installer.h"
#include "mm/native_path.h"
#include "mm/stock_content.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MarcusMediaPackDirectory
{
    MARCUS_MEDIA_PACK_TARGET, MARCUS_MEDIA_PACK_STAGE
} MarcusMediaPackDirectory;

typedef void (*MarcusMediaPackVisit)(void *, const char *name);

typedef enum MarcusMediaPackResult
{
    MARCUS_MEDIA_PACK_OK, MARCUS_MEDIA_PACK_MEMORY, MARCUS_MEDIA_PACK_HOST_ERROR,
    MARCUS_MEDIA_PACK_NO_STAGE, MARCUS_MEDIA_PACK_INCOMPLETE, MARCUS_MEDIA_PACK_PUBLISH_ERROR
} MarcusMediaPackResult;

typedef struct MarcusMediaPackServices
{
    void *context;
    /* Visit all nonempty regular files in a real directory. Return positive
     * after visiting, zero for absence or another file type, negative on error. */
    int (*scan)(void *, MarcusMediaPackDirectory, MarcusMediaPackVisit, void *);
    int (*names_equal)(const char *, const char *);
    /* Reserve a private stage, including any retries after name collisions. */
    MarcusMediaPackResult (*reserve)(void *);
    int (*populate)(void *);
    /* Return positive for a completed rename, zero for a filesystem rename
     * error stored by the host, or negative for an operation failure. */
    int (*publish)(void *);
    int (*target_exists)(void *);
    void (*wait)(void *, unsigned milliseconds);
    /* Remove only the private stage. Preserve any earlier failure. */
    void (*cleanup)(void *);
} MarcusMediaPackServices;

MarcusMediaPackResult marcus_prepare_media_pack(const MMStockExpansionDefinition *, const MarcusMediaPackServices *);

typedef enum MarcusMediaPackPathOperation
{
    MARCUS_MEDIA_PACK_CANONICAL, MARCUS_MEDIA_PACK_CREATE_DIRECTORY, MARCUS_MEDIA_PACK_TARGET_EXISTS
} MarcusMediaPackPathOperation;

typedef struct MarcusMediaPackInput
{
    MMStockExpansion id;
    const char *source, *base, *fixups;
    /* A member selects a community ZIP. Otherwise the source is an ISO. */
    const char *member;
} MarcusMediaPackInput;

typedef struct MarcusMediaPackFiles
{
    void *context;
    void (*scan_error)(void *, const char *directory, MMNativeScanOperation, const char *leaf, int native_error);
    int (*names_equal)(const char *, const char *);
    int (*import_iso)(void *, MMStockExpansion, const char *image, const char *base, const char *fixups,
                      const char *output);
    MarcusInstallerResult (*install_community)(const MMStockExpansionDefinition *, const char *archive,
                                               const char *member, const char *stage, const char *output,
                                               int *size_error);
    void (*installer_error)(void *, const MMStockExpansionDefinition *, const char *archive,
                             MarcusInstallerResult, int size_error);
    void (*wait)(unsigned milliseconds);
    void (*path_error)(void *, MarcusMediaPackPathOperation, const char *, int native_error);
} MarcusMediaPackFiles;

/* Resolve the cache parent only when staging is needed. Borrow the input
 * paths while populating the stage. Rename the prepared pack to the UTF-8
 * target. On publication error return the last rename's native error code. */
MarcusMediaPackResult marcus_prepare_media_pack_files(const MMStockExpansionDefinition *, const char *cache_parent,
                                                     const char *target, const MarcusMediaPackInput *,
                                                     const MarcusMediaPackFiles *, int *publish_error);

#ifdef __cplusplus
}
#endif
#endif
