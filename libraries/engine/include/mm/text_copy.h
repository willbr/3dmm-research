/* Rich-document/property copying and embedded-object edit policy. */
#ifndef MM_ENGINE_TEXT_COPY_H
#define MM_ENGINE_TEXT_COPY_H
#include "text_replace.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_TEXT_COPY_GROW,
        MM_TEXT_COPY_ARGUMENT
    };
    enum
    {
        MM_TEXT_OBJECT_NOT_AT,
        MM_TEXT_OBJECT_RESERVED_INSERT
    };
    /* Owns native code units, including the final return, and both style maps. */
    typedef struct MMTextCopySnapshot
    {
        MMCollectionStorage bytes;
        MMTextCollection *properties, *arguments;
        MMI32 characters;
        unsigned unit;
    } MMTextCopySnapshot;
    typedef struct MMTextCopyRestoreServices
    {
        void *context;
        MMI32 (*characters)(void *);
        int (*invalidate)(void *, MMI32 at, MMI32 inserted, MMI32 deleted);
        MMTextFormatRanges *format;
    } MMTextCopyRestoreServices;
    typedef struct MMTextCopyServices
    {
        void *context;
        MMTextReplaceRichServices target;
        MMTextPropertyServices source;
        MMI32 (*source_characters)(void *);
        MMGroup (*source_arguments)(void *);
        void *(*source_stream)(void *);
        int (*check_tail)(void *, MMI32 cp, MMI32 inserted, MMI32 deleted);
        void (*check_properties)(void *, MMI32 from, MMI32 at, MMI32 source_span, MMI32 target_span);
        void (*warning)(void *, int);
        const MMTextCopySnapshot *snapshot;
    } MMTextCopyServices;
    typedef int (*MMTextCopySnapshotApply)(const MMTextCopySnapshot *, MMU32 flags, const MMTextCopyServices *);
    typedef int (*MMTextCopySnapshotRestore)(const MMTextCopySnapshot *, MMPieceTable *, MMTextCollection **properties,
                                            MMTextCollection **arguments, const MMTextCollectionConfig *,
                                            const MMTextCopyRestoreServices *);
    typedef struct MMTextObjectServices
    {
        void *context;
        unsigned unit;
        MMTextReplaceRichServices target;
        MMGroup (*arguments)(void *);
        int (*allocate)(void *, MMI32 bytes, void **owned);
        void (*free)(void *, void *owned);
        void (*publish_at)(void *, MMI32), (*publish_bytes)(void *, MMI32);
        int (*dispatch)(void *, int draw, MMI32 index, unsigned kind);
        void (*diagnostic)(void *, int);
    } MMTextObjectServices;
    /* Valid native ranges, distinct source/destination documents. Copy clears while
     * traversing the live destination map, retaining its index-shift/skip behavior.
     * It clips source ranges and extends the last source value to the destination
     * end. Defaults are not rebased. Ordinary reserve/import failures warn/continue.
     * Property import reads size before locking; object import locks before size.
     * Locks always release after destination interning, including exception results.
     * Other partial edits/references retain native non-atomic behavior. */
    int mm_text_copy_properties(MMI32 from, MMI32 at, MMI32 source_span, MMI32 target_span, unsigned first_kind,
                                unsigned end_kind, const MMTextCopyServices *);
    int mm_text_copy_document(MMI32 from, MMI32 count, MMI32 at, MMI32 deleted, MMU32 flags,
                              const MMTextCopyServices *);
    /* Capture into an empty payload. Failed capture leaves it empty. Applying
     * to a new rich document uses the ordinary rich-copy style and tail rules. */
    int mm_text_copy_snapshot_capture(MMTextCopySnapshot *, MMPieceTable *, const MMTextCollection *properties,
                                      const MMTextCollection *arguments, unsigned unit);
    /* Own native text units and append a separate terminal return. Failure
     * preserves the destination. The piece-table form captures plain text. */
    int mm_text_copy_snapshot_set_text(MMTextCopySnapshot *, const void *, MMI32 count, unsigned unit);
    int mm_text_copy_snapshot_capture_plain(MMTextCopySnapshot *, MMPieceTable *, unsigned unit,
                                            MMI32 first, MMI32 count);
    void mm_text_copy_snapshot_dispose(MMTextCopySnapshot *);
    int mm_text_copy_snapshot_apply(const MMTextCopySnapshot *, MMU32 flags, const MMTextCopyServices *);
    /* Capture the styled span as an independent snapshot with its own trailing return.
     * Insert copies another snapshot's span and only publishes a successful merge. */
    int mm_text_copy_snapshot_capture_span(MMTextCopySnapshot *, MMPieceTable *, const MMTextCollection *properties,
                                           MMTextCollection *arguments, unsigned unit, MMI32 first, MMI32 count);
    int mm_text_copy_snapshot_insert(MMTextCopySnapshot *, const MMTextCopySnapshot *, MMI32 at);
    /* Replace a live span with the saved text, excluding the snapshot's own return. */
    int mm_text_copy_snapshot_replace(const MMTextCopySnapshot *, MMI32 at, MMI32 deleted, MMU32 flags,
                                       const MMTextCopyServices *);
    /* Restore a detached document with the original property and argument indexes.
     * After publication, invalidate the text cache and then clear the format ranges.
     * Synchronous cache services do not throw. A negative invalidation result
     * leaves the restored content published and the format ranges untouched. */
    int mm_text_copy_snapshot_restore(const MMTextCopySnapshot *, MMPieceTable *, MMTextCollection **properties,
                                      MMTextCollection **arguments, const MMTextCollectionConfig *,
                                      const MMTextCopyRestoreServices *);
    /* Object queries concern built-in kind 192. Miss publishes the next/end position
     * but leaves size/data outputs alone. Allocation failure still reports found;
     * the allocation service publishes its output (normally null) directly to the
     * caller. Any owner returned on an exception remains caller-owned. If the row
     * disappears or shrinks during successful allocation, discard the new
     * buffer and report the already found position with null data. */
    int mm_text_object_fetch(MMI32 cp, MMI32 *at, void **owned, MMI32 *bytes, const MMTextObjectServices *);
    int mm_text_object_dispatch(MMI32 cp, int draw, const MMTextObjectServices *);
    /* Insert retains legacy staged-reference behavior: reservation failure releases
     * the object reference but not a successfully generated character batch; failed
     * virtual replacement releases that batch before the object/undo cancellation.
     * A reference never acquired is represented by zero, avoiding native undefined
     * uninitialized-output reads. Successful insertion's ordinary reserved-insert
     * failure diagnoses/continues. Exception results preserve other partial effects.
     * Services are synchronous, 1/0 or -1/-2, with no exceptions crossing C; primitive
     * collection access, locks, publication, checks and diagnostics never throw. */
    int mm_text_object_insert(const void *, MMI32 bytes, MMI32 cp, MMI32 deleted, MMU32 flags,
                              const MMTextObjectServices *);
    int mm_text_object_apply(const void *, MMI32 bytes, MMI32 cp, MMU32 flags, const MMTextObjectServices *);

    typedef enum MMTextClipboardPayloadKind
    {
        MM_TEXT_PAYLOAD_PLAIN,
        MM_TEXT_PAYLOAD_RICH,
        MM_TEXT_PAYLOAD_IMPORTED
    } MMTextClipboardPayloadKind;
    typedef struct MMTextClipboardPayload
    {
        MMTextClipboardPayloadKind kind;
        MMTextCopySnapshot snapshot;
    } MMTextClipboardPayload;
    typedef struct MMTextClipboardCaptureServices
    {
        void *context;
        unsigned unit;
        MMPieceTable *(*pieces)(void *);
        int (*styled_span)(void *, MMI32 first, MMI32 count, MMTextCopySnapshot *);
    } MMTextClipboardCaptureServices;
    typedef struct MMTextClipboardDocumentServices
    {
        void *context;
        MMI32 text_format, plain_format, rich_format;
        int (*create)(void *, int rich, void **owned);
        int (*restore_rich)(void *, void *document, const MMTextCopySnapshot *);
        int (*insert_plain)(void *, void *document, void *text, MMI32 count);
        int (*dirty)(void *, void *document);
        void (*release)(void *, void *document);
    } MMTextClipboardDocumentServices;
    enum
    {
        MM_TEXT_PAYLOAD_UNSUPPORTED = -3,
        MM_TEXT_PAYLOAD_TOO_LONG = -4
    };
    int mm_text_clipboard_payload_is_rich(const MMTextClipboardPayload *);
    int mm_text_clipboard_payload_capture(MMTextClipboardPayload *, MMI32 first, MMI32 count,
                                          const MMTextClipboardCaptureServices *);
    int mm_text_clipboard_payload_import(MMTextClipboardPayload *, const void *, long count, unsigned unit);
    /* Services return 1/0 or a negative host error without unwinding through C.
     * Failed construction releases the staged document and leaves the output
     * null. A format probe never constructs a document. An unsupported request
     * leaves the output untouched for the host's fallback. */
    int mm_text_clipboard_payload_document(const MMTextClipboardPayload *, void **owned,
                                           const MMTextClipboardDocumentServices *);
    int mm_text_clipboard_payload_format(const MMTextClipboardPayload *, long format, void **owned,
                                         const MMTextClipboardDocumentServices *);

    enum
    {
        MM_TEXT_CLIPBOARD_PLAIN,
        MM_TEXT_CLIPBOARD_RICH,
        MM_TEXT_CLIPBOARD_STREAM,
        MM_TEXT_CLIPBOARD_SPAN
    };
    typedef enum MMTextClipboardOperation
    {
        MM_TEXT_CLIPBOARD_SELECTION,
        MM_TEXT_CLIPBOARD_ALLOCATE,
        MM_TEXT_CLIPBOARD_COPY,
        MM_TEXT_CLIPBOARD_PUBLISH,
        MM_TEXT_CLIPBOARD_RELEASE,
        MM_TEXT_CLIPBOARD_CLEAR,
        MM_TEXT_CLIPBOARD_HAS_FORMAT,
        MM_TEXT_CLIPBOARD_ACQUIRE,
        MM_TEXT_CLIPBOARD_SIZE,
        MM_TEXT_CLIPBOARD_HIDE,
        MM_TEXT_CLIPBOARD_SHOW,
        MM_TEXT_CLIPBOARD_BUMP_UNDO,
        MM_TEXT_CLIPBOARD_IS_RICH,
        MM_TEXT_CLIPBOARD_PLAIN_STYLE,
        MM_TEXT_CLIPBOARD_PASTE_PLAIN,
        MM_TEXT_CLIPBOARD_PASTE_RICH,
        MM_TEXT_CLIPBOARD_CARET
    } MMTextClipboardOperation;
    typedef struct MMTextClipboardRequest
    {
        void *document;
        const MMTextCopySnapshot *snapshot;
        MMI32 anchor, focus, first, inserted, deleted;
        int format, snapshot_rich;
    } MMTextClipboardRequest;
    struct MMByteTextEditServices;
    typedef struct MMTextClipboardServices
    {
        void *context;
        int kind;
        int (*call)(void *, MMTextClipboardOperation, MMTextClipboardRequest *);
        const struct MMByteTextEditServices *byte_edit;
    } MMTextClipboardServices;

    /* ALLOCATE and ACQUIRE return one owned document on success. PUBLISH
     * transfers the copy or writes null on ordinary creation failure.
     * SELECTION fills anchor/focus. SIZE fills inserted with the entire
     * source length, including the document's terminal character in text
     * views. HAS_FORMAT and ACQUIRE receive format. A span acquisition also
     * borrows the snapshot until its clipboard handle is released and sets
     * snapshot_rich for rich-copy formatting. Copy and paste use first
     * and inserted/deleted counts; CLEAR uses anchor/focus and CARET uses
     * first. Byte-stream views use the typed edit services for sizing, splicing
     * and edit effects. Results are 1/0 or negative errors with native partial effects. */
    int mm_text_clipboard_copy(int create, const MMTextClipboardServices *);
    int mm_text_clipboard_clear(const MMTextClipboardServices *);
    int mm_text_clipboard_paste(int standard, int apply, const MMTextClipboardServices *);
#ifdef __cplusplus
}
#endif
#endif
