#ifndef MM_ENGINE_APP_MODAL_H
#define MM_ENGINE_APP_MODAL_H
#include "collections.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMAppModalFrame
{
    void *commands, *clock;
    MMU32 scale;
    long long_operations;
} MMAppModalFrame;

/* Initialize at a stable address. Saved frames own their manager and clock. */
typedef struct MMAppModal
{
    MMCollectionStorage storage;
    MMArray frames;
    long loop_depth, result, long_operations;
    int ending;
} MMAppModal;

typedef struct MMAppModalServices
{
    /* Read the active command manager and clock, including its scale. */
    void (*snapshot)(void *context, MMAppModalFrame *);
    /* Acquisition publishes an owned reference. Acquisition and registration
     * can return zero if unavailable. All callbacks returning int use
     * positive for success and negative for a host error. A failed scale
     * leaves the clock unchanged. */
    int (*acquire_commands)(void *context, void *requested, void **commands);
    int (*create_clock)(void *context, void **clock);
    int (*register_app)(void *context, void *commands);
    int (*unregister_app)(void *context, void *commands);
    int (*suspend)(void *context, void *commands, int suspended);
    int (*scale)(void *context, void *clock, MMU32 scale);
    void (*set_commands)(void *context, void *commands);
    void (*set_clock)(void *context, void *clock);
    int (*release_commands)(void *context, void *commands);
    int (*release_clock)(void *context, void *clock);
} MMAppModalServices;

int mm_app_modal_init(MMAppModal *, const MMStorageAllocator *, int trash_unused);
/* At shutdown, return the original references to the host without activating
 * them, and release the resources acquired by still-open modal contexts. */
void mm_app_modal_dispose(MMAppModal *, const MMAppModalServices *, void *context);
/* Failed pushes restore the previous live context. Pop returns zero when
 * empty. A pop restores the context and runs all cleanup even on host error. */
int mm_app_modal_push(MMAppModal *, void *requested, const MMAppModalServices *, void *context);
int mm_app_modal_pop(MMAppModal *, const MMAppModalServices *, void *context);
int mm_app_modal_top(const MMAppModal *, MMAppModalFrame *);
/* Visit copies of saved frames from inner to outer. Stop on a host error. */
int mm_app_modal_visit(const MMAppModal *, int (*visit)(void *context, const MMAppModalFrame *), void *context);

/* The loop callback returns a negative host error on failure. When the
 * loop returns normally, publish its result and whether it ended modally. */
int mm_app_modal_loop(MMAppModal *, int (*loop)(void *context), void *context, long *result);
void mm_app_modal_end(MMAppModal *, long result);

typedef struct MMAppCursorSelection
{
    void *custom;
    int wait;
} MMAppCursorSelection;

/* Return whether the host should refresh the cursor after a depth change. */
int mm_app_modal_begin_long_operation(MMAppModal *);
int mm_app_modal_end_long_operation(MMAppModal *, int all);
/* A null custom cursor selects the platform default for that slot. */
MMAppCursorSelection mm_app_modal_cursor(const MMAppModal *, void *normal, void *wait);

#ifdef __cplusplus
}
#endif
#endif
