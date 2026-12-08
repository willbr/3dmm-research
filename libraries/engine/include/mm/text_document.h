/* Text document ownership, initialization and file-save transactions. */
#ifndef MM_ENGINE_TEXT_DOCUMENT_H
#define MM_ENGINE_TEXT_DOCUMENT_H
#include "piece_table.h"
#include "text_store.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_TEXT_PLAIN,
        MM_TEXT_RICH,
        MM_TEXT_RAW
    };
    enum
    {
        MM_TEXT_OWNER_FILE,
        MM_TEXT_OWNER_STREAM,
        MM_TEXT_OWNER_ARCHIVE,
        MM_TEXT_OWNER_PROPERTIES,
        MM_TEXT_OWNER_ARGUMENTS
    };
    enum
    {
        MM_TEXT_DOC_NO_FILE,
        MM_TEXT_DOC_ENCODING,
        MM_TEXT_DOC_PARTIAL_CHAR
    };
    enum
    {
        MM_TEXT_DOC_READ,
        MM_TEXT_DOC_SAVE
    };
    typedef struct MMTextDocumentConfig
    {
        unsigned unit;
        int system, big;
    } MMTextDocumentConfig;
    typedef struct MMTextFontDefaults
    {
        MMI32 font, height;
    } MMTextFontDefaults;
    typedef struct MMTextDocumentBackgroundServices
    {
        void *context;
        void (*store)(void *, MMU32 color);
        int (*mark_dirty)(void *);
        int (*invalidate_all)(void *);
    } MMTextDocumentBackgroundServices;
    typedef int (*MMTextDocumentBackgroundApply)(MMU32 previous, MMU32 color, MMU32 flags,
                                                 const MMTextDocumentBackgroundServices *);
    /* An unchanged color has no effects. Publish a changed color before
     * marking dirty and requesting full invalidation for update/invalidate. */
    int mm_text_document_set_background(MMU32 previous, MMU32 color, MMU32 flags,
                                         const MMTextDocumentBackgroundServices *);
    typedef struct MMTextDocumentWidthServices
    {
        void *context;
        void (*store)(void *, MMI32 width);
        int (*mark_dirty)(void *);
        int (*hide_selection)(void *);
        int (*characters)(void *, MMI32 *count);
        int (*invalidate)(void *, MMI32 at, MMI32 inserted, MMI32 deleted);
    } MMTextDocumentWidthServices;
    /* The caller supplies a valid live width. A changed width is stored
     * before dirtying, hiding the selection, and invalidating the current
     * text span for reflow. Stop at the first failed callback. */
    int mm_text_document_set_width(MMI32 previous, MMI32 width, const MMTextDocumentWidthServices *);
    typedef struct MMTextDocumentObjects
    {
        void *context;
        void *(*get)(void *, int slot);
        void (*set)(void *, int slot, void *);
        void (*retain)(void *, int kind, void *);
        void (*release)(void *, int kind, void *);
    } MMTextDocumentObjects;
    typedef struct MMTextBaseServices
    {
        void *context;
        MMTextDocumentObjects objects;
        MMPieceTable *(*pieces)(void *stream);
        MMI32 (*file_bytes)(void *, void *);
        int (*open)(void *, void *name, void **owned);
        int (*new_stream)(void *, void **owned);
        int (*load)(void *, int system);
        int (*translate)(void *, MMTextLocation *owned, int system);
        void (*diagnostic)(void *, int kind);
        const MMBlockFileServices *files;
    } MMTextBaseServices;
    typedef struct MMTextRichInitServices
    {
        void *context;
        MMTextDocumentObjects objects;
        int (*open)(void *, void *name, void **owned);
        int (*first)(void *, void *archive, MMU32 type, MMTextChunk *);
        int (*read)(void *, void *archive, const MMTextChunk *);
        int (*base)(void *);
        int (*properties)(void *, MMU32 width, void **owned);
        void (*min_grow)(void *, void *, MMU32);
        int (*font)(void *, int system, MMI32 height);
        void (*error)(void *, int kind);
    } MMTextRichInitServices;
    typedef struct MMTextFileServices
    {
        void *context;
        MMTextDocumentObjects objects;
        int (*name)(void *, int profile, void *owner, void *output);
        int (*is_temp)(void *, int profile, void *owner);
        MMPieceTable *(*pieces)(void *stream);
        const MMHandleServices *handles;
        const MMBlockFileServices *files;
        const MMStorageAllocator *copy_allocator;
        int (*create)(void *, int profile, void *name, void **owned);
        int (*chunk)(void *, void *archive, int redirect);
        int (*save)(void *, void *archive);
        int (*rename)(void *, int profile, void *owner, void *name);
        void (*keep)(void *, int profile, void *owner), (*clean)(void *);
        void (*diagnostic)(void *, int kind), (*error)(void *, int kind);
    } MMTextFileServices;
    typedef struct MMTextFactoryServices
    {
        void *context;
        int (*create)(void *, void **owned), (*init)(void *, void *);
        void (*release)(void *, void *), (*read_error)(void *);
    } MMTextFactoryServices;

    typedef int (*MMTextViewReformat)(void *, void *view, MMI32 at, MMI32 inserted, MMI32 deleted);
    typedef struct MMTextDocumentViewServices
    {
        void *context;
        int (*mark_dirty)(void *);
        int (*lookup)(void *, MMI32 index, void **view);
        int (*matches)(void *, void *view);
        MMTextViewReformat reformat;
        int (*invalidate)(void *, void *view);
    } MMTextDocumentViewServices;

    /* Mark dirty before reading the live view list. For plain and rich text,
     * zero flags stop after dirtying. MM_DOC_UPDATE_VIEWS reformats matching
     * views. Every other notified view receives full invalidation. Raw edits
     * only reformat matching views. Lookup returns zero at the end and matches
     * returns zero for a different view type. Other callbacks return positive
     * on success. A failure leaves completed effects in place. */
    int mm_text_document_notify_edit(int raw, MMI32 at, MMI32 inserted, MMI32 deleted, MMU32 flags,
                                     const MMTextDocumentViewServices *);

    typedef struct MMTextDocumentSelectionServices
    {
        int (*active)(void *, void **view);
        int (*matches)(void *, void *view);
        int (*hide)(void *, void *view);
        int (*set)(void *, void *view, MMI32 anchor, MMI32 focus, MMI32 damage_mode);
        int (*show)(void *, void *view);
    } MMTextDocumentSelectionServices;
    /* A zero from active or matches skips the operation. A negative result
     * stops dispatch. Otherwise return the selected view effect's result. */
    int mm_text_document_hide_selection(const MMTextDocumentSelectionServices *, void *context);
    int mm_text_document_set_selection(const MMTextDocumentSelectionServices *, void *context, MMI32 anchor,
                                       MMI32 focus, MMI32 damage_mode);
    int mm_text_document_show_selection(const MMTextDocumentSelectionServices *, void *context);

    /* Services are synchronous, return 1/0 or -1/-2 for native allocation/foreign
     * exceptions, and never throw across C. Getters/release/publication never throw.
     * Owned outputs remain valid if returned on failure. Base initialization keeps
     * published partial owners for the object's destructor; borrowed streams retain
     * before publication and gain a native CR sentinel. A virtual load hook may
     * replace the published stream; the sentinel is appended to its current owner.
     * Translation owns a retained, mutable file location and releases its final
     * owner on all exits. Raw initialization needs no character config, loads
     * a named file as bytes, and skips alignment, translation and the sentinel.
     * Piece and block operations use nonthrowing services.
     * Rich open holds its archive privately until a successful read, releasing before
     * ordinary read errors. New rich documents use width-eight groups, grow ten and
     * height twelve. Factory failures release the partial object before native rethrow;
     * ordinary chunk-read errors precede object release like the original factory. */
    int mm_text_base_init(int profile, const MMTextDocumentConfig *, void *name, void *borrowed_stream, int encoding,
                          const MMTextBaseServices *);
    int mm_text_base_load(int encoding, const MMTextBaseServices *);
    int mm_text_rich_init(const MMTextDocumentConfig *, void *name, MMU32 type, const MMTextRichInitServices *);
    void mm_text_document_dispose(int rich_part, const MMTextDocumentObjects *);
    int mm_text_document_create(void **owned, int read_error, const MMTextFactoryServices *);
    /* Normal save selects the current name and forces adoption. Copies preserve the
     * current owner/dirty flag. Plain writes omit the stream sentinel, prepend a native
     * UTF-16 BOM for two-byte units, and redirect before renaming. Raw saves use all
     * source bytes without a BOM or character config. Rich chunk saves also
     * redirect before container commit/rename. Ordinary redirect failure is ignored.
     * Failure releases the temporary owner but does not undo stream redirection.
     * Successful rename clears temporary status; adoption releases old owner, transfers
     * new owner and clears dirty. Only rich ordinary failures publish save errors.
     * Missing-current-file/name failures never publish an ordinary save error. */
    int mm_text_document_name(int profile, void *output, const MMTextFileServices *);
    int mm_text_document_save(int profile, const MMTextDocumentConfig *, void *name, void *fallback_name, int adopt,
                              const MMTextFileServices *);
#ifdef __cplusplus
}
#endif
#endif
