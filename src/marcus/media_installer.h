#ifndef MARCUS_MEDIA_INSTALLER_H
#define MARCUS_MEDIA_INSTALLER_H

#include "mm/zip.h"
#include "mm/stock_content.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MARCUS_INSTALLER_LIMIT (64UL * 1024 * 1024)

typedef enum MarcusInstallerResult
{
    MARCUS_INSTALLER_OK, MARCUS_INSTALLER_SIZE, MARCUS_INSTALLER_MEMORY,
    MARCUS_INSTALLER_READ, MARCUS_INSTALLER_ZIP, MARCUS_INSTALLER_MEMBER, MARCUS_INSTALLER_EXTRACT,
    MARCUS_INSTALLER_FINISH
} MarcusInstallerResult;

typedef struct MarcusInstallerServices
{
    void *context;
    /* Stream callbacks return nonzero on success. */
    int (*read_archive)(void *, void *, size_t);
    int (*open_output)(void *);
    int (*append_output)(void *, const void *, size_t);
    /* Called once after a successful open, even if extraction fails. */
    int (*close_output)(void *);
} MarcusInstallerServices;

MarcusInstallerResult marcus_extract_installer(const char *member, MMZipSize, const MarcusInstallerServices *);

#ifdef _WIN32
typedef wchar_t MarcusInstallerPathChar;
#else
typedef char MarcusInstallerPathChar;
#endif
/* Use the path length already obtained by the caller. Read exactly that
 * many bytes and close the input before accessing the ZIP or opening output. */
MarcusInstallerResult marcus_extract_installer_file(const MarcusInstallerPathChar *archive, MMZipSize,
                                                    const char *member, const MarcusInstallerPathChar *output);

typedef enum MarcusInstallerProcessResult
{
    MARCUS_INSTALLER_NOT_LAUNCHED, MARCUS_INSTALLER_EXIT_OK, MARCUS_INSTALLER_EXIT_FAILED
} MarcusInstallerProcessResult;

/* Borrow the NUL-terminated argument vector until the callback returns.
 * A failed wait is reported as a failed exit after launching. */
typedef MarcusInstallerProcessResult (*MarcusInstallerRun)(void *, const char *const *arguments);

typedef enum MarcusInstallerCommandResult
{
    MARCUS_INSTALLER_COMMAND_OK, MARCUS_INSTALLER_COMMAND_MEMORY, MARCUS_INSTALLER_COMMAND_UNAVAILABLE,
    MARCUS_INSTALLER_COMMAND_FAILED
} MarcusInstallerCommandResult;

/* Paths are encoded by the host. Pass only the requested stock members to
 * the installer reader. Retry another executable only on a failed launch. */
MarcusInstallerCommandResult marcus_run_community_installer(const MMStockExpansionDefinition *, const char *input,
                                                            const char *output, MarcusInstallerRun, void *);

/* Launch with SDL's background process services and wait for completion. */
MarcusInstallerCommandResult marcus_launch_community_installer(const MMStockExpansionDefinition *, const char *input,
                                                               const char *output);

#ifdef __cplusplus
}
#endif
#endif
