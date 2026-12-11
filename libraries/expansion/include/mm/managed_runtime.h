/* Licensed under the MIT License. */
#ifndef MM_MANAGED_RUNTIME_H
#define MM_MANAGED_RUNTIME_H
#include "mm/managed_preferences.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef enum MMManagedStageState
    {
        MM_MANAGED_STAGE_NONE,
        MM_MANAGED_STAGE_PENDING,
        MM_MANAGED_STAGE_PUBLISHED
    } MMManagedStageState;

    typedef struct MMManagedEdits
    {
        MMManagedPreference original[MM_STOCK_EXPANSION_COUNT];
        MMManagedPreference values[MM_STOCK_EXPANSION_COUNT];
        MMManagedStageState stages[MM_STOCK_EXPANSION_COUNT];
        int before_removal[MM_STOCK_EXPANSION_COUNT];
    } MMManagedEdits;

    typedef enum MMManagedEditResult
    {
        MM_MANAGED_EDIT_OK,
        MM_MANAGED_EDIT_ALREADY_MANAGED,
        MM_MANAGED_EDIT_READ_ONLY,
        MM_MANAGED_EDIT_FAILED
    } MMManagedEditResult;

    /* Pack indices and arrays follow MMStockExpansion order. */
    void mm_managed_edits_init(MMManagedEdits *, const MMManagedPreference saved[MM_STOCK_EXPANSION_COUNT],
                               const int active_enabled[MM_STOCK_EXPANSION_COUNT]);
    int mm_managed_edits_has_stage(const MMManagedEdits *, MMStockExpansion);
    int mm_managed_edits_is_managed(const MMManagedEdits *, MMStockExpansion);
    void mm_managed_edits_enable(MMManagedEdits *, MMStockExpansion, int enabled);

    /* Successful staging writes the generated, NUL-terminated identifier.
     * The host owns the staged files and their native paths. */
    typedef int (*MMManagedEditStage)(void *, MMStockExpansion, char generation[MM_MANAGED_GENERATION_BYTES]);
    typedef int (*MMManagedEditDiscard)(void *, MMStockExpansion);
    MMManagedEditResult mm_managed_edits_install(MMManagedEdits *, MMStockExpansion, MMManagedEditStage, void *);
    MMManagedEditResult mm_managed_edits_toggle_remove(MMManagedEdits *, MMStockExpansion, MMManagedEditDiscard,
                                                       void *);
    /* End the edit session by attempting all staged discards. The host reports
     * failures. Any undiscarded stage is kept available for a cleanup retry. */
    void mm_managed_edits_cancel(MMManagedEdits *, MMManagedEditDiscard, void *);

    typedef struct MMManagedCommitServices
    {
        void *context;
        int (*publish)(void *, MMStockExpansion);
        int (*save)(void *, const MMManagedPreference[MM_STOCK_EXPANSION_COUNT]);
        void (*retire)(void *, MMStockExpansion);
    } MMManagedCommitServices;

    /* Keep all stage records on failure so they remain available to retry or
     * discard. Resume publication after any stages that already succeeded. */
    int mm_managed_edits_commit(MMManagedEdits *, const MMManagedCommitServices *);

    typedef struct MMManagedStartupServices
    {
        void *context;
        /* Return 1 for completed removal, 0 if still pending, or -1 to stop
         * startup. The host reports the result of the removal attempt. */
        int (*remove)(void *, MMStockExpansion, const MMManagedPreferenceView *);
        int (*inspect)(void *, MMStockExpansion, const MMManagedPreferenceView *);
        int (*save)(void *);
        size_t product_count;
        /* Borrow an available legacy product row by catalogue index. Use a
         * zero count when there is no usable catalogue. */
        void (*read_product)(void *, size_t, MMStockProduct *);
    } MMManagedStartupServices;

    /* For initial preferences, apply valid legacy IDs in catalogue order.
     * Process removal and inspection in stock order. Save initial preferences
     * or any completed removals after all inspections succeed. */
    int mm_managed_startup(MMManagedPreferenceView[MM_STOCK_EXPANSION_COUNT], int save_initial,
                           const MMManagedStartupServices *);

#ifdef __cplusplus
}
#endif
#endif
