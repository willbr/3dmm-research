/* Licensed under the MIT License. */
#ifndef MM_MANAGED_RUNTIME_H
#define MM_MANAGED_RUNTIME_H
#include "mm/managed_preferences.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct MMManagedCommitServices
    {
        void *context;
        /* On success, the host records that the stage has been published. */
        int (*publish)(void *, MMStockExpansion);
        int (*save)(void *);
        void (*retire)(void *, MMStockExpansion);
    } MMManagedCommitServices;

    /* The pending flags describe unpublished stages in stock order. Keep all
     * stage records on failure so they remain available to retry or discard. */
    int mm_managed_commit(const int pending[MM_STOCK_EXPANSION_COUNT], const MMManagedCommitServices *);

    typedef struct MMManagedStartupServices
    {
        void *context;
        /* Return 1 for completed removal, 0 if still pending, or -1 to stop
         * startup. The host reports the result of the removal attempt. */
        int (*remove)(void *, MMStockExpansion, const MMManagedPreferenceView *);
        int (*inspect)(void *, MMStockExpansion, const MMManagedPreferenceView *);
        int (*save)(void *);
    } MMManagedStartupServices;

    /* Process removal and inspection in stock order. Save initial preferences
     * or any completed removals after all inspections succeed. */
    int mm_managed_startup(MMManagedPreferenceView[MM_STOCK_EXPANSION_COUNT], int save_initial,
                           const MMManagedStartupServices *);

#ifdef __cplusplus
}
#endif
#endif
