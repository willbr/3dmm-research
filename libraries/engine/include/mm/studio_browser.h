#ifndef MM_ENGINE_STUDIO_BROWSER_H
#define MM_ENGINE_STUDIO_BROWSER_H
#include "browser_thumbnail.h"
#include "pixel_raster.h"
#include "rollcall_storage.h"
#include "string_value.h"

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

/* Only a frame displaying the override item writes the requested ID. */
int mm_studio_browser_frame_override(const MMStudioBrowserState *, long frame, long *control);

typedef struct MMStudioBrowserTextRow
{
    long parent, control;
    int horizontal, vertical;
    MMPixelRect absolute, relative;
} MMStudioBrowserTextRow;

typedef struct MMStudioBrowserTextRowServices
{
    void *context;
    int (*create)(void *, const MMStudioBrowserTextRow *);
} MMStudioBrowserTextRowServices;

/* Attach a label to every frame, including slots that start out empty.
 * A failed row stops creation. The host's browser tree owns attached rows. */
int mm_studio_browser_create_text_rows(const MMStudioBrowserState *, long first_parent, MMI32 inset_x, MMI32 inset_y,
                                      const MMStudioBrowserTextRowServices *);

typedef enum MMStudioBrowserLabelKind
{
    MM_STUDIO_BROWSER_LABEL_TEXT, MM_STUDIO_BROWSER_LABEL_NAMED, MM_STUDIO_BROWSER_LABEL_FONT
} MMStudioBrowserLabelKind;

typedef struct MMStudioBrowserLabelServices
{
    void *context;
    /* Label text is borrowed for this call. A null label clears the control. */
    int (*set_text)(void *, const MMStringValue *);
    int (*set_font)(void *, MMI32 font, int horizontal, int vertical);
} MMStudioBrowserLabelServices;

/* Named rows resolve the thumbnail's label index. They still succeed when
 * the control is unavailable. Font rows style the label after setting text. */
int mm_studio_browser_draw_label(const MMStringTable *, const MMArray *thumbnails, long index,
                                MMStudioBrowserLabelKind, const MMStudioBrowserLabelServices *);
int mm_studio_browser_clear_label(const MMStudioBrowserLabelServices *);
int mm_studio_browser_label_font(const MMStringTable *, long index, MMI32 *font);

enum { MM_STUDIO_BROWSER_STYLE_ROOT = 0x54595448UL }; /* TYTH */

typedef enum MMStudioBrowserPopupKind
{
    MM_STUDIO_BROWSER_POPUP_THUMBNAILS, MM_STUDIO_BROWSER_POPUP_STYLE, MM_STUDIO_BROWSER_POPUP_FONT
} MMStudioBrowserPopupKind;

typedef struct MMStudioBrowserPopupServices
{
    void *context;
    int (*measure)(void *, int use_frame_parent, MMPixelRect *row, MMPixelRect *absolute);
    int (*position)(void *, const MMPixelRect *absolute);
} MMStudioBrowserPopupServices;

typedef struct MMStudioBrowserPopupPayload
{
    MMI32 first, second;
} MMStudioBrowserPopupPayload;

typedef enum MMStudioBrowserPopupOpenEffect
{
    MM_STUDIO_BROWSER_POPUP_BUILD, MM_STUDIO_BROWSER_POPUP_ALLOCATE, MM_STUDIO_BROWSER_POPUP_RETAIN_LABELS,
    MM_STUDIO_BROWSER_POPUP_BIND_GRAPHICS, MM_STUDIO_BROWSER_POPUP_INITIALIZE, MM_STUDIO_BROWSER_POPUP_REGISTER,
    MM_STUDIO_BROWSER_POPUP_DRAW, MM_STUDIO_BROWSER_POPUP_BIND_COMMAND, MM_STUDIO_BROWSER_POPUP_RESIZE,
    MM_STUDIO_BROWSER_POPUP_RELEASE
} MMStudioBrowserPopupOpenEffect;

typedef struct MMStudioBrowserPopupOpenPolicy
{
    int wrap;
    long scroll_step, handler_priority;
} MMStudioBrowserPopupOpenPolicy;

typedef struct MMStudioBrowserPopupOpenServices
{
    void *context;
    int (*effect)(void *, MMStudioBrowserPopupOpenEffect, const MMStudioBrowserPopupOpenPolicy *);
} MMStudioBrowserPopupOpenServices;

/* After successful allocation, a failed effect releases the popup and its
 * native registrations. On success the host retains the popup. */
int mm_studio_browser_open_popup(MMStudioBrowserPopupKind, const MMStudioBrowserPopupOpenServices *);
MMStudioBrowserPopupKind mm_studio_browser_popup_kind(MMU32 root);
/* Scrolling popups keep their bounds. Font rows measure the frame parent. */
int mm_studio_browser_resize_popup(long count, long capacity, int anchor_bottom, MMStudioBrowserPopupKind,
                                   const MMStudioBrowserPopupServices *);
/* Style matches keep the last row whose mask and value match. Missing
 * thumbnail selections request the native warning when a value was supplied. */
long mm_studio_browser_find_popup(MMStudioBrowserPopupKind, const MMArray *, MMBrowserThumbnailKey,
                                  MMI32 value, MMI32 source, int *warn);
int mm_studio_browser_popup_payload(MMStudioBrowserPopupKind, const MMArray *, const MMStringTable *,
                                    long index, long source, MMStudioBrowserPopupPayload *);

typedef struct MMStudioBrowserGraphicServices
{
    void *context;
    /* A null control requests a generated ID. Centering also reads parent bounds. */
    int (*create)(void *, MMU32 number, const long *control, MMPixelRect *absolute, MMPixelRect *parent);
    int (*position)(void *, const MMPixelRect *absolute);
} MMStudioBrowserGraphicServices;

int mm_studio_browser_draw_graphic(const MMStudioBrowserState *, MMU32 number, MMI32 offset_x, MMI32 offset_y,
                                  int center, const MMStudioBrowserGraphicServices *);

typedef struct MMStudioBrowserRollCallServices
{
    void *context;
    const MMStudioBrowserGraphicServices *graphic;
    long actor_help, prop_help;
    int (*text)(void *, const long *control, int vertical, const MMStringValue *name);
    int (*help)(void *, long slot, const MMStringValue *name);
} MMStudioBrowserRollCallServices;

/* A missing text control still publishes its rollover label. Clearing a
 * hidden row sends a null name. Callback text is valid for the call. */
int mm_studio_browser_draw_rollcall(const MMStudioBrowserState *, const MMRollCallTable *, int props, MMI32 thumbnail,
                                    MMI32 inset_x, MMI32 inset_y, const MMStudioBrowserRollCallServices *);
int mm_studio_browser_clear_rollcall_help(long frame, int props, const MMStudioBrowserRollCallServices *);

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

typedef enum MMStudioBrowserLaunchKind
{
    MM_STUDIO_LAUNCH_BACKGROUND, MM_STUDIO_LAUNCH_CAMERA, MM_STUDIO_LAUNCH_PROP, MM_STUDIO_LAUNCH_ACTOR,
    MM_STUDIO_LAUNCH_ACTION, MM_STUDIO_LAUNCH_SORTER, MM_STUDIO_LAUNCH_EFFECT, MM_STUDIO_LAUNCH_SPEECH,
    MM_STUDIO_LAUNCH_MUSIC, MM_STUDIO_LAUNCH_IMPORT_EFFECT, MM_STUDIO_LAUNCH_IMPORT_SPEECH,
    MM_STUDIO_LAUNCH_IMPORT_MUSIC, MM_STUDIO_LAUNCH_ROLL_CALL_PROP, MM_STUDIO_LAUNCH_ROLL_CALL_ACTOR,
    MM_STUDIO_LAUNCH_COUNT
} MMStudioBrowserLaunchKind;

typedef enum MMStudioBrowserFamily
{
    MM_STUDIO_BROWSER_BACKGROUNDS, MM_STUDIO_BROWSER_CAMERAS, MM_STUDIO_BROWSER_TEMPLATES,
    MM_STUDIO_BROWSER_ACTIONS, MM_STUDIO_BROWSER_SCENE_SORTER, MM_STUDIO_BROWSER_SOUNDS,
    MM_STUDIO_BROWSER_IMPORT_SOUNDS, MM_STUDIO_BROWSER_ROLL_CALL
} MMStudioBrowserFamily;

typedef enum MMStudioBrowserLaunchEffect
{
    MM_STUDIO_LAUNCH_BUSY, MM_STUDIO_LAUNCH_HAS_MOVIE, MM_STUDIO_LAUNCH_PREPARE_CONTEXTS,
    MM_STUDIO_LAUNCH_HAS_SCENE, MM_STUDIO_LAUNCH_CHECK_TEMPLATE_SCENE, MM_STUDIO_LAUNCH_READ_BACKGROUND,
    MM_STUDIO_LAUNCH_READ_ACTION, MM_STUDIO_LAUNCH_READ_SOUND_TOOL, MM_STUDIO_LAUNCH_FIND_CONTEXT,
    MM_STUDIO_LAUNCH_NEW_CONTEXT, MM_STUDIO_LAUNCH_CREATE, MM_STUDIO_LAUNCH_PREPARE_ACTIONS,
    MM_STUDIO_LAUNCH_PREPARE_ROLL_CALL, MM_STUDIO_LAUNCH_INITIALIZE, MM_STUDIO_LAUNCH_DRAW,
    MM_STUDIO_LAUNCH_SAVE_CONTEXT, MM_STUDIO_LAUNCH_PUBLISH_ROLL_CALL, MM_STUDIO_LAUNCH_DROP_CONTEXT,
    MM_STUDIO_LAUNCH_DROP_BROWSER, MM_STUDIO_LAUNCH_VISIBLE, MM_STUDIO_LAUNCH_OPEN_SORTER,
    MM_STUDIO_LAUNCH_SORTER_ERROR, MM_STUDIO_LAUNCH_UNKNOWN
} MMStudioBrowserLaunchEffect;

typedef struct MMStudioBrowserLaunch
{
    MMStudioBrowserFamily family;
    MMBrowserThumbnailKey key;
    MMU32 root_type, child_type;
    MMI32 sound_style;
    int prop;
    long id, selection, source, first;
    MMU32 root_number;
} MMStudioBrowserLaunch;

typedef struct MMStudioBrowserLaunchRequest
{
    MMStudioBrowserLaunch browser;
    MMTag tag;  /* Current background event or sound tool, according to the read. */
    MMU32 background_number; /* The loaded background's chunk number. */
    long camera, action;
    int enabled;
} MMStudioBrowserLaunchRequest;

typedef struct MMStudioBrowserLaunchServices
{
    void *context;
    int (*effect)(void *, MMStudioBrowserLaunchEffect, MMStudioBrowserLaunchRequest *);
} MMStudioBrowserLaunchServices;

/* The native IDs are indexed by MMStudioBrowserLaunchKind. Ordinary effects
 * return positive on success, zero on failure or absence, and negative on a
 * fatal error. Context creation is optional, and an ordinary draw failure is
 * advisory. After starting the busy cursor, the controller ends it and drops
 * its temporary context reference. SAVE_CONTEXT transfers that reference if
 * newly published.
 * The scene sorter reports its own failure and leaves browser visibility alone. */
int mm_studio_browser_launch(long id, long product_source, const long ids[MM_STUDIO_LAUNCH_COUNT],
                             const MMStudioBrowserLaunchServices *);

#ifdef __cplusplus
}
#endif
#endif
