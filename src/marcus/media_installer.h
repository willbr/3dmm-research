#ifndef MARCUS_MEDIA_INSTALLER_H
#define MARCUS_MEDIA_INSTALLER_H

#include "mm/zip.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MARCUS_INSTALLER_LIMIT (64UL * 1024 * 1024)

typedef enum MarcusInstallerResult
{
    MARCUS_INSTALLER_OK, MARCUS_INSTALLER_HOST_ERROR, MARCUS_INSTALLER_SIZE, MARCUS_INSTALLER_MEMORY,
    MARCUS_INSTALLER_READ, MARCUS_INSTALLER_ZIP, MARCUS_INSTALLER_MEMBER, MARCUS_INSTALLER_EXTRACT,
    MARCUS_INSTALLER_FINISH
} MarcusInstallerResult;

typedef struct MarcusInstallerServices
{
    void *context;
    /* Positive means success. Negative means a native error whose diagnostic
     * the host retains. Stream callbacks may also return zero on failure. */
    int (*archive_size)(void *, MMZipSize *);
    int (*read_archive)(void *, void *, size_t);
    int (*open_output)(void *);
    int (*append_output)(void *, const void *, size_t);
    /* Called once after a successful open, even if extraction fails. */
    int (*close_output)(void *);
} MarcusInstallerServices;

MarcusInstallerResult marcus_extract_installer(const char *member, const MarcusInstallerServices *);

#ifdef __cplusplus
}
#endif
#endif
