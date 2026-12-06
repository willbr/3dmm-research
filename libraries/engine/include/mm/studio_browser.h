#ifndef MM_ENGINE_STUDIO_BROWSER_H
#define MM_ENGINE_STUDIO_BROWSER_H

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_STUDIO_BROWSER_NONE = -1 };

typedef struct MMStudioBrowserState
{
    long first, selection, capacity, visible, scroll_step, override_index;
    int wrap, keep_visible_selection;
} MMStudioBrowserState;

typedef enum MMStudioBrowserFrameState
{
    MM_STUDIO_BROWSER_HIDDEN, MM_STUDIO_BROWSER_ENABLED, MM_STUDIO_BROWSER_SELECTED
} MMStudioBrowserFrameState;

typedef enum MMStudioBrowserEffect
{
    MM_STUDIO_BROWSER_DRAW_FRAME, MM_STUDIO_BROWSER_SHOW_PAGE, MM_STUDIO_BROWSER_CHANGE_HIGHLIGHT,
    MM_STUDIO_BROWSER_PREVIEW, MM_STUDIO_BROWSER_REFRESH, MM_STUDIO_BROWSER_RESOLVE_THUMBNAIL
} MMStudioBrowserEffect;

enum { MM_STUDIO_BROWSER_HIGHLIGHT_REJECTED = 2 };

typedef struct MMStudioBrowserRequest
{
    long frame, thumbnail, source, page, pages;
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

#ifdef __cplusplus
}
#endif
#endif
