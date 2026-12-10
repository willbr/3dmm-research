/* Licensed under the MIT License. */
#ifndef MM_ENGINE_ISO_CACHE_PUBLISH_H
#define MM_ENGINE_ISO_CACHE_PUBLISH_H
#include "iso_cache_plan.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef enum MMIsoCacheRename
    {
        MM_ISO_CACHE_RENAMED,
        MM_ISO_CACHE_RENAME_FAILED,
        MM_ISO_CACHE_RENAME_TRANSIENT,
        MM_ISO_CACHE_RENAME_IO
    } MMIsoCacheRename;

    typedef enum MMIsoCachePublishResult
    {
        MM_ISO_CACHE_PUBLISHED,
        MM_ISO_CACHE_PUBLISH_IO,
        MM_ISO_CACHE_PUBLISH_MEMORY,
        MM_ISO_CACHE_GENERATIONS_EXHAUSTED,
        MM_ISO_CACHE_STAGES_EXHAUSTED,
        MM_ISO_CACHE_RENAME_EXHAUSTED
    } MMIsoCachePublishResult;

    typedef struct MMIsoCachePublication
    {
        char directory[64];
        int reused;
    } MMIsoCachePublication;

    /* Names are relative to the available cache parent. Callbacks are synchronous.
     * Queries use 1 for success, 0 for a miss and -1 for a host failure. Commands
     * use 1 for success and 0 for failure, except reserve, which distinguishes
     * an occupied name (0) from a host failure (-1). The caller retains details
     * about I/O and rename errors. file_info receives a null link output for
     * the completion marker. When reporting a link, it may leave size unset.
     * nonce writes sixteen hex digits and a terminator. */
    typedef struct MMIsoCacheServices
    {
        void *context;
        int (*exists)(void *, const char *directory);
        int (*is_link)(void *, const char *directory);
        int (*file_info)(void *, const char *directory, const char *path, size_t *bytes, int *link);
        int (*read_file)(void *, const char *directory, const char *path, void *buffer, size_t bytes);
        int (*nonce)(void *, char hex[17]);
        int (*reserve)(void *, const char *directory);
        int (*copy_file)(void *, const char *staging, const MMIsoCacheFile *);
        int (*make_directory)(void *, const char *staging, const char *path);
        int (*write_file)(void *, const char *staging, const char *path, const void *buffer, size_t bytes);
        MMIsoCacheRename (*rename)(void *, const char *staging, const char *destination);
        int (*wait)(void *, unsigned milliseconds);
        int (*discard)(void *, const char *staging);
    } MMIsoCacheServices;

    /* Uses a finished plan. An unsuccessful call leaves the result untouched
     * and attempts to discard its own staging directory. */
    MMIsoCachePublishResult mm_iso_cache_publish(const MMIsoCachePlan *, const MMIsoCacheServices *,
                                                 MMIsoCachePublication *);

#ifdef __cplusplus
}
#endif
#endif
