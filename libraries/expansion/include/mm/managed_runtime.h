/* Licensed under the MIT License. */
#ifndef MM_MANAGED_RUNTIME_H
#define MM_MANAGED_RUNTIME_H
#include "mm/managed_pack.h"
#include "mm/managed_preferences.h"
#include "mm/native_content.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct MMManagedEdits
    {
        MMManagedPreference original[MM_STOCK_EXPANSION_COUNT];
        MMManagedPreference values[MM_STOCK_EXPANSION_COUNT];
        MMManagedStage *stages[MM_STOCK_EXPANSION_COUNT];
        int before_removal[MM_STOCK_EXPANSION_COUNT];
    } MMManagedEdits;

    typedef enum MMManagedEditResult
    {
        MM_MANAGED_EDIT_OK,
        MM_MANAGED_EDIT_ALREADY_MANAGED,
        MM_MANAGED_EDIT_READ_ONLY,
        MM_MANAGED_EDIT_FAILED
    } MMManagedEditResult;

    /* Pack indices and arrays follow MMStockExpansion order. The edit
     * session owns its stages and must not be copied after initialization. */
    void mm_managed_edits_init(MMManagedEdits *, const MMManagedPreference saved[MM_STOCK_EXPANSION_COUNT],
                               const int active_enabled[MM_STOCK_EXPANSION_COUNT]);
    /* Release the session's records without altering the filesystem. */
    void mm_managed_edits_dispose(MMManagedEdits *);
    int mm_managed_edits_has_stage(const MMManagedEdits *, MMStockExpansion);
    const char *mm_managed_edits_pending_path(const MMManagedEdits *, MMStockExpansion);
    int mm_managed_edits_is_managed(const MMManagedEdits *, MMStockExpansion);
    void mm_managed_edits_enable(MMManagedEdits *, MMStockExpansion, int enabled);

    /* Transfer a pending stage for the requested pack, or return NULL. */
    typedef MMManagedStage *(*MMManagedEditStage)(void *, MMStockExpansion);
    MMManagedEditResult mm_managed_edits_install(MMManagedEdits *, MMStockExpansion, MMManagedEditStage, void *);

    typedef struct MMManagedEditFiles
    {
        const char *root;
        void *context;
        MMManagedDirectoryError directory_error;
        /* Report the result after any native directory diagnostic. */
        void (*failed)(void *, MMManagedResult, const char *detail);
    } MMManagedEditFiles;

    MMManagedEditResult mm_managed_edits_toggle_remove(MMManagedEdits *, MMStockExpansion, const MMManagedEditFiles *);
    /* Attempt all staged discards. Any failed discard keeps its stage and
     * draft row available for a cleanup retry. */
    void mm_managed_edits_cancel(MMManagedEdits *, const MMManagedEditFiles *);

    typedef int (*MMManagedEditSave)(void *, const MMManagedPreference[MM_STOCK_EXPANSION_COUNT]);

    /* Keep all stage records on failure so they remain available to retry or
     * discard. Resume publication after any stages that already succeeded. */
    int mm_managed_edits_commit(MMManagedEdits *, const MMManagedEditFiles *, MMManagedEditSave, void *context);

    typedef struct MMManagedStartupInspection
    {
        const char *managed_path, *managed_detail;
        MMManagedResult managed_result;
        const char *external_path;
        MMStockStatus external_status;
        int external_result;
    } MMManagedStartupInspection;

    typedef struct MMManagedStartupServices
    {
        void *context;
        MMManagedDirectoryError directory_error;
        MMNativeContentError external_error;
        /* Report each native removal attempt. A native failure leaves removal
         * queued. Return zero from a host callback to stop startup. */
        int (*removed)(void *, MMStockExpansion, MMManagedResult, size_t kept, const char *detail);
        /* Borrow the updated row and both native inspection results. A row
         * without a generation has no managed path. */
        int (*project)(void *, MMStockExpansion, const MMManagedPreferenceView *, const MMManagedStartupInspection *);
        int (*save)(void *);
        size_t product_count;
        /* Borrow an available legacy product row by catalogue index. Use a
         * zero count when there is no usable catalogue. */
        void (*read_product)(void *, size_t, MMStockProduct *);
    } MMManagedStartupServices;

    /* For initial preferences, apply valid legacy IDs in catalogue order.
     * Process removal and inspection in stock order. Save initial preferences
     * or any completed removals after all inspections succeed. */
    int mm_managed_startup(const char *root, const char *content_root,
                           MMManagedPreferenceView[MM_STOCK_EXPANSION_COUNT], int save_initial,
                           const MMManagedStartupServices *);

#ifdef __cplusplus
}
#endif
#endif
