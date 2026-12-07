#include "mm/clipboard.h"
#ifdef _WIN32
#include "mm/native_clipboard.h"
#define NOMINMAX
#include <windows.h>
#endif
#include "mm/piece_table.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "clipboard check failed at %d\n", __LINE__); exit(1); } } while (0)

enum { BYTE_FORMAT = 1, WIDE_FORMAT = 13, FOREIGN_FORMAT = 51, DOCUMENT_CLASS = 97, PAYLOAD_CLASS = 98 };

typedef struct Document
{
    int refs, views;
} Document;

typedef struct Test
{
    MMClipboard state;
    MMClipboardServices services;
    Document local, second, imported, editable;
    Document *rename_owner, *payload;
    void *published;
    unsigned char data[16], export_buffer[16];
    MMI32 data_bytes, imported_bytes, allocated_bytes, flushed_format;
    int open, data_available, text_available, delay, import_error;
    int copy_result, copy_on_error, open_view;
    int reads, imports, probes, closes, locks, unlocks, allocations, flushes, diagnostic;
    int owns_export, export_locked, export_locks, export_unlocks, frees, transfers;
    int allocate_result, allocate_partial, lock_result, publish_result, abort_export;
    char events[32];
    size_t events_used;
} Test;

static void event(Test *t, char value)
{
    CHECK(t->events_used + 1 < sizeof(t->events));
    t->events[t->events_used++] = value;
    t->events[t->events_used] = 0;
}

static int callback(void *context, MMClipboardOperation op, MMClipboardRequest *q)
{
    Test *t = context;
    Document *document = q->document;
    switch (op)
    {
    case MM_CLIPBOARD_HAS_VIEWS: event(t, 'v'); return document->views;
    case MM_CLIPBOARD_RENAME:
        CHECK(t->state.document == t->rename_owner);
        event(t, 'n');
        break;
    case MM_CLIPBOARD_RETAIN: event(t, '+'); ++document->refs; break;
    case MM_CLIPBOARD_RELEASE: event(t, '-'); --document->refs; break;
    case MM_CLIPBOARD_ACTIVATE: event(t, 'a'); break;
    case MM_CLIPBOARD_OPEN_VIEW:
        event(t, 's');
        if (t->open_view > 0 && document == &t->editable)
        {
            ++document->views;
            ++document->refs;
        }
        return t->open_view;
    case MM_CLIPBOARD_COPY_FOR_VIEW:
        CHECK(document == t->payload);
        event(t, 'c');
        if (t->copy_result > 0 || t->copy_on_error)
        {
            q->editable = &t->editable;
            ++t->editable.refs;
        }
        return t->copy_result;
    case MM_CLIPBOARD_EXPORT_DOCUMENT:
        event(t, 'e');
        if (t->abort_export)
        {
            void *buffer;
            CHECK(mm_clipboard_begin_export(&t->state, &t->services) == 1);
            CHECK(mm_clipboard_export_buffer(&t->state, 3, WIDE_FORMAT, &buffer, &t->services) == 1);
            CHECK(buffer == t->export_buffer);
            return -2;
        }
        break;
    case MM_CLIPBOARD_IS_FORMAT:
        if (q->format == PAYLOAD_CLASS)
        {
            event(t, 't');
            return document == t->payload;
        }
        return q->format == DOCUMENT_CLASS;
    case MM_CLIPBOARD_DOCUMENT_FORMAT: event(t, 'd'); return 0;
    case MM_CLIPBOARD_PUBLISH_DOCUMENT: event(t, 'p'); t->published = document; break;
    case MM_CLIPBOARD_DIAGNOSTIC: t->diagnostic = q->diagnostic; break;
    case MM_CLIPBOARD_READ_TEXT:
        ++t->reads;
        q->buffer = t->data;
        q->bytes = t->data_bytes;
        return t->text_available;
    case MM_CLIPBOARD_OPEN_READ:
    case MM_CLIPBOARD_OPEN_WRITE:
        return t->open;
    case MM_CLIPBOARD_NEXT_FORMAT:
        q->format = q->format == 0 ? FOREIGN_FORMAT : q->format == FOREIGN_FORMAT ? WIDE_FORMAT : 0;
        return q->format != 0;
    case MM_CLIPBOARD_GET_DATA:
        q->handle = t->data;
        return t->data_available;
    case MM_CLIPBOARD_LOCK_DATA:
        if (q->handle == t->export_buffer)
        {
            CHECK(t->owns_export && !t->export_locked);
            ++t->export_locks;
            if (t->lock_result > 0)
            {
                t->export_locked = 1;
                q->buffer = t->export_buffer;
                q->bytes = t->allocated_bytes;
            }
            return t->lock_result;
        }
        CHECK(q->handle == t->data);
        ++t->locks;
        q->buffer = t->data;
        q->bytes = t->data_bytes;
        break;
    case MM_CLIPBOARD_UNLOCK_DATA:
        if (q->handle == t->export_buffer)
        {
            CHECK(t->owns_export && t->export_locked);
            t->export_locked = 0;
            ++t->export_unlocks;
        }
        else
            ++t->unlocks;
        break;
    case MM_CLIPBOARD_CLOSE: ++t->closes; break;
    case MM_CLIPBOARD_IMPORT_DOCUMENT:
        CHECK(t->state.current && t->state.importing && !t->state.exporting);
        if (!q->output)
        {
            ++t->probes;
            return q->format == WIDE_FORMAT;
        }
        ++t->imports;
        if (t->import_error)
            return t->import_error;
        t->imported_bytes = q->bytes;
        if (!document)
        {
            q->document = &t->imported;
            ++t->imported.refs;
        }
        q->delay = q->allow_delay && t->delay;
        break;
    case MM_CLIPBOARD_ALLOCATE_EXPORT:
        CHECK(t->state.exporting && !t->state.importing && !t->owns_export);
        ++t->allocations;
        t->allocated_bytes = q->bytes;
        if (t->allocate_result > 0 || t->allocate_partial)
        {
            q->handle = t->export_buffer;
            t->owns_export = 1;
        }
        return t->allocate_result;
    case MM_CLIPBOARD_PUBLISH_EXPORT:
        CHECK(t->state.exporting && t->owns_export && q->handle == t->export_buffer);
        ++t->flushes;
        t->flushed_format = q->format;
        if (t->services.transport == MM_CLIPBOARD_TEXT)
        {
            CHECK(t->export_locked && q->buffer == t->export_buffer);
            CHECK(q->bytes == t->allocated_bytes - (MMI32)t->services.text_unit);
        }
        else
        {
            CHECK(!t->export_locked && !q->buffer);
            if (t->publish_result > 0)
            {
                t->owns_export = 0;
                ++t->transfers;
            }
        }
        return t->publish_result;
    case MM_CLIPBOARD_FREE_EXPORT:
        CHECK(q->handle == t->export_buffer && t->owns_export && !t->export_locked);
        t->owns_export = 0;
        ++t->frees;
        break;
    }
    return 1;
}

static void initialize(Test *t, int transport)
{
    static const unsigned char data[] = {'A', 0, 0, 0, 'B', 0, 'Z'};
    memset(t, 0, sizeof(*t));
    t->services.context = t;
    t->services.transport = transport;
    t->services.call = callback;
    t->services.text_unit = 2;
    t->services.text_format = t->services.wide_format = WIDE_FORMAT;
    t->services.byte_format = BYTE_FORMAT;
    t->services.max_bytes = 16;
    t->services.payload_format = PAYLOAD_CLASS;
    t->open = t->data_available = t->text_available = 1;
    t->copy_result = t->open_view = 1;
    t->allocate_result = t->lock_result = t->publish_result = 1;
    t->local.refs = t->second.refs = 1;
    t->diagnostic = -1;
    memcpy(t->data, data, sizeof(data));
    t->data_bytes = sizeof(data);
}

static void documents(void)
{
    Test t;
    initialize(&t, MM_CLIPBOARD_TEXT);
    t.local.views = t.second.views = 1;
    t.rename_owner = &t.local;
    CHECK(mm_clipboard_set(&t.state, &t.local, 1, &t.services) == 1);
    CHECK(strcmp(t.events, "+vne") == 0 && t.state.document == &t.local && t.local.refs == 2);
    t.events_used = 0;
    t.rename_owner = &t.second;
    CHECK(mm_clipboard_set(&t.state, &t.second, 0, &t.services) == 1);
    CHECK(strcmp(t.events, "vn-+vn") == 0 && t.state.document == &t.second && t.local.refs == 1);
    CHECK(mm_clipboard_set(&t.state, &t.second, 1, &t.services) == 1 && t.events_used == 6);

    t.events_used = 0;
    CHECK(mm_clipboard_get(&t.state, DOCUMENT_CLASS, 0, &t.services) == 1 && !t.events_used);
    CHECK(mm_clipboard_get(&t.state, DOCUMENT_CLASS, 1, &t.services) == 1);
    CHECK(strcmp(t.events, "p+") == 0 && t.published == &t.second && t.second.refs == 3);
    --t.second.refs;
    CHECK(mm_clipboard_get(&t.state, FOREIGN_FORMAT, 1, &t.services) == 0 && strcmp(t.events, "p+d") == 0);
    CHECK(mm_clipboard_show(&t.state, &t.services) == 1 && strcmp(t.events, "p+dva") == 0);
    t.second.views = 0;
    CHECK(mm_clipboard_show(&t.state, &t.services) == 1 && strcmp(t.events, "p+dvavts") == 0);
    CHECK(mm_clipboard_invalidate(&t.state, &t.services) == 1 && !t.state.current && t.second.refs == 2);
    t.second.views = 1;
    t.rename_owner = NULL;
    CHECK(mm_clipboard_invalidate(&t.state, &t.services) == 1 && !t.state.document && t.second.refs == 1);
}

static void show_payload(void)
{
    static const int copy_results[] = {0, -1, 1, 1, 1};
    static const int window_results[] = {1, 1, 0, -2, 1};
    static const int results[] = {1, -1, 1, -2, 1};
    static const char *const events[] = {"vtc", "vtc-", "vtcs-", "vtcs-", "vtcsv-+vn-"};
    Test t;
    unsigned i;
    initialize(&t, MM_CLIPBOARD_UNAVAILABLE);
    CHECK(mm_clipboard_show(&t.state, &t.services) == 1 && !t.events_used);

    for (i = 0; i < sizeof(copy_results) / sizeof(copy_results[0]); ++i)
    {
        int adopted = i == 4;
        initialize(&t, MM_CLIPBOARD_UNAVAILABLE);
        t.payload = &t.local;
        t.rename_owner = &t.editable;
        CHECK(mm_clipboard_set(&t.state, &t.local, 0, &t.services) == 1 && t.local.refs == 2);
        t.events_used = 0;
        t.copy_result = copy_results[i];
        t.copy_on_error = i == 1;
        t.open_view = window_results[i];
        CHECK(mm_clipboard_show(&t.state, &t.services) == results[i]);
        CHECK(!strcmp(t.events, events[i]));
        CHECK(t.state.document == (adopted ? &t.editable : &t.local));
        CHECK(t.local.refs == (adopted ? 1 : 2) && t.editable.refs == (adopted ? 2 : 0));
        CHECK(t.editable.views == adopted && !t.flushes);
    }
    t.events_used = 0;
    CHECK(mm_clipboard_show(&t.state, &t.services) == 1 && !strcmp(t.events, "va"));
    CHECK(t.state.document == &t.editable && t.editable.refs == 2 && t.editable.views == 1);

    initialize(&t, MM_CLIPBOARD_FORMATS);
    t.delay = 1;
    t.payload = &t.imported;
    t.rename_owner = &t.editable;
    CHECK(mm_clipboard_get(&t.state, DOCUMENT_CLASS, 0, &t.services) == 1);
    CHECK(t.state.delayed && t.state.document == &t.imported && t.imported.refs == 1);
    t.events_used = 0;
    CHECK(mm_clipboard_show(&t.state, &t.services) == 1 && !strcmp(t.events, "+-vtcsv-+vn-"));
    CHECK(!t.state.delayed && !t.state.import_format && t.imports == 2 && t.closes == 2);
    CHECK(t.state.document == &t.editable && t.editable.refs == 2 && !t.imported.refs);
}

static void imports(void)
{
    Test t;
    initialize(&t, MM_CLIPBOARD_FORMATS);
    t.delay = 1;
    CHECK(mm_clipboard_get(&t.state, DOCUMENT_CLASS, 0, &t.services) == 1);
    CHECK(t.state.delayed && t.state.import_format == WIDE_FORMAT && t.imported.refs == 1 && !t.published);
    CHECK(t.probes == 2 && t.imports == 1 && t.imported_bytes == 2 && t.closes == 1);
    t.data_available = 0;
    CHECK(mm_clipboard_get(&t.state, DOCUMENT_CLASS, 1, &t.services) == 1);
    CHECK(t.imports == 1 && t.state.delayed && t.imported.refs == 2 && t.closes == 2);
    --t.imported.refs;
    t.data_available = 1;
    CHECK(mm_clipboard_get(&t.state, DOCUMENT_CLASS, 1, &t.services) == 1);
    CHECK(t.imports == 2 && !t.state.delayed && !t.state.import_format && t.imported.refs == 2 && t.closes == 3);
    CHECK(t.locks == 2 && t.unlocks == 2);

    initialize(&t, MM_CLIPBOARD_TEXT);
    CHECK(mm_clipboard_get(&t.state, DOCUMENT_CLASS, 0, &t.services) == 1);
    CHECK(t.reads == 1 && t.imports == 1 && t.imported_bytes == 2 && t.imported.refs == 1);
    t.text_available = 0;
    CHECK(mm_clipboard_invalidate(&t.state, &t.services) == 1);
    CHECK(mm_clipboard_get(&t.state, DOCUMENT_CLASS, 0, &t.services) == 1);
    CHECK(t.reads == 2 && t.imports == 1 && t.imported.refs == 1);
    t.text_available = 1;
    t.data_bytes = 0;
    CHECK(mm_clipboard_invalidate(&t.state, &t.services) == 1);
    CHECK(mm_clipboard_is_document(&t.state, NULL, &t.services) == 1 && !t.imported.refs);

    initialize(&t, MM_CLIPBOARD_TEXT);
    t.import_error = MM_CLIPBOARD_ALLOCATION_ERROR;
    CHECK(mm_clipboard_is_document(&t.state, NULL, &t.services) == 1 && t.state.importing && t.state.current);
    initialize(&t, MM_CLIPBOARD_TEXT);
    t.import_error = -2;
    CHECK(mm_clipboard_is_document(&t.state, NULL, &t.services) == -2 && t.state.importing && t.state.current);
}

static void exports(void)
{
    Test t;
    void *buffer;
    initialize(&t, MM_CLIPBOARD_TEXT);
    CHECK(mm_clipboard_export_buffer(&t.state, 3, WIDE_FORMAT, &buffer, &t.services) == 0 && !buffer);
    CHECK(t.diagnostic == MM_CLIPBOARD_NOT_EXPORTING);
    CHECK(mm_clipboard_begin_export(&t.state, &t.services) == 1);
    CHECK(!mm_clipboard_begin_export(&t.state, &t.services) && t.diagnostic == MM_CLIPBOARD_BUSY_WRITE);
    CHECK(mm_clipboard_set(&t.state, &t.local, 0, &t.services) == 1 && !t.state.document);
    CHECK(t.diagnostic == MM_CLIPBOARD_BUSY_SET);
    CHECK(mm_clipboard_export_buffer(&t.state, 3, WIDE_FORMAT, &buffer, &t.services) == 1);
    CHECK(buffer == t.export_buffer && t.allocated_bytes == 5 && !t.flushes && t.state.export_handle == t.export_buffer);
    CHECK(!mm_clipboard_export_buffer(&t.state, 3, FOREIGN_FORMAT, &buffer, &t.services) && !buffer);
    CHECK(t.allocations == 1 && t.flushes == 1 && t.flushed_format == WIDE_FORMAT && t.frees == 1);
    CHECK(!mm_clipboard_export_buffer(&t.state, 15, WIDE_FORMAT, &buffer, &t.services) && !buffer);
    CHECK(mm_clipboard_end_export(&t.state, &t.services) == 1 && !t.state.exporting && t.flushes == 1);
    CHECK(mm_clipboard_end_export(&t.state, &t.services) == 1 && t.flushes == 1);
    CHECK(!t.state.export_handle && !t.state.export_buffer && t.export_locks == 1 && t.export_unlocks == 1);

    initialize(&t, MM_CLIPBOARD_FORMATS);
    t.open = 0;
    CHECK(!mm_clipboard_begin_export(&t.state, &t.services) && !t.state.exporting);
    t.open = 1;
    CHECK(mm_clipboard_begin_export(&t.state, &t.services) == 1);
    CHECK(mm_clipboard_export_buffer(&t.state, 3, WIDE_FORMAT, &buffer, &t.services) == 1 && t.allocated_bytes == 6);
    CHECK(mm_clipboard_export_buffer(&t.state, 3, FOREIGN_FORMAT, &buffer, &t.services) == 1 && t.allocated_bytes == 3);
    CHECK(mm_clipboard_end_export(&t.state, &t.services) == 1 && t.flushed_format == FOREIGN_FORMAT && t.closes == 1);
    CHECK(t.transfers == 2 && !t.frees && !t.state.export_handle && !t.owns_export && t.export_unlocks == 2);
}

static void failed_exports(void)
{
    Test t;
    void *buffer;
    initialize(&t, MM_CLIPBOARD_FORMATS);
    CHECK(mm_clipboard_begin_export(&t.state, &t.services) == 1);
    t.allocate_result = -1;
    t.allocate_partial = 1;
    CHECK(mm_clipboard_export_buffer(&t.state, 3, WIDE_FORMAT, &buffer, &t.services) == -1 && !buffer);
    CHECK(t.frees == 1 && !t.export_locks && !t.state.export_handle && !t.owns_export);
    t.allocate_result = 1;
    t.lock_result = 0;
    CHECK(mm_clipboard_export_buffer(&t.state, 3, WIDE_FORMAT, &buffer, &t.services) == 0 && !buffer);
    CHECK(t.frees == 2 && t.export_locks == 1 && !t.export_unlocks && !t.flushes && !t.state.export_handle);
    t.lock_result = 1;
    t.publish_result = 0;
    CHECK(mm_clipboard_export_buffer(&t.state, 3, WIDE_FORMAT, &buffer, &t.services) == 1);
    CHECK(mm_clipboard_end_export(&t.state, &t.services) == 1 && !t.state.exporting && !t.owns_export);
    CHECK(t.frees == 3 && t.export_unlocks == 1 && t.flushes == 1 && !t.transfers && t.closes == 1);

    initialize(&t, MM_CLIPBOARD_TEXT);
    t.publish_result = -2;
    CHECK(mm_clipboard_begin_export(&t.state, &t.services) == 1);
    CHECK(mm_clipboard_export_buffer(&t.state, 3, WIDE_FORMAT, &buffer, &t.services) == 1);
    CHECK(mm_clipboard_end_export(&t.state, &t.services) == -2 && !t.state.exporting && !t.owns_export);
    CHECK(t.flushes == 1 && t.frees == 1 && t.export_unlocks == 1 && t.closes == 1);
    CHECK(mm_clipboard_begin_export(&t.state, &t.services) == 1);
    CHECK(mm_clipboard_end_export(&t.state, &t.services) == 1 && t.closes == 2 && t.flushes == 1);

    initialize(&t, MM_CLIPBOARD_FORMATS);
    t.abort_export = 1;
    CHECK(mm_clipboard_set(&t.state, &t.local, 1, &t.services) == -2);
    CHECK(!t.state.exporting && !t.state.export_handle && !t.owns_export && t.state.document == &t.local);
    CHECK(!t.flushes && !t.transfers && t.frees == 1 && t.export_unlocks == 1 && t.closes == 1);
}

typedef struct TextTransfer
{
    void *slot, *input;
    const void *expected_released;
    char events[40], fail;
    unsigned steps;
    int failure, deferred, kind, suspension;
    MMI32 inserted, requested, characters;
    MMPieceTable source, alternate, *published;
    int switch_source, file_refs;
    unsigned char buffer[2052];
} TextTransfer;

static int text_event(void *p, char code)
{
    TextTransfer *t = p;
    CHECK(t->steps + 1 < sizeof(t->events));
    t->events[t->steps++] = code;
    t->events[t->steps] = 0;
    return t->fail == code ? t->failure : 1;
}

static void *text_get(void *p)
{
    TextTransfer *t = p;
    text_event(p, 'g');
    return t->slot;
}

static void text_publish(void *p, void *document)
{
    TextTransfer *t = p;
    text_event(p, document ? 'p' : '0');
    t->slot = document;
}

static void text_delay(void *p, int deferred)
{
    text_event(p, 'd');
    ((TextTransfer *)p)->deferred = deferred;
}

static int text_classify(void *p, void *document)
{
    TextTransfer *t = p;
    CHECK(document == t->slot);
    text_event(p, 'i');
    return t->kind;
}

static int text_release(void *p, void *document)
{
    TextTransfer *t = p;
    CHECK(document == t->expected_released && t->slot == document);
    return text_event(p, 'l');
}

static int text_create(void *p, void **document)
{
    TextTransfer *t = p;
    int status = text_event(p, 'c');
    CHECK(!t->slot);
    if (status > 0)
    {
        *document = &t->slot;
        t->kind = MM_CLIPBOARD_TEXT_PAYLOAD;
    }
    return status;
}

static int text_store(void *p, void *document, void *data, MMI32 inserted)
{
    TextTransfer *t = p;
    CHECK(t->kind == MM_CLIPBOARD_TEXT_PAYLOAD && t->slot == document && data == t->input);
    t->inserted = inserted;
    return text_event(p, 'w');
}

static int text_suspend(void *p, void *document)
{
    TextTransfer *t = p;
    int result = text_event(p, 's');
    CHECK(document == t->slot && t->kind == MM_CLIPBOARD_TEXT_DOCUMENT && t->suspension == 2);
    if (result > 0)
        ++t->suspension;
    return result;
}

static int text_characters(void *p, void *document, MMI32 *count)
{
    TextTransfer *t = p;
    CHECK(document == t->slot && t->suspension == 3);
    *count = t->characters;
    return text_event(p, 'n');
}

static int text_replace_document(void *p, void *document, void *data, MMI32 at, MMI32 inserted, MMI32 deleted)
{
    TextTransfer *t = p;
    CHECK(document == t->slot && t->suspension == 3 && data == t->input && at == 0 && deleted == t->characters - 1);
    t->inserted = inserted;
    return text_event(p, 'r');
}

static int text_resume(void *p, void *document)
{
    TextTransfer *t = p;
    int result = text_event(p, 'u');
    CHECK(document == t->slot && t->suspension == 3);
    if (result > 0)
        --t->suspension;
    return result;
}

static int export_begin(void *p)
{
    return text_event(p, 'b');
}

static int export_buffer(void *p, MMI32 bytes, MMI32 format, void **buffer)
{
    TextTransfer *t = p;
    int status = text_event(p, 'a');
    CHECK(format == WIDE_FORMAT);
    t->requested = bytes;
    if (t->switch_source)
        t->published = &t->alternate;
    if (status > 0)
        *buffer = t->buffer;
    return status;
}

static MMPieceTable *export_pieces(void *p)
{
    TextTransfer *t = p;
    text_event(p, 'n');
    return t->published;
}

static void export_retain(void *p, void *file)
{
    TextTransfer *t = p;
    CHECK(file == t);
    ++t->file_refs;
}

static void export_release(void *p, void *file)
{
    TextTransfer *t = p;
    CHECK(file == t && t->file_refs > 0);
    --t->file_refs;
}

static int export_read(void *p, const MMFilePiece *piece, void *buffer)
{
    TextTransfer *t = p;
    CHECK(piece->file == t && !piece->offset && piece->length == 2048 && buffer == t->buffer);
    return text_event(p, 'r') > 0;
}

static int export_end(void *p)
{
    return text_event(p, 'e');
}

static void text_documents(void)
{
    TextTransfer t;
    unsigned char input[1026] = {0};
    MMClipboardTextImport import = {0};
    MMClipboardTextExport export = {0};
    MMPieceFiles files = {0};
    MMFilePiece piece;
    unsigned i;

    memset(&t, 0, sizeof(t));
    t.input = input;
    import.context = &t;
    import.format = WIDE_FORMAT;
    import.unit = 2;
    import.get = text_get;
    import.publish = text_publish;
    import.delay = text_delay;
    import.classify = text_classify;
    import.release = text_release;
    import.create_payload = text_create;
    import.store_payload = text_store;
    import.suspend_undo = text_suspend;
    import.characters = text_characters;
    import.replace_document = text_replace_document;
    import.resume_undo = text_resume;
    CHECK(!mm_clipboard_import_text(FOREIGN_FORMAT, input, 8, &import) && !t.steps);
    CHECK(mm_clipboard_import_text(WIDE_FORMAT, NULL, 0, &import) == 1 && !t.steps);
    CHECK(mm_clipboard_import_text(WIDE_FORMAT, input, 1026, &import) == 1);
    CHECK(!strcmp(t.events, "gcpd") && t.slot == &t.slot && t.deferred);
    t.steps = 0;
    t.fail = 'w';
    CHECK(mm_clipboard_import_text(WIDE_FORMAT, input, 1024, &import) == 1);
    CHECK(!strcmp(t.events, "gidw") && !t.deferred && t.inserted == 512);
    t.steps = 0;
    t.failure = -2;
    import.delay = NULL;
    CHECK(mm_clipboard_import_text(WIDE_FORMAT, input, 1025, &import) == -2);
    CHECK(!strcmp(t.events, "giw") && t.inserted == 512);
    t.steps = 0;
    t.kind = MM_CLIPBOARD_TEXT_UNSUPPORTED;
    t.slot = input;
    t.expected_released = input;
    t.fail = 'c';
    t.failure = 0;
    CHECK(!mm_clipboard_import_text(WIDE_FORMAT, input, 4, &import));
    CHECK(!strcmp(t.events, "gil0c0") && !t.slot);

    t.steps = 0;
    t.slot = input;
    t.kind = MM_CLIPBOARD_TEXT_DOCUMENT;
    t.characters = 12;
    t.suspension = 2;
    import.delay = text_delay;
    CHECK(mm_clipboard_import_text(WIDE_FORMAT, input, 1026, &import) == 1);
    CHECK(!strcmp(t.events, "gid") && t.deferred && t.suspension == 2 && t.slot == input);
    t.steps = 0;
    t.fail = 'r';
    CHECK(mm_clipboard_import_text(WIDE_FORMAT, input, 1024, &import) == 1);
    CHECK(!strcmp(t.events, "gidsnru") && !t.deferred && t.suspension == 2 && t.inserted == 512);
    import.delay = NULL;
    t.steps = 0;
    t.characters = 1;
    t.fail = 0;
    CHECK(mm_clipboard_import_text(WIDE_FORMAT, input, 1, &import) == 1);
    CHECK(!strcmp(t.events, "gisnru") && t.suspension == 2 && !t.inserted);
    t.steps = 0;
    t.fail = 'r';
    t.failure = -2;
    CHECK(mm_clipboard_import_text(WIDE_FORMAT, input, 4, &import) == -2);
    CHECK(!strcmp(t.events, "gisnr") && t.suspension == 3 && t.slot == input);

    memset(&t, 0, sizeof(t));
    files.context = &t;
    files.retain = export_retain;
    files.release = export_release;
    files.read = export_read;
    CHECK(mm_piece_table_init(&t.source, NULL, &files, 0) == MM_DATA_OK);
    CHECK(mm_piece_table_init(&t.alternate, NULL, &files, 0) == MM_DATA_OK);
    t.published = &t.source;
    export.context = &t;
    export.format = WIDE_FORMAT;
    export.unit = 2;
    export.pieces = export_pieces;
    export.begin = export_begin;
    export.buffer = export_buffer;
    export.end = export_end;
    CHECK(mm_piece_table_replace(&t.source, 0, 0, "\r\0", 2) == MM_DATA_OK);
    CHECK(mm_clipboard_export_text(&export) == 1 && !strcmp(t.events, "n"));
    t.steps = 0;
    CHECK(mm_piece_table_replace(&t.source, 0, 0, "a\0b\0\0\0c\0", 8) == MM_DATA_OK);
    CHECK(mm_piece_table_replace(&t.alternate, 0, 0, "1\0\0\0\r\nX\0\r\0", 10) == MM_DATA_OK);
    t.switch_source = 1;
    memset(t.buffer, 0xa5, sizeof(t.buffer));
    CHECK(mm_clipboard_export_text(&export) == 1 && !strcmp(t.events, "nbane") && t.requested == 8);
    CHECK(!memcmp(t.buffer, "1\0\0\0\r\nX\0", 8) && t.buffer[8] == 0xa5);
    t.steps = 0;
    memset(t.buffer, 0xa5, sizeof(t.buffer));
    CHECK(mm_clipboard_export_text_buffer("Z\0\0\0\r\0", 3, &export) == 1 && !strcmp(t.events, "bae"));
    CHECK(t.requested == 4 && !memcmp(t.buffer, "Z\0\0\0", 4) && t.buffer[4] == 0xa5);
    t.switch_source = 0;
    t.steps = 0;
    t.fail = 'a';
    CHECK(mm_clipboard_export_text(&export) == 1 && !strcmp(t.events, "nbae"));
    t.steps = 0;
    t.failure = -2;
    CHECK(mm_clipboard_export_text(&export) == -2 && !strcmp(t.events, "nba"));

    t.steps = 0;
    t.published = &t.source;
    t.fail = 'r';
    t.failure = 0;
    piece.file = &t;
    piece.offset = 0;
    piece.length = 2050;
    CHECK(mm_piece_table_replace_file(&t.source, 0, t.source.length, &piece, 0) == MM_DATA_OK);
    CHECK(mm_clipboard_export_text(&export) == 1 && !strcmp(t.events, "nbanre") && t.requested == 2048);
    for (i = 0; i < 2048; ++i)
        CHECK(t.buffer[i] == 0xa3);
    CHECK(mm_piece_table_dispose(&t.alternate) == MM_DATA_OK);
    CHECK(mm_piece_table_dispose(&t.source) == MM_DATA_OK && !t.file_refs);
}

static void utf8_clipboard(void)
{
    static const char input[] = "A\r\n\xc3\xa9\n\0\xf0\x9f\x99\x82";
    static const unsigned char narrow[] = {'A', '\r', 0xe9, '\r', 0, '?'};
    static const unsigned short wide[] = {'A', '\r', 0xe9, '\r', 0, 0xd83d, 0xde42};
    static const unsigned char ansi_export[] = {0xe9, '\r', '\n', 0, 0xff};
    static const unsigned char wide_export[] = {0x3d, 0xd8, 0x42, 0xde, 0, 0, 0x00, 0xd8};
    static const unsigned char invalid_wide[] = {'A', 0, 0, 0xd8};
    static const char invalid_utf8[] = "A\xed\xa0\x80";
    MMClipboardTextBuffer output = {0};
    void *previous;
    char *encoded;

    CHECK(mm_clipboard_decode_utf8(NULL, input, sizeof(input) - 1, 1, &output));
    CHECK(output.bytes == sizeof(narrow) && !memcmp(output.data, narrow, sizeof(narrow)));
    previous = output.data;
    CHECK(!mm_clipboard_decode_utf8(NULL, invalid_utf8, sizeof(invalid_utf8) - 1, 1, &output));
    CHECK(output.data == previous && output.bytes == sizeof(narrow));
    CHECK(mm_clipboard_decode_utf8(NULL, input, sizeof(input) - 1, 2, &output));
    CHECK(output.bytes == sizeof(wide) && !memcmp(output.data, wide, sizeof(wide)));
    CHECK(mm_clipboard_decode_utf8(NULL, NULL, 0, 2, &output) && !output.data && !output.bytes);

    encoded = mm_clipboard_encode_utf8(NULL, ansi_export, sizeof(ansi_export), 1);
    CHECK(encoded && !strcmp(encoded, "\xc3\xa9\r\n"));
    mm_clipboard_text_free(encoded);
    encoded = mm_clipboard_encode_utf8(NULL, wide_export, sizeof(wide_export), 2);
    CHECK(encoded && !strcmp(encoded, "\xf0\x9f\x99\x82"));
    mm_clipboard_text_free(encoded);
    CHECK(!mm_clipboard_encode_utf8(NULL, invalid_wide, sizeof(invalid_wide), 2));
    encoded = mm_clipboard_encode_utf8(NULL, NULL, 0, 1);
    CHECK(encoded && !*encoded);
    mm_clipboard_text_free(encoded);
}

#ifdef _WIN32
static struct
{
    HWND application;
    UINT message;
    WPARAM word;
    LPARAM value;
    int delivered, clear_application;
} viewer_probe;

static LRESULT CALLBACK viewer_probe_proc(HWND window, UINT message, WPARAM word, LPARAM value)
{
    if (message == WM_DRAWCLIPBOARD || message == WM_CHANGECBCHAIN)
    {
        viewer_probe.message = message;
        viewer_probe.word = word;
        viewer_probe.value = value;
        ++viewer_probe.delivered;
        if (viewer_probe.clear_application)
            viewer_probe.application = NULL;
        return 0;
    }
    return DefWindowProcA(window, message, word, value);
}

static void *viewer_probe_window(void)
{
    return viewer_probe.application;
}

static void native_viewer_messages(void)
{
    MMNativeClipboardViewer viewer = {0};
    WNDCLASSA window_class = {0};
    HWND application, receiver;
    window_class.lpfnWndProc = viewer_probe_proc;
    window_class.hInstance = GetModuleHandleA(NULL);
    window_class.lpszClassName = "MMClipboardViewerFixture";
    CHECK(RegisterClassA(&window_class));
    application = CreateWindowExA(0, window_class.lpszClassName, "", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL,
                                  window_class.hInstance, NULL);
    receiver = CreateWindowExA(0, window_class.lpszClassName, "", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL,
                               window_class.hInstance, NULL);
    CHECK(application && receiver);
    viewer_probe.application = application;
    viewer.next = receiver;

    mm_native_clipboard_viewer_chain(&viewer, (size_t)application, 0);
    CHECK(viewer_probe.delivered == 1 && viewer_probe.message == WM_CHANGECBCHAIN);
    CHECK(viewer_probe.word == (WPARAM)application && viewer_probe.value == 0 && viewer.next == receiver);
    mm_native_clipboard_viewer_chain(&viewer, (size_t)receiver, (ptrdiff_t)application);
    CHECK(viewer_probe.delivered == 1 && viewer.next == application);

    CHECK(mm_native_clipboard_viewer_draw(&viewer, (size_t)-1, -27, viewer_probe_window));
    CHECK(viewer_probe.delivered == 2 && viewer_probe.message == WM_DRAWCLIPBOARD);
    CHECK(viewer_probe.word == (WPARAM)-1 && viewer_probe.value == -27);
    viewer_probe.clear_application = 1;
    CHECK(!mm_native_clipboard_viewer_draw(&viewer, 0, 0, viewer_probe_window));
    CHECK(viewer_probe.delivered == 3 && !viewer_probe.application);

    mm_native_clipboard_viewer_disconnect(&viewer, NULL);
    CHECK(!viewer.next);
    CHECK(!mm_native_clipboard_viewer_draw(&viewer, 0, 0, viewer_probe_window) && viewer_probe.delivered == 3);
    CHECK(DestroyWindow(receiver) && DestroyWindow(application));
    CHECK(UnregisterClassA(window_class.lpszClassName, window_class.hInstance));
}

static void native_export_handles(void)
{
    MMClipboardRequest request = {0};
    unsigned char *buffer;
    unsigned i;
    CHECK(mm_native_clipboard_call(NULL, MM_CLIPBOARD_EXPORT_DOCUMENT, &request) == MM_NATIVE_CLIPBOARD_UNHANDLED);
    request.bytes = 7;
    request.format = MM_NATIVE_CLIPBOARD_BYTE_FORMAT;
    CHECK(mm_native_clipboard_call(NULL, MM_CLIPBOARD_ALLOCATE_EXPORT, &request) == 1 && request.handle);
    CHECK(mm_native_clipboard_call(NULL, MM_CLIPBOARD_LOCK_DATA, &request) == 1 && request.buffer && request.bytes >= 7);
    buffer = request.buffer;
    for (i = 0; i < 7; ++i)
        CHECK(!buffer[i]);
    buffer[0] = 'A';
    CHECK(mm_native_clipboard_call(NULL, MM_CLIPBOARD_UNLOCK_DATA, &request) == 1);
    /* Without an open clipboard, the system declines publication and the caller still owns the handle. */
    CHECK(mm_native_clipboard_call(NULL, MM_CLIPBOARD_PUBLISH_EXPORT, &request) == 0);
    CHECK(mm_native_clipboard_call(NULL, MM_CLIPBOARD_LOCK_DATA, &request) == 1 && request.buffer);
    CHECK(((const unsigned char *)request.buffer)[0] == 'A');
    CHECK(mm_native_clipboard_call(NULL, MM_CLIPBOARD_UNLOCK_DATA, &request) == 1);
    CHECK(mm_native_clipboard_call(NULL, MM_CLIPBOARD_FREE_EXPORT, &request) == 1);
}
#endif

int main(void)
{
    unsigned short text[] = {'a', 10, 10, 13, 10, 'b', 13, 'c'};
    static const unsigned short normalized[] = {'a', 13, 13, 13, 'b', 13, 'c'};
    static const unsigned char wide[] = {0, 'a', 'b', 0, 0, 0, 'c'};
    CHECK(mm_clipboard_normalize_paragraphs(text, sizeof(text) / sizeof(text[0])) == 7);
    CHECK(memcmp(text, normalized, sizeof(normalized)) == 0);
    CHECK(mm_clipboard_text_bytes(wide, sizeof(wide), 2) == 4);
    CHECK(mm_clipboard_text_bytes(wide + 1, 6, 1) == 2);
    CHECK(mm_clipboard_text_bytes(wide, 3, 2) == 2);
    utf8_clipboard();
    documents();
    show_payload();
    imports();
    exports();
    failed_exports();
#ifdef _WIN32
    native_export_handles();
    native_viewer_messages();
#endif
    text_documents();
    puts("Clipboard ownership, import, export and text policy passed");
    return 0;
}
