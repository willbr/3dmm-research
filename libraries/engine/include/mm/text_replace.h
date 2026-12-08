/* Plain/rich text replacement transactions over piece tables and virtual services. */
#ifndef MM_ENGINE_TEXT_REPLACE_H
#define MM_ENGINE_TEXT_REPLACE_H
#include "text_format.h"
#include "text_selection.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_TEXT_REPLACE_BYTES,
        MM_TEXT_REPLACE_LOCATION,
        MM_TEXT_REPLACE_STREAM
    };
    enum
    {
        MM_TEXT_REPLACE_BAD_LOCATION,
        MM_TEXT_REPLACE_BAD_SOURCE,
        MM_TEXT_REPLACE_PARA_BEFORE,
        MM_TEXT_REPLACE_PARA_AFTER
    };
    typedef struct MMTextReplaceRequest
    {
        int kind, copy, system;
        const void *data;
        MMTextLocation location;
        void *stream;
        MMI32 source, inserted, at, deleted;
        MMU32 flags;
    } MMTextReplaceRequest;
    typedef struct MMTextReplaceBaseServices
    {
        void *context;
        int (*translate)(void *, MMTextLocation *owned, int system);
        MMPieceTable *(*destination)(void *context);
        MMPieceTable *(*pieces)(void *stream);
        int (*invalidate)(void *, MMI32 at, MMI32 inserted, MMI32 deleted);
        void (*validate)(void *);
        int (*notify)(void *, MMI32 at, MMI32 inserted, MMI32 deleted, MMU32 flags);
        const MMBlockFileServices *files; /* Retains the location across translation and insertion. */
    } MMTextReplaceBaseServices;
    typedef struct MMTextReplaceRichServices
    {
        void *context;
        MMTextReplaceBaseServices base;
        MMTextFormatEditServices edit;
        int has_character, has_paragraph;
        MMI32 (*characters)(void *);
        int (*replace_base)(void *, const MMTextReplaceRequest *);
        int (*replace_virtual)(void *, const MMTextReplaceRequest *);
        int (*adjust)(void *, MMI32 at, MMI32 inserted, MMI32 deleted);
        void (*validate_apply)(void *, MMI32 at, MMI32 span);
        void (*too_much)(void *), (*diagnostic)(void *, int);
        int (*notify)(void *, MMI32 at, MMI32 inserted, MMI32 deleted, MMU32 flags);
    } MMTextReplaceRichServices;
    /* Native units are 1/2 bytes, with valid source/destination ranges. Locations
     * acquire an independent mutable file reference and release its final owner on
     * every exit. Base locations release after cache/validation/notification effects;
     * rich success releases its translated view before map adjustment/undo commit.
     * Ordinary failures cancel only established undo, retaining prior dirty/text effects.
     * Negative native exception results retain partial edit/reference effects without
     * added cancellation/rollback, while releasing owned file locations. */
    int mm_text_replace_base(unsigned unit, const MMTextReplaceRequest *, const MMTextReplaceBaseServices *);
    int mm_text_replace_rich(unsigned unit, int system, const MMTextReplaceRequest *,
                             const MMTextReplaceRichServices *);
    /* Formatted replacement generates deltas before undo, reserves before setup,
     * dispatches through virtual unformatted replacement, then applies its batches.
     * Paragraph batches use contained old/new ranges and expanded undo extents.
     * These services use the same synchronous exception contract as text_format.h. */
    int mm_text_replace_formatted(unsigned unit, int system, const MMTextReplaceRequest *,
                                  const MMTextReplaceRichServices *);
    /* The legacy formatted-location wrapper forwards the original BYTE count as
     * the core insertion count, even after translation; it is not silently repaired.
     * Copying is disabled if this wrapper's translation replaces the source owner. */
    int mm_text_replace_formatted_location(unsigned unit, int system, const MMTextReplaceRequest *,
                                           const MMTextReplaceRichServices *);

    typedef struct MMTextInsertionStyleServices
    {
        int (*paragraph_start)(void *, MMI32 position, int *);
        int (*step)(void *, MMI32 position, int forward, MMI32 *);
        int (*length)(void *, MMI32 *);
        int (*read)(void *, MMI32 position, void *style);
    } MMTextInsertionStyleServices;
    /* A selected range uses the lower endpoint. At an interior caret, use
     * the previous character unless this starts a nonempty paragraph. The
     * view supplies its native editing style. */
    int mm_text_view_fetch_style(MMI32 first, MMI32 end, void *style, const MMTextInsertionStyleServices *, void *);
    int mm_text_view_ensure_style(const MMTextSelection *, int *valid, void *style,
                                 const MMTextInsertionStyleServices *, void *);

    typedef struct MMTextViewReplaceServices
    {
        int (*hide)(void *);
        int (*cached_style)(void *, void *style);
        int (*range_style)(void *, MMI32 first, MMI32 end, void *style);
        int (*replace)(void *, void *characters, MMI32 inserted, MMI32 at, MMI32 deleted, void *style);
        int (*caret)(void *, MMI32 at);
        int (*reveal)(void *);
        int (*remember_style)(void *, const void *style);
    } MMTextViewReplaceServices;
    /* A null style selects plain-text replacement. For rich text, the current
     * selection uses its cached typing style, which is restored after caret
     * movement and reveal. Other ranges fetch their editing style. Callbacks
     * return positive on success and nonpositive on failure. A failure stops
     * subsequent effects in place. */
    int mm_text_view_replace(void *characters, MMI32 inserted, MMI32 first, MMI32 end,
                             const MMTextSelection *, void *style, const MMTextViewReplaceServices *, void *);

    enum { MM_TEXT_KEY_BATCH_LIMIT = 64, MM_TEXT_KEY_BATCH_CAPACITY = MM_TEXT_KEY_BATCH_LIMIT + 1 };
    typedef struct MMTextKeyEvent
    {
        int action;
        MMU32 character, modifiers;
        MMI32 repeat;
    } MMTextKeyEvent;

    typedef struct MMTextKeyEditServices
    {
        int (*next)(void *, MMTextKeyEvent *);
        int (*replace)(void *, void *characters, MMI32 count, MMI32 anchor, MMI32 focus);
        int (*navigate)(void *, const MMTextKeyEvent *);
        int (*length)(void *, MMI32 *);
        int (*step)(void *, MMI32 character, int forward, int word, MMI32 *);
    } MMTextKeyEditServices;

    /* Buffer typed units until the batch fills or an action is consumed. The
     * caller supplies MM_TEXT_KEY_BATCH_CAPACITY units of writable storage.
     * With CRLF enabled, a CR in the last slot may use the extra unit for LF.
     * Replacement may update the live selection before the action. A refused
     * insertion still allows the action. A negative callback stops dispatch. */
    int mm_text_edit_keys(const MMTextKeyEvent *, unsigned unit, int crlf, int rich, void *buffer,
                          const MMTextSelection *, const MMTextKeyEditServices *, void *);
#ifdef __cplusplus
}
#endif
#endif
