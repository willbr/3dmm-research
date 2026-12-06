/* Borrowed document view storage, activation and title policy. */
#ifndef MM_ENGINE_DOCUMENT_VIEWS_H
#define MM_ENGINE_DOCUMENT_VIEWS_H
#include "collections.h"
#include "document_lifecycle.h"
#include "graphics_tree.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMDocumentViews
    {
        MMCollectionStorage storage;
        MMU32 count;
        int ready, trash;
    } MMDocumentViews;
    enum
    {
        MM_DOC_NAME_CLIPBOARD,
        MM_DOC_NAME_FILE,
        MM_DOC_NAME_UNTITLED
    };
    typedef struct MMDocumentViewServices
    {
        void *context;
        int (*status)(void *);
        void (*validate)(void *), (*missing)(void *);
        void *(*get)(void *, MMDocumentNode *, MMI32 index);
        int (*active)(void *, void *view);
        void *(*window)(void *, void *view);
        int (*activate_window)(void *, void *window);
        int (*read_name)(void *, MMDocumentNode *), (*set_title)(void *, void *window);
        int (*clipboard)(void *, MMDocumentNode *), (*current_name)(void *, MMDocumentNode *);
        int (*emit_name)(void *, int kind, MMI32 untitled);
    } MMDocumentViewServices;
    /* Initialize once; do not copy owning storage. Entries are borrowed; duplicates
     * are retained and never gain/release references. Find/remove/front use the
     * first match. Miss leaves the find output unchanged. Services return 1/0 or
     * -1/-2 without throwing across C. Allocator status precedes ordinary failure
     * handling. Primitive borrowed view/window access and diagnostics never throw.
     * Title traversal reads live views after name/title hooks; callbacks keep the
     * current document alive. Exception results preserve partial storage/output/
     * title/counter effects without rollback. */
    int mm_document_views_init(MMDocumentViews *, const MMStorageAllocator *, int trash);
    int mm_document_views_add(MMDocumentViews *, void *view, const MMDocumentViewServices *);
    int mm_document_views_find(const MMDocumentViews *, void *view, MMI32 *index);
    void *mm_document_views_get(const MMDocumentViews *, MMU32 index);
    void mm_document_views_remove(MMDocumentViews *, void *view, const MMDocumentViewServices *);
    int mm_document_views_first(MMDocumentViews *, void *view, const MMDocumentViewServices *);
    int mm_document_views_dispose(MMDocumentViews *, const MMDocumentViewServices *);
    int mm_document_view_active(MMDocumentNode *, void **out, const MMDocumentViewServices *);
    int mm_document_view_activate(MMDocumentNode *, const MMDocumentViewServices *);
    int mm_document_titles(MMDocumentNode *, const MMDocumentViewServices *);
    MMI32 mm_document_untitled(MMDocumentRegistry *, MMDocumentNode *);
    int mm_document_name(MMDocumentRegistry *, MMDocumentNode *, const MMDocumentViewServices *);

    typedef enum MMDocumentDisplayOperation
    {
        MM_DISPLAY_SET_CREATING, MM_DISPLAY_REGISTER_VIEW,
        MM_DISPLAY_FIND_ACTIVE, MM_DISPLAY_FIND_MDI, MM_DISPLAY_READ_PARENT,
        MM_DISPLAY_RAISE, MM_DISPLAY_MAKE_FIRST, MM_DISPLAY_APPLY_ACTIVE, MM_DISPLAY_STORE_ACTIVE,
        MM_DISPLAY_REMOVE_HANDLER, MM_DISPLAY_ADD_HANDLER,
        MM_DISPLAY_INIT_VIEW, MM_DISPLAY_ACTIVATE_VIEW, MM_DISPLAY_RELEASE_VIEW,
        MM_DISPLAY_UNLINK_VIEW, MM_DISPLAY_READ_ACTIVE, MM_DISPLAY_ACTIVATE_NEXT, MM_DISPLAY_RELEASE_DOCUMENT,
        MM_DISPLAY_IS_VIEW
    } MMDocumentDisplayOperation;
    typedef struct MMDocumentDisplayRequest
    {
        void *view, *related;
        int active;
    } MMDocumentDisplayRequest;
    typedef struct MMDocumentDisplayServices
    {
        void *context;
        /* FIND operations and READ_PARENT publish a borrowed object in
         * related. ACTIVATE_NEXT receives the MDI window in related.
         * READ_ACTIVE publishes the view's flag in active. REGISTER_VIEW,
         * INIT_VIEW and IS_VIEW return 1/0. Negative results stop at the
         * current operation, preserving the completed effects. */
        int (*call)(void *, MMDocumentDisplayOperation, MMDocumentDisplayRequest *);
        /* Optional view-specific initialization before activation. Returns
         * 1 on success, 0 to refuse, or a negative host error. */
        int (*prepare)(void *, void *view);
    } MMDocumentDisplayServices;
    int mm_document_display_register(void *view, const MMDocumentDisplayServices *);
    /* Zero means the requested state was already set. */
    int mm_document_display_activate(void *view, int was_active, int active, const MMDocumentDisplayServices *);
    int mm_document_display_handlers(void *view, int active, const MMDocumentDisplayServices *);
    /* Accepts a newly allocated view or null. Refused initialization
     * releases the view. A positive result passes ownership to the caller. */
    int mm_document_display_create(void *view, const MMDocumentDisplayServices *);
    int mm_document_display_destroy(void *view, const MMDocumentDisplayServices *);
    /* An open MDI window activates its first remaining view in tree order. */
    int mm_document_display_activate_next(MMGraphicsTreeNode *window, void *closing,
                                          const MMDocumentDisplayServices *);

    typedef enum MMDocumentMdiOperation
    {
        MM_MDI_ALLOCATE, MM_MDI_GET_TITLE, MM_MDI_ATTACH, MM_MDI_ADD_SIZE_BOX, MM_MDI_ADD_MAIN_WINDOW, MM_MDI_RELEASE,
        MM_MDI_FIND_ACTIVE, MM_MDI_IS_WINDOW, MM_MDI_FIND_DISPLAY, MM_MDI_DISPLAY_IS_ACTIVE, MM_MDI_ACTIVATE_DISPLAY,
        MM_MDI_QUERY_CLOSE, MM_MDI_CANCEL_CLOSE
    } MMDocumentMdiOperation;

    typedef struct MMDocumentMdiRequest
    {
        void *document, *window, *display;
        MMPixelRect absolute, relative;
        int active;
    } MMDocumentMdiRequest;

    typedef struct MMDocumentMdiServices
    {
        void *context;
        /* ALLOCATE and FIND_ACTIVE publish window. FIND_DISPLAY publishes
         * display. ADD_MAIN_WINDOW receives absolute and relative placement.
         * Predicates and refusal return zero. Negative results stop at the
         * failing operation. RELEASE may destroy the window. */
        int (*call)(void *, MMDocumentMdiOperation, MMDocumentMdiRequest *);
    } MMDocumentMdiServices;

    /* Match the host's window ownership. Refusal after allocation releases
     * the window and all its attached children. */
    int mm_document_mdi_create(void *document, void **window, const MMDocumentMdiServices *);
    int mm_document_mdi_active(void **window, const MMDocumentMdiServices *);
    int mm_document_mdi_activate(void *window, int active, const MMDocumentMdiServices *);
    int mm_document_mdi_close(void *window, const MMDocumentMdiServices *);

    enum
    {
        MM_DOC_COMMAND_UNKNOWN,
        MM_DOC_COMMAND_SAVE,
        MM_DOC_COMMAND_CUT,
        MM_DOC_COMMAND_COPY,
        MM_DOC_COMMAND_CLEAR,
        MM_DOC_COMMAND_PASTE,
        MM_DOC_COMMAND_PASTE_SPECIAL,
        MM_DOC_COMMAND_UNDO,
        MM_DOC_COMMAND_REDO
    };
    typedef struct MMDocumentEditServices
    {
        void *context;
        int (*dirty)(void *), (*has_history)(void *, int redo);
        int (*copy)(void *, void **owned);
        int (*clipboard_empty)(void *), (*clipboard_is_self)(void *);
        int (*publish)(void *, void *), (*release)(void *, void *);
        int (*clear)(void *), (*paste)(void *, int apply, int command);
        void (*unknown)(void *);
    } MMDocumentEditServices;
    /* Copy with no output probes the selection. Successful copy with an
     * output transfers one reference; publish retains it. Callbacks return
     * 1/0 or a negative error. Errors preserve the completed prefix. */
    int mm_document_edit_enabled(int command, const MMDocumentEditServices *);
    int mm_document_edit_clipboard(int command, const MMDocumentEditServices *);
#ifdef __cplusplus
}
#endif
#endif
