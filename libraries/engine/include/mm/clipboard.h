#ifndef MM_ENGINE_CLIPBOARD_H
#define MM_ENGINE_CLIPBOARD_H
#include "text.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { MM_CLIPBOARD_TEXT, MM_CLIPBOARD_FORMATS, MM_CLIPBOARD_UNAVAILABLE };
enum { MM_CLIPBOARD_BUSY_SET, MM_CLIPBOARD_BUSY_READ, MM_CLIPBOARD_BUSY_WRITE, MM_CLIPBOARD_NOT_EXPORTING };
enum { MM_CLIPBOARD_ALLOCATION_ERROR = -1 };

typedef struct MMClipboard
{
    void *document;
    void *export_handle, *export_buffer;
    MMI32 import_format, export_format, export_bytes;
    int current, importing, exporting, delayed;
} MMClipboard;

typedef enum MMClipboardOperation
{
    MM_CLIPBOARD_HAS_VIEWS,
    MM_CLIPBOARD_RENAME,
    MM_CLIPBOARD_RETAIN,
    MM_CLIPBOARD_RELEASE,
    MM_CLIPBOARD_ACTIVATE,
    MM_CLIPBOARD_OPEN_VIEW,
    MM_CLIPBOARD_EXPORT_DOCUMENT,
    MM_CLIPBOARD_IS_FORMAT,
    MM_CLIPBOARD_DOCUMENT_FORMAT,
    MM_CLIPBOARD_PUBLISH_DOCUMENT,
    MM_CLIPBOARD_DIAGNOSTIC,
    MM_CLIPBOARD_READ_TEXT,
    MM_CLIPBOARD_OPEN_READ,
    MM_CLIPBOARD_NEXT_FORMAT,
    MM_CLIPBOARD_GET_DATA,
    MM_CLIPBOARD_LOCK_DATA,
    MM_CLIPBOARD_UNLOCK_DATA,
    MM_CLIPBOARD_CLOSE,
    MM_CLIPBOARD_IMPORT_DOCUMENT,
    MM_CLIPBOARD_OPEN_WRITE,
    MM_CLIPBOARD_ALLOCATE_EXPORT,
    MM_CLIPBOARD_PUBLISH_EXPORT,
    MM_CLIPBOARD_COPY_FOR_VIEW,
    MM_CLIPBOARD_FREE_EXPORT
} MMClipboardOperation;

typedef struct MMClipboardRequest
{
    void *document, *buffer, *handle, *editable;
    MMI32 format, bytes;
    int output, allow_delay, delay, diagnostic;
} MMClipboardRequest;

typedef struct MMClipboardServices
{
    void *context;
    int transport;
    MMI32 text_format, byte_format, wide_format, max_bytes, payload_format;
    unsigned text_unit;
    int (*call)(void *, MMClipboardOperation, MMClipboardRequest *);
} MMClipboardServices;

/* A zeroed clipboard starts stale and empty. Services run synchronously and
 * return 1/0 or negative errors. Negative results preserve the completed
 * native prefix. Lazy whole-text import absorbs allocation errors, retaining
 * the completed prefix. Other negative results propagate. Document handles
 * are borrowed except the retained clipboard owner and IMPORT_DOCUMENT's
 * in/out reference. On an acquiring format match,
 * PUBLISH_DOCUMENT writes the output before RETAIN. DOCUMENT_FORMAT delegates
 * to the document and may write the same caller output directly.
 * For Show Clipboard, IS_FORMAT checks payload_format. COPY_FOR_VIEW returns
 * an owned editable document in editable, or null if construction fails.
 * OPEN_VIEW reports whether a window opened. The controller adopts a copy
 * only after a successful open and always releases the temporary reference.
 *
 * READ_TEXT returns borrowed native text and its byte count until the next
 * call to READ_TEXT. NEXT_FORMAT starts with format 0 and updates it. GET_DATA
 * returns an OS handle, LOCK_DATA fills buffer/bytes, and CLOSE ends a
 * successful open. IMPORT_DOCUMENT with output=0 only probes the format.
 * text_unit is one or two. ALLOCATE_EXPORT receives the padded byte count
 * and returns a zeroed, unlocked allocation in handle. LOCK_DATA returns
 * the writable buffer and capacity. The controller owns the allocation
 * until FREE_EXPORT or a successful native-format publication. A text
 * publication borrows the locked buffer and its unpadded byte count. A
 * native-format publication receives an unlocked handle and takes it only
 * on success. FREE_EXPORT disposes of an untransferred, unlocked handle.
 * Ending the session attempts to close it even if publication fails. A
 * document export exception discards its pending allocation before closing. */
int mm_clipboard_set(MMClipboard *, void *document, int export_document, const MMClipboardServices *);
int mm_clipboard_is_document(MMClipboard *, void *document, const MMClipboardServices *);
int mm_clipboard_show(MMClipboard *, const MMClipboardServices *);
int mm_clipboard_get(MMClipboard *, MMI32 format, int output, const MMClipboardServices *);
int mm_clipboard_invalidate(MMClipboard *, const MMClipboardServices *);
int mm_clipboard_begin_export(MMClipboard *, const MMClipboardServices *);
int mm_clipboard_export_buffer(MMClipboard *, MMI32 bytes, MMI32 format, void **buffer, const MMClipboardServices *);
int mm_clipboard_end_export(MMClipboard *, const MMClipboardServices *);

/* Native clipboard text stops at the first zero unit and drops any incomplete
 * trailing unit. Byte order is immaterial. Paragraph normalization compacts
 * UTF-16 in place, turning LF and CRLF into CR. */
size_t mm_clipboard_text_bytes(const void *, size_t bytes, unsigned unit);
size_t mm_clipboard_normalize_paragraphs(unsigned short *, size_t units);

typedef struct MMClipboardTextBuffer
{
    void *data;
    MMI32 bytes;
} MMClipboardTextBuffer;

/* On success, import replaces the owned buffer with native text bytes and
 * normalizes paragraphs. Failure leaves the buffer untouched. Export reads
 * ANSI or UTF-16LE and returns a zero-terminated UTF-8 allocation or null on
 * failure. It stops at the first decoded zero. Start with a zeroed buffer and
 * free either allocation with mm_clipboard_text_free. */
int mm_clipboard_decode_utf8(const MMTextHost *, const char *, size_t bytes, unsigned unit, MMClipboardTextBuffer *);
char *mm_clipboard_encode_utf8(const MMTextHost *, const void *, size_t bytes, unsigned unit);
void mm_clipboard_text_free(void *);

enum { MM_CLIPBOARD_TEXT_UNSUPPORTED, MM_CLIPBOARD_TEXT_PAYLOAD, MM_CLIPBOARD_TEXT_DOCUMENT };

typedef struct MMClipboardTextImport
{
    void *context;
    MMI32 format;
    unsigned unit;
    void *(*get)(void *);
    void (*publish)(void *, void *document);
    void (*delay)(void *, int deferred);
    int (*classify)(void *, void *document);
    int (*release)(void *, void *document);
    int (*create_payload)(void *, void **owned);
    int (*store_payload)(void *, void *document, void *data, MMI32 count);
    int (*suspend_undo)(void *, void *document);
    int (*characters)(void *, void *document, MMI32 *count);
    int (*replace_document)(void *, void *document, void *data, MMI32 at, MMI32 inserted, MMI32 deleted);
    int (*resume_undo)(void *, void *document);
} MMClipboardTextImport;

struct MMPieceTable;
typedef struct MMClipboardTextExport
{
    void *context;
    MMI32 format;
    unsigned unit;
    struct MMPieceTable *(*pieces)(void *);
    int (*begin)(void *);
    int (*buffer)(void *, MMI32 bytes, MMI32 format, void **out);
    int (*end)(void *);
} MMClipboardTextExport;

/* Import passes a count of one- or two-byte native text units to the destination.
 * A null get callback probes support. Publish transfers the created
 * document to the caller's slot. A delay callback allows inputs larger
 * than 1024 bytes to defer replacement. Classify returns a destination kind
 * or a negative error. Characters supplies the full count and returns 1 or
 * a negative error. Live document replacement runs with undo suspended and
 * keeps the existing terminal return. Ordinary replacement failure still
 * resumes undo and reports supported. Export counts include the terminal character. Export
 * closes a started session even when there is no buffer. It reads the current piece table after buffer
 * allocation and keeps its unreadable-byte behavior. Negative callbacks return
 * the native exception immediately with the effects already completed. */
int mm_clipboard_import_text(MMI32 format, void *data, MMI32 bytes, const MMClipboardTextImport *);
int mm_clipboard_export_text(const MMClipboardTextExport *);
/* Export native text units from a contiguous buffer, including its final return in the count. */
int mm_clipboard_export_text_buffer(const void *text, MMU32 characters, const MMClipboardTextExport *);

#ifdef __cplusplus
}
#endif
#endif
