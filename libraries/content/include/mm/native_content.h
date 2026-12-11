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

/* Format a native directory failure. Free the result with free(). A null
 * result denotes a memory failure. */
char *mm_native_content_error(MMNativeScanOperation, const char *path, int native_error);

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

/* Read THREEDMM_CONTENT_ROOT without touching the filesystem. unit is 1 on
 * POSIX and 1 for ANSI or 2 for UTF-16 on Windows. Capacity and length are
 * in native units. READY copies a terminated root and publishes its length.
 * MISSING means unset or empty. Other results leave path and length intact.
 * native_error receives the host diagnostic on error and zero otherwise. */
MMStockStatus mm_native_configured_content_root(void *path, size_t capacity, unsigned unit, size_t *length,
                                                 int *native_error);

struct MMStringValue;
/* Fill the caller's counted path. Return one for a configured root, zero
 * when absent, or minus one on failure. Only success changes the path. */
int mm_native_read_configured_root(const struct MMStringValue *);

typedef enum MMNativeContentRootResult
{
    MM_NATIVE_CONTENT_ROOT_READY, MM_NATIVE_CONTENT_ROOT_INVALID, MM_NATIVE_CONTENT_ROOT_ENCODING
} MMNativeContentRootResult;

/* Bind a UTF-8 cache root to counted native storage. POSIX retains path
 * bytes. Windows requires a representable path in the requested width.
 * Leave the original path untouched on invalid length, syntax or encoding. */
MMNativeContentRootResult mm_native_content_root_utf8(const char *, const struct MMStringValue *);

#ifdef _WIN32
/* Read the 32-bit registry view of a product key. unit is the width of the
 * native key and result fields (1 for ANSI, 2 for UTF-16). machine selects
 * HKLM, otherwise HKCU. Only READY publishes an owned snapshot. A missing
 * key is an error, and native_error receives the Windows error code. */
MMStockStatus mm_native_read_product_registry(const void *key, unsigned unit, int machine,
                                              MMStockProductSnapshot **, int *native_error);
/* Read the retail installation's product key in HKLM. */
MMStockStatus mm_native_read_installed_products(unsigned unit, MMStockProductSnapshot **, int *native_error);
#else
/* Read the POSIX products.tsv under an existing, absolute native byte root.
 * Return MISSING for an absent manifest and INVALID for a malformed root,
 * non-directory root, or invalid file type, size, or format. A missing root
 * is an I/O error. Only READY publishes an owned snapshot, and native_error
 * receives errno when available. */
MMStockStatus mm_native_read_product_manifest(const char *root, MMStockProductSnapshot **, int *native_error);
#endif

#ifdef __cplusplus
}
#endif
#endif
