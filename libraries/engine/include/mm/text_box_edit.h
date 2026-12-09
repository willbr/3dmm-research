/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_TEXT_BOX_EDIT_H
#define MM_ENGINE_TEXT_BOX_EDIT_H
#include "scene_runtime.h"
#include "text_box_runtime.h"
#include "text_copy.h"
#include "text_document.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { MM_BOX_UNDO_TYPE, MM_BOX_UNDO_SIZE, MM_BOX_UNDO_HIDE, MM_BOX_UNDO_EDIT, MM_BOX_UNDO_COLOR };
enum { MM_BOX_TEXT_COLOR, MM_BOX_TEXT_HEIGHT, MM_BOX_TEXT_STYLE, MM_BOX_TEXT_FONT };
enum { MM_BOX_UNDO_LIMIT, MM_BOX_BAD_TEXT_VIEW };
typedef struct MMTextBoxUndo
{
    int kind, story;
    MMI32 index, first, end;
    MMU32 color;
    MMTextBoxBounds bounds;
    void *edit; /* retained wrapped document undo record */
} MMTextBoxUndo;
typedef struct MMTextBoxClipboard
{
    MMTextCopySnapshot text;
    MMTextBoxBounds bounds;
    MMI32 font, height;
    MMU32 background;
    int story;
} MMTextBoxClipboard;
typedef struct MMTextBoxRevision
{
    MMTextBoxClipboard content;
    MMMovieTitle font_name;
    MMI32 width, font_system;
    MMI32 first, end;
} MMTextBoxRevision;
typedef struct MMTextBoxRevisionMetadata
{
    MMI32 width, font_system;
    const void *font_name;
    MMU32 font_count;
    unsigned font_unit;
} MMTextBoxRevisionMetadata;
typedef enum MMTextBoxEditOperation
{
    MM_BOX_ALLOCATE, MM_BOX_INITIALIZE, MM_BOX_RELEASE, MM_BOX_RETAIN,
    MM_BOX_INPUT_BOUNDS, MM_BOX_UNDO_MAXIMUM, MM_BOX_SET_UNDO_LIMIT,
    MM_BOX_PUBLISH, MM_BOX_DIAGNOSTIC,
    MM_BOX_SUSPEND_UNDO, MM_BOX_RESUME_UNDO, MM_BOX_CHARACTERS, MM_BOX_REPLACE,
    MM_BOX_SET_TYPE, MM_BOX_ALLOCATE_UNDO, MM_BOX_ADD_UNDO, MM_BOX_PARENT_ADD_UNDO,
    MM_BOX_CLEAR_UNDO, MM_BOX_PARENT_CLEAR_UNDO, MM_BOX_SHOW, MM_BOX_HIDE, MM_BOX_REMOVE,
    MM_BOX_SCENE_BOX, MM_BOX_VIEW, MM_BOX_CHECK_TEXT_VIEW, MM_BOX_APPLY_CHARACTER,
    MM_BOX_ACTIVE_VIEW, MM_BOX_SELECTION, MM_BOX_FETCH_CHARACTER, MM_BOX_PUBLISH_CHARACTER,
    MM_BOX_PUBLISH_MASK, MM_BOX_WORKSPACE,
    MM_BOX_SET_BOUNDS, MM_BOX_ADD, MM_BOX_SELECT, MM_BOX_ATTACH_MOUSE,
    MM_BOX_UNDO_SCENE, MM_BOX_UNDO_FRAME, MM_BOX_CURRENT_SCENE, MM_BOX_SWITCH_SCENE,
    MM_BOX_STORY, MM_BOX_GET_BOUNDS, MM_BOX_POSITION_VIEW,
    MM_BOX_GOTO, MM_BOX_FLUSH, MM_BOX_REPLAY_EDIT
} MMTextBoxEditOperation;
typedef struct MMTextBoxEditRequest
{
    void *object, *other;
    MMI32 value, second;
    MMU32 word;
    MMTextBoxBounds bounds;
    MMTextCharacter character, difference;
} MMTextBoxEditRequest;
struct MMSceneSelectionServices;
typedef void (*MMTextBoxSelectionApply)(void *caption, const struct MMSceneSelectionServices *);
struct MMSceneContentServices;
typedef int (*MMTextBoxSceneApply)(void *caption, const struct MMSceneContentServices *, void *);
/* Lend the live caption and its current scene for one synchronous operation. */
typedef int (*MMTextBoxSceneScope)(void *, MMTextBoxSceneApply, void *);
typedef int (*MMTextBoxSnapshotCapture)(MMTextCopySnapshot *, MMPieceTable *, const MMTextCollection *properties,
                                        const MMTextCollection *arguments, unsigned unit);
typedef struct MMTextBoxEditServices
{
    void *context;
    /* Synchronous native primitives: 1/0 for success/ordinary false, negative
     * for errors. Never unwind across C. Queries fill their named request
     * fields and leave others unchanged. Allocation returns object or null;
     * PUBLISH writes the caller's output immediately (including null).
     * Metadata/runtime/undo/clipboard views below are borrowed plain C storage;
     * view access itself never throws. Ordinary failure cleanup is operation
     * specific. Exceptions retain the original completed prefix, with no newly
     * introduced rollback or owner release.
     * Request field conventions:
     * - document/view/undo operations receive object; ADD_UNDO receives the
     *   record in object and text in other; REPLACE receives destination/source
     *   in object/other and source/destination counts in value/second;
     * - INPUT_BOUNDS returns presence in value and bounds; UNDO_LIMIT uses value;
     * - SCENE_BOX receives index in value, text in other for document calls;
     *   VIEW/ACTIVE_VIEW return object; CHECK_TEXT_VIEW receives value=1 for
     *   a text-box view, 0 for a generic text view, then returns a boolean;
     * - SELECTION returns value/second; FETCH_CHARACTER receives cp in value
     *   and returns character/end in character/second; APPLY_CHARACTER receives
     *   character/difference; publication uses character or word (mask);
     * - WORKSPACE returns width/height in value/second; ALLOCATE_UNDO receives
     *   kind in value; UNDO_FRAME/UNDO_SCENE/CURRENT_SCENE return value;
     *   SWITCH_SCENE/GOTO receive value; REPLAY_EDIT receives record,
     *   document and undo boolean in object/other/value. */
    int (*call)(void *, MMTextBoxEditOperation, MMTextBoxEditRequest *);
    MMTextBoxState *(*state)(void *, void *);
    MMTextBoxRuntime *(*runtime)(void *, void *);
    MMTextBoxUndo *(*undo)(void *, void *);
    /* On success, return an owned document and its borrowed, empty payload. */
    int (*allocate_clipboard)(void *, void **document, MMTextBoxClipboard **payload);
    /* Lend the live text and style tables for a synchronous capture into an empty snapshot. */
    int (*with_snapshot_source)(void *, void *text, MMTextBoxSnapshotCapture, MMTextCopySnapshot *);
    /* Lend the live rich-copy services or the detached document's exact storage. */
    int (*with_snapshot_copy)(void *, void *text, const MMTextCopySnapshot *, MMU32 flags, MMTextCopySnapshotApply);
    int (*with_snapshot_restore)(void *, void *text, const MMTextCopySnapshot *, MMTextCopySnapshotRestore);
    /* The read borrows counted font units until the next host call. The apply
     * copies the name and layout into the detached document synchronously. */
    int (*read_revision_metadata)(void *, void *text, MMTextBoxRevisionMetadata *);
    int (*apply_revision_metadata)(void *, void *text, const MMTextBoxRevisionMetadata *);
    int (*read_font_defaults)(void *, void *text, MMTextFontDefaults *);
    int (*write_font_defaults)(void *, void *text, const MMTextFontDefaults *);
    int (*set_initial_width)(void *, void *text, MMI32 width);
    int (*read_background)(void *, void *text, MMU32 *);
    int (*with_background)(void *, void *text, MMU32 color, MMU32 flags, MMTextDocumentBackgroundApply);
    MMU32 black, clear, update;
    /* Borrow the scene of a caption, or the current scene for undo when text is null. */
    const struct MMSceneOwner *(*scene_owner)(void *, void *text);
    /* Guarded runtime scope supplies type, bounds, visibility, seeking and mouse placement. */
    int (*with_runtime)(void *, void *text, MMTextBoxRuntimeApply, void *);
    /* Borrow the current scene's selection services for a synchronous operation. */
    int (*with_selection)(void *, void *text, MMTextBoxSelectionApply);
    /* Lend the caption's scene or its destination while the caption is detached. */
    int (*with_scene)(void *, void *text, MMTextBoxSceneApply, void *);
    /* Lend the active scene runtime after switching during undo. Keep the
     * guard installed throughout the operation and return a negative host error. */
    int (*with_scene_runtime)(void *, MMSceneRuntimeApply, void *);
} MMTextBoxEditServices;
typedef int (*MMTextBoxEditApply)(void *caption, const MMTextBoxEditServices *, void *);
typedef int (*MMTextBoxEditScope)(void *caption, MMTextBoxEditApply, void *);
/* New caption bounds are read through INPUT_BOUNDS after initialization.
 * Detached copies use their saved bounds in the same factory. Constructors
 * publish null first, then the completed owner. Duplicate instead
 * publishes the new document before suspension/replacement and nulls on failure. */
int mm_text_box_create(void *scene, int story, const MMTextBoxEditServices *);
typedef struct MMTextBoxLoadTarget
{
    void *document;
    MMTextBoxState *state;
    MMTextBoxRuntime *runtime;
} MMTextBoxLoadTarget;
typedef struct MMTextBoxLoadServices
{
    void *context;
    int (*create)(void *, MMTextBoxLoadTarget *);
    int (*materialize)(void *, void *, const struct MMMovieArchiveEditor *, const MMTextChunk *);
    void (*release)(void *, void *);
    void (*bad_file)(void *);
} MMTextBoxLoadServices;
/* Validate the header and rich-text link before allocation. Return 1 and
 * transfer the attached document on success. Otherwise leave output null,
 * release a partial document and preserve a negative host status. */
int mm_text_box_read_document(void *scene, MMU32 number, const struct MMMovieArchiveEditor *,
                              const MMTextBoxLoadServices *, void **output);
struct MMResourceCache;
struct MMMovieArchiveText;
int mm_text_box_read_cache(void *scene, MMU32 number, struct MMResourceCache *, const struct MMMovieArchiveText *,
                           const MMTextBoxLoadServices *, void **output);
int mm_text_box_duplicate(void *source, const MMTextBoxEditServices *);
/* A detached or unregistered caption leaves the output untouched. */
int mm_text_box_index(void *text, MMI32 *index, const MMTextBoxEditServices *);
/* Change kind is UNDO_TYPE or UNDO_COLOR. Register the matching record before
 * applying; selection kinds below are TEXT_COLOR/HEIGHT/STYLE/FONT.
 * A hide at/before first delegates to scene removal without a hide record.
 * show clears movie undo only on success, retaining the original behavior. */
int mm_text_box_change(void *text, int kind, MMU32 value, const MMTextBoxEditServices *);
int mm_text_box_show_edit(void *text, const MMTextBoxEditServices *);
int mm_text_box_hide_edit(void *text, const MMTextBoxEditServices *);
/* Apply changes without registering a second undo record. */
int mm_text_box_set_type_for_edit(void *text, int story, const MMTextBoxEditServices *);
int mm_text_box_set_background_for_edit(void *text, MMU32 color, MMU32 flags, const MMTextBoxEditServices *);
int mm_text_box_set_bounds_for_edit(void *text, const MMTextBoxBounds *, const MMTextBoxEditServices *);
int mm_text_box_show_for_edit(void *text, const MMTextBoxEditServices *);
int mm_text_box_hide_for_edit(void *text, const MMTextBoxEditServices *);
int mm_text_box_select_for_edit(void *text, const MMTextBoxEditServices *);
int mm_text_box_add_edit_undo(void *text, void *record, const MMTextBoxEditServices *);
int mm_text_box_clear_edit_undo(void *text, const MMTextBoxEditServices *);
int mm_text_box_apply_selection(void *text, int kind, MMU32 value, const MMTextBoxEditServices *);
int mm_text_box_fetch_selection(void *text, const MMTextBoxEditServices *);
int mm_text_box_wrap_undo(void *record, const MMTextBoxEditServices *);
/* The source caption is borrowed. On success, output owns a clipboard document
 * containing its text and style data. On failure, output is null.
 * Paste creates a caption at the destination frame through the normal add/undo path. */
int mm_text_box_clipboard_create(void *text, const MMTextBoxEditServices *, void **output);
typedef int (*MMTextBoxCreateClipboardApply)(void *text, const MMTextBoxEditServices *, void **output);
void mm_text_box_clipboard_dispose(MMTextBoxClipboard *);
int mm_text_box_clipboard_paste(const MMTextBoxClipboard *, const MMTextBoxEditServices *);
typedef int (*MMTextBoxPasteApply)(const MMTextBoxClipboard *, const MMTextBoxEditServices *);
/* Capture into an empty revision. Failure leaves it untouched. Rebuild returns
 * a detached owner. Its scene supplies frame state on insertion. */
int mm_text_box_revision_capture(void *text, MMTextBoxRevision *, const MMTextBoxEditServices *);
int mm_text_box_revision_rebuild(const MMTextBoxRevision *, void **text, const MMTextBoxEditServices *);
typedef int (*MMTextBoxRevisionCapture)(void *text, MMTextBoxRevision *, const MMTextBoxEditServices *);
typedef int (*MMTextBoxRevisionRebuild)(const MMTextBoxRevision *, void **text, const MMTextBoxEditServices *);
void mm_text_box_revision_dispose(MMTextBoxRevision *);

enum
{
    MM_BOX_CLIP_UNKNOWN,
    MM_BOX_CLIP_CUT,
    MM_BOX_CLIP_COPY,
    MM_BOX_CLIP_PASTE,
    MM_BOX_CLIP_CUT_TOOL,
    MM_BOX_CLIP_COPY_TOOL,
    MM_BOX_CLIP_PASTE_TOOL
};
enum { MM_BOX_CLIP_USE_PARENT, MM_BOX_CLIP_ENABLED, MM_BOX_CLIP_DISABLED };
enum { MM_BOX_CLIP_UNSUPPORTED, MM_BOX_CLIP_NOTHING, MM_BOX_CLIP_BAD_TOOL };
typedef enum MMTextBoxClipboardOperation
{
    MM_BOX_CLIP_BOX_SELECTED,
    MM_BOX_CLIP_TEXT_SELECTED,
    MM_BOX_CLIP_EMPTY,
    MM_BOX_CLIP_CAN_PASTE_TEXT,
    MM_BOX_CLIP_HAS_ACTOR,
    MM_BOX_CLIP_HAS_BOX,
    MM_BOX_CLIP_GET_ACTOR,
    MM_BOX_CLIP_GET_BOX,
    MM_BOX_CLIP_ROUTE_ONLY,
    MM_BOX_CLIP_RELEASE,
    MM_BOX_CLIP_PUBLISH,
    MM_BOX_CLIP_EDIT_TEXT,
    MM_BOX_CLIP_COLLAPSE,
    MM_BOX_CLIP_CUE,
    MM_BOX_CLIP_FORWARD,
    MM_BOX_CLIP_DIAGNOSTIC
} MMTextBoxClipboardOperation;
typedef struct MMTextBoxClipboardRequest
{
    void *object;
    int action, inline_text;
} MMTextBoxClipboardRequest;
struct MMMovieContentServices;
typedef int (*MMMovieContentApply)(const struct MMMovieContentServices *);
typedef struct MMTextBoxClipboardServices
{
    void *context;
    int (*call)(void *, MMTextBoxClipboardOperation, MMTextBoxClipboardRequest *);
    /* Borrow the current movie and scene after capturing a whole-caption cut. */
    int (*with_movie)(void *, MMMovieContentApply);
    /* Lend the source caption and its edit services to produce an owned document. */
    int (*with_create)(void *, MMTextBoxCreateClipboardApply, void **document);
    /* Lend the clipboard document and destination edit services synchronously. */
    int (*with_paste)(void *, void *document, MMTextBoxPasteApply);
} MMTextBoxClipboardServices;

typedef int (*MMTextBoxClipboardDispatch)(int action, int inline_text, const MMTextBoxClipboardServices *);
/* Lend the active view's clipboard services for one synchronous dispatch. */
typedef int (*MMTextBoxClipboardScope)(void *, MMTextBoxClipboardDispatch, int action, int inline_text);

/* Synchronous callbacks return 1/0 or a negative error. Successful GET returns
 * an owned clipboard document. PUBLISH retains its document. EDIT_TEXT
 * and CUE receive the logical action; DIAGNOSTIC receives its code in action.
 * Negative results preserve the completed native prefix. */
int mm_text_box_clipboard_command(int command, const MMTextBoxClipboardServices *);
int mm_text_box_clipboard_enable(int command, const MMTextBoxClipboardServices *);
int mm_text_box_clipboard_click(int action, int inline_text, const MMTextBoxClipboardServices *);

int mm_text_box_apply_scene_index(void *caption, const struct MMSceneContentServices *, void *index);
int mm_text_box_apply_scene_removal(void *caption, const struct MMSceneContentServices *, void *);

/* Studio's movie tool numbers, also used for cursors and sound cues. */
enum
{
    MM_BOX_TOOL_COPY_OBJECT = 12, MM_BOX_TOOL_CUT_OBJECT, MM_BOX_TOOL_PASTE_OBJECT,
    MM_BOX_TOOL_MOVE = 17, MM_BOX_TOOL_VERTICAL, MM_BOX_TOOL_HORIZONTAL, MM_BOX_TOOL_FALLING, MM_BOX_TOOL_RISING,
    MM_BOX_TOOL_DELETE_SCENE = 22, MM_BOX_TOOL_IBEAM, MM_BOX_TOOL_CHOP_SCENE, MM_BOX_TOOL_CHOP_BACK,
    MM_BOX_TOOL_CUT_TEXT, MM_BOX_TOOL_COPY_TEXT, MM_BOX_TOOL_PASTE_TEXT,
    MM_BOX_TOOL_DELETE = 32, MM_BOX_TOOL_PAINT, MM_BOX_TOOL_FILL, MM_BOX_TOOL_STORY, MM_BOX_TOOL_CREDIT,
    MM_BOX_TOOL_FONT = 42, MM_BOX_TOOL_STYLE, MM_BOX_TOOL_SIZE
};
enum { MM_BOX_POINTER_DOWN = 1, MM_BOX_POINTER_HELD = 2 };
typedef enum MMTextBoxToolOperation
{
    MM_BOX_TOOL_SET_VIEW, MM_BOX_TOOL_SET_STUDIO, MM_BOX_TOOL_TRACK_SELECTION, MM_BOX_TOOL_POINTER,
    MM_BOX_TOOL_CLICKED, MM_BOX_TOOL_READ_TOOL, MM_BOX_TOOL_SOUND,
    MM_BOX_TOOL_READ_FORMAT
} MMTextBoxToolOperation;
typedef struct MMTextBoxToolRequest
{
    int value;
    MMI32 index;
    MMU32 word;
} MMTextBoxToolRequest;
typedef struct MMTextBoxToolServices
{
    void *context;
    /* POINTER and READ_TOOL return live values in value. CLICKED receives
     * the scene index and the press/release flag. SOUND receives the tool
     * and Shift flag in value/word.
     * READ_FORMAT receives a text property kind in value and returns its
     * word. The edit scope supplies the caption view handling the pointer.
     * Ordinary refusals still consume the pointer command. A negative result
     * stops dispatch at the current operation. */
    int (*call)(void *, MMTextBoxToolOperation, MMTextBoxToolRequest *);
    MMTextBoxClipboardScope with_clipboard;
    MMTextBoxSceneScope with_scene;
    int (*with_edit)(void *, MMTextBoxEditApply, void *);
} MMTextBoxToolServices;

int mm_text_box_tool_clipboard(int tool);
int mm_text_box_tool_cursor(int tool);
int mm_text_box_tool_hits(int tool, int text_mode);
int mm_text_box_tool_edit(int tool, MMI32 inserted, MMI32 deleted, const MMTextBoxToolServices *);
int mm_text_box_tool_track(int tool, const MMTextBoxToolServices *);
#ifdef __cplusplus
}
#endif
#endif
