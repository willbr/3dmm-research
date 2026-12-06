#ifndef MM_ENGINE_STUDIO_BROWSER_H
#define MM_ENGINE_STUDIO_BROWSER_H
#include "collections.h"
#include "string_table.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_STUDIO_BROWSER_NONE = -1 };

typedef struct MMStudioBrowserState
{
    long first, selection, capacity, visible, scroll_step, override_index, override_control;
    int wrap, keep_visible_selection;
} MMStudioBrowserState;

typedef struct MMStudioBrowserContext
{
    long id, first, stock_count;
    MMU32 root_number;
    int has_stock;
} MMStudioBrowserContext;

typedef enum MMStudioBrowserFrameState
{
    MM_STUDIO_BROWSER_HIDDEN, MM_STUDIO_BROWSER_ENABLED, MM_STUDIO_BROWSER_SELECTED
} MMStudioBrowserFrameState;

typedef enum MMStudioBrowserEffect
{
    MM_STUDIO_BROWSER_DRAW_FRAME, MM_STUDIO_BROWSER_SHOW_PAGE, MM_STUDIO_BROWSER_CHANGE_HIGHLIGHT,
    MM_STUDIO_BROWSER_PREVIEW, MM_STUDIO_BROWSER_REFRESH, MM_STUDIO_BROWSER_RESOLVE_THUMBNAIL,
    MM_STUDIO_BROWSER_MEASURE, MM_STUDIO_BROWSER_SHOW_ARROWS, MM_STUDIO_BROWSER_READ_OVERRIDE,
    MM_STUDIO_BROWSER_NEW_STOCK, MM_STUDIO_BROWSER_RESTORE_STOCK, MM_STUDIO_BROWSER_LOAD_STOCK,
    MM_STUDIO_BROWSER_EMPTY_STOCK, MM_STUDIO_BROWSER_SORT_STOCK, MM_STUDIO_BROWSER_BIND_CONTEXT,
    MM_STUDIO_BROWSER_SAVE_STOCK, MM_STUDIO_BROWSER_MINIMIZE_CACHE, MM_STUDIO_BROWSER_RELEASE_GRAPHICS,
    MM_STUDIO_BROWSER_STOP_AUDIO, MM_STUDIO_BROWSER_CLEAR_TOOL_TAG, MM_STUDIO_BROWSER_HIDE_CAST,
    MM_STUDIO_BROWSER_READ_SELECTION, MM_STUDIO_BROWSER_BUSY, MM_STUDIO_BROWSER_APPLY_SELECTION,
    MM_STUDIO_BROWSER_DISMISS
} MMStudioBrowserEffect;

enum { MM_STUDIO_BROWSER_HIGHLIGHT_REJECTED = 2 };

typedef struct MMStudioBrowserRequest
{
    long frame, thumbnail, source, page, pages, count, capacity, control;
    int enabled;
    MMStudioBrowserFrameState frame_state;
} MMStudioBrowserRequest;

typedef struct MMStudioBrowserServices
{
    void *context;
    int (*effect)(void *, MMStudioBrowserEffect, MMStudioBrowserRequest *);
} MMStudioBrowserServices;

/* A nonpositive scroll step means whole pages. Negative effect results stop
 * the operation. A failed refresh leaves the selection and page untouched.
 * Resolve replaces thumbnail with the row index or MM_STUDIO_BROWSER_NONE. */
void mm_studio_browser_layout(MMStudioBrowserState *, long count);
int mm_studio_browser_scroll_visible(const MMStudioBrowserState *, long count);
void mm_studio_browser_step(MMStudioBrowserState *, long count, int forward);
void mm_studio_browser_reveal_selection(MMStudioBrowserState *, long selection);
int mm_studio_browser_draw(MMStudioBrowserState *, long count, const MMStudioBrowserServices *);
int mm_studio_browser_select_frame(MMStudioBrowserState *, long frame, const MMStudioBrowserServices *);
int mm_studio_browser_select_thumbnail(MMStudioBrowserState *, long thumbnail, long source, int highlight, int refresh,
                                       const MMStudioBrowserServices *);

/* Initialization measures the populated browser, updates arrows and then
 * resolves the display page, including a project thumbnail override. */
void mm_studio_browser_configure(MMStudioBrowserState *, int wrap, long scroll_step);
int mm_studio_browser_initialize(MMStudioBrowserState *, MMStudioBrowserContext *, long id, long selection,
                                 long first, const MMStudioBrowserServices *);
/* The context is optional. Reuse requires published stock for the same root
 * number. The host owns the native references. The stock count excludes user
 * rows added by refresh. A zero refresh result keeps the browser open. */
int mm_studio_browser_initialize_list(MMStudioBrowserState *, MMStudioBrowserContext *, long id, MMU32 root_number,
                                      long thumbnail, long source, long *stock_count, const MMStudioBrowserServices *);
int mm_studio_browser_trim_stock(MMArray *, MMStringTable *, long stock_count);
int mm_studio_browser_release(const MMStudioBrowserState *, MMStudioBrowserContext *, long stock_count,
                              const MMStudioBrowserServices *);
/* Commands may destroy the browser during DISMISS. STOP_AUDIO can run after
 * destruction for a named list. BUSY is balanced on failed application. */
int mm_studio_browser_finish(const MMStudioBrowserState *, int accept, int named, const MMStudioBrowserServices *);

#ifdef __cplusplus
}
#endif
#endif
