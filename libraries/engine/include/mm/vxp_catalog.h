/* Licensed under the MIT License. */
#ifndef MM_ENGINE_VXP_CATALOG_H
#define MM_ENGINE_VXP_CATALOG_H
#include "sha256.h"
#include "wide.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMVxpFiles MMVxpFiles;
int mm_vxp_stored_name_valid(const char *);
typedef struct MMVxpFile
{
    const char *name, *filename, *hash, *stamp;
    MMWide bytes;
    int verified;
} MMVxpFile;

MMVxpFiles *mm_vxp_files_create(void);
void mm_vxp_files_close(MMVxpFiles *);
/* Copy a file record with its original virtual name and flat stored name.
 * An empty virtual name denotes the package archive. */
int mm_vxp_files_append(MMVxpFiles *, const MMVxpFile *);
void mm_vxp_files_sort(MMVxpFiles *);
size_t mm_vxp_files_count(const MMVxpFiles *);
size_t mm_vxp_files_member_count(const MMVxpFiles *);
/* The returned row and its text are borrowed until the next mutation. */
const MMVxpFile *mm_vxp_files_at(const MMVxpFiles *, size_t);
const MMVxpFile *mm_vxp_files_find(const MMVxpFiles *, const char *name);

typedef struct MMVxpFileObservation
{
    MMWide bytes;
    const char *stamp;
} MMVxpFileObservation;

typedef struct MMVxpFileServices
{
    void *context;
    /* Observe a regular file without following a link at the leaf. The
     * timestamp is borrowed until the next call. */
    int (*observe)(void *, const MMVxpFile *, MMVxpFileObservation *);
    /* Write the lowercase SHA-256 digest as NUL-terminated hex. */
    int (*digest)(void *, const MMVxpFile *, char output[MM_SHA256_TEXT_BYTES]);
} MMVxpFileServices;

typedef enum MMVxpFileResult
{
    MM_VXP_FILES_OK, MM_VXP_FILES_EMPTY, MM_VXP_FILES_INVALID, MM_VXP_FILES_MISSING,
    MM_VXP_FILES_HASH_READ, MM_VXP_FILES_HASH_CHANGED, MM_VXP_FILES_UNSTABLE, MM_VXP_FILES_MEMORY
} MMVxpFileResult;

/* Check size and timestamp first, hash changed or unverified rows, and
 * confirm the observation again after hashing. Force hashes every row.
 * Keep all persisted stamps and flags intact if any row fails. */
MMVxpFileResult mm_vxp_files_verify(MMVxpFiles *, int force, const MMVxpFileServices *, int *changed);

#ifdef __cplusplus
}
#endif
#endif
