#ifndef MM_NATIVE_ISO_DISCOVERY_H
#define MM_NATIVE_ISO_DISCOVERY_H
#include "mm/source_discovery.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Scan the executable directory first and the working directory only on a
 * miss. Empty or null directories are skipped. On success, the caller owns
 * the UTF-8 path and frees it with free(). Other results leave path untouched. */
MMSourceIsoResult mm_native_discover_iso(const char *executable, const char *current, char **path);

typedef enum MMNativeIsoDirectory
{
    MM_NATIVE_ISO_EXECUTABLE_DIRECTORY, MM_NATIVE_ISO_WORKING_DIRECTORY, MM_NATIVE_ISO_PREFERENCE_DIRECTORY
} MMNativeIsoDirectory;

typedef struct MMNativeIsoBootstrap
{
    void *context;
    MMSourceIsoEnvironment *environment;
    /* Borrow executable and working paths through discovery and the
     * preference path through the cache join. A missing executable
     * directory is a discovery miss. Other requested directories are required. */
    const char *(*directory)(void *, MMNativeIsoDirectory);
    /* The preparation callback borrows paths for the call. Each stage returns
     * nonzero on success, including configuration of an absent bundled asset. */
    int (*prepare)(void *, const char *image, const char *cache);
    int (*read_root)(void *);
    int (*configure_asset)(void *, const char *variable, const char *relative_path);
    int (*publish)(void *);
} MMNativeIsoBootstrap;

typedef enum MMNativeIsoBootstrapResult
{
    MM_NATIVE_ISO_BOOTSTRAP_NONE, MM_NATIVE_ISO_BOOTSTRAP_READY, MM_NATIVE_ISO_BOOTSTRAP_MEMORY,
    MM_NATIVE_ISO_BOOTSTRAP_ENCODING, MM_NATIVE_ISO_BOOTSTRAP_WORKING_DIRECTORY,
    MM_NATIVE_ISO_BOOTSTRAP_AMBIGUOUS, MM_NATIVE_ISO_BOOTSTRAP_DISCOVERY,
    MM_NATIVE_ISO_BOOTSTRAP_CACHE_OVERRIDE, MM_NATIVE_ISO_BOOTSTRAP_PREFERENCE_DIRECTORY,
    MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR
} MMNativeIsoBootstrapResult;

/* Borrow the terminated command-line path in its native width if supplied.
 * Own the selected ISO and cache paths through preparation, then validate
 * the root, configure bundled asset defaults and publish success. The optional
 * native error receives the command-line conversion error or zero. */
MMNativeIsoBootstrapResult mm_native_bootstrap_iso(const void *command_line, unsigned unit, int automatic,
                                                   const MMNativeIsoBootstrap *, int *native_error);

#ifdef __cplusplus
}
#endif
#endif
