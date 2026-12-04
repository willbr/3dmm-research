#include "mm/text_undo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check(int ok, int line)
{
    if (!ok)
    {
        fprintf(stderr, "text undo failed at %d\n", line);
        exit(1);
    }
}
#define CHECK(x) check(!!(x), __LINE__)
typedef struct Owner
{
    int kind, refs;
    MMTextUndoControl control;
    MMTextUndoRecord record;
    char text[128];
    MMI32 length;
} Owner;
typedef struct Host
{
    Owner target, records[8], previous;
    MMTextUndoRecordServices s;
    MMTextUndoTransactionServices t;
    int records_used, buffers, partial, ordinal, seen, result, used;
    int maximum, done, accepted, diagnostics[2], copies, selections, added, clears;
    char log[2048], fail;
    MMI32 selection_first[8], selection_end[8];
    MMI32 copy_from[8], copy_count[8], copy_at[8], copy_deleted[8];
    Owner *stack;
} Host;
static void event(Host *h, char c)
{
    CHECK(h->used < 2047);
    h->log[h->used++] = c;
    h->log[h->used] = 0;
}
static int effect(Host *h, char c)
{
    event(h, c);
    return h->fail == c && ++h->seen == h->ordinal ? h->result : 1;
}
static void init_document(Owner *p, const char *text)
{
    memset(p, 0, sizeof(*p));
    p->refs = 1;
    p->length = (MMI32)strlen(text);
    CHECK(p->length < 128);
    memcpy(p->text, text, (size_t)p->length + 1);
}
static int allocate(void *v, void **out)
{
    Host *h = (Host *)v;
    int r = effect(h, 'A');
    if (r > 0 || h->partial)
    {
        Owner *p;
        CHECK(h->records_used < 8);
        p = &h->records[h->records_used++];
        memset(p, 0, sizeof(*p));
        p->kind = 1;
        p->refs = 1;
        *out = p;
    }
    return r;
}
static MMTextUndoRecord *record(void *v, void *p)
{
    (void)v;
    CHECK(((Owner *)p)->kind == 1 && ((Owner *)p)->refs);
    return &((Owner *)p)->record;
}
static void release(void *v, void *owner)
{
    Host *h = (Host *)v;
    Owner *p = (Owner *)owner;
    CHECK(p->refs > 0);
    CHECK(p->kind == 1);
    event(h, 'R');
    if (--p->refs == 0 && p->kind)
        mm_text_undo_record_dispose(&p->record);
}
static MMI32 characters(void *v, void *p)
{
    (void)v;
    CHECK(((Owner *)p)->refs > 0 && !((Owner *)p)->kind);
    return ((Owner *)p)->length;
}
static int accept(void *v, void *p)
{
    (void)p;
    return ((Host *)v)->accepted;
}
static int suspend(void *v, void *p)
{
    Host *h = (Host *)v;
    int r = effect(h, 'S');
    if (r > 0 || h->partial)
        mm_text_undo_suspend(&((Owner *)p)->control);
    return r;
}
static int resume(void *v, void *p)
{
    Host *h = (Host *)v;
    int r = effect(h, 'r');
    if (r > 0 || h->partial)
        mm_text_undo_resume(&((Owner *)p)->control);
    return r;
}
static void edit(Owner *p, const char *text, MMI32 count, MMI32 at, MMI32 deleted)
{
    CHECK(at >= 0 && deleted >= 0 && count >= 0 && at + deleted <= p->length);
    CHECK(p->length + count - deleted < 128);
    memmove(p->text + at + count, p->text + at + deleted, (size_t)(p->length - at - deleted + 1));
    if (count)
        memcpy(p->text + at, text, (size_t)count);
    p->length += count - deleted;
}
static void *resize_saved(void *v, void *old, MMU32 previous, MMU32 bytes, int priority)
{
    Host *h = v;
    void *data;
    (void)previous;
    (void)priority;
    if (!old)
        ++h->buffers;
    data = realloc(old, bytes);
    CHECK(data);
    return data;
}
static void release_saved(void *v, void *data, MMU32 bytes)
{
    Host *h = v;
    (void)bytes;
    CHECK(h->buffers > 0);
    --h->buffers;
    free(data);
}
static void snapshot(Host *h, MMTextCopySnapshot *out, const char *bytes, MMI32 count)
{
    MMStorageAllocator allocator = {0};
    allocator.context = h;
    allocator.resize = resize_saved;
    allocator.release = release_saved;
    CHECK(mm_storage_init(&out->bytes, &allocator) == MM_STORAGE_OK);
    CHECK(mm_storage_resize_exact(&out->bytes, 0, (MMU32)count + 1, MM_STORAGE_NORMAL) == MM_STORAGE_OK);
    out->unit = 1;
    out->characters = count + 1;
    memcpy(out->bytes.buffers[0].data, bytes, (size_t)count);
    out->bytes.buffers[0].data[count] = '\r';
}
static int capture(void *v, void *source, MMI32 from, MMI32 count, MMTextCopySnapshot *out)
{
    Host *h = (Host *)v;
    Owner *src = (Owner *)source;
    int r = effect(h, 'C'), i = h->copies++;
    CHECK(i < 8 && from >= 0 && from + count <= src->length);
    h->copy_from[i] = from;
    h->copy_count[i] = count;
    if (r > 0 || h->partial)
        snapshot(h, out, src->text + from, count);
    return r;
}
static int replace(void *v, void *dest, MMI32 at, MMI32 deleted, const MMTextCopySnapshot *saved)
{
    Host *h = (Host *)v;
    int r = effect(h, 'P'), i = h->copies++;
    CHECK(i < 8 && saved->unit == 1 && saved->characters > 1);
    h->copy_count[i] = saved->characters - 1;
    h->copy_at[i] = at;
    h->copy_deleted[i] = deleted;
    if (r > 0 || h->partial)
        edit((Owner *)dest, (const char *)saved->bytes.buffers[0].data, saved->characters - 1, at, deleted);
    return r;
}
static int remove_text(void *v, void *p, MMI32 at, MMI32 count)
{
    Host *h = (Host *)v;
    int r = effect(h, 'X');
    if (r > 0 || h->partial)
        edit((Owner *)p, 0, 0, at, count);
    return r;
}
static int selection(void *v, void *p, int kind, MMI32 first, MMI32 end)
{
    Host *h = (Host *)v;
    int i;
    CHECK(p == &h->target && kind >= 0 && kind < 4);
    if (kind >= MM_TEXT_UNDO_SELECT_QUIET)
    {
        i = h->selections++;
        CHECK(i < 8);
        h->selection_first[i] = first;
        h->selection_end[i] = end;
    }
    return effect(h, "HVQE"[kind]);
}
static void diagnostic(void *v, int kind)
{
    Host *h = (Host *)v;
    CHECK(kind >= 0 && kind < 2);
    ++h->diagnostics[kind];
    event(h, '!');
}
static void check_range(void *v, void *p, MMI32 at)
{
    CHECK(at >= 0 && at < ((Owner *)p)->length);
    event((Host *)v, 'b');
}
static MMI32 maximum(void *v)
{
    return ((Host *)v)->maximum;
}
static MMI32 done(void *v)
{
    return ((Host *)v)->done;
}
static int resume_target(void *v)
{
    return resume(v, &((Host *)v)->target);
}
static int create_record(void *v, MMI32 combine, MMI32 first, MMI32 end, MMI32 inserted, void **out)
{
    Host *h = (Host *)v;
    event(h, 'T');
    return mm_text_undo_record_create(out, combine, &h->target, first, end, inserted, &h->s);
}
static void *previous(void *v, MMI32 index)
{
    Host *h = (Host *)v;
    CHECK(index == h->done - 1);
    return &h->previous;
}
static int is_record(void *v, void *p)
{
    int r = effect((Host *)v, 'K');
    return r > 0 ? ((Owner *)p)->kind : r;
}
static int combine_records(void *v, void *a, void *b)
{
    Host *h = (Host *)v;
    int r = effect(h, 'B');
    return r > 0 ? mm_text_undo_record_combine(&((Owner *)a)->record, &((Owner *)b)->record) : r;
}
static int clear_redo(void *v)
{
    Host *h = (Host *)v;
    ++h->clears;
    return effect(h, 'Z');
}
static int add(void *v, void *p)
{
    Host *h = (Host *)v;
    int r = effect(h, 'L');
    ++h->added;
    if (r > 0)
    {
        ++((Owner *)p)->refs;
        h->stack = (Owner *)p;
    }
    return r;
}
static void check_pending(void *v, void *p)
{
    (void)v;
    CHECK(((Owner *)p)->kind && ((Owner *)p)->refs > 0);
}
static void init(Host *h)
{
    memset(h, 0, sizeof(*h));
    init_document(&h->target, "abXYZfg\r");
    h->maximum = 10;
    h->accepted = 1;
    h->ordinal = 1;
    h->s.context = h;
    h->s.allocate = allocate;
    h->s.record = record;
    h->s.release = release;
    h->s.characters = characters;
    h->s.accept = accept;
    h->s.suspend = suspend;
    h->s.resume = resume;
    h->s.capture = capture;
    h->s.replace = replace;
    h->s.remove = remove_text;
    h->s.selection = selection;
    h->s.diagnostic = diagnostic;
    h->s.check_range = check_range;
    h->t.context = h;
    h->t.control = &h->target.control;
    h->t.maximum = maximum;
    h->t.done = done;
    h->t.resume = resume_target;
    h->t.create = create_record;
    h->t.release = release;
    h->t.previous = previous;
    h->t.is_record = is_record;
    h->t.combine = combine_records;
    h->t.clear_redo = clear_redo;
    h->t.add = add;
    h->t.check_pending = check_pending;
    h->t.diagnostic = diagnostic;
}
static void fault(Host *h, char tag, int result, int ordinal)
{
    h->used = h->seen = 0;
    h->log[0] = 0;
    h->fail = tag;
    h->result = result;
    h->ordinal = ordinal;
}
static void saved(Host *h, MMTextUndoRecord *record, const char *text)
{
    snapshot(h, &record->saved, text, (MMI32)strlen(text));
}
static int saved_equals(const MMTextUndoRecord *record, const char *text, MMI32 count)
{
    return record->saved.characters == count && !memcmp(record->saved.bytes.buffers[0].data, text, (size_t)count);
}
static void no_private_owners(Host *h)
{
    int i;
    for (i = 0; i < h->records_used; ++i)
        CHECK(!h->records[i].refs);
    CHECK(!h->buffers);
}
static int same_record(const MMTextUndoRecord *a, const MMTextUndoRecord *b)
{
    return a->combine == b->combine && a->at == b->at && a->inserted == b->inserted &&
           a->saved.characters == b->saved.characters && a->saved.bytes.buffers[0].data == b->saved.bytes.buffers[0].data;
}
static void counters(void)
{
    MMTextUndoControl c;
    memset(&c, 0, sizeof(c));
    mm_text_undo_suspend(&c);
    mm_text_undo_suspend(&c);
    mm_text_undo_bump(&c);
    CHECK(c.suspended == 2 && !c.combine);
    mm_text_undo_resume(&c);
    mm_text_undo_resume(&c);
    mm_text_undo_bump(&c);
    CHECK(!c.suspended && c.combine == 1);
    mm_text_undo_resume(&c);
    mm_text_undo_bump(&c);
    CHECK(c.suspended == -1 && c.combine == 2);
    c.combine = 2147483647L;
    mm_text_undo_bump(&c);
    CHECK(c.combine == (-2147483647L - 1));
}
static void construction(void)
{
    Host h;
    void *out;
    Owner *p;
    const char *tags = "AC";
    int i, result, partial;
    init(&h);
    CHECK(mm_text_undo_record_create(&out, 7, &h.target, 5, 2, 1, &h.s) == 1);
    p = (Owner *)out;
    CHECK(p->record.combine == 7 && p->record.at == 2 && p->record.inserted == 1);
    CHECK(saved_equals(&p->record, "XYZ\r", 4));
    CHECK(!strcmp(h.log, "bAC") && h.copy_from[0] == 2 && h.copy_count[0] == 3);
    release(&h, p);
    no_private_owners(&h);
    init(&h);
    CHECK(mm_text_undo_record_create(&out, 7, &h.target, 2, 2, 3, &h.s) == 1);
    CHECK(!((Owner *)out)->record.saved.characters && !strcmp(h.log, "bA"));
    release(&h, out);
    for (i = 0; tags[i]; ++i)
        for (result = 0; result >= -2; --result)
            for (partial = 0; partial <= 1; ++partial)
            {
                init(&h);
                fault(&h, tags[i], result, 1);
                h.partial = partial;
                out = &h;
                CHECK(mm_text_undo_record_create(&out, 7, &h.target, 5, 2, 1, &h.s) == result);
                CHECK(!out && !h.target.control.suspended && !strcmp(h.target.text, "abXYZfg\r"));
                no_private_owners(&h);
            }
}
static void replay(void)
{
    Host h;
    MMTextUndoRecord r, old;
    const char *tags = "SHrQVE";
    int result, i, partial;
    init(&h);
    memset(&r, 0, sizeof(r));
    r.at = 2;
    r.inserted = 3;
    saved(&h, &r, "bc");
    CHECK(mm_text_undo_record_apply(&r, &h.target, &h.s) == 1);
    CHECK(!strcmp(h.target.text, "abbcfg\r") && saved_equals(&r, "XYZ\r", 4));
    CHECK(r.inserted == 2 && h.buffers == 1 && !strcmp(h.log, "CSHPrQVE"));
    CHECK(h.copies == 2 && h.copy_from[0] == 2 && h.copy_count[0] == 3 &&
          h.copy_at[1] == 2 && h.copy_count[1] == 2 && h.copy_deleted[1] == 3);
    CHECK(h.selection_first[0] == 2 && h.selection_end[0] == 4);
    CHECK(h.selection_first[1] == 4 && h.selection_end[1] == 4);
    CHECK(mm_text_undo_record_apply(&r, &h.target, &h.s) == 1);
    CHECK(!strcmp(h.target.text, "abXYZfg\r") && r.inserted == 3 && saved_equals(&r, "bc\r", 3));
    mm_text_undo_record_dispose(&r);
    no_private_owners(&h);
    init(&h);
    memset(&r, 0, sizeof(r));
    r.at = 2;
    r.inserted = 3;
    CHECK(mm_text_undo_record_apply(&r, &h.target, &h.s) == 1);
    CHECK(saved_equals(&r, "XYZ\r", 4) && !r.inserted && !strcmp(h.target.text, "abfg\r"));
    fault(&h, 0, 0, 1);
    CHECK(mm_text_undo_record_apply(&r, &h.target, &h.s) == 1);
    CHECK(!r.saved.characters && r.inserted == 3 && !strcmp(h.target.text, "abXYZfg\r"));
    CHECK(!strcmp(h.log, "SHPrQVE") && !h.buffers);
    for (i = 0; i < 5; ++i)
    {
        init(&h);
        memset(&r, 0, sizeof(r));
        r.at = i == 0 ? -1 : i == 1 ? 8 : 2;
        r.inserted = i == 2 ? -1 : i == 3 ? 7 : 1;
        h.accepted = i != 4;
        CHECK(!mm_text_undo_record_apply(&r, &h.target, &h.s));
        CHECK(!strcmp(h.log, "!") && h.diagnostics[MM_TEXT_UNDO_WRONG_DOCUMENT] == 1);
    }
    for (i = 0; tags[i]; ++i)
        for (result = -1; result >= -2; --result)
        {
            init(&h);
            memset(&r, 0, sizeof(r));
            r.at = 2;
            r.inserted = 3;
            saved(&h, &r, "bc");
            old = r;
            fault(&h, tags[i], result, 1);
            CHECK(mm_text_undo_record_apply(&r, &h.target, &h.s) == result);
            CHECK(same_record(&r, &old) && h.buffers == 1);
            CHECK(h.target.control.suspended == (tags[i] == 'H' || tags[i] == 'r'));
            mm_text_undo_record_dispose(&r);
            no_private_owners(&h);
        }
    for (i = 0; i < 2; ++i)
        for (result = 0; result >= -2; --result)
            for (partial = 0; partial <= 1; ++partial)
            {
                init(&h);
                memset(&r, 0, sizeof(r));
                r.at = 2;
                r.inserted = 3;
                saved(&h, &r, "bc");
                old = r;
                fault(&h, i ? 'P' : 'C', result, 1);
                h.partial = partial;
                CHECK(mm_text_undo_record_apply(&r, &h.target, &h.s) == result);
                CHECK(same_record(&r, &old) && h.buffers == 1);
                CHECK(h.target.control.suspended == (i && result));
                CHECK(!strcmp(h.target.text, i && partial ? "abbcfg\r" : "abXYZfg\r"));
                if (!i)
                    CHECK(!strcmp(h.log, "C"));
                mm_text_undo_record_dispose(&r);
                no_private_owners(&h);
            }
    for (result = 0; result >= -2; --result)
    {
        init(&h);
        memset(&r, 0, sizeof(r));
        r.at = 2;
        r.inserted = 3;
        fault(&h, 'X', result, 1);
        CHECK(mm_text_undo_record_apply(&r, &h.target, &h.s) == result);
        CHECK(!r.saved.characters && r.inserted == 3 && !h.buffers);
        CHECK(h.target.control.suspended == (result != 0));
    }
}
static void combination(void)
{
    Host h;
    MMTextUndoRecord a, b, original;
    init(&h);
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    a.combine = b.combine = 7;
    a.at = 2;
    a.inserted = 3;
    b.at = 5;
    b.inserted = 2;
    CHECK(mm_text_undo_record_combine(&a, &b) == 1 && a.inserted == 5 && !h.used);
    b.combine = 8;
    CHECK(!mm_text_undo_record_combine(&a, &b) && a.inserted == 5 && !h.used);
    b.combine = 7;
    CHECK(!mm_text_undo_record_combine(&a, &b) && !h.used);
    a.inserted = b.inserted = 0;
    saved(&h, &a, "ab");
    saved(&h, &b, "cd");
    b.at = a.at;
    CHECK(mm_text_undo_record_combine(&a, &b) == 1 && a.at == 2 && saved_equals(&a, "abcd\r", 5));
    CHECK(saved_equals(&b, "cd\r", 3) && h.buffers == 1);
    mm_text_undo_record_dispose(&a);
    mm_text_undo_record_dispose(&b);
    no_private_owners(&h);
    a.at = 4;
    b.at = 2;
    saved(&h, &a, "cd");
    saved(&h, &b, "ab");
    original = a;
    b.saved.unit = 2;
    CHECK(!mm_text_undo_record_combine(&a, &b) && same_record(&a, &original) && saved_equals(&a, "cd\r", 3));
    b.saved.unit = 1;
    CHECK(mm_text_undo_record_combine(&a, &b) == 1 && a.at == 2 && saved_equals(&a, "abcd\r", 5));
    b.at = 7;
    CHECK(!mm_text_undo_record_combine(&a, &b));
    mm_text_undo_record_dispose(&a);
    mm_text_undo_record_dispose(&b);
    no_private_owners(&h);
}
static void transactions(void)
{
    Host h;
    Owner *p;
    int result, mode;
    init(&h);
    h.target.control.combine = 7;
    CHECK(mm_text_undo_setup(2, 4, 1, &h.t) == 1);
    p = (Owner *)h.target.control.pending;
    CHECK(p && p->record.combine == 7 && h.target.control.suspended == 1);
    CHECK(mm_text_undo_setup(1, 3, 2, &h.t) == 1 && h.records_used == 1);
    CHECK(mm_text_undo_cancel(&h.t) == 1 && h.target.control.pending == p && h.target.control.suspended == 1);
    CHECK(mm_text_undo_cancel(&h.t) == 1 && !h.target.control.pending && !h.target.control.suspended);
    no_private_owners(&h);
    for (mode = 0; mode < 2; ++mode)
    {
        init(&h);
        h.maximum = mode ? 10 : 0;
        CHECK(mm_text_undo_setup(2, mode ? 2 : 4, 0, &h.t) == 1);
        CHECK(!h.target.control.pending && h.target.control.suspended == 1 && !h.records_used);
        CHECK(mm_text_undo_commit(&h.t) == 1 && !h.target.control.suspended);
    }
    for (result = 0; result >= -2; --result)
    {
        init(&h);
        fault(&h, 'C', result, 1);
        CHECK(mm_text_undo_setup(2, 4, 1, &h.t) == result);
        CHECK(!h.target.control.pending && h.target.control.suspended == (result != 0));
        no_private_owners(&h);
        init(&h);
        CHECK(mm_text_undo_setup(2, 4, 1, &h.t) == 1);
        p = (Owner *)h.target.control.pending;
        fault(&h, 'L', result, 1);
        CHECK(mm_text_undo_commit(&h.t) == (result ? result : 1));
        CHECK(!h.target.control.suspended && h.target.control.pending == (result ? p : 0));
        CHECK(p->refs == (result != 0));
        if (p->refs)
            release(&h, p);
        no_private_owners(&h);
    }
    for (mode = 0; mode < 3; ++mode)
    {
        init(&h);
        CHECK(mm_text_undo_setup(2, 2, 1, &h.t) == 1);
        p = (Owner *)h.target.control.pending;
        h.done = 1;
        h.previous.kind = mode != 0;
        h.previous.refs = 1;
        h.previous.record.at = mode == 2 ? 3 : 1;
        h.previous.record.inserted = 1;
        fault(&h, 0, 0, 1);
        CHECK(mm_text_undo_commit(&h.t) == 1 && !h.target.control.pending);
        CHECK(h.clears == (mode == 1) && h.added == (mode != 1));
        CHECK(p->refs == (mode != 1));
        if (mode == 1)
            CHECK(!strcmp(h.log, "rKBZR") && h.previous.record.inserted == 2);
    }
    for (mode = 0; mode < 4; ++mode)
        for (result = -1; result >= -2; --result)
        {
            init(&h);
            CHECK(mm_text_undo_setup(2, 2, 1, &h.t) == 1);
            p = (Owner *)h.target.control.pending;
            h.done = 1;
            h.previous.kind = h.previous.refs = 1;
            h.previous.record.at = h.previous.record.inserted = 1;
            fault(&h, "rKBZ"[mode], result, 1);
            CHECK(mm_text_undo_commit(&h.t) == result);
            CHECK(h.target.control.pending == p && p->refs == 1);
            CHECK(h.target.control.suspended == (mode == 0));
        }
    init(&h);
    CHECK(mm_text_undo_setup(2, 2, 1, &h.t) == 1);
    p = (Owner *)h.target.control.pending;
    fault(&h, 'r', -2, 1);
    CHECK(mm_text_undo_cancel(&h.t) == -2 && h.target.control.pending == p && p->refs == 1);
}
int main(void)
{
    counters();
    construction();
    replay();
    combination();
    transactions();
    puts("text undo tests passed");
    return 0;
}
