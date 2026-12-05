#ifndef MM_ENGINE_KIDSPACE_FILTER_H
#define MM_ENGINE_KIDSPACE_FILTER_H
#include "command_dispatch.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MM_KIDSPACE_FILTER_NO_SCRIPT 0xffffffffUL

typedef struct MMKidspaceFilters
{
    MMCollectionStorage storage;
    MMArray rows;
    int registered;
} MMKidspaceFilters;

enum MMKidspaceFilterNotice
{
    MM_KIDSPACE_FILTER_MISSING_SCRIPT,
    MM_KIDSPACE_FILTER_EMPTY_KEY
};

typedef struct MMKidspaceFilterUpdateServices
{
    int (*has_script)(void *context, MMU32 child);
    void (*notice)(void *context, enum MMKidspaceFilterNotice);
    /* Refresh global registration when active, otherwise remove it. */
    int (*registration)(void *context, int active);
} MMKidspaceFilterUpdateServices;

/* A stable-address owner. Allocation uses the collection allocator. */
int mm_kidspace_filters_init(MMKidspaceFilters *, const MMStorageAllocator *, int trash_unused);
void mm_kidspace_filters_dispose(MMKidspaceFilters *);
/* A missing script removes that pair. The all-zero pair clears the table
 * when no script is supplied. Failed registration leaves the rule pending
 * so an update can retry registering the handler. */
int mm_kidspace_filters_set(MMKidspaceFilters *, MMI32 command, MMI32 handler, MMU32 script,
                            const MMKidspaceFilterUpdateServices *, void *context);

typedef struct MMKidspaceFilterCommand
{
    MMI32 command, handler;
    MMI32 arguments[MM_COMMAND_ARGUMENTS];
    int has_handler;
} MMKidspaceFilterCommand;

typedef struct MMKidspaceFilterDispatchServices
{
    void (*current)(void *context, MMKidspaceFilterCommand *);
    /* Return zero if the filtering object died, or negative on a host
     * error. Publish whether the script succeeded and its value if so. */
    int (*run)(void *context, MMU32 child, const MMI32 *arguments, int *succeeded, MMI32 *value);
} MMKidspaceFilterDispatchServices;

/* Match the exact pair, handler-wide rule, then command-wide rule. Read the
 * live command before each lookup. Return positive if consumed, zero if
 * unhandled, or negative on a host error. */
int mm_kidspace_filters_dispatch(const MMKidspaceFilters *, const MMKidspaceFilterDispatchServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
