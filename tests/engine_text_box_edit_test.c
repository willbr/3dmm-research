#include "text_box_edit_test_host.h"
#include "mm/movie_archive_edit.h"
#include "mm/movie_content.h"
#include "mm/scene_content.h"
#include "mm/text.h"
#include "scene_member_fixture.h"

enum { BOX_TEST_READ_HEADER = -2, BOX_TEST_MATERIALIZE = -3, BOX_TEST_ADMIT_REFUSED = -4 };
typedef struct BoxInput
{
    BoxTestHost *host;
    MMMemoryStream stream;
    unsigned char bytes[MM_TEXT_BOX_HEADER_BYTES];
} BoxInput;

static int read_header(void *context, MMU32 type, MMU32 number, MMReadStream *out)
{
    BoxInput *input = context;
    int status = box_step(input->host, BOX_TEST_READ_HEADER);
    if (status <= 0)
        return status;
    if (type != MM_TEXT_BOX || number != 1 ||
        !mm_text_box_encode(&input->host->objects[0].state, 0x0303, 0, input->bytes))
        return 0;
    mm_memory_stream_init(&input->stream, input->bytes, sizeof(input->bytes));
    *out = input->stream.stream;
    return 1;
}

static MMU32 box_count(void *context)
{
    (void)context;
    return 1;
}

static int box_entry(void *context, MMU32 position, MMChunkEntry *entry)
{
    (void)context;
    if (position != 0)
        return 0;
    memset(entry, 0, sizeof(*entry));
    entry->type = MM_TEXT_BOX;
    entry->number = 1;
    entry->child_count = 1;
    return 1;
}

static int box_child(void *context, MMU32 parent, MMU32 position, MMChunkChild *child)
{
    (void)context;
    if (parent != 0 || position != 0)
        return 0;
    child->type = MM_TEXT_ROOT;
    child->number = 7;
    child->slot = 0;
    return 1;
}

static int create_document(void *context, MMTextBoxLoadTarget *target)
{
    MMTextBoxEditRequest q;
    int result = box_call(context, MM_BOX_ALLOCATE, &q);
    if (result <= 0 || !q.object)
        return result <= 0 ? result : 0;
    target->document = q.object;
    target->state = box_state(context, q.object);
    target->runtime = box_runtime(context, q.object);
    return 1;
}

static int materialize_document(void *context, void *object, const MMMovieArchiveEditor *archive,
                                struct MMChunkOwnerRead *reader, const MMTextChunk *chunk)
{
    int result = box_step(context, BOX_TEST_MATERIALIZE);
    (void)object;
    (void)archive;
    (void)reader;
    return result <= 0 ? result : chunk->type == MM_TEXT_ROOT && chunk->number == 7;
}

static void release_document(void *context, void *document)
{
    MMTextBoxEditRequest q;
    q.object = document;
    box_call(context, MM_BOX_RELEASE, &q);
}

static void bad_document(void *context)
{
    MMTextBoxEditRequest q = {0};
    box_call(context, MM_BOX_DIAGNOSTIC, &q);
}

static int read_document(BoxTestHost *h)
{
    BoxInput input;
    MMMovieArchiveEditor archive = {0};
    MMTextBoxLoadServices load = {NULL, create_document, materialize_document, release_document, bad_document};
    input.host = h;
    load.context = h;
    archive.context = &input;
    archive.read = read_header;
    archive.edit.count = box_count;
    archive.edit.entry = box_entry;
    archive.edit.child = box_child;
    return mm_text_box_read_document(&h->objects[6], 1, &archive, NULL, &load, &h->published);
}

static int invoke(int kind, BoxTestHost *h, const MMTextBoxEditServices *p)
{
    void *text = &h->objects[0];
    switch (kind)
    {
    case 0: return mm_text_box_create(&h->objects[6], 1, p);
    case 1: return read_document(h);
    case 2: return mm_text_box_duplicate(text, p);
    case 3: return mm_text_box_change(text, MM_BOX_UNDO_TYPE, 1, p);
    case 4: return mm_text_box_change(text, MM_BOX_UNDO_COLOR, 0x776655, p);
    case 5: return mm_text_box_show_edit(text, p);
    case 6: return mm_text_box_hide_edit(text, p);
    case 7: return mm_text_box_wrap_undo(&h->objects[5], p);
    case 8: return mm_text_box_add_edit_undo(text, &h->objects[5], p);
    case 9: return mm_text_box_clear_edit_undo(text, p);
    case 10: return mm_text_box_apply_selection(text, MM_BOX_TEXT_HEIGHT, 23, p);
    case 11: return mm_text_box_fetch_selection(text, p);
    case 12: return mm_text_box_clipboard_create(text, p, &h->published);
    case 13: mm_text_box_clipboard_dispose(&h->objects[3].clipboard); return 1;
    default: return mm_text_box_clipboard_paste(&h->objects[3].clipboard, p);
    }
}

enum { CLIP_TEST_CREATE = -5 };
typedef struct ViewClipboardTest
{
    int calls[12];
    int count, fail, exception;
    int actor_refs, document_refs;
    int actor, route, text_selected, box_selected, can_paste_text, error;
    int has_caption, hide_at, hide_status, missing_caption;
    int has_box, paste_at, paste_error, paste_refused;
    BoxTestHost paste;
} ViewClipboardTest;

static int clipboard_call(void *context, MMTextBoxClipboardOperation operation, MMTextBoxClipboardRequest *q)
{
    ViewClipboardTest *t = context;
    int *refs;
    t->calls[t->count++] = operation;
    if ((int)operation == t->exception)
        return -73;
    if ((int)operation == t->fail)
        return 0;
    switch (operation)
    {
    case MM_BOX_CLIP_PUBLISH:
        ++t->document_refs;
        break;
    case MM_BOX_CLIP_GET_BOX:
        if (!t->has_box)
            return 0;
        q->object = &t->document_refs;
        ++t->document_refs;
        break;
    case MM_BOX_CLIP_GET_ACTOR:
        if (!t->actor)
            return 0;
        q->object = &t->actor_refs;
        ++t->actor_refs;
        break;
    case MM_BOX_CLIP_RELEASE:
        refs = q->object;
        --*refs;
        break;
    case MM_BOX_CLIP_ROUTE_ONLY: return t->route;
    case MM_BOX_CLIP_TEXT_SELECTED: return t->text_selected;
    case MM_BOX_CLIP_BOX_SELECTED: return t->box_selected;
    case MM_BOX_CLIP_EMPTY: return !t->can_paste_text;
    case MM_BOX_CLIP_CAN_PASTE_TEXT: return t->can_paste_text;
    case MM_BOX_CLIP_HAS_ACTOR: return t->actor;
    case MM_BOX_CLIP_HAS_BOX: return t->has_box;
    case MM_BOX_CLIP_DIAGNOSTIC:
        t->error = q->action;
        break;
    default:
        break;
    }
    return 1;
}

static int with_view_create(void *context, MMTextBoxCreateClipboardApply apply, void **document)
{
    ViewClipboardTest *test = context;
    test->calls[test->count++] = CLIP_TEST_CREATE;
    if (apply != mm_text_box_clipboard_create)
        return -74;
    if (test->exception == CLIP_TEST_CREATE)
        return -73;
    if (test->fail == CLIP_TEST_CREATE)
        return 0;
    *document = &test->document_refs;
    ++test->document_refs;
    return 1;
}

static int clipboard_hide_caption(void *context)
{
    ViewClipboardTest *test = context;
    test->hide_at = test->count;
    return test->hide_status;
}

static void clipboard_missing_caption(void *context)
{
    ++((ViewClipboardTest *)context)->missing_caption;
}

static int with_clipboard_movie(void *context, MMMovieContentApply apply)
{
    ViewClipboardTest *test = context;
    MMMovieContentServices movie = {0};
    MMSceneContentServices scene = {0};
    MMSceneOwner owner = {0};
    owner.selected_text = test->has_caption ? test : NULL;
    scene.events.owner = &owner;
    movie.edit.context = test;
    movie.caption_scene = &scene;
    movie.hide_caption = clipboard_hide_caption;
    movie.missing_caption = clipboard_missing_caption;
    return apply(&movie);
}

static int with_view_paste(void *context, void *document, MMTextBoxPasteApply apply)
{
    ViewClipboardTest *test = context;
    MMTextBoxEditServices edit = box_setup(&test->paste);
    if (document != &test->document_refs || test->document_refs != 1)
        return -75;
    test->paste_at = test->count;
    test->paste.failAt = test->paste_error;
    if (test->paste_refused)
        test->paste.falseOp = MM_BOX_ADD;
    return apply(&test->paste.objects[3].clipboard, &edit);
}

static void *refuse_paste_undo(void *context, int text)
{
    if (text)
        box_step(context, BOX_TEST_ADMIT_REFUSED);
    return NULL;
}

static int with_refusing_paste_scene(void *context, void *caption, MMTextBoxSceneApply apply, void *data)
{
    BoxTestHost *host = context;
    MMSceneContentServices scene = {0};
    if (caption != &host->objects[1] || host->objects[1].runtime.scene)
        return -74;
    scene.context = host;
    scene.new_undo = refuse_paste_undo;
    return apply(caption, &scene, data);
}

static void clipboard_init(ViewClipboardTest *t)
{
    memset(t, 0, sizeof(*t));
    t->fail = t->exception = t->error = -1;
    t->has_caption = t->hide_status = 1;
}

static int clipboard_view(void)
{
    static const int cut[] = {
        CLIP_TEST_CREATE, MM_BOX_CLIP_PUBLISH, MM_BOX_CLIP_RELEASE, MM_BOX_CLIP_CUE
    };
    ViewClipboardTest t;
    MMTextBoxClipboardServices s;
    s.context = &t;
    s.call = clipboard_call;
    s.with_movie = with_clipboard_movie;
    s.with_create = with_view_create;
    s.with_paste = with_view_paste;

    clipboard_init(&t);
    t.fail = CLIP_TEST_CREATE;
    CHECK(!mm_text_box_clipboard_click(MM_BOX_CLIP_CUT, 0, &s));
    CHECK(t.count == 1 && t.calls[0] == CLIP_TEST_CREATE && !t.document_refs && !t.hide_at);
    clipboard_init(&t);
    t.exception = CLIP_TEST_CREATE;
    CHECK(mm_text_box_clipboard_click(MM_BOX_CLIP_CUT, 0, &s) == -73);
    CHECK(t.count == 1 && t.calls[0] == CLIP_TEST_CREATE && !t.document_refs && !t.hide_at);
    clipboard_init(&t);
    t.hide_status = 0;
    CHECK(!mm_text_box_clipboard_click(MM_BOX_CLIP_CUT, 0, &s));
    CHECK(t.hide_at == 1 && t.count == 2 && t.calls[1] == MM_BOX_CLIP_RELEASE && !t.document_refs);
    clipboard_init(&t);
    t.hide_status = -73;
    CHECK(mm_text_box_clipboard_click(MM_BOX_CLIP_CUT, 0, &s) == -73);
    CHECK(t.hide_at == 1 && t.count == 2 && t.calls[1] == MM_BOX_CLIP_RELEASE && !t.document_refs);
    clipboard_init(&t);
    t.has_caption = 0;
    CHECK(!mm_text_box_clipboard_click(MM_BOX_CLIP_CUT, 0, &s));
    CHECK(t.missing_caption == 1 && !t.hide_at && t.count == 2 && t.calls[1] == MM_BOX_CLIP_RELEASE && !t.document_refs);
    clipboard_init(&t);
    t.exception = MM_BOX_CLIP_PUBLISH;
    CHECK(mm_text_box_clipboard_click(MM_BOX_CLIP_COPY, 0, &s) == -73);
    CHECK(t.count == 3 && t.calls[2] == MM_BOX_CLIP_RELEASE && !t.document_refs);
    clipboard_init(&t);
    CHECK(mm_text_box_clipboard_click(MM_BOX_CLIP_CUT, 0, &s) == 1);
    CHECK(t.hide_at == 1 && t.count == 4 && !memcmp(t.calls, cut, sizeof(cut)) && t.document_refs == 1);

    clipboard_init(&t);
    CHECK(mm_text_box_clipboard_command(MM_BOX_CLIP_CUT, &s) == 1);
    CHECK(t.hide_at == 2 && t.count == 5 && t.calls[0] == MM_BOX_CLIP_TEXT_SELECTED);
    CHECK(!memcmp(t.calls + 1, cut, sizeof(cut)) && t.document_refs == 1);

    clipboard_init(&t);
    t.text_selected = 1;
    CHECK(mm_text_box_clipboard_click(MM_BOX_CLIP_CUT, 1, &s) == 1);
    CHECK(t.count == 3 && t.calls[1] == MM_BOX_CLIP_CUE && t.calls[2] == MM_BOX_CLIP_EDIT_TEXT && !t.hide_at);

    clipboard_init(&t);
    t.has_box = 1;
    CHECK(mm_text_box_clipboard_click(MM_BOX_CLIP_PASTE, 0, &s) == 1);
    CHECK(t.paste_at == 1 && t.count == 3 && t.calls[0] == MM_BOX_CLIP_GET_BOX);
    CHECK(t.calls[1] == MM_BOX_CLIP_RELEASE && t.calls[2] == MM_BOX_CLIP_CUE && !t.document_refs);
    CHECK(t.paste.objects[1].state.left == MM_BOX_DEFAULT_LEFT && !t.paste.objects[1].refs);

    clipboard_init(&t);
    t.has_box = t.paste_refused = 1;
    CHECK(!mm_text_box_clipboard_click(MM_BOX_CLIP_PASTE, 0, &s));
    CHECK(t.paste_at == 1 && t.count == 3 && t.calls[1] == MM_BOX_CLIP_RELEASE && t.calls[2] == MM_BOX_CLIP_CUE);
    CHECK(!t.document_refs && !t.paste.objects[1].refs);

    clipboard_init(&t);
    t.has_box = t.paste_error = 1;
    CHECK(mm_text_box_clipboard_click(MM_BOX_CLIP_PASTE, 0, &s) == -73);
    CHECK(t.paste_at == 1 && t.count == 2 && t.calls[1] == MM_BOX_CLIP_RELEASE && !t.document_refs);

    clipboard_init(&t);
    t.has_box = 1;
    CHECK(mm_text_box_clipboard_click(MM_BOX_CLIP_PASTE, 1, &s) == 1);
    CHECK(t.count == 3 && t.calls[2] == MM_BOX_CLIP_DIAGNOSTIC && t.error == MM_BOX_CLIP_UNSUPPORTED);
    CHECK(!t.paste_at && !t.document_refs);

    clipboard_init(&t);
    t.actor = t.route = 1;
    CHECK(mm_text_box_clipboard_command(MM_BOX_CLIP_PASTE_TOOL, &s) == 1);
    CHECK(t.count == 4 && t.calls[2] == MM_BOX_CLIP_DIAGNOSTIC && t.error == MM_BOX_CLIP_UNSUPPORTED &&
          t.calls[3] == MM_BOX_CLIP_RELEASE && !t.actor_refs);
    t.count = t.route = 0;
    CHECK(mm_text_box_clipboard_command(MM_BOX_CLIP_PASTE_TOOL, &s) == 1);
    CHECK(t.count == 4 && t.calls[2] == MM_BOX_CLIP_FORWARD && t.calls[3] == MM_BOX_CLIP_RELEASE && !t.actor_refs);

    clipboard_init(&t);
    t.text_selected = 1;
    t.fail = MM_BOX_CLIP_EDIT_TEXT;
    CHECK(!mm_text_box_clipboard_click(MM_BOX_CLIP_COPY, 1, &s));
    CHECK(t.count == 4 && t.calls[1] == MM_BOX_CLIP_CUE && t.calls[3] == MM_BOX_CLIP_COLLAPSE);
    t.count = 0;
    t.exception = MM_BOX_CLIP_EDIT_TEXT;
    CHECK(mm_text_box_clipboard_click(MM_BOX_CLIP_COPY, 1, &s) == -73 && t.count == 3);

    clipboard_init(&t);
    CHECK(mm_text_box_clipboard_enable(MM_BOX_CLIP_COPY, &s) == MM_BOX_CLIP_USE_PARENT && !t.count);
    CHECK(mm_text_box_clipboard_enable(MM_BOX_CLIP_COPY_TOOL, &s) == MM_BOX_CLIP_ENABLED && !t.count);
    CHECK(mm_text_box_clipboard_enable(MM_BOX_CLIP_PASTE, &s) == MM_BOX_CLIP_DISABLED);
    t.count = 0;
    t.box_selected = t.can_paste_text = 1;
    CHECK(mm_text_box_clipboard_enable(MM_BOX_CLIP_PASTE_TOOL, &s) == MM_BOX_CLIP_ENABLED);
    CHECK(t.count == 3 && t.calls[2] == MM_BOX_CLIP_CAN_PASTE_TEXT);
    return 0;
}

typedef struct RevisionTestHost
{
    BoxTestHost base;
    MMMovieTitle source_font, restored_font;
    MMI32 source_encoding, restored_encoding;
} RevisionTestHost;

enum { BOX_TEST_SNAPSHOT_RESTORE = -11, BOX_TEST_READ_REVISION = -12, BOX_TEST_APPLY_REVISION = -13 };
typedef struct RevisionRestoreTarget
{
    MMPieceTable pieces;
    unsigned unit;
    int invalidations;
} RevisionRestoreTarget;

static MMI32 revision_characters(void *context)
{
    RevisionRestoreTarget *target = context;
    return (MMI32)(target->pieces.length / target->unit);
}

static int revision_invalidate(void *context, MMI32 at, MMI32 inserted, MMI32 deleted)
{
    RevisionRestoreTarget *target = context;
    ++target->invalidations;
    return at == 0 && inserted == revision_characters(target) && deleted == 1 ? 1 : -74;
}

static int with_revision_restore(void *context, void *text, const MMTextCopySnapshot *snapshot,
                                 MMTextCopySnapshotRestore restore)
{
    RevisionTestHost *host = context;
    TestBox *box = text;
    const MMPieceFiles files = {NULL, box_piece_reference, box_piece_reference, NULL, NULL, NULL, NULL};
    const unsigned char narrow_return = '\r';
    const unsigned short wide_return = '\r';
    unsigned char restored[6];
    RevisionRestoreTarget target;
    MMTextFormatRanges format = {0};
    MMTextCopyRestoreServices services;
    MMTextCollection *properties = NULL, *arguments = NULL;
    int result = box_step(&host->base, BOX_TEST_SNAPSHOT_RESTORE);
    if (result <= 0)
        return result;
    if (restore != mm_text_copy_snapshot_restore || !box->suspended || box->runtime.scene ||
        !box->state.story || box->undoLimit != 1 || box->width != 170)
        return -74;
    target.unit = snapshot->unit;
    target.invalidations = 0;
    services.context = &target;
    services.characters = revision_characters;
    services.invalidate = revision_invalidate;
    services.format = &format;
    format.character_end = 1;
    if (mm_piece_table_init(&target.pieces, NULL, &files, 0) != MM_DATA_OK)
        return 0;
    result = mm_piece_table_replace(&target.pieces, 0, 0,
                                    target.unit == 1 ? (const void *)&narrow_return : (const void *)&wide_return,
                                    target.unit) == MM_DATA_OK;
    if (result)
        result = restore(snapshot, &target.pieces, &properties, &arguments, NULL, &services);
    if (result > 0)
    {
        box->count = revision_characters(&target);
        if (target.invalidations != 1 || format.character_end || !properties || !arguments ||
            target.pieces.length > sizeof(restored) ||
            mm_piece_table_read(&target.pieces, 0, restored, target.pieces.length) != MM_DATA_OK ||
            memcmp(restored, snapshot->bytes.buffers[0].data, target.pieces.length))
            result = -74;
    }
    mm_text_collection_dispose(arguments);
    mm_text_collection_dispose(properties);
    mm_piece_table_dispose(&target.pieces);
    return result;
}

static int read_revision_metadata(void *context, void *text, MMTextBoxRevisionMetadata *metadata)
{
    RevisionTestHost *host = context;
    TestBox *box = text;
    int result = box_step(&host->base, BOX_TEST_READ_REVISION);
    if (result <= 0)
        return result;
    metadata->width = box->width;
    metadata->font_system = host->source_encoding;
    metadata->font_count = host->source_font.count;
    metadata->font_unit = host->source_font.unit;
    metadata->font_name = mm_movie_title_text(&host->source_font);
    return 1;
}

static int apply_revision_metadata(void *context, void *text, const MMTextBoxRevisionMetadata *metadata)
{
    RevisionTestHost *host = context;
    TestBox *box = text;
    int result = box_step(&host->base, BOX_TEST_APPLY_REVISION);
    if (result <= 0)
        return result;
    box->width = metadata->width;
    host->restored_encoding = metadata->font_system;
    return mm_movie_title_init(&host->restored_font, metadata->font_unit) &&
           mm_movie_title_set(&host->restored_font, metadata->font_name, metadata->font_count);
}

static int revision_metadata(void)
{
    const unsigned char narrow[] = {'F', 0xe9, 'o'};
    const unsigned short wide[] = {'F', 0x00e9, 'o'};
    const unsigned char narrow_text[] = {'A', 0xe9, '\r'};
    const unsigned short wide_text[] = {'A', 0x00e9, '\r'};
    const MMU32 font_property[] = {0x02000000UL, 1};
    RevisionTestHost host;
    MMTextBoxRevision revision = {0};
    MMTextBoxEditServices services;
    TestBox *source, *rebuilt;
    const void *name, *expected_text, *argument;
    void *output;
    MMTextCollection *properties, *arguments;
    MMU32 row, property[2];
    MMI32 bytes;
    unsigned unit;

    for (unit = 1; unit <= 2; ++unit)
    {
        services = box_setup(&host.base);
        services.context = &host;
        services.read_revision_metadata = read_revision_metadata;
        services.apply_revision_metadata = apply_revision_metadata;
        services.with_snapshot_restore = with_revision_restore;
        source = &host.base.objects[0];
        source->width = 123;
        source->count = 3;
        source->state.story = 1;
        host.base.snapshotUnit = unit;
        properties = mm_text_collection_new(MM_TEXT_PROPERTIES, NULL);
        arguments = mm_text_collection_new(MM_TEXT_ARGUMENTS, NULL);
        CHECK(properties && arguments);
        CHECK(mm_text_collection_put_property(properties, 0, font_property, 1));
        CHECK(mm_text_collection_add_argument(arguments, "Caption font", 13, 0x02000001UL, &row) && row == 0);
        host.base.snapshotProperties = properties;
        host.base.snapshotArguments = arguments;
        host.source_encoding = unit == 1 ? MM_TEXT_MAC : MM_TEXT_UTF16_BE;
        name = unit == 1 ? (const void *)narrow : (const void *)wide;
        expected_text = unit == 1 ? (const void *)narrow_text : (const void *)wide_text;
        CHECK(mm_movie_title_init(&host.source_font, unit) && mm_movie_title_set(&host.source_font, name, 3));

        host.base.failAt = 4;
        revision.width = 99;
        CHECK(mm_text_box_revision_capture(source, &revision, &services) == -73);
        CHECK(revision.width == 99 && !revision.content.text.bytes.buffers[0].data);
        CHECK(host.base.events[3].op == BOX_TEST_READ_REVISION);

        host.base.calls = host.base.failAt = 0;
        host.source_font.unit = 3;
        CHECK(!mm_text_box_revision_capture(source, &revision, &services));
        CHECK(revision.width == 99 && !revision.content.text.bytes.buffers[0].data);
        host.source_font.unit = unit;
        host.base.calls = 0;
        CHECK(mm_text_box_revision_capture(source, &revision, &services) == 1);
        CHECK(revision.width == 123 && revision.font_system == host.source_encoding &&
              revision.font_name.unit == unit && revision.font_name.count == 3);
        CHECK(revision.first == 1 && revision.end == 10 && revision.content.bounds.right == 190 &&
              revision.content.story && revision.content.font == 3 && revision.content.height == 19);
        CHECK(revision.content.text.unit == unit && revision.content.text.characters == 3);
        CHECK(!memcmp(revision.content.text.bytes.buffers[0].data, expected_text, 3 * unit));
        CHECK(revision.content.text.properties != properties && revision.content.text.arguments != arguments);
        CHECK(mm_text_collection_property(revision.content.text.properties, 0, property));
        CHECK(property[0] == font_property[0] && property[1] == font_property[1]);
        argument = mm_text_collection_argument(revision.content.text.arguments, 0, &bytes);
        CHECK(argument && bytes == 13 && !memcmp(argument, "Caption font", 13));
        CHECK(mm_movie_title_set(&host.source_font, NULL, 0));
        CHECK(!memcmp(mm_movie_title_text(&revision.font_name), name, 3 * unit));

        host.base.calls = 0;
        CHECK(mm_text_box_revision_rebuild(&revision, &output, &services) == 1 && output == &host.base.objects[1]);
        rebuilt = output;
        CHECK(rebuilt->width == 123 && rebuilt->count == 3 && !rebuilt->suspended &&
              rebuilt->font == 3 && rebuilt->height == 19 && rebuilt->background == source->background);
        CHECK(host.restored_encoding == host.source_encoding && host.restored_font.count == 3 &&
              !memcmp(mm_movie_title_text(&host.restored_font), name, 3 * unit));
        CHECK(host.base.events[0].op == MM_BOX_ALLOCATE && host.base.events[4].op == MM_BOX_SET_UNDO_LIMIT);
        CHECK(host.base.events[6].op == BOX_TEST_SNAPSHOT_RESTORE &&
              host.base.events[7].op == BOX_TEST_APPLY_REVISION && host.base.events[8].op == BOX_TEST_WRITE_FONT_DEFAULTS);

        host.base.calls = 0;
        host.base.failAt = 7;
        output = rebuilt;
        CHECK(mm_text_box_revision_rebuild(&revision, &output, &services) == -73 && !output && !rebuilt->refs);
        CHECK(host.base.calls == 8 && host.base.events[7].op == MM_BOX_RELEASE);

        host.base.calls = host.base.failAt = 0;
        rebuilt->refs = 1;
        rebuilt->suspended = 0;
        host.base.falseOp = BOX_TEST_APPLY_REVISION;
        CHECK(!mm_text_box_revision_rebuild(&revision, &output, &services) && !output && !rebuilt->refs);
        CHECK(host.base.calls == 9 && host.base.events[8].op == MM_BOX_RELEASE);
        mm_text_box_revision_dispose(&revision);

        CHECK(mm_text_box_revision_capture(source, &revision, &services) == 1);
        CHECK(revision.font_name.unit == unit && !revision.font_name.count);
        revision.font_name.count = MM_STRING_MAX + 1;
        host.base.calls = 0;
        output = source;
        CHECK(!mm_text_box_revision_rebuild(&revision, &output, &services) && !output && !host.base.calls);
        mm_text_box_revision_dispose(&revision);
        mm_text_collection_dispose(arguments);
        mm_text_collection_dispose(properties);
    }
    return 0;
}

static const MMSceneOwner *box_scene_owner(void *context, void *text)
{
    (void)context;
    return ((TestBox *)text)->runtime.scene;
}

static int live_roster(void)
{
    BoxTestHost h;
    MMTextBoxEditServices p = box_setup(&h);
    MMSceneOwner owner;
    SceneMemberMemory memory = {0};
    MMI32 index = -1;
    p.scene_owner = box_scene_owner;
    CHECK(!mm_text_box_index(&h.objects[0], &index, &p) && index == -1 && !h.calls);
    init_scene_members(&owner, &memory);
    h.objects[0].runtime.scene = &owner;
    CHECK(mm_scene_member_append(&owner, MM_SCENE_TEXTS, &h.objects[3]));
    CHECK(!invoke(3, &h, &p) && !invoke(8, &h, &p) && !h.calls);
    CHECK(mm_scene_member_append(&owner, MM_SCENE_TEXTS, &h.objects[0]));
    CHECK(mm_text_box_index(&h.objects[0], &index, &p) == 1 && index == 1);
    CHECK(invoke(3, &h, &p) == 1 && h.objects[2].undo.index == 1 && h.objects[0].state.story);
    return 0;
}

typedef struct ToolEvent
{
    MMTextBoxToolOperation op;
    int value;
    MMI32 index;
    MMU32 word;
} ToolEvent;

typedef struct ToolTest
{
    ToolEvent events[12];
    ViewClipboardTest clipboard;
    BoxTestHost edit;
    MMU32 format_word;
    int count, pointer, live_tool, tool_after_click, tool_after_change, selection, fail_at;
    int clipboard_at, clipboard_action;
    int deletion_at;
    int edit_at, edit_calls_at_cue, initial_story, refuse_edit, fail_edit_at;
} ToolTest;

static int tool_call(void *context, MMTextBoxToolOperation op, MMTextBoxToolRequest *q)
{
    ToolTest *test = context;
    ToolEvent *event = &test->events[test->count++];
    event->op = op;
    event->value = q->value;
    event->index = q->index;
    event->word = q->word;
    if (test->count == test->fail_at)
        return -73;
    switch (op)
    {
    case MM_BOX_TOOL_POINTER: q->value = test->pointer; break;
    case MM_BOX_TOOL_CLICKED:
        if (test->tool_after_click)
            test->live_tool = test->tool_after_click;
        break;
    case MM_BOX_TOOL_READ_TOOL: q->value = test->live_tool; break;
    case MM_BOX_TOOL_READ_FORMAT: q->word = test->format_word; break;
    case MM_BOX_TOOL_SOUND: test->edit_calls_at_cue = test->edit.calls; break;
    case MM_BOX_TOOL_TRACK_SELECTION: return 0;
    default: break;
    }
    return 1;
}

static int with_tool_clipboard(void *context, MMTextBoxClipboardDispatch dispatch, int action, int inline_text)
{
    ToolTest *test = context;
    MMTextBoxClipboardServices services;
    test->clipboard_at = test->count;
    test->clipboard_action = action;
    services.context = &test->clipboard;
    services.call = clipboard_call;
    services.with_movie = with_clipboard_movie;
    services.with_create = with_view_create;
    services.with_paste = with_view_paste;
    return dispatch(action, inline_text, &services);
}

static int with_tool_scene(void *context, MMTextBoxSceneApply apply, void *data)
{
    ToolTest *test = context;
    MMSceneOwner owner;
    MMSceneContentServices scene = {0};
    SceneMemberMemory memory = {0};
    int result;
    if (apply == mm_text_box_apply_scene_removal)
    {
        test->deletion_at = test->count;
        return 0;
    }
    init_scene_members(&owner, &memory);
    CHECK(mm_scene_member_append(&owner, MM_SCENE_TEXTS, &test->clipboard));
    CHECK(mm_scene_member_append(&owner, MM_SCENE_TEXTS, test));
    scene.events.owner = &owner;
    result = apply(test, &scene, data);
    mm_scene_owner_dispose(&owner, NULL);
    return result;
}

static int with_tool_edit(void *context, MMTextBoxEditApply apply, void *data)
{
    ToolTest *test = context;
    MMTextBoxEditServices services = box_setup(&test->edit);
    int result;
    test->edit_at = test->count;
    test->edit.objects[0].state.story = test->initial_story;
    test->edit.selectionFirst = test->selection ? 8 : 2;
    test->edit.selectionEnd = 2;
    test->edit.failAt = test->fail_edit_at;
    if (test->refuse_edit)
        test->edit.falseOp = MM_BOX_ADD_UNDO;
    result = apply(&test->edit.objects[0], &services, data);
    test->live_tool = test->tool_after_change;
    return result;
}

static void tool_init(ToolTest *test, int tool, int pointer)
{
    memset(test, 0, sizeof(*test));
    test->live_tool = tool;
    test->pointer = pointer;
    test->selection = 1;
    test->tool_after_change = MM_BOX_TOOL_MOVE;
    test->format_word = 0x1234;
    test->initial_story = tool == MM_BOX_TOOL_CREDIT;
    clipboard_init(&test->clipboard);
    test->clipboard.text_selected = 1;
}

static int tool_view(void)
{
    static const int formatting[] = {MM_BOX_TOOL_PAINT, MM_BOX_TOOL_FONT, MM_BOX_TOOL_STYLE, MM_BOX_TOOL_SIZE};
    static const int kinds[] = {MM_BOX_TEXT_COLOR, MM_BOX_TEXT_FONT, MM_BOX_TEXT_STYLE, MM_BOX_TEXT_HEIGHT};
    static const int clipboard[] = {MM_BOX_TOOL_CUT_OBJECT, MM_BOX_TOOL_COPY_OBJECT, MM_BOX_TOOL_PASTE_OBJECT};
    static const int cursors[] = {MM_BOX_TOOL_CUT_TEXT, MM_BOX_TOOL_COPY_TEXT, MM_BOX_TOOL_PASTE_TEXT};
    static const MMTextBoxToolOperation release[] = {
        MM_BOX_TOOL_TRACK_SELECTION, MM_BOX_TOOL_POINTER, MM_BOX_TOOL_CLICKED, MM_BOX_TOOL_READ_TOOL,
        MM_BOX_TOOL_READ_FORMAT, MM_BOX_TOOL_READ_TOOL, MM_BOX_TOOL_SOUND
    };
    ToolTest test;
    MMTextBoxToolServices services;
    unsigned i, j;
    int pointer;

    services.context = &test;
    services.call = tool_call;
    services.with_clipboard = with_tool_clipboard;
    services.with_scene = with_tool_scene;
    services.with_edit = with_tool_edit;

    CHECK(!mm_text_box_tool_hits(MM_BOX_TOOL_MOVE, 0));
    CHECK(!mm_text_box_tool_hits(MM_BOX_TOOL_DELETE_SCENE, 1));
    CHECK(!mm_text_box_tool_hits(MM_BOX_TOOL_CHOP_SCENE, 1));
    CHECK(!mm_text_box_tool_hits(MM_BOX_TOOL_CHOP_BACK, 1));
    CHECK(mm_text_box_tool_hits(MM_BOX_TOOL_MOVE, 1));
    CHECK(mm_text_box_tool_cursor(MM_BOX_TOOL_MOVE) == MM_BOX_TOOL_IBEAM);
    CHECK(mm_text_box_tool_cursor(MM_BOX_TOOL_FILL) == MM_BOX_TOOL_FILL);
    CHECK(mm_text_box_tool_cursor(MM_BOX_TOOL_DELETE) == MM_BOX_TOOL_DELETE);
    for (i = 0; i < sizeof(formatting) / sizeof(formatting[0]); ++i)
    {
        CHECK(mm_text_box_tool_cursor(formatting[i]) == formatting[i]);
        tool_init(&test, formatting[i], 0);
        CHECK(mm_text_box_tool_edit(formatting[i], 7, 7, &services) == 1 && test.count == 0);
        CHECK(mm_text_box_tool_edit(formatting[i], 2, 7, &services) == 1 && test.count == 2);
        CHECK(test.events[0].op == MM_BOX_TOOL_SET_VIEW && test.events[0].value == MM_BOX_TOOL_MOVE);
        CHECK(test.events[1].op == MM_BOX_TOOL_SET_STUDIO && test.events[1].value == MM_BOX_TOOL_MOVE);
        tool_init(&test, formatting[i], 0);
        CHECK(mm_text_box_tool_track(formatting[i], &services) == 1 && test.count == 7);
        for (j = 0; j < sizeof(release) / sizeof(release[0]); ++j)
            CHECK(test.events[j].op == release[j]);
        CHECK(test.events[2].index == 1 && test.events[2].value == 0 && test.events[4].value == kinds[i]);
        CHECK(test.events[6].value == formatting[i] && test.events[6].word == 0);
        CHECK(test.edit_at == 4 && test.edit_calls_at_cue == 2 && test.edit.calls == 3);
        CHECK(test.edit.events[0].op == MM_BOX_VIEW && test.edit.events[1].op == MM_BOX_SELECTION);
        CHECK(test.edit.events[2].op == MM_BOX_APPLY_CHARACTER);
        CHECK(test.edit.character.background == 0x01000000 && test.edit.difference.background == 0x01000000);
        switch (kinds[i])
        {
        case MM_BOX_TEXT_COLOR: CHECK(test.edit.character.foreground == 0x1234 && test.edit.difference.foreground == ~(MMU32)0x1234); break;
        case MM_BOX_TEXT_FONT: CHECK(test.edit.character.font == 0x1234 && test.edit.difference.font == -0x1235); break;
        case MM_BOX_TEXT_STYLE: CHECK(test.edit.character.style == 0x1234 && test.edit.difference.style == ~(MMU32)0x1234); break;
        case MM_BOX_TEXT_HEIGHT: CHECK(test.edit.character.height == 0x1234 && test.edit.difference.height == -0x1235); break;
        }
    }
    for (i = 0; i < sizeof(clipboard) / sizeof(clipboard[0]); ++i)
    {
        CHECK(mm_text_box_tool_cursor(clipboard[i]) == cursors[i]);
        tool_init(&test, MM_BOX_TOOL_MOVE, 0);
        test.tool_after_click = clipboard[i];
        CHECK(mm_text_box_tool_track(MM_BOX_TOOL_MOVE, &services) == 1 && test.count == 4);
        CHECK(test.clipboard_at == 4 && test.clipboard_action == (int)i + MM_BOX_CLIP_CUT);
        CHECK(!test.clipboard.document_refs && test.clipboard.count == (i == 0 ? 3 : 4));
        CHECK(test.clipboard.calls[0] == (i == 2 ? MM_BOX_CLIP_HAS_ACTOR : MM_BOX_CLIP_TEXT_SELECTED));
        CHECK(test.clipboard.calls[i == 2 ? 3 : 2] == MM_BOX_CLIP_EDIT_TEXT);
        CHECK(i != 1 || test.clipboard.calls[3] == MM_BOX_CLIP_COLLAPSE);
    }
    for (pointer = 0; pointer < 4; ++pointer)
    {
        tool_init(&test, MM_BOX_TOOL_MOVE, pointer);
        CHECK(mm_text_box_tool_track(MM_BOX_TOOL_MOVE, &services) == 1);
        CHECK(test.count == (pointer == 0 || pointer == 3 ? 4 : 2));
        tool_init(&test, MM_BOX_TOOL_DELETE, pointer);
        CHECK(mm_text_box_tool_track(MM_BOX_TOOL_DELETE, &services) == 1);
        CHECK(test.events[0].op == MM_BOX_TOOL_POINTER);
        if (pointer & MM_BOX_POINTER_DOWN)
        {
            CHECK(test.count == 3 && test.events[1].op == MM_BOX_TOOL_CLICKED &&
                  test.events[1].index == 1 && test.events[1].value == 1);
            CHECK(test.events[2].op == MM_BOX_TOOL_SOUND && test.events[2].value == MM_BOX_TOOL_DELETE && test.events[2].word == 1);
            CHECK(test.deletion_at == 3);
        }
        else
            CHECK(test.count == 1);
    }
    for (i = MM_BOX_TOOL_FILL; i <= MM_BOX_TOOL_CREDIT; ++i)
    {
        tool_init(&test, i, MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD);
        test.format_word = 0xffffffffU;
        CHECK(mm_text_box_tool_track(i, &services) == 1 && test.events[0].op == MM_BOX_TOOL_POINTER);
        CHECK(test.events[1].op == MM_BOX_TOOL_CLICKED && test.events[1].value == 1);
        CHECK(test.events[2].op == MM_BOX_TOOL_READ_TOOL && test.count == test.edit_at + 2);
        CHECK(test.events[test.edit_at].op == MM_BOX_TOOL_READ_TOOL);
        if (i == MM_BOX_TOOL_FILL)
        {
            CHECK(test.edit_at == 4 && test.events[3].op == MM_BOX_TOOL_READ_FORMAT);
            CHECK(test.edit.objects[0].background == test.format_word && test.edit.flags == 8);
            CHECK(test.edit.activeUndo->kind == MM_BOX_UNDO_COLOR && test.edit.activeUndo->color == 0x112233);
            CHECK(test.edit.events[test.edit.calls - 1].op == BOX_TEST_APPLY_BACKGROUND);
        }
        else
        {
            CHECK(test.edit_at == 3 && test.edit.objects[0].state.story == (i == MM_BOX_TOOL_STORY));
            CHECK(test.edit.activeUndo->kind == MM_BOX_UNDO_TYPE && test.edit.activeUndo->story == test.initial_story);
            CHECK(test.edit.events[test.edit.calls - 1].op == MM_BOX_SET_TYPE);
        }
        CHECK(test.edit.activeUndo->index == 0);
        CHECK(test.events[test.count - 1].op == MM_BOX_TOOL_SOUND && test.events[test.count - 1].value == MM_BOX_TOOL_MOVE);
    }
    tool_init(&test, MM_BOX_TOOL_STORY, MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD);
    test.initial_story = 1;
    CHECK(mm_text_box_tool_track(MM_BOX_TOOL_STORY, &services) == 1);
    CHECK(test.count == test.edit_at + 2 && !test.edit.calls && test.events[test.count - 1].op == MM_BOX_TOOL_SOUND);
    tool_init(&test, MM_BOX_TOOL_FILL, MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD);
    test.refuse_edit = 1;
    CHECK(mm_text_box_tool_track(MM_BOX_TOOL_FILL, &services) == 1);
    CHECK(test.count == test.edit_at + 2 && test.edit.objects[0].background == 0x112233);
    CHECK(test.events[test.count - 1].op == MM_BOX_TOOL_SOUND && test.edit.events[test.edit.calls - 1].op == MM_BOX_RELEASE);
    tool_init(&test, MM_BOX_TOOL_STORY, MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD);
    test.fail_edit_at = 2;
    CHECK(mm_text_box_tool_track(MM_BOX_TOOL_STORY, &services) == -73);
    CHECK(test.count == test.edit_at && test.edit.calls == 2 && !test.edit.objects[0].state.story);
    tool_init(&test, MM_BOX_TOOL_FONT, 0);
    test.selection = 0;
    CHECK(mm_text_box_tool_track(MM_BOX_TOOL_FONT, &services) == 1 && test.count == 4);
    CHECK(test.edit.calls == 2 && test.edit.events[1].op == MM_BOX_SELECTION);
    for (i = 0; i < sizeof(release) / sizeof(release[0]); ++i)
    {
        tool_init(&test, MM_BOX_TOOL_SIZE, 0);
        test.fail_at = i + 1;
        CHECK(mm_text_box_tool_track(MM_BOX_TOOL_SIZE, &services) == -73 && test.count == test.fail_at);
    }
    for (i = 1; i <= 3; ++i)
    {
        tool_init(&test, MM_BOX_TOOL_SIZE, 0);
        test.fail_edit_at = i;
        CHECK(mm_text_box_tool_track(MM_BOX_TOOL_SIZE, &services) == -73 && test.edit.calls == (int)i);
        CHECK(test.count == (i < 3 ? 4 : 7));
    }
    tool_init(&test, MM_BOX_TOOL_FONT, 0);
    test.fail_at = 1;
    CHECK(mm_text_box_tool_edit(MM_BOX_TOOL_FONT, 1, 0, &services) == -73 && test.count == 1);
    return 0;
}

int main(void)
{
    BoxTestHost h, reference;
    MMTextBoxEditServices p;
    int kind, failure, i, result, width, height;
    p = box_setup(&h); h.mutate = 1;
    CHECK(mm_text_box_create(&h.objects[6], 1, &p) == 1);
    CHECK(h.published == &h.objects[1] && h.objects[1].width == 197);
    CHECK(h.objects[1].runtime.scene == &h.objects[6] && h.objects[1].state.story == 1);
    CHECK(h.objects[1].background == p.clear && !h.flags);
    p = box_setup(&h); h.falseOp = MM_BOX_INITIALIZE;
    CHECK(!invoke(0, &h, &p) && !h.published && !h.objects[1].refs);
    p = box_setup(&h);
    CHECK(invoke(1, &h, &p) == 1 && h.published == &h.objects[1]);
    CHECK(h.objects[1].state.first == 1 && h.objects[1].state.current == 0 &&
          h.objects[1].runtime.scene == &h.objects[6]);
    p = box_setup(&h); h.falseOp = BOX_TEST_READ_HEADER;
    CHECK(!invoke(1, &h, &p) && h.calls == 2 && h.events[1].op == MM_BOX_DIAGNOSTIC);
    p = box_setup(&h); h.objects[0].state.child = 4;
    CHECK(!invoke(1, &h, &p) && !h.published && h.calls == 2 && h.events[1].op == MM_BOX_DIAGNOSTIC);
    p = box_setup(&h); h.falseOp = BOX_TEST_MATERIALIZE;
    CHECK(!invoke(1, &h, &p) && !h.objects[1].refs && !h.published);
    p = box_setup(&h);
    h.mutate = 1;
    h.objects[0].state.left = -13;
    h.objects[0].runtime.scene = &h.objects[6];
    CHECK(invoke(2, &h, &p) == 1 && h.published == &h.objects[1]);
    CHECK(h.objects[1].font == 3 && h.objects[1].height == 19 && h.objects[1].count == 9 && !h.objects[1].suspended);
    CHECK(h.objects[1].state.left == -13 && h.objects[1].width == 193 && h.objects[1].undoLimit == 1);
    CHECK(!h.objects[1].runtime.scene && !h.objects[1].state.story);
    CHECK(h.events[0].op == MM_BOX_ALLOCATE && h.events[1].op == MM_BOX_INITIALIZE &&
          h.events[5].op == MM_BOX_PUBLISH && h.events[6].op == MM_BOX_SUSPEND_UNDO);
    p = box_setup(&h); h.falseOp = MM_BOX_INITIALIZE; h.published = &h.objects[7];
    CHECK(!invoke(2, &h, &p) && !h.published && !h.objects[1].refs);
    CHECK(h.calls == 4 && h.events[2].op == MM_BOX_RELEASE && h.events[3].op == MM_BOX_PUBLISH);
    p = box_setup(&h); h.falseOp = MM_BOX_REPLACE;
    CHECK(!invoke(2, &h, &p) && !h.published && !h.objects[1].refs && h.objects[1].suspended == 1);
    p = box_setup(&h); h.falseOp = MM_BOX_ADD_UNDO;
    CHECK(!invoke(3, &h, &p) && h.objects[0].state.story == 0 && !h.objects[2].refs);
    p = box_setup(&h); h.objects[0].state.story = 1;
    CHECK(invoke(3, &h, &p) == 1 && !h.calls);
    p = box_setup(&h); h.falseOp = MM_BOX_SHOW;
    CHECK(!invoke(5, &h, &p) && h.events[h.calls - 1].op == MM_BOX_SHOW);
    p = box_setup(&h); h.objects[0].state.current = 1;
    CHECK(invoke(6, &h, &p) == 1 && h.calls == 1 && h.events[0].op == MM_BOX_REMOVE);
    p = box_setup(&h); h.falseOp = MM_BOX_ADD_UNDO;
    CHECK(!invoke(8, &h, &p) && h.events[h.calls - 2].op == MM_BOX_CLEAR_UNDO && !h.objects[2].refs);
    p = box_setup(&h); h.falseOp = MM_BOX_PARENT_ADD_UNDO;
    CHECK(!invoke(8, &h, &p) && h.objects[2].refs == 1);
    for (kind = 0; kind < 4; ++kind)
    {
        p = box_setup(&h);
        CHECK(mm_text_box_apply_selection(&h.objects[0], kind, 23, &p) == 1);
        CHECK(h.character.background == p.black && h.difference.foreground == p.black);
        if (kind == MM_BOX_TEXT_HEIGHT) CHECK(h.character.height == 23 && h.difference.height == -24);
        if (kind == MM_BOX_TEXT_STYLE) CHECK(h.character.style == 23 && h.difference.style == ~23U);
        if (kind == MM_BOX_TEXT_FONT) CHECK(h.character.font == 23 && h.difference.font == -24);
        if (kind == MM_BOX_TEXT_COLOR) CHECK(h.character.foreground == 23);
    }
    p = box_setup(&h); h.selectionFirst = 8; h.selectionEnd = 0;
    CHECK(invoke(11, &h, &p) == 1 && !h.mask && h.character.font == 3 && h.character.height == 12);
    p = box_setup(&h); h.validView = 0; h.mask = 99;
    CHECK(invoke(11, &h, &p) == 1 && !h.mask);
    p = box_setup(&h); h.hasView = 0;
    CHECK(!invoke(10, &h, &p) && h.calls == 1);
    p = box_setup(&h);
    h.objects[0].state.story = 1;
    CHECK(invoke(12, &h, &p) == 1 && h.published == &h.objects[3]);
    CHECK(h.events[0].op == BOX_TEST_ALLOCATE_CLIPBOARD && h.calls == 4);
    CHECK(h.objects[3].clipboard.text.characters == 9 && h.objects[3].clipboard.story == 1);
    CHECK(h.objects[3].clipboard.font == 3 && h.objects[3].clipboard.height == 19 &&
          h.objects[3].clipboard.background == 0x112233);
    CHECK(h.objects[3].clipboard.bounds.left == 10 && h.objects[3].clipboard.bounds.bottom == 100);
    mm_text_box_clipboard_dispose(&h.objects[3].clipboard);
    p = box_setup(&h); h.falseOp = BOX_TEST_ALLOCATE_CLIPBOARD; h.published = &h.objects[7];
    CHECK(!invoke(12, &h, &p) && h.calls == 1 && !h.published);
    p = box_setup(&h); h.malformedSnapshot = 1; h.published = &h.objects[7];
    CHECK(!invoke(12, &h, &p) && h.events[h.calls - 1].op == MM_BOX_RELEASE && !h.published);
    CHECK(h.events[h.calls - 2].op == BOX_TEST_SNAPSHOT_SOURCE && !h.objects[3].refs);
    /* Every callback error leaves precisely the successful observable prefix. */
    for (kind = 0; kind < 15; ++kind)
    {
        p = box_setup(&reference); CHECK(invoke(kind, &reference, &p) >= 0);
        if (kind == 12)
            mm_text_box_clipboard_dispose(&reference.objects[3].clipboard);
        for (failure = 1; failure <= reference.calls; ++failure)
        {
            p = box_setup(&h); h.failAt = failure;
            result = invoke(kind, &h, &p);
            CHECK(result == -73 && h.calls >= failure);
            if (h.calls != failure)
                CHECK((kind == 1 || kind >= 12) && h.calls == failure + 1 && h.events[failure].op == MM_BOX_RELEASE);
            if (kind == 1 && h.events[failure - 1].op == BOX_TEST_MATERIALIZE)
                CHECK(!h.objects[1].refs && !h.published);
            if (kind == 12)
                CHECK(!h.published && h.objects[3].refs == (failure == 1));
            CHECK(!memcmp(h.events, reference.events, failure * sizeof(BoxTestEvent)));
        }
    }
    /* Paste shifts the whole rectangle to (177,78), then intersects the client
     * workspace. Independent dimensions check clipping and empty normalization. */
    for (width = -20; width <= 700; width += 40) for (height = -20; height <= 500; height += 40)
    {
        p = box_setup(&h); h.workspaceWidth = width; h.workspaceHeight = height;
        CHECK(invoke(14, &h, &p) == 1);
        if (width <= 177 || height <= 78)
            CHECK(!h.objects[1].state.left && !h.objects[1].state.right && !h.objects[1].state.bottom);
        else
        {
            CHECK(h.objects[1].state.left == 177 && h.objects[1].state.top == 78);
            CHECK(h.objects[1].state.right == (width < 357 ? width : 357));
            CHECK(h.objects[1].state.bottom == (height < 158 ? height : 158));
        }
    }
    for (i = 0; i < 2; ++i)
    {
        p = box_setup(&h); h.falseOp = i ? MM_BOX_ADD : BOX_TEST_SNAPSHOT_COPY;
        CHECK(!invoke(14, &h, &p));
        CHECK(h.events[h.calls - 2].op == MM_BOX_CLEAR_UNDO);
        CHECK(!h.objects[1].refs);
    }
    p = box_setup(&h); h.falseOp = MM_BOX_INITIALIZE;
    CHECK(!invoke(14, &h, &p) && !h.objects[1].refs);
    CHECK(h.calls == 5 && h.events[3].op == MM_BOX_RELEASE && h.events[4].op == MM_BOX_CLEAR_UNDO);
    p = box_setup(&h);
    p.with_scene = with_refusing_paste_scene;
    CHECK(!invoke(14, &h, &p));
    CHECK(h.events[h.calls - 3].op == BOX_TEST_ADMIT_REFUSED);
    CHECK(h.events[h.calls - 2].op == MM_BOX_CLEAR_UNDO && !h.objects[1].refs);
    p = box_setup(&h);
    h.objects[3].clipboard.bounds.left = (-2147483647L - 1);
    h.objects[3].clipboard.bounds.right = 2147483647L;
    CHECK(invoke(14, &h, &p) == 1 && !h.objects[1].state.right);
    p = box_setup(&h);
    p.update = 23;
    h.objects[3].clipboard.bounds.left = 2147483647L;
    h.objects[3].clipboard.bounds.right = (-2147483647L - 1);
    CHECK(invoke(14, &h, &p) == 1 && h.objects[1].state.left == 177 && h.objects[1].state.right == 178);
    CHECK(h.snapshotFlags == 23);
    CHECK(!clipboard_view());
    CHECK(!revision_metadata());
    CHECK(!tool_view());
    CHECK(!live_roster());
    puts("C89 text-box factories, transactions, property selection, clipboard commands and failures passed");
    return 0;
}
