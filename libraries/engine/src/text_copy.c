#include "mm/text_copy.h"
#include "mm/byte_text.h"
#include "mm/string_ops.h"
#include "mm/text_access.h"
#include "mm/wide.h"
#include <string.h>
static MMU32 key(unsigned kind, MMI32 cp)
{
    return ((MMU32)kind << 24) | ((MMU32)cp & 0xffffffUL);
}
static MMI32 position(MMU32 key)
{
    return (MMI32)(key & 0xffffffUL);
}
static MMI32 source_characters(const MMTextCopyServices *s)
{
    return s->snapshot ? s->snapshot->characters : s->source_characters(s->context);
}
static int import(MMI32 index, unsigned kind, int lock_first, MMI32 *out, const MMTextCopyServices *s)
{
    MMGroup rows;
    const void *bytes;
    MMI32 count;
    int r = 0;
    if (s->snapshot)
    {
        MMGroup *group = mm_text_collection_argument_group(s->snapshot->arguments);
        if (!group)
            return 0;
        rows = *group;
    }
    else
        rows = s->source_arguments(s->context);
    if (lock_first && mm_storage_lock(rows.storage, 0) != MM_STORAGE_OK)
        return 0;
    bytes = mm_text_argument_payload(&rows, index, &count);
    if (lock_first || (bytes && mm_storage_lock(rows.storage, 0) == MM_STORAGE_OK))
    {
        if (bytes)
            r = mm_text_argument_ensure(kind, bytes, count, out, &s->target.edit.format.properties.arguments);
        mm_storage_unlock(rows.storage, 0);
    }
    return r;
}
static int apply(MMI32 at, MMI32 span, const MMTextPropertyChange *change, const MMTextCopyServices *s)
{
    if (s->target.validate_apply)
        s->target.validate_apply(s->target.context, at, span);
    return mm_text_properties_apply_changes(at, span, s->target.characters(s->target.context), change, 1,
                                            &s->target.edit.format.properties);
}
int mm_text_copy_properties(MMI32 from, MMI32 at, MMI32 source_span, MMI32 target_span, unsigned first, unsigned end,
                            const MMTextCopyServices *s)
{
    MMTextPropertyEntry entry;
    MMTextPropertyChange change;
    const MMTextPropertyServices *target = &s->target.edit.format.properties;
    MMI32 i, a, b, value;
    unsigned kind;
    int r;
    if (s->check_properties)
        s->check_properties(s->context, from, at, source_span, target_span);
    change.kind = 0;
    change.value = 0;
    change.mask = 0xffffffffUL;
    mm_text_property_find(key(first, 0), s->target.characters(s->target.context), 0, 0, &i, target);
    while (mm_text_property_fetch(i++, s->target.characters(s->target.context), &entry, 0, target))
    {
        kind = (unsigned)(entry.key >> 24);
        if (kind >= end)
            break;
        if (change.kind == kind)
            continue;
        change.kind = kind;
        r = s->target.edit.reserve(s->target.edit.context, 2);
        if (r < 0)
            return r;
        if (r)
        {
            r = apply(at, target_span, &change, s);
            if (r < 0)
                return r;
        }
        else
            s->warning(s->context, MM_TEXT_COPY_GROW);
    }
    mm_text_property_find(key(first, 0), source_characters(s), 0, 0, &i, &s->source);
    while (mm_text_property_fetch(i++, source_characters(s), &entry, &b, &s->source))
    {
        kind = (unsigned)(entry.key >> 24);
        if (kind >= end)
            break;
        a = position(entry.key);
        if (b <= from || a >= from + source_span)
            continue;
        if (b >= from + source_span)
            b = from + target_span;
        a += at - from;
        b += at - from;
        if (a < at)
            a = at;
        if (b > at + target_span)
            b = at + target_span;
        if (a >= b)
            continue;
        change.kind = kind;
        if (mm_text_property_has_argument(kind) && entry.value > 0)
        {
            r = import(entry.value - 1, kind, 0, &value, s);
            if (r < 0)
                return r;
            if (!r)
            {
                s->warning(s->context, MM_TEXT_COPY_ARGUMENT);
                continue;
            }
            change.value = (MMU32)value;
        }
        else
            change.value = (MMU32)entry.value;
        r = s->target.edit.reserve(s->target.edit.context, 2);
        if (r < 0)
            return r;
        if (r)
        {
            r = apply(a, b - a, &change, s);
            if (r < 0)
                return r;
        }
        else
        {
            s->warning(s->context, MM_TEXT_COPY_GROW);
            mm_text_property_ref(kind, mm_signed_word(change.value), 0, &target->arguments);
        }
    }
    return 1;
}
int mm_text_copy_document(MMI32 from, MMI32 count, MMI32 at, MMI32 deleted, MMU32 flags, const MMTextCopyServices *s)
{
    MMTextReplaceRequest q;
    MMTextPropertyEntry entry, fresh;
    const MMTextPropertyServices *target = &s->target.edit.format.properties;
    MMI32 protected_tail = 0, a, b, source_span, i, index, cp;
    unsigned kind;
    int r, t;
    if (s->target.characters(s->target.context) + count >= 0x00800000L)
    {
        s->target.too_much(s->target.context);
        return 0;
    }
    r = s->target.edit.undo(s->target.edit.context, at, at + deleted, count);
    if (r <= 0)
        return r;
    if (at + deleted == s->target.characters(s->target.context))
    {
        if (!s->snapshot)
        {
            r = s->check_tail(s->context, from + count - 1, count, deleted);
            if (r <= 0)
                return r;
        }
        --deleted;
        --count;
        protected_tail = 1;
    }
    if (count > 0 || deleted > 0)
    {
        memset(&q, 0, sizeof(q));
        if (s->snapshot)
        {
            q.kind = MM_TEXT_REPLACE_BYTES;
            q.data = s->snapshot->bytes.buffers[0].data + (size_t)from * s->snapshot->unit;
        }
        else
        {
            q.kind = MM_TEXT_REPLACE_STREAM;
            q.stream = s->source_stream(s->context);
        }
        q.source = from;
        q.inserted = count;
        q.at = at;
        q.deleted = deleted;
        r = s->target.replace_virtual(s->target.context, &q);
        if (r < 0)
            return r;
        if (!r)
        {
            t = s->target.edit.cancel(s->target.edit.context);
            return t < 0 ? t : 0;
        }
    }
    if (count > 0)
    {
        r = mm_text_copy_properties(from, at, count, count, 0, 128, s);
        if (r < 0)
            return r;
    }
    if (count + protected_tail > 0)
    {
        a = at;
        b = at + count;
        r = mm_text_paragraph_bounds(&a, &b, s->target.characters(s->target.context), 0, &s->target.edit.paragraphs);
        if (r <= 0)
            return r;
        source_span = count - a + at;
        if (source_span > 0 && a < b)
        {
            r = mm_text_copy_properties(from + a - at, a, source_span, b - a, 128, 192, s);
            if (r < 0)
                return r;
        }
    }
    if (count > 0)
    {
        mm_text_property_find(key(192, from), source_characters(s), 0, 0, &i, &s->source);
        while (i < s->source.rows.count(s->source.rows.context))
        {
            s->source.rows.get(s->source.rows.context, i++, &entry);
            cp = position(entry.key);
            if (cp < from || cp >= from + count || entry.value < 1)
                continue;
            kind = (unsigned)(entry.key >> 24);
            fresh.key = key(kind, at + cp - from);
            /* The native object pass imports every kind as an argument, even
             * client odd kinds classified inline elsewhere. */
            r = import(entry.value - 1, kind, 1, &fresh.value, s);
            if (r < 0)
                return r;
            if (!r)
                continue;
            if (mm_text_property_find(fresh.key, s->target.characters(s->target.context), 0, 0, &index, target))
                ++index;
            r = target->rows.insert(target->rows.context, index, &fresh);
            if (r < 0)
                return r;
            if (!r)
                mm_text_argument_ref(fresh.value, 0, &target->arguments);
        }
    }
    r = s->target.edit.commit(s->target.edit.context);
    if (r <= 0)
        return r;
    s->target.edit.validate(s->target.edit.context);
    return s->target.notify(s->target.context, at, count + protected_tail, deleted + protected_tail, flags);
}

void mm_text_copy_snapshot_dispose(MMTextCopySnapshot *snapshot)
{
    if (snapshot->unit)
        mm_storage_dispose(&snapshot->bytes);
    mm_text_collection_dispose(snapshot->arguments);
    mm_text_collection_dispose(snapshot->properties);
    memset(snapshot, 0, sizeof(*snapshot));
}

static unsigned char *snapshot_text_buffer(MMTextCopySnapshot *snapshot, MMI32 count, unsigned unit)
{
    unsigned char *text;
    unsigned short cr = '\r';
    if ((unit != 1 && unit != 2) || count < 0 || (MMU32)count >= MM_STORAGE_LIMIT / unit - 1)
        return NULL;
    if (mm_storage_init(&snapshot->bytes, NULL) != MM_STORAGE_OK)
        return NULL;
    snapshot->unit = unit;
    if (mm_storage_resize_exact(&snapshot->bytes, 0, ((MMU32)count + 1) * unit, MM_STORAGE_NORMAL) != MM_STORAGE_OK)
    {
        mm_text_copy_snapshot_dispose(snapshot);
        return NULL;
    }
    snapshot->characters = count + 1;
    text = snapshot->bytes.buffers[0].data;
    if (unit == 1)
        text[count] = (unsigned char)cr;
    else
        memcpy(text + (size_t)count * unit, &cr, unit);
    return text;
}

int mm_text_copy_snapshot_set_text(MMTextCopySnapshot *snapshot, const void *text, MMI32 count, unsigned unit)
{
    MMTextCopySnapshot staged = {0};
    unsigned char *buffer;
    if (count && !text)
        return 0;
    buffer = snapshot_text_buffer(&staged, count, unit);
    if (!buffer)
        return 0;
    if (count)
        memcpy(buffer, text, (size_t)count * unit);
    mm_text_copy_snapshot_dispose(snapshot);
    *snapshot = staged;
    return 1;
}

int mm_text_copy_snapshot_capture_plain(MMTextCopySnapshot *snapshot, MMPieceTable *source, unsigned unit,
                                        MMI32 first, MMI32 count)
{
    MMTextCopySnapshot staged = {0};
    unsigned char *buffer;
    if ((unit != 1 && unit != 2) || first < 0 || count <= 0 || source->length % unit ||
        (MMU32)first > source->length / unit || (MMU32)count > source->length / unit - (MMU32)first)
        return 0;
    buffer = snapshot_text_buffer(&staged, count, unit);
    if (!buffer)
        return 0;
    if (mm_piece_table_read(source, (MMU32)first * unit, buffer, (MMU32)count * unit) != MM_DATA_OK)
    {
        mm_text_copy_snapshot_dispose(&staged);
        return 0;
    }
    mm_text_copy_snapshot_dispose(snapshot);
    *snapshot = staged;
    return 1;
}

int mm_text_copy_snapshot_capture(MMTextCopySnapshot *snapshot, MMPieceTable *source,
                                  const MMTextCollection *properties, const MMTextCollection *arguments,
                                  unsigned unit)
{
    const MMU32 bytes = source->length;
    unsigned char *text;
    unsigned short tail = 0;
    if ((unit != 1 && unit != 2) || !bytes || bytes % unit || bytes / unit >= 0x00800000UL)
        return 0;
    if (mm_storage_init(&snapshot->bytes, NULL) != MM_STORAGE_OK)
        return 0;
    snapshot->unit = unit;
    if (mm_storage_resize_exact(&snapshot->bytes, 0, bytes, MM_STORAGE_NORMAL) != MM_STORAGE_OK)
        goto failed;
    text = snapshot->bytes.buffers[0].data;
    if (mm_piece_table_read(source, 0, text, bytes) != MM_DATA_OK)
        goto failed;
    if (unit == 1)
        tail = text[bytes - 1];
    else
        memcpy(&tail, text + bytes - unit, unit);
    if (tail != '\r')
        goto failed;
    if (properties && !(snapshot->properties = mm_text_collection_clone(properties, NULL)))
        goto failed;
    if (arguments && !(snapshot->arguments = mm_text_collection_clone(arguments, NULL)))
        goto failed;
    snapshot->characters = (MMI32)(bytes / unit);
    return 1;
failed:
    mm_text_copy_snapshot_dispose(snapshot);
    return 0;
}

static int copy_snapshot(const MMTextCopySnapshot *snapshot, MMI32 count, MMI32 at, MMI32 deleted, MMU32 flags,
                         const MMTextCopyServices *target)
{
    MMTextCopyServices services = *target;
    MMTextPropertyBinding source = {0};
    source.collection = snapshot->properties;
    mm_text_collection_property_rows(&services.source.rows, &source);
    services.snapshot = snapshot;
    services.check_properties = NULL;
    return mm_text_copy_document(0, count, at, deleted, flags, &services);
}

int mm_text_copy_snapshot_apply(const MMTextCopySnapshot *snapshot, MMU32 flags, const MMTextCopyServices *target)
{
    if (!snapshot->characters)
        return 0;
    return copy_snapshot(snapshot, snapshot->characters, 0, target->target.characters(target->target.context),
                         flags, target);
}

int mm_text_copy_snapshot_replace(const MMTextCopySnapshot *snapshot, MMI32 at, MMI32 deleted, MMU32 flags,
                                  const MMTextCopyServices *target)
{
    if (snapshot->characters <= 1)
        return 0;
    return copy_snapshot(snapshot, snapshot->characters - 1, at, deleted, flags, target);
}

int mm_text_copy_snapshot_restore(const MMTextCopySnapshot *snapshot, MMPieceTable *target,
                                  MMTextCollection **properties, MMTextCollection **arguments,
                                  const MMTextCollectionConfig *config, const MMTextCopyRestoreServices *services)
{
    MMTextCollection *new_properties = NULL, *new_arguments = NULL;
    MMI32 previous = services->characters(services->context);
    int result;
    if (!snapshot->characters)
        return 0;
    if (snapshot->properties && !(new_properties = mm_text_collection_clone(snapshot->properties, config)))
        return 0;
    if (snapshot->arguments && !(new_arguments = mm_text_collection_clone(snapshot->arguments, config)))
        goto failed;
    if (mm_piece_table_replace(target, 0, target->length, snapshot->bytes.buffers[0].data,
                               (MMU32)snapshot->characters * snapshot->unit) != MM_DATA_OK)
        goto failed;
    mm_text_collection_dispose(*arguments);
    mm_text_collection_dispose(*properties);
    *arguments = new_arguments;
    *properties = new_properties;
    result = services->invalidate(services->context, 0, services->characters(services->context), previous);
    if (result < 0)
        return result;
    mm_text_format_clear_ranges(services->format);
    return 1;
failed:
    mm_text_collection_dispose(new_arguments);
    mm_text_collection_dispose(new_properties);
    return 0;
}

/* Bind a private C snapshot as the destination of the same rich-copy operations
 * used by the live editor. It needs paragraph navigation and property interning,
 * with no document, view, or undo callbacks. */
typedef struct SnapshotCopy
{
    MMTextCopySnapshot *target;
    MMPieceTable *pieces;
    MMTextCollection *arguments;
    MMTextPropertyBinding properties;
    MMTextPropertyServices *property_services;
    int failed;
} SnapshotCopy;

static MMI32 snapshot_characters(void *context)
{
    return ((SnapshotCopy *)context)->target->characters;
}
static int snapshot_character(void *context, MMI32 cp, MMU32 *out)
{
    const MMTextCopySnapshot *text = ((SnapshotCopy *)context)->target;
    const unsigned char *data = text->bytes.buffers[0].data + (size_t)cp * text->unit;
    unsigned short wide;
    if (text->unit == 1)
        *out = *data;
    else
    {
        memcpy(&wide, data, sizeof(wide));
        *out = wide;
    }
    return 1;
}
static unsigned snapshot_flags(void *context, MMU32 character)
{
    (void)context;
    return mm_string_character_flags(character);
}
static void snapshot_ignore_diagnostic(void *context, int issue)
{
    (void)context;
    (void)issue;
}
static int snapshot_paragraph(void *context, int kind, MMI32 cp, MMI32 *out)
{
    static const int nav[] = {MM_TEXT_NAV_START, MM_TEXT_NAV_END, MM_TEXT_NAV_IS_START, MM_TEXT_NAV_NEXT};
    MMTextAccessServices access = {0};
    access.context = context;
    access.character = snapshot_character;
    access.classify = snapshot_flags;
    access.diagnostic = snapshot_ignore_diagnostic;
    return mm_text_navigate(nav[kind], cp, 0, snapshot_characters(context), out, &access);
}
static int snapshot_paragraph_end(void *context, MMI32 cp, MMI32 *out)
{
    return snapshot_paragraph(context, MM_TEXT_PARA_END, cp, out);
}
static void *snapshot_arguments(void *context, int slot)
{
    (void)slot;
    return ((SnapshotCopy *)context)->target->arguments;
}
static void snapshot_set_arguments(void *context, int slot, void *arguments)
{
    (void)slot;
    ((SnapshotCopy *)context)->target->arguments = arguments;
}
static int snapshot_new_arguments(void *context, MMI32 bytes, void **out)
{
    (void)context;
    *out = mm_text_collection_new_arguments((MMU32)bytes, NULL);
    return *out ? 1 : -1;
}
static int snapshot_add_argument(void *context, void *group, const void *data, MMI32 bytes, MMU32 fixed, MMI32 *out)
{
    MMU32 index;
    (void)context;
    if (!mm_text_collection_add_argument(group, data, (MMU32)bytes, fixed, &index))
        return -1;
    *out = (MMI32)index;
    return 1;
}
static int snapshot_reserve(void *context, MMI32 count)
{
    return mm_text_collection_reserve_properties(((SnapshotCopy *)context)->target->properties, count) ? 1 : -1;
}
static void snapshot_diagnostic(void *context, int issue)
{
    (void)issue;
    ((SnapshotCopy *)context)->failed = 1;
}
static void snapshot_noop(void *context)
{
    (void)context;
}
static int snapshot_ok(void *context)
{
    (void)context;
    return 1;
}
static int snapshot_no_edit(void *context, MMI32 at, MMI32 end, MMI32 inserted)
{
    (void)context;
    (void)at;
    (void)end;
    (void)inserted;
    return 1;
}
static int snapshot_no_notify(void *context, MMI32 at, MMI32 inserted, MMI32 deleted, MMU32 flags)
{
    (void)flags;
    return snapshot_no_edit(context, at, deleted, inserted);
}
static int snapshot_replace(void *context, const MMTextReplaceRequest *q)
{
    SnapshotCopy *copy = context;
    MMTextCopySnapshot *text = copy->target;
    size_t offset = (size_t)q->at * text->unit, bytes = (size_t)q->inserted * text->unit;
    MMI32 characters = text->characters + q->inserted - q->deleted;
    unsigned char *buffer;
    if (mm_storage_ensure(&text->bytes, (MMU32)characters * text->unit, 0, 0) != MM_STORAGE_OK)
        return 0;
    buffer = text->bytes.buffers[0].data;
    memmove(buffer + offset + bytes, buffer + offset + (size_t)q->deleted * text->unit,
            (size_t)(text->characters - q->at - q->deleted) * text->unit);
    if (q->kind == MM_TEXT_REPLACE_STREAM)
    {
        if (mm_piece_table_read(q->stream, (MMU32)q->source * text->unit, buffer + offset, (MMU32)bytes) != MM_DATA_OK)
            return 0;
    }
    else if (bytes)
        memcpy(buffer + offset, q->data, bytes);
    text->characters = characters;
    return mm_text_properties_adjust(q->at, q->inserted, q->deleted, characters, copy->property_services);
}
static void snapshot_target(SnapshotCopy *copy, MMTextCopyServices *s)
{
    MMTextReplaceRichServices *target = &s->target;
    MMTextPropertyServices *properties = &target->edit.format.properties;
    MMTextArgumentServices *arguments = &properties->arguments;
    copy->property_services = properties;
    s->context = target->context = target->edit.context = copy;
    s->warning = snapshot_diagnostic;
    target->characters = snapshot_characters;
    target->replace_virtual = snapshot_replace;
    target->notify = snapshot_no_notify;
    target->too_much = snapshot_noop;
    target->edit.undo = snapshot_no_edit;
    target->edit.cancel = target->edit.commit = snapshot_ok;
    target->edit.validate = snapshot_noop;
    target->edit.reserve = snapshot_reserve;
    target->edit.paragraphs.context = copy;
    target->edit.paragraphs.query = snapshot_paragraph;
    copy->properties.collection = copy->target->properties;
    copy->properties.insert_failure = -1;
    mm_text_collection_property_rows(&properties->rows, &copy->properties);
    properties->context = copy;
    properties->clear_cache = snapshot_noop;
    properties->diagnostic = snapshot_diagnostic;
    properties->paragraph_end = snapshot_paragraph_end;
    arguments->context = arguments->objects.context = copy;
    arguments->objects.get = snapshot_arguments;
    arguments->objects.set = snapshot_set_arguments;
    arguments->create = snapshot_new_arguments;
    arguments->diagnostic = snapshot_diagnostic;
    mm_text_collection_argument_rows(&arguments->rows);
    arguments->rows.add = snapshot_add_argument;
}
static MMI32 span_source_characters(void *context)
{
    SnapshotCopy *copy = context;
    return (MMI32)(copy->pieces->length / copy->target->unit);
}
static void *span_source_stream(void *context)
{
    return ((SnapshotCopy *)context)->pieces;
}
static MMGroup span_source_arguments(void *context)
{
    MMGroup *rows = mm_text_collection_argument_group(((SnapshotCopy *)context)->arguments);
    MMGroup empty = {0};
    return rows ? *rows : empty;
}
int mm_text_copy_snapshot_capture_span(MMTextCopySnapshot *snapshot, MMPieceTable *pieces,
                                       const MMTextCollection *properties, MMTextCollection *arguments,
                                       unsigned unit, MMI32 first, MMI32 count)
{
    MMTextPropertyBinding source = {0};
    SnapshotCopy copy = {0};
    MMTextCopyServices services = {0};
    if ((unit != 1 && unit != 2) || first < 0 || count <= 0 || pieces->length % unit ||
        pieces->length / unit >= 0x00800000UL || (MMU32)first > pieces->length / unit ||
        (MMU32)count > pieces->length / unit - (MMU32)first)
        return 0;
    if (!snapshot_text_buffer(snapshot, 0, unit))
        return 0;
    snapshot->properties = mm_text_collection_new(MM_TEXT_PROPERTIES, NULL);
    if (!snapshot->properties)
        goto failed;
    copy.target = snapshot;
    copy.pieces = pieces;
    copy.arguments = arguments;
    snapshot_target(&copy, &services);
    source.collection = (MMTextCollection *)properties;
    mm_text_collection_property_rows(&services.source.rows, &source);
    services.source_characters = span_source_characters;
    services.source_arguments = span_source_arguments;
    services.source_stream = span_source_stream;
    if (mm_text_copy_document(first, count, 0, 0, 0, &services) > 0 && !copy.failed)
        return 1;
failed:
    mm_text_copy_snapshot_dispose(snapshot);
    return 0;
}

int mm_text_copy_snapshot_insert(MMTextCopySnapshot *destination, const MMTextCopySnapshot *source, MMI32 at)
{
    MMTextCopySnapshot staged = {0};
    SnapshotCopy copy = {0};
    MMTextCopyServices services = {0};
    if (at < 0 || at >= destination->characters || source->characters <= 1 || source->unit != destination->unit)
        return 0;
    if (mm_storage_init(&staged.bytes, NULL) != MM_STORAGE_OK)
        return 0;
    staged.unit = destination->unit;
    staged.characters = destination->characters;
    if (mm_storage_copy(&staged.bytes, &destination->bytes, (MMU32)staged.characters * staged.unit, 0) != MM_STORAGE_OK)
        goto failed;
    staged.properties = destination->properties ? mm_text_collection_clone(destination->properties, NULL) :
                                                   mm_text_collection_new(MM_TEXT_PROPERTIES, NULL);
    if (!staged.properties || (destination->arguments &&
                               !(staged.arguments = mm_text_collection_clone(destination->arguments, NULL))))
        goto failed;
    copy.target = &staged;
    snapshot_target(&copy, &services);
    if (mm_text_copy_snapshot_replace(source, at, 0, 0, &services) <= 0 || copy.failed)
        goto failed;
    mm_text_copy_snapshot_dispose(destination);
    *destination = staged;
    return 1;
failed:
    mm_text_copy_snapshot_dispose(&staged);
    return 0;
}

static int exact(MMI32 cp, MMTextPropertyEntry *entry, MMI32 *index, const MMTextObjectServices *s)
{
    const MMTextPropertyServices *p = &s->target.edit.format.properties;
    return mm_text_property_find(key(192, cp), s->target.characters(s->target.context), entry, 0, index, p) &&
           position(entry->key) == cp;
}
int mm_text_object_fetch(MMI32 cp, MMI32 *at, void **owned, MMI32 *bytes, const MMTextObjectServices *s)
{
    const MMTextPropertyServices *p = &s->target.edit.format.properties;
    MMTextPropertyEntry entry;
    MMGroup rows;
    MMI32 index, n, available;
    const void *data;
    int r;
    r = mm_text_property_find(key(192, cp), s->target.characters(s->target.context), &entry, at, &index, p);
    if (r && cp == position(entry.key))
        *at = cp;
    if (s->publish_at)
        s->publish_at(s->context, *at);
    if (!(r && cp == position(entry.key)))
    {
        if (*at >= s->target.characters(s->target.context))
            return 0;
        if (r)
            ++index;
        p->rows.get(p->rows.context, index, &entry);
    }
    if (!bytes && !owned)
        return 1;
    if (entry.value < 1)
        return 0;
    rows = s->arguments(s->context);
    if (!mm_text_argument_payload(&rows, entry.value - 1, &n))
        return 0;
    if (bytes)
    {
        *bytes = n;
        if (s->publish_bytes)
            s->publish_bytes(s->context, *bytes);
    }
    if (owned)
    {
        r = s->allocate(s->context, n, owned);
        if (r < 0)
            return r;
        if (r)
        {
            rows = s->arguments(s->context);
            data = mm_text_argument_payload(&rows, entry.value - 1, &available);
            if (!data || available < n)
            {
                s->free(s->context, *owned);
                *owned = NULL;
            }
            else if (n)
                memcpy(*owned, data, (size_t)n);
        }
    }
    return 1;
}
int mm_text_object_dispatch(MMI32 cp, int draw, const MMTextObjectServices *s)
{
    MMTextPropertyEntry entry;
    if (!exact(cp, &entry, 0, s))
        return 0;
    return s->dispatch(s->context, draw, entry.value - 1, (unsigned)(entry.key >> 24));
}
int mm_text_object_insert(const void *bytes, MMI32 length, MMI32 cp, MMI32 deleted, MMU32 flags,
                          const MMTextObjectServices *s)
{
    MMTextPropertyEntry entry;
    MMTextPropertyChange changes[4];
    MMTextFormatConfig config;
    MMTextCharacter value, old;
    MMTextReplaceRequest q;
    unsigned short marker = 1;
    unsigned char narrow_marker = 1;
    const MMTextPropertyServices *p = &s->target.edit.format.properties;
    MMI32 reference = 0, count = 0, index;
    int r, t, has_old;
    s->target.edit.bump(s->target.edit.context);
    r = s->target.edit.undo(s->target.edit.context, cp, cp + deleted, 1);
    if (r <= 0)
        return r;
    r = mm_text_argument_ensure(192, bytes, length, &reference, &p->arguments);
    if (r < 0)
        return r;
    if (!r)
        goto fail;
    if (s->target.has_character)
    {
        s->target.edit.read_input(s->target.edit.context, 0, &config, &value, &old, &has_old);
        r = mm_text_format_changes(0, &config, &value, 0, changes, &count, &s->target.edit.format);
        if (r < 0)
            return r;
        if (!r)
            goto fail;
    }
    r = s->target.edit.reserve(s->target.edit.context, 2 * count + 1);
    if (r < 0)
        return r;
    if (!r)
        goto fail;
    memset(&q, 0, sizeof(q));
    q.kind = MM_TEXT_REPLACE_BYTES;
    q.at = cp;
    q.inserted = 1;
    q.deleted = deleted;
    q.data = s->unit == 1 ? (const void *)&narrow_marker : (const void *)&marker;
    r = s->target.replace_virtual(s->target.context, &q);
    if (r < 0)
        return r;
    if (!r)
    {
        for (index = 0; index < count; ++index)
            mm_text_property_ref(changes[index].kind, mm_signed_word(changes[index].value), 0, &p->arguments);
        goto fail;
    }
    if (count > 0)
    {
        if (s->target.validate_apply)
            s->target.validate_apply(s->target.context, cp, 1);
        r = mm_text_properties_apply_changes(cp, 1, s->target.characters(s->target.context), changes, count, p);
        if (r < 0)
            return r;
    }
    entry.key = key(192, cp);
    entry.value = reference;
    if (mm_text_property_find(entry.key, s->target.characters(s->target.context), 0, 0, &index, p))
        ++index;
    r = p->rows.insert(p->rows.context, index, &entry);
    if (r < 0)
        return r;
    if (!r)
        s->diagnostic(s->context, MM_TEXT_OBJECT_RESERVED_INSERT);
    r = s->target.edit.commit(s->target.edit.context);
    if (r <= 0)
        return r;
    s->target.edit.bump(s->target.edit.context);
    s->target.edit.validate(s->target.edit.context);
    return s->target.notify(s->target.context, cp, 1, deleted, flags);
fail:
    mm_text_property_ref(192, reference, 0, &p->arguments);
    t = s->target.edit.cancel(s->target.edit.context);
    return t < 0 ? t : 0;
}
int mm_text_object_apply(const void *bytes, MMI32 length, MMI32 cp, MMU32 flags, const MMTextObjectServices *s)
{
    MMTextPropertyEntry entry;
    MMI32 index, old;
    int r, t;
    const MMTextPropertyServices *p = &s->target.edit.format.properties;
    if (!exact(cp, &entry, &index, s))
    {
        s->diagnostic(s->context, MM_TEXT_OBJECT_NOT_AT);
        return 0;
    }
    s->target.edit.bump(s->target.edit.context);
    r = s->target.edit.undo(s->target.edit.context, cp, cp + 1, 1);
    if (r <= 0)
        return r;
    old = entry.value;
    r = mm_text_argument_ensure(192, bytes, length, &entry.value, &p->arguments);
    if (r < 0)
        return r;
    if (!r)
    {
        t = s->target.edit.cancel(s->target.edit.context);
        return t < 0 ? t : 0;
    }
    p->rows.put(p->rows.context, index, &entry);
    mm_text_property_ref(192, old, 0, &p->arguments);
    r = s->target.edit.commit(s->target.edit.context);
    if (r <= 0)
        return r;
    s->target.edit.bump(s->target.edit.context);
    s->target.edit.validate(s->target.edit.context);
    return s->target.notify(s->target.context, cp, 1, 1, flags);
}

#define CLIP(op) s->call(s->context, op, &q)
#define CLIP_TRY(value) do { int status_ = (value); if (status_ < 0) return status_; } while (0)
#define CLIP_TRY_OWNED(value) do { int status_ = (value); if (status_ < 0) return clipboard_release(&q, s, status_); } while (0)

int mm_text_clipboard_payload_is_rich(const MMTextClipboardPayload *payload)
{
    return payload->kind != MM_TEXT_PAYLOAD_PLAIN;
}

int mm_text_clipboard_payload_capture(MMTextClipboardPayload *payload, MMI32 first, MMI32 count,
                                      const MMTextClipboardCaptureServices *services)
{
    if (payload->snapshot.characters || payload->kind == MM_TEXT_PAYLOAD_IMPORTED)
        return 0;
    if (payload->kind == MM_TEXT_PAYLOAD_RICH)
        return services->styled_span(services->context, first, count, &payload->snapshot);
    return mm_text_copy_snapshot_capture_plain(&payload->snapshot, services->pieces(services->context),
                                               services->unit, first, count);
}

int mm_text_clipboard_payload_import(MMTextClipboardPayload *payload, const void *text, long count, unsigned unit)
{
    if (count >= 0x00800000L - 1)
        return MM_TEXT_PAYLOAD_TOO_LONG;
    if (count < 0)
        return 0;
    return mm_text_copy_snapshot_set_text(&payload->snapshot, text, (MMI32)count, unit);
}

int mm_text_clipboard_payload_document(const MMTextClipboardPayload *payload, void **owned,
                                       const MMTextClipboardDocumentServices *services)
{
    const MMTextCopySnapshot *snapshot = &payload->snapshot;
    int rich = mm_text_clipboard_payload_is_rich(payload);
    void *document = NULL;
    int result;
    *owned = NULL;
    result = services->create(services->context, rich, &document);
    if (result > 0 && snapshot->characters > 1)
    {
        if (rich)
        {
            result = services->restore_rich(services->context, document, snapshot);
            if (result > 0)
                result = services->dirty(services->context, document);
        }
        else
            result = services->insert_plain(services->context, document, snapshot->bytes.buffers[0].data,
                                            snapshot->characters - 1);
    }
    if (result > 0)
        *owned = document;
    else if (document)
        services->release(services->context, document);
    return result;
}

int mm_text_clipboard_payload_format(const MMTextClipboardPayload *payload, long format, void **owned,
                                     const MMTextClipboardDocumentServices *services)
{
    MMI32 concrete = mm_text_clipboard_payload_is_rich(payload) ? services->rich_format : services->plain_format;
    if (format != services->text_format && format != concrete)
        return MM_TEXT_PAYLOAD_UNSUPPORTED;
    return owned ? mm_text_clipboard_payload_document(payload, owned, services) : 1;
}

static void clipboard_range(MMTextClipboardRequest *q)
{
    MMI32 end;
    if (q->anchor < q->focus)
    {
        q->first = q->anchor;
        end = q->focus;
    }
    else
    {
        q->first = q->focus;
        end = q->anchor;
    }
    q->deleted = mm_signed_word((MMU32)end - (MMU32)q->first);
}

static int clipboard_release(MMTextClipboardRequest *q, const MMTextClipboardServices *s, int result)
{
    int released = q->document ? s->call(s->context, MM_TEXT_CLIPBOARD_RELEASE, q) : 1;
    q->document = NULL;
    q->snapshot = NULL;
    return result < 0 || released > 0 ? result : released;
}

int mm_text_clipboard_copy(int create, const MMTextClipboardServices *s)
{
    MMTextClipboardRequest q = {0};
    const MMByteTextEditServices *byte = s->byte_edit;
    MMPieceTable *target, *source;
    int result, published;

    CLIP_TRY(CLIP(MM_TEXT_CLIPBOARD_SELECTION));
    if (q.anchor == q.focus)
        return 0;
    if (!create)
        return 1;
    result = CLIP(MM_TEXT_CLIPBOARD_ALLOCATE);
    CLIP_TRY_OWNED(result);
    if (result > 0)
    {
        if (s->kind != MM_TEXT_CLIPBOARD_STREAM)
            CLIP_TRY_OWNED(CLIP(MM_TEXT_CLIPBOARD_SELECTION));
        clipboard_range(&q);
        q.inserted = q.deleted;
        q.deleted = 0;
        if (s->kind == MM_TEXT_CLIPBOARD_STREAM)
        {
            target = byte->pieces(byte->context, q.document);
            source = byte->pieces(byte->context, NULL);
            result = mm_piece_table_replace_table(target, 0, 0, source, q.first, q.inserted) == MM_DATA_OK;
        }
        else
            result = CLIP(MM_TEXT_CLIPBOARD_COPY);
        CLIP_TRY_OWNED(result);
    }
    if (!result)
    {
        result = clipboard_release(&q, s, result);
        CLIP_TRY(result);
    }
    published = CLIP(MM_TEXT_CLIPBOARD_PUBLISH);
    return published > 0 ? result : clipboard_release(&q, s, published);
}

int mm_text_clipboard_clear(const MMTextClipboardServices *s)
{
    MMTextClipboardRequest q = {0};

    CLIP_TRY(CLIP(MM_TEXT_CLIPBOARD_SELECTION));
    if (s->kind == MM_TEXT_CLIPBOARD_STREAM)
    {
        CLIP_TRY(mm_byte_text_edit(NULL, 0, q.anchor, q.focus, s->byte_edit));
        return 1;
    }
    CLIP_TRY(CLIP(MM_TEXT_CLIPBOARD_CLEAR));
    return CLIP(MM_TEXT_CLIPBOARD_SHOW);
}

int mm_text_clipboard_paste(int standard, int apply, const MMTextClipboardServices *s)
{
    MMTextClipboardRequest q = {0};
    const MMByteTextEditServices *byte = s->byte_edit;
    MMPieceTable *source = NULL;
    int result, rich = 0;

    if (!standard)
        return 0;
    q.format = s->kind == MM_TEXT_CLIPBOARD_STREAM ? MM_TEXT_CLIPBOARD_STREAM : MM_TEXT_CLIPBOARD_PLAIN;
    result = CLIP(MM_TEXT_CLIPBOARD_HAS_FORMAT);
    if (result <= 0 || !apply)
        return result;
    result = 0;
    if (s->kind != MM_TEXT_CLIPBOARD_STREAM)
    {
        q.format = MM_TEXT_CLIPBOARD_SPAN;
        result = CLIP(MM_TEXT_CLIPBOARD_ACQUIRE);
        CLIP_TRY_OWNED(result);
    }
    if (!result && s->kind == MM_TEXT_CLIPBOARD_RICH)
    {
        q.format = MM_TEXT_CLIPBOARD_RICH;
        result = CLIP(MM_TEXT_CLIPBOARD_ACQUIRE);
        CLIP_TRY_OWNED(result);
    }
    if (!result)
    {
        q.format = s->kind == MM_TEXT_CLIPBOARD_STREAM ? MM_TEXT_CLIPBOARD_STREAM : MM_TEXT_CLIPBOARD_PLAIN;
        result = CLIP(MM_TEXT_CLIPBOARD_ACQUIRE);
    }
    if (result <= 0)
        return clipboard_release(&q, s, result);

    if (s->kind == MM_TEXT_CLIPBOARD_STREAM)
    {
        source = byte->pieces(byte->context, q.document);
        q.inserted = source ? (MMI32)source->length : 0;
    }
    else if (q.snapshot)
        q.inserted = q.snapshot->characters - 1;
    else
    {
        CLIP_TRY_OWNED(CLIP(MM_TEXT_CLIPBOARD_SIZE));
        if (q.inserted > 0)
            --q.inserted;
    }
    if (q.inserted <= 0)
        return clipboard_release(&q, s, 1);

    if (source)
        CLIP_TRY_OWNED(byte->hide(byte->context));
    else
        CLIP_TRY_OWNED(CLIP(MM_TEXT_CLIPBOARD_HIDE));
    CLIP_TRY_OWNED(CLIP(MM_TEXT_CLIPBOARD_SELECTION));
    clipboard_range(&q);
    if (s->kind == MM_TEXT_CLIPBOARD_RICH)
    {
        CLIP_TRY_OWNED(CLIP(MM_TEXT_CLIPBOARD_BUMP_UNDO));
        rich = q.snapshot ? q.snapshot_rich : CLIP(MM_TEXT_CLIPBOARD_IS_RICH);
        CLIP_TRY_OWNED(rich);
        if (!rich)
            CLIP_TRY_OWNED(CLIP(MM_TEXT_CLIPBOARD_PLAIN_STYLE));
    }
    if (source)
        result = mm_piece_table_replace_table(byte->pieces(byte->context, NULL), q.first, q.deleted, source, 0,
                                              q.inserted) == MM_DATA_OK;
    else
        result = rich ? CLIP(MM_TEXT_CLIPBOARD_PASTE_RICH) : CLIP(MM_TEXT_CLIPBOARD_PASTE_PLAIN);
    result = clipboard_release(&q, s, result);
    if (result <= 0)
        return result;
    if (s->kind == MM_TEXT_CLIPBOARD_RICH)
        CLIP_TRY(CLIP(MM_TEXT_CLIPBOARD_BUMP_UNDO));
    if (s->kind == MM_TEXT_CLIPBOARD_STREAM)
        return mm_byte_text_finish_edit(q.first, q.inserted, q.deleted, byte);
    q.first = mm_signed_word((MMU32)q.first + (MMU32)q.inserted);
    CLIP_TRY(CLIP(MM_TEXT_CLIPBOARD_CARET));
    return CLIP(MM_TEXT_CLIPBOARD_SHOW);
}

#undef CLIP_TRY
#undef CLIP_TRY_OWNED
#undef CLIP
