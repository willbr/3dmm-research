#include "mm/clipboard.h"
#include "mm/piece_table.h"
#include <stdlib.h>
#include <string.h>

#define CALL(op) s->call(s->context, op, &q)
#define TRY(value) do { int status_ = (value); if (status_ < 0) return status_; } while (0)

size_t mm_clipboard_text_bytes(const void *buffer, size_t bytes, unsigned unit)
{
    const unsigned char *p = buffer;
    size_t i;

    if (unit == 1)
    {
        for (i = 0; i < bytes && p[i]; ++i)
            ;
    }
    else
    {
        bytes &= ~(size_t)1;
        for (i = 0; i < bytes && (p[i] || p[i + 1]); i += 2)
            ;
    }
    return i;
}

size_t mm_clipboard_normalize_paragraphs(unsigned short *text, size_t count)
{
    size_t i, used = 0;
    unsigned short previous = 0, unit;

    for (i = 0; i < count; ++i)
    {
        unit = text[i];
        if (unit != 10 || previous != 13)
            text[used++] = unit == 10 ? 13 : unit;
        previous = unit;
    }
    return used;
}

static int measure_utf16(void *context, const unsigned short *text, size_t count)
{
    size_t *length = context;
    (void)text;
    *length += count;
    return 1;
}

int mm_clipboard_decode_utf8(const MMTextHost *host, const char *text, size_t bytes, unsigned unit,
                             MMClipboardTextBuffer *out)
{
    unsigned short *units = NULL;
    void *native = NULL;
    size_t count = 0, length;
    if ((unit != 1 && unit != 2) || (!text && bytes))
        return 0;
    if (mm_text_decode_utf8(text, bytes, &count, measure_utf16) != 1 || count > (size_t)-1 / sizeof(*units))
        return 0;
    if (count)
    {
        units = malloc(count * sizeof(*units));
        if (!units || mm_text_read_utf8(text, bytes, units, count, &count) != 1)
            goto failed;
        count = mm_clipboard_normalize_paragraphs(units, count);
    }
    if (unit == 1)
    {
        length = mm_text_ansi_from_units(host, units, count, NULL, 0, 0);
        if (length > 2147483647UL)
            goto failed;
        if (length)
        {
            native = calloc(length, 1);
            if (!native || !mm_text_ansi_from_units(host, units, count, native, length, 0))
                goto failed;
        }
        free(units);
    }
    else
    {
        length = count * sizeof(*units);
        if (length > 2147483647UL)
            goto failed;
        native = units;
    }
    free(out->data);
    out->data = native;
    out->bytes = (MMI32)length;
    return 1;

failed:
    free(native);
    free(units);
    return 0;
}

static int measure_utf8(void *context, const char *text, size_t count)
{
    size_t *length = context;
    (void)text;
    if (count > (size_t)-1 - *length - 1)
        return 0;
    *length += count;
    return 1;
}

char *mm_clipboard_encode_utf8(const MMTextHost *host, const void *text, size_t bytes, unsigned unit)
{
    int encoding;
    unsigned short *units = NULL;
    char *utf8 = NULL;
    size_t count, length = 0;
    if ((unit != 1 && unit != 2) || (!text && bytes))
        return NULL;
    encoding = unit == 1 ? MM_TEXT_WINDOWS : MM_TEXT_UTF16_LE;
    count = mm_text_utf16(host, text, bytes, encoding, NULL, 0);
    if (count > (size_t)-1 / sizeof(*units))
        return NULL;
    if (count)
    {
        units = calloc(count, sizeof(*units));
        if (!units || !mm_text_utf16(host, text, bytes, encoding, units, count))
            goto done;
        count = mm_clipboard_text_bytes(units, count * sizeof(*units), sizeof(*units)) / sizeof(*units);
    }
    if (mm_text_encode_utf8(units, count, &length, measure_utf8) != 1)
        goto done;
    utf8 = malloc(length + 1);
    if (utf8)
    {
        if (mm_text_write_utf8(units, count, utf8, length, &length) == 1)
            utf8[length] = '\0';
        else
        {
            free(utf8);
            utf8 = NULL;
        }
    }
done:
    free(units);
    return utf8;
}

void mm_clipboard_text_free(void *text)
{
    free(text);
}

static int has_views(MMClipboardRequest *q, const MMClipboardServices *s)
{
    return q->document ? s->call(s->context, MM_CLIPBOARD_HAS_VIEWS, q) : 0;
}

static int release_document(MMClipboardRequest *q, const MMClipboardServices *s)
{
    return q->document ? s->call(s->context, MM_CLIPBOARD_RELEASE, q) : 1;
}

static int finish_export(MMClipboard *, const MMClipboardServices *, int status);

int mm_clipboard_set(MMClipboard *clip, void *document, int export_document, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result;

    if (clip->exporting || clip->importing)
    {
        q.diagnostic = MM_CLIPBOARD_BUSY_SET;
        return CALL(MM_CLIPBOARD_DIAGNOSTIC);
    }
    if (document == clip->document)
        return 1;

    clip->current = 1;
    clip->delayed = 0;
    clip->import_format = 0;
    q.document = clip->document;
    clip->document = document;
    result = has_views(&q, s);
    TRY(result);
    if (result)
        TRY(CALL(MM_CLIPBOARD_RENAME));
    TRY(release_document(&q, s));
    q.document = clip->document;
    if (q.document)
    {
        TRY(CALL(MM_CLIPBOARD_RETAIN));
        result = has_views(&q, s);
        TRY(result);
        if (result)
        {
            q.document = clip->document;
            TRY(CALL(MM_CLIPBOARD_RENAME));
        }
        if (export_document)
        {
            q.document = clip->document;
            result = CALL(MM_CLIPBOARD_EXPORT_DOCUMENT);
            return finish_export(clip, s, result);
        }
    }
    return 1;
}

int mm_clipboard_invalidate(MMClipboard *clip, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result;

    q.document = clip->document;
    result = has_views(&q, s);
    TRY(result);
    if (result)
        TRY(mm_clipboard_set(clip, 0, 1, s));
    clip->current = 0;
    return 1;
}

static int import_document(MMClipboard *clip, MMClipboardRequest *q, const MMClipboardServices *s)
{
    int result;

    if (q->buffer && q->bytes > 0)
    {
        if (s->wide_format && q->format == s->wide_format)
            q->bytes = (MMI32)mm_clipboard_text_bytes(q->buffer, (size_t)q->bytes, 2);
        else if (s->byte_format && q->format == s->byte_format)
            q->bytes = (MMI32)mm_clipboard_text_bytes(q->buffer, (size_t)q->bytes, 1);
    }
    clip->importing = 1;
    result = s->call(s->context, MM_CLIPBOARD_IMPORT_DOCUMENT, q);
    TRY(result);
    clip->importing = 0;
    return result;
}

static int read_text(MMClipboard *clip, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result = CALL(MM_CLIPBOARD_READ_TEXT);

    if (result <= 0)
        return result;
    if (!q.bytes)
        return mm_clipboard_set(clip, 0, 0, s);
    if (q.bytes < 0 || q.bytes > s->max_bytes)
        return 0;
    q.format = s->text_format;
    q.output = 1;
    result = import_document(clip, &q, s);
    TRY(result);
    if (result)
        TRY(mm_clipboard_set(clip, q.document, 0, s));
    return release_document(&q, s);
}

static int read_formats(MMClipboard *clip, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result = CALL(MM_CLIPBOARD_OPEN_READ);

    if (result <= 0)
        return result;
    for (;;)
    {
        result = CALL(MM_CLIPBOARD_NEXT_FORMAT);
        TRY(result);
        if (!result)
            break;
        q.document = q.buffer = 0;
        q.bytes = q.output = q.delay = q.allow_delay = 0;
        result = import_document(clip, &q, s);
        TRY(result);
        if (!result)
            continue;
        result = CALL(MM_CLIPBOARD_GET_DATA);
        TRY(result);
        if (!result)
            continue;
        TRY(CALL(MM_CLIPBOARD_LOCK_DATA));
        q.output = q.allow_delay = 1;
        result = import_document(clip, &q, s);
        TRY(result);
        TRY(CALL(MM_CLIPBOARD_UNLOCK_DATA));
        if (result)
        {
            TRY(mm_clipboard_set(clip, q.document, 0, s));
            clip->delayed = q.delay && q.document != 0;
            clip->import_format = q.format;
            TRY(release_document(&q, s));
            break;
        }
    }
    return CALL(MM_CLIPBOARD_CLOSE);
}

static int ensure_document(MMClipboard *clip, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result;

    if (clip->exporting || clip->importing)
    {
        q.diagnostic = MM_CLIPBOARD_BUSY_READ;
        return CALL(MM_CLIPBOARD_DIAGNOSTIC);
    }
    if (clip->current)
        return 1;

    clip->current = 1;
    if (s->transport == MM_CLIPBOARD_TEXT)
    {
        result = read_text(clip, s);
        return result == MM_CLIPBOARD_ALLOCATION_ERROR ? 0 : result;
    }
    if (s->transport == MM_CLIPBOARD_FORMATS)
        return read_formats(clip, s);
    return 1;
}

static int complete_import(MMClipboard *clip, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result;

    if (!clip->document || !clip->delayed || !clip->import_format || s->transport != MM_CLIPBOARD_FORMATS)
        return 1;
    result = CALL(MM_CLIPBOARD_OPEN_READ);
    if (result <= 0)
        return result;
    q.format = clip->import_format;
    result = CALL(MM_CLIPBOARD_GET_DATA);
    TRY(result);
    if (result)
    {
        q.document = clip->document;
        if (q.document)
            TRY(CALL(MM_CLIPBOARD_RETAIN));
        TRY(CALL(MM_CLIPBOARD_LOCK_DATA));
        q.output = 1;
        result = import_document(clip, &q, s);
        TRY(result);
        TRY(CALL(MM_CLIPBOARD_UNLOCK_DATA));
        if (result)
            TRY(mm_clipboard_set(clip, q.document, 0, s));
        clip->delayed = 0;
        clip->import_format = 0;
        TRY(release_document(&q, s));
    }
    return CALL(MM_CLIPBOARD_CLOSE);
}

int mm_clipboard_is_document(MMClipboard *clip, void *document, const MMClipboardServices *s)
{
    if (!document)
        TRY(ensure_document(clip, s));
    return clip->document == document;
}

int mm_clipboard_show(MMClipboard *clip, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result;

    TRY(ensure_document(clip, s));
    TRY(complete_import(clip, s));
    q.document = clip->document;
    if (!q.document)
        return 1;
    result = has_views(&q, s);
    TRY(result);
    q.document = clip->document;
    if (result)
        return CALL(MM_CLIPBOARD_ACTIVATE);

    q.format = s->payload_format;
    result = CALL(MM_CLIPBOARD_IS_FORMAT);
    TRY(result);
    if (!result)
    {
        TRY(CALL(MM_CLIPBOARD_OPEN_VIEW));
        return 1;
    }

    result = CALL(MM_CLIPBOARD_COPY_FOR_VIEW);
    q.document = q.editable;
    if (result > 0 && q.document)
    {
        result = CALL(MM_CLIPBOARD_OPEN_VIEW);
        if (result > 0)
            result = mm_clipboard_set(clip, q.document, 0, s);
    }
    TRY(release_document(&q, s));
    TRY(result);
    return 1;
}

int mm_clipboard_get(MMClipboard *clip, MMI32 format, int output, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result;

    TRY(ensure_document(clip, s));
    if (output)
        TRY(complete_import(clip, s));
    q.document = clip->document;
    if (!q.document)
        return 0;
    q.format = format;
    q.output = output;
    result = CALL(MM_CLIPBOARD_IS_FORMAT);
    TRY(result);
    q.document = clip->document;
    if (!result)
        return CALL(MM_CLIPBOARD_DOCUMENT_FORMAT);
    if (output)
    {
        TRY(CALL(MM_CLIPBOARD_PUBLISH_DOCUMENT));
        TRY(CALL(MM_CLIPBOARD_RETAIN));
    }
    return 1;
}

int mm_clipboard_begin_export(MMClipboard *clip, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result;

    if (clip->importing || clip->exporting)
    {
        q.diagnostic = MM_CLIPBOARD_BUSY_WRITE;
        TRY(CALL(MM_CLIPBOARD_DIAGNOSTIC));
        return 0;
    }
    result = CALL(MM_CLIPBOARD_OPEN_WRITE);
    TRY(result);
    clip->exporting = result != 0;
    return result;
}

static int discard_export(MMClipboardRequest *q, const MMClipboardServices *s, int status)
{
    int result;
    if (q->buffer)
    {
        result = s->call(s->context, MM_CLIPBOARD_UNLOCK_DATA, q);
        if (result < 0)
            status = result;
    }
    result = s->call(s->context, MM_CLIPBOARD_FREE_EXPORT, q);
    return result < 0 ? result : status;
}

static void take_export(MMClipboard *clip, MMClipboardRequest *q)
{
    q->handle = clip->export_handle;
    q->buffer = clip->export_buffer;
    q->bytes = clip->export_bytes;
    q->format = clip->export_format;
    clip->export_handle = clip->export_buffer = NULL;
    clip->export_bytes = 0;
}

static int publish_export(MMClipboard *clip, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    int result;
    if (!clip->export_handle)
        return 1;
    take_export(clip, &q);
    if (s->transport == MM_CLIPBOARD_TEXT)
    {
        result = CALL(MM_CLIPBOARD_PUBLISH_EXPORT);
        return discard_export(&q, s, result);
    }
    result = CALL(MM_CLIPBOARD_UNLOCK_DATA);
    q.buffer = NULL;
    if (result > 0)
    {
        result = CALL(MM_CLIPBOARD_PUBLISH_EXPORT);
        if (result > 0)
            return result;
    }
    return discard_export(&q, s, result);
}

int mm_clipboard_export_buffer(MMClipboard *clip, MMI32 bytes, MMI32 format, void **buffer, const MMClipboardServices *s)
{
    MMClipboardRequest q = {0};
    MMU32 padded, unit = s->text_unit;
    int result;

    *buffer = 0;
    if (!clip->exporting)
    {
        q.diagnostic = MM_CLIPBOARD_NOT_EXPORTING;
        TRY(CALL(MM_CLIPBOARD_DIAGNOSTIC));
        return 0;
    }
    TRY(publish_export(clip, s));
    if (bytes <= 0 || bytes > s->max_bytes)
        return 0;
    padded = (MMU32)bytes;
    if (s->transport == MM_CLIPBOARD_TEXT)
    {
        if (format != s->text_format || padded + unit > (MMU32)s->max_bytes)
            return 0;
        padded += unit;
    }
    else if (format == s->text_format)
    {
        padded += unit;
        padded += (unit - padded % unit) % unit;
        if (padded > 0x7fffffffUL)
            return 0;
    }
    q.format = format;
    q.bytes = (MMI32)padded;
    result = CALL(MM_CLIPBOARD_ALLOCATE_EXPORT);
    if (!q.handle)
        return result < 0 ? result : 0;
    if (result <= 0)
        return discard_export(&q, s, result);
    result = CALL(MM_CLIPBOARD_LOCK_DATA);
    if (result <= 0 || !q.buffer || q.bytes < (MMI32)padded)
        return discard_export(&q, s, result < 0 ? result : 0);
    clip->export_handle = q.handle;
    clip->export_buffer = q.buffer;
    clip->export_bytes = bytes;
    clip->export_format = format;
    *buffer = q.buffer;
    return 1;
}

static int finish_export(MMClipboard *clip, const MMClipboardServices *s, int status)
{
    MMClipboardRequest q = {0};

    if (!clip->exporting)
        return status < 0 ? status : 1;
    if (status >= 0)
        status = publish_export(clip, s);
    else if (clip->export_handle)
    {
        take_export(clip, &q);
        status = discard_export(&q, s, status);
    }
    TRY(CALL(MM_CLIPBOARD_CLOSE));
    clip->exporting = 0;
    TRY(status);
    return 1;
}

int mm_clipboard_end_export(MMClipboard *clip, const MMClipboardServices *s)
{
    return finish_export(clip, s, 1);
}

int mm_clipboard_import_text(MMI32 format, void *data, MMI32 bytes, const MMClipboardTextImport *s)
{
    void *document;
    MMI32 count, characters;
    int kind, result;

    if (format != s->format)
        return 0;
    if (!data || !bytes || !s->get)
        return 1;
    if (bytes < 0 || (s->unit != 1 && s->unit != 2))
        return 0;
    document = s->get(s->context);
    kind = document ? s->classify(s->context, document) : MM_CLIPBOARD_TEXT_UNSUPPORTED;
    TRY(kind);
    if (kind == MM_CLIPBOARD_TEXT_UNSUPPORTED)
    {
        if (document)
        {
            TRY(s->release(s->context, document));
            s->publish(s->context, 0);
        }
        document = 0;
        result = s->create_payload(s->context, &document);
        TRY(result);
        s->publish(s->context, document);
        if (!result)
            return 0;
        kind = MM_CLIPBOARD_TEXT_PAYLOAD;
    }
    if (s->delay)
    {
        s->delay(s->context, bytes > 1024);
        if (bytes > 1024)
            return 1;
    }
    count = bytes / (MMI32)s->unit;
    if (kind == MM_CLIPBOARD_TEXT_PAYLOAD)
        TRY(s->store_payload(s->context, document, data, count));
    else
    {
        TRY(s->suspend_undo(s->context, document));
        TRY(s->characters(s->context, document, &characters));
        TRY(s->replace_document(s->context, document, data, 0, count, characters - 1));
        TRY(s->resume_undo(s->context, document));
    }
    return 1;
}

static int export_text(const void *text, MMU32 count, const MMClipboardTextExport *s)
{
    MMU32 bytes;
    void *buffer = 0;
    int result;

    if (count <= 1)
        return 1;
    if (count - 1 > 0x7fffffffUL / s->unit)
        return 0;
    bytes = (count - 1) * s->unit;
    result = s->begin(s->context);
    if (result <= 0)
        return result;
    TRY(s->buffer(s->context, (MMI32)bytes, s->format, &buffer));
    if (buffer)
    {
        if (text)
            memcpy(buffer, text, bytes);
        else
            mm_piece_table_read(s->pieces(s->context), 0, buffer, bytes);
    }
    return s->end(s->context);
}

int mm_clipboard_export_text(const MMClipboardTextExport *s)
{
    if (s->unit != 1 && s->unit != 2)
        return 0;
    return export_text(NULL, s->pieces(s->context)->length / s->unit, s);
}

int mm_clipboard_export_text_buffer(const void *text, MMU32 characters, const MMClipboardTextExport *s)
{
    if ((s->unit != 1 && s->unit != 2) || (!text && characters > 1))
        return 0;
    return export_text(text, characters, s);
}

#undef TRY
#undef CALL
