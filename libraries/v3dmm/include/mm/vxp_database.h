/* Licensed under the MIT License. */
#ifndef MM_VXP_DATABASE_H
#define MM_VXP_DATABASE_H
#include "mm/vmm_dependencies.h"
#include "mm/vxp_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMVxpDatabase MMVxpDatabase;

typedef struct MMVxpDbError
{
    char message[384];
    int memory;
} MMVxpDbError;

typedef struct MMVxpInstallation
{
    const char *hash, *name, *author, *short_name, *error;
    int enabled;
} MMVxpInstallation;

/* SQLite accepts a native UTF-8 path. The host checks its location first. */
MMVxpDatabase *mm_vxp_db_open(const char *path, MMVxpDbError *);
void mm_vxp_db_close(MMVxpDatabase *);
const MMVxpDbError *mm_vxp_db_error(const MMVxpDatabase *);

typedef int MMVxpDbImportRow(void *, const MMVxpInstallation *, const MMVxpFiles *);
typedef int MMVxpDbImport(void *, MMVxpDbImportRow *, void *writer);

/* Run the host's legacy reader inside the initial catalogue transaction.
 * The reader submits rows synchronously and stops at the first failure. */
int mm_vxp_db_migrate(MMVxpDatabase *, MMVxpDbImport *, void *);

/* The visitor owns the listed member files, including when rejecting a row.
 * The installation text is borrowed only for the duration of the call. */
typedef int MMVxpDbVisit(void *, const MMVxpInstallation *, MMVxpFiles *members);
/* Append identities and deliver installed rows from the same read snapshot. */
int mm_vxp_db_read(MMVxpDatabase *, MMVmmPackageCatalog *, MMVxpDbVisit *, void *);
/* Return owned file records with their stored fingerprints. */
MMVxpFiles *mm_vxp_db_files(MMVxpDatabase *, const char *hash);
int mm_vxp_db_verified(MMVxpDatabase *, const char *hash, const MMVxpFiles *);

/* Add at the end, reusing the existing row for an already installed ID. */
int mm_vxp_db_install(MMVxpDatabase *, const MMVxpInstallation *, const MMVxpFiles *, int *created);
/* Replace repaired metadata and files, preserving position and enabled state. */
int mm_vxp_db_repair(MMVxpDatabase *, const MMVxpInstallation *, const MMVxpFiles *, int *enabled);
int mm_vxp_db_set_enabled(MMVxpDatabase *, const char *hash, int enabled);

#ifdef __cplusplus
}
#endif
#endif
