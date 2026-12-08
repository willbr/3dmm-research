/* Byte-stream editor cache and line indexing. */
#ifndef MM_ENGINE_BYTE_TEXT_H
#define MM_ENGINE_BYTE_TEXT_H
#include "piece_table.h"
#include "text_selection.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum { MM_BYTE_TEXT_CACHE_BYTES = 512 };
    typedef struct MMByteTextView
    {
        MMCollectionStorage storage;
        MMArray lines;
        MMI32 cache_first, cache_end;
        unsigned char cache[MM_BYTE_TEXT_CACHE_BYTES];
    } MMByteTextView;
    /* Owns fixed-width line offsets. Initialize before use, without copying;
     * dispose also accepts zeroed state or a failed initialization. */
    int mm_byte_text_init(MMByteTextView *, const MMStorageAllocator *, int trash_unused);
    int mm_byte_text_dispose(MMByteTextView *);
    /* All positions are byte offsets. Failed file reads remain readable as the
     * piece reader's poison. Fetch/line queries leave the result on range failure.
     * Next-line scanning may fill a bounded output even at an unterminated EOF.
     * A supplied output uses native one- or two-byte character units. */
    int mm_byte_text_fetch(MMByteTextView *, MMPieceTable *, MMI32, unsigned char *);
    int mm_byte_text_line_start(MMByteTextView *, MMPieceTable *, MMI32, MMI32 *);
    int mm_byte_text_next_line(MMByteTextView *, MMPieceTable *, MMI32, MMI32 *, void *, MMI32 capacity, unsigned unit);
    int mm_byte_text_cached_line_start(MMByteTextView *, MMPieceTable *, MMI32 visible, MMI32 at, MMI32 *first);
    int mm_byte_text_cached_next_line(MMByteTextView *, MMPieceTable *, MMI32 visible, MMI32 at, MMI32 *next,
                                      void *, MMI32 capacity, unsigned unit);
    int mm_byte_text_read(MMPieceTable *, MMI32 first, MMI32 count, void *, unsigned unit);
    /* Read an indexed row into native character units, up to capacity. The
     * first byte and count are available on success or an I/O poison read. */
    int mm_byte_text_read_line(const MMByteTextView *, MMPieceTable *, MMI32 row, void *, MMI32 capacity,
                               unsigned unit, MMI32 *first, MMI32 *count);
    void mm_byte_text_invalidate(MMByteTextView *, MMI32 first, MMI32 inserted, MMI32 deleted);
    MMI32 mm_byte_text_line_at(const MMByteTextView *, MMI32 line, MMI32 end);
    MMI32 mm_byte_text_line_index(const MMByteTextView *, MMI32 at, MMI32 visible);
    void mm_byte_text_set_first_line(MMByteTextView *, MMI32 at);
    /* An allocation failure can leave a valid partial index. EOF truncates the
     * index. Edits report the line changes made before a partial rebuild ends. */
    int mm_byte_text_reformat(MMByteTextView *, MMPieceTable *, MMI32 first_line, MMI32 visible);
    int mm_byte_text_reformat_edit(MMByteTextView *, MMPieceTable *, MMI32 visible, MMI32 first, MMI32 inserted,
                                  MMI32 deleted, MMI32 *changed_line, MMI32 *added, MMI32 *removed);

    typedef struct MMByteTextFont
    {
        MMI32 id;
        MMU32 style;
        MMI32 size, line_height, tab_width;
    } MMByteTextFont;
    typedef int (*MMByteTextMeasureSpace)(void *, MMI32 id, MMU32 style, MMI32 size, MMI32 *width, MMI32 *height);
    /* Measure one space in the requested font. Use its height for each row
     * and four times its width for a tab. A failed measurement leaves the
     * font record intact. */
    int mm_byte_text_font_init(MMByteTextFont *, MMI32 id, MMU32 style, MMI32 size, MMByteTextMeasureSpace, void *);
    MMI32 mm_byte_text_horizontal_max(const MMByteTextFont *);

    typedef struct MMByteTextViewport
    {
        MMI32 visible, whole;
    } MMByteTextViewport;
    typedef struct MMByteTextViewServices
    {
        int (*register_view)(void *);
        int (*warn_reformat)(void *);
        int (*resize_parent)(void *);
    } MMByteTextViewServices;
    /* Register before allocating the first line. A partial initial format
     * reports a warning and leaves its completed index usable. */
    int mm_byte_text_view_init(MMByteTextView *, MMPieceTable *, const MMByteTextViewport *,
                                const MMStorageAllocator *, int trash, const MMByteTextViewServices *, void *);
    /* Publish the new row counts before extending or trimming the index.
     * An uninitialized index is left for the initial format. The parent
     * receives the resize even after an ordinary partial format warning. */
    int mm_byte_text_view_resize(MMByteTextView *, MMPieceTable *, MMByteTextViewport *, MMI32 height, MMI32 line_height,
                                  const MMByteTextViewServices *, void *);

    typedef struct MMByteTextRowChanges
    {
        MMI32 first, inserted, deleted;
    } MMByteTextRowChanges;
    /* Adjust the view after the piece table has applied an edit. Rebase the
     * selection, then invalidate and rebuild the cache. Returns 1 on success,
     * 0 for a partial rebuild with usable row changes, or a negative selection
     * callback error before touching the cache or publishing row changes.
     * Selection services can be omitted when the selection is hidden. */
    int mm_byte_text_refresh_edit(MMByteTextView *, MMPieceTable *, MMI32 visible, MMI32 first, MMI32 inserted,
                                  MMI32 deleted, MMTextSelection *, const MMTextSelectionServices *, void *,
                                  MMByteTextRowChanges *);
    /* Include the preceding row because the edit can change its line ending. */
    void mm_byte_text_edit_redraw(const MMByteTextRowChanges *, const MMPixelRect *view, MMI32 visible,
                                  MMI32 line_height, int active, MMTextRedraw *);

    typedef struct MMByteTextEditLayout
    {
        MMPixelRect bounds;
        MMI32 visible, line_height;
        int active;
    } MMByteTextEditLayout;
    typedef struct MMByteTextViewEditServices
    {
        const MMTextSelectionServices *selection;
        int (*warn_reformat)(void *);
        int (*layout)(void *, MMByteTextEditLayout *);
        const MMTextRedrawServices *redraw;
    } MMByteTextViewEditServices;
    /* After the piece table has changed, rebase the selection and refresh
     * the line index. Report partial formatting before querying the live
     * layout and applying redraw. Return 1 after the requested effects or
     * propagate a failed callback, retaining the completed edits. */
    int mm_byte_text_view_after_edit(MMByteTextView *, MMPieceTable *, MMI32 visible, MMI32 first, MMI32 inserted,
                                     MMI32 deleted, MMTextSelection *, MMTextCaretColumn *,
                                     const MMByteTextViewEditServices *, void *);

    MMI32 mm_byte_text_scroll_max(MMByteTextView *, MMPieceTable *, MMI32 visible);
    /* Apply an MMDocumentScrollAction to the live line index. Viewport line
     * counts can be zero before layout. Line height is positive. The index,
     * first byte and signed pixel delta are published on success (1) or a partial rebuild (-1).
     * An unhandled action returns 0 and leaves the outputs intact. */
    int mm_byte_text_scroll(MMByteTextView *, MMPieceTable *, MMI32 action, MMI32 value, MMI32 visible,
                             MMI32 whole, MMI32 line_height, MMI32 *first, MMI32 *delta);

    typedef struct MMByteTextScrollLayout
    {
        MMPieceTable *pieces;
        MMI32 visible, whole, line_height;
    } MMByteTextScrollLayout;
    typedef enum MMByteTextScrollDiagnostic
    {
        MM_BYTE_SCROLL_BAD_HORIZONTAL, MM_BYTE_SCROLL_BAD_VERTICAL, MM_BYTE_SCROLL_PARTIAL_REFORMAT
    } MMByteTextScrollDiagnostic;
    typedef struct MMByteTextScrollServices
    {
        MMDocumentScrollMaximum maximum;
        int (*layout)(void *, MMByteTextScrollLayout *);
        int (*diagnostic)(void *, MMByteTextScrollDiagnostic);
        MMDocumentScrollEffects effects;
    } MMByteTextScrollServices;
    /* Resolve horizontal movement before reading the live vertical layout.
     * Publish a partial reformat's first byte and retain its pixel delta.
     * Report the failure before updating scrollbars and redrawing. A native
     * callback error stops subsequent effects. */
    int mm_byte_text_view_scroll(MMByteTextView *, MMDocumentScroll *, MMI32 width, MMI32 horizontal, MMI32 vertical,
                                 MMI32 x, MMI32 y, const MMByteTextScrollServices *, void *context);

    typedef struct MMByteTextMetrics
    {
        void *context;
        MMI32 origin, tab_width;
        unsigned unit;
        int (*set_font)(void *);
        int (*measure_run)(void *, void *characters, MMI32 count, MMI32 *width);
    } MMByteTextMetrics;
    /* Measure native character units from the line origin. The host measures
     * text runs while C applies tabs and skips CR/LF. Returns 1 on success, or
     * propagates a nonpositive failure with the output intact. */
    int mm_byte_text_measure(const MMByteTextMetrics *, void *characters, MMI32 count, MMI32 *x);
    /* Measure the prefix of the cached or scanned line containing a byte. The
     * caller supplies a buffer for MM_BYTE_TEXT_CACHE_BYTES native units. */
    int mm_byte_text_measure_caret(MMByteTextView *, MMPieceTable *, MMI32 visible, MMI32 byte,
                                    void *characters, const MMByteTextMetrics *, MMI32 *x);
    typedef struct MMByteTextPaint
    {
        int (*fill_background)(void *, const MMPixelRect *);
        int (*draw_run)(void *, void *characters, MMI32 count, MMI32 x, MMI32 y);
        int (*draw_selection)(void *);
    } MMByteTextPaint;
    /* Paint indexed rows in view-local coordinates, using the original clip
     * for run culling and the view intersection for the trailing background.
     * The buffer holds MM_BYTE_TEXT_CACHE_BYTES native units. Paint callbacks
     * share the metrics context. Failure stops subsequent drawing. */
    int mm_byte_text_draw(const MMByteTextView *, MMPieceTable *, const MMPixelRect *view, const MMPixelRect *clip,
                          MMI32 line_height, void *characters, const MMByteTextMetrics *, const MMByteTextPaint *,
                          int selection_visible);
    /* Both hit functions use a caller buffer for MM_BYTE_TEXT_CACHE_BYTES
     * native units. Point hits use indexed rows; vertical keyboard movement
     * resolves the line containing the supplied byte, even outside the view.
     * They trim line endings and choose the later byte on equal distances. */
    int mm_byte_text_hit_point(const MMByteTextView *, MMPieceTable *, MMI32 x, MMI32 y, MMI32 line_height,
                                void *characters, const MMByteTextMetrics *, MMI32 *byte);
    int mm_byte_text_hit_line(MMByteTextView *, MMPieceTable *, MMI32 visible, MMI32 at, MMI32 x,
                               void *characters, const MMByteTextMetrics *, MMI32 *byte);
    typedef struct MMByteTextNavigationLayout
    {
        MMI32 visible, whole, horizontal;
        void *characters;
        const MMByteTextMetrics *metrics;
    } MMByteTextNavigationLayout;
    /* Resolve a key through the live line index and piece table. The layout
     * supplies the same buffer and font metrics as hit testing. Apply the
     * resolved range and reveal it after a successful lookup. The view
     * applies its selection clamp. */
    int mm_byte_text_navigate(MMByteTextView *, MMPieceTable *, const MMByteTextNavigationLayout *,
                              const MMTextSelection *, MMTextCaretColumn *, int action, int command, int shift,
                              const MMTextNavigationEffects *, void *);
    typedef struct MMByteTextEditServices
    {
        void *context;
        MMPieceTable *(*pieces)(void *, void *document);
        int (*hide)(void *);
        int (*invalidate)(void *, MMI32 at, MMI32 inserted, MMI32 deleted);
        int (*caret)(void *, MMI32 at);
        int (*show)(void *);
    } MMByteTextEditServices;
    /* The view supplies its current piece table for a null document. Effects
     * may return negative errors, without throwing across C. A failed splice
     * leaves the selection hidden and skips invalidation and caret movement. */
    int mm_byte_text_edit(const void *, MMI32 bytes, MMI32 anchor, MMI32 focus, const MMByteTextEditServices *);
    int mm_byte_text_finish_edit(MMI32 at, MMI32 inserted, MMI32 deleted, const MMByteTextEditServices *);
    MMI32 mm_byte_text_rebase(MMI32 position, MMI32 at, MMI32 inserted, MMI32 deleted);
#ifdef __cplusplus
}
#endif
#endif
