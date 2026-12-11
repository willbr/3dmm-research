/* Licensed under the MIT License. */
#ifndef MM_NATIVE_CONTENT_H
#define MM_NATIVE_CONTENT_H
#include "mm/native_path.h"
#include "mm/stock_content.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Borrow the failing UTF-8 path until the reporter returns. */
typedef void (*MMNativeContentError)(void *, MMNativeScanOperation, const char *path, int native_error);

/* Create a VFS that opens mounted UTF-8 paths as native regular files.
 * Open files keep their handles independently of the mount table. */
MMVfs *mm_vfs_create_native(void);

/* Visit immediate regular files, including empty files and links to files.
 * Paths are absolute and lexically normalized. Names and paths are borrowed
 * for each visit. Return an MM_VFS status, reporting native I/O errors. */
int mm_vfs_read_directory_utf8(const char *directory, MMVfsVisit *, void *visitor,
                               MMNativeContentError, void *diagnostics);

/* Mount the directory's archive files as one VFS transaction. Return an
 * MM_VFS status and optionally report the native failure. */
int mm_vfs_mount_directory_utf8(MMVfs *, const char *source, const char *directory, MMNativeContentError,
                                void *diagnostics);

/* Mount the retail source using the stock direct or discovery policy.
 * Discover alias-matched children in native directory order. A missing root
 * or a scan with no mountable retail content returns MM_VFS_OK. */
int mm_vfs_mount_retail_utf8(MMVfs *, const char *root, MMStockRetailLayout, MMNativeContentError, void *diagnostics);

/* Inspect the stock pack under root, preferring its title directory. On
 * success, return the chosen UTF-8 path (free with free()), or NULL if both
 * directories are missing. Leave both outputs unchanged on an MM_VFS error. */
int mm_stock_inspect_external_utf8(const char *root, const MMStockExpansionDefinition *, MMStockStatus *, char **path,
                                   MMNativeContentError, void *diagnostics);

#ifdef __cplusplus
}
#endif
#endif
