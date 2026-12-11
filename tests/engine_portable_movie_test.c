/* Licensed under the MIT License. */
#include "chunk_edit_fixture.h"
#include "mm/collections.h"
#include "mm/movie_archive_edit.h"
#include "mm/movie_content_resolver.h"
#include "mm/movie_package.h"
#include "mm/movie_portable.h"
#include "mm/movie_session.h"
#include "mm/scene_data.h"
#include "mm/text.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct Output
{
    unsigned char data[160];
    MMU32 length;
    int calls;
} Output;

static int receive(void *context, const unsigned char *data, MMU32 length)
{
    Output *out = (Output *)context;
    assert(length <= sizeof(out->data));
    memcpy(out->data, data, length);
    out->length = length;
    ++out->calls;
    return 1;
}

static void word(unsigned char *bytes, MMU32 value, int big)
{
    unsigned i;
    for (i = 0; i < 4; ++i) bytes[big ? 3 - i : i] = (unsigned char)(value >> (8 * i));
}

static int map_background(void *context, MMU32 number, MMU32 *out)
{
    (void)context;
    assert(number == 14);
    *out = 21;
    return 1;
}

static void start_events(int big)
{
    MMCollectionHeader header = {0};
    unsigned char input[104] = {0}, expected[104];
    unsigned char *records = input + 20;
    MMMemoryStream stream;
    Output out = {0};
    header.kind = MM_COLLECTION_GROUP;
    header.count = 3;
    header.bytes = 60;
    header.width = 8;
    header.free_count = -1;
    header.big_endian = big;
    header.system = MM_TEXT_WINDOWS;
    assert(mm_collection_header_write(&header, input, sizeof(input)) == MM_STORAGE_OK);
    /* Physical row order differs from event order. */
    word(records + 4, MM_SCENE_SET_BACKGROUND, big);
    word(records + 8, 2, big);
    word(records + 12, 0x12345678, big);
    word(records + 16, 0x424b4744UL, big);
    word(records + 20, 14, big);
    word(records + 28, MM_SCENE_ADD_ACTOR, big);
    word(records + 32, 9, big);
    memcpy(records + 36, records, 24);
    word(records + 60, 24, big);
    word(records + 64, 12, big);
    word(records + 68, 36, big);
    word(records + 72, 24, big);
    word(records + 76, 0, big);
    word(records + 80, 24, big);
    memcpy(expected, input, sizeof(input));
    word(expected + 28, 6, big);
    word(expected + 32, 0, big);
    word(expected + 40, 0x87654322UL, big);
    memcpy(expected + 64, expected + 28, 16);
    assert(mm_memory_stream_init(&stream, input, sizeof(input)));
    assert(mm_scene_retarget_start_background(&stream.stream, 6, 0x87654322UL, receive, &out));
    assert(out.calls == 1 && out.length == sizeof(input) && !memcmp(expected, out.data, sizeof(input)));
    assert(memcmp(out.data, input, sizeof(input)));
    assert(mm_scene_rebind_start_backgrounds(&stream.stream, map_background, receive, &out) && out.calls == 1);
    word(records + 44, 0, big);
    memcpy(expected, input, sizeof(input));
    word(expected + 76, 21, big);
    assert(mm_scene_rebind_start_backgrounds(&stream.stream, map_background, receive, &out));
    assert(out.calls == 2 && !memcmp(expected, out.data, sizeof(input)));
    word(records + 80, 23, big);
    assert(!mm_scene_retarget_start_background(&stream.stream, 6, 0, receive, &out));
    assert(out.calls == 2);
}

static void sources(int big, int system)
{
    unsigned char input[40] = {0};
    unsigned unit = system == MM_TEXT_UTF16_BE ? 2 : 1;
    MMCollectionHeader header = {0};
    MMMemoryStream stream, saved;
    MMMovieSourceTable table;
    MMMovieSourceName row;
    char name[MM_MOVIE_SOURCE_NAME_BYTES];
    Output out = {0};
    header.kind = MM_COLLECTION_STRINGS;
    header.width = 8;
    header.count = 1;
    header.bytes = 2 * unit;
    header.free_count = -1;
    header.system = system;
    header.big_endian = big;
    assert(mm_collection_header_write(&header, input, sizeof(input)) == MM_STORAGE_OK);
    input[20 + unit - 1] = 1;
    input[20 + 2 * unit - 1] = 'X';
    word(input + 24 + 2 * unit, 2, big);
    assert(mm_memory_stream_init(&stream, input, 28 + 2 * unit));
    assert(mm_movie_ensure_portable_source(&stream.stream, MM_TEXT_MAC, !big, receive, &out) == MM_PORTABLE_SOURCE_OK);
    assert(out.calls == 1 && mm_memory_stream_init(&saved, out.data, out.length));
    assert(mm_movie_source_table_open(&saved.stream, sizeof(out.data), &table) == MM_MOVIE_OK &&
        table.count == 2 && table.big_endian == big && table.encoding == system);
    assert(mm_movie_source_table_at(&table, 0, &row) == MM_MOVIE_OK &&
        row.id == 2 && row.size == unit && !memcmp(row.bytes, input + 20 + unit, unit));
    assert(mm_movie_source_table_at(&table, 1, &row) == MM_MOVIE_OK && row.id == MM_PORTABLE_SOURCE_ID &&
        mm_movie_source_name_utf8(&row, name) == MM_MOVIE_OK && !strcmp(name, "Virtual3dmm/v3dmm"));
    assert(mm_movie_ensure_portable_source(&saved.stream, system, big, receive, &out) == MM_PORTABLE_SOURCE_OK && out.calls == 1);
    word(out.data + table.rows_offset + 4, MM_PORTABLE_SOURCE_ID, big);
    assert(mm_movie_ensure_portable_source(&saved.stream, system, big, receive, &out) == MM_PORTABLE_SOURCE_CONFLICT &&
        out.calls == 1);
    assert(mm_movie_ensure_portable_source(NULL, system, big, receive, &out) == MM_PORTABLE_SOURCE_OK && out.calls == 2);
    assert(mm_memory_stream_init(&saved, out.data, out.length) &&
        mm_movie_source_table_open(&saved.stream, sizeof(out.data), &table) == MM_MOVIE_OK && table.count == 1);
}

typedef struct Links
{
    ChunkIndexFixture index;
    char calls[4];
    int count, fail;
} Links;
static int write_child(void *context, MMU32 offset, const void *data, size_t size)
{
    Links *links = (Links *)context;
    assert(!offset && *(const unsigned char *)data == 99 && size == 1);
    links->calls[links->count++] = 'W';
    return links->fail != 1;
}
static int add_child(void *context, MMU32 type, MMU32 size, MMU32 *number, MMStorageWriter *writer)
{
    Links *links = context;
    assert(type == 1 && size == 1);
    if (links->fail == 3)
        return 0;
    *number = 12;
    fixture_chunk_add(&links->index, type, *number);
    writer->context = links;
    writer->length = size;
    writer->write_at = write_child;
    return 1;
}
static int adopt_child(void *context, MMU32 number, const MMChunkChild *child)
{
    Links *links = (Links *)context;
    assert(number == 3 && child->type == 1 && child->number == 12 && child->slot == 1);
    links->calls[links->count++] = 'A';
    return links->fail != 2;
}
static void remove_child(void *context, MMU32 number, const MMChunkChild *child)
{
    Links *links = (Links *)context;
    assert(number == 3 && child->type == 1 && child->slot == 1 && child->number == 11);
    links->calls[links->count++] = 'L';
}
static void drop_child(void *context, const MMChunkEntry *entry)
{
    Links *links = context;
    assert(entry->type == 1 && entry->number == 12 && !entry->parent_count);
    links->calls[links->count++] = 'D';
}
static void replacement(void)
{
    static const char *orders[] = {"WAL", "WD", "WAD", ""};
    const MMChunkChild child = {1, 11, 1};
    const unsigned char data = 99;
    MMMovieArchiveEditor editor = {0};
    Links links;
    MMChunkAccess index;
    MMChunkEntry entry;
    MMU32 row, number;
    int fail;
    editor.context = &links;
    editor.add = add_child;
    editor.edit = fixture_chunk_edit(&links.index);
    for (fail = 0; fail < 4; ++fail)
    {
        memset(&links, 0, sizeof(links));
        links.fail = fail;
        fixture_chunk_add(&links.index, 1, 11);
        fixture_chunk_add(&links.index, 2, 3);
        fixture_chunk_add(&links.index, 2, 4);
        assert(mm_chunk_adopt(&editor.edit, 2, 3, &child, 1) == MM_CHUNK_OK);
        assert(mm_chunk_adopt(&editor.edit, 2, 4, &child, 1) == MM_CHUNK_OK);
        links.index.observer = &links;
        links.index.before_insert = adopt_child;
        links.index.before_unlink = remove_child;
        links.index.before_delete = drop_child;
        assert(mm_movie_archive_replace_child(&editor, 2, 3, &child, 1, &data, 1) == !fail);
        assert((size_t)links.count == strlen(orders[fail]) && !memcmp(links.calls, orders[fail], links.count));
        index = fixture_chunk_access(&links.index);
        assert(mm_chunk_link_number(&index, 2, 3, 1, 1, &number) == MM_CHUNK_OK &&
               number == (fail ? 11 : 12));
        assert(mm_chunk_link_number(&index, 2, 4, 1, 1, &number) == MM_CHUNK_OK && number == 11);
        assert(mm_chunk_find(&index, 1, 11, &row) == MM_CHUNK_OK &&
               mm_chunk_at(&index, row, &entry) == MM_CHUNK_OK && entry.parent_count == (fail ? 2U : 1U));
        assert(index.count == (fail ? 3U : 4U));
    }
}

#define MOVIE_TYPE 0x4d564945UL
#define SOURCE_TYPE 0x47535420UL
typedef struct SourceEdit
{
    MMMemoryStream input;
    Output output;
    ChunkIndexFixture index;
    MMMovieSessionGraph graph;
    int has_table, fail_link, step, portable, fail_write, discards, reject_read;
} SourceEdit;

static void source_access(void *context, MMChunkAccess *out)
{
    SourceEdit *edit = context;
    *out = fixture_chunk_access(&edit->index);
}

static int source_payload(void *context, const MMChunkEntry *entry, MMReadReceiver receive, void *out)
{
    SourceEdit *edit = context;
    assert(entry->type == SOURCE_TYPE && (entry->number == 7 || (edit->portable && entry->number == 8)) &&
           edit->has_table && edit->step == 0);
    assert((entry->flags & MM_CHUNK_PACKED) == (entry->number == 7 ? MM_CHUNK_PACKED : 0));
    return edit->reject_read ? MM_MOVIE_BAD_FILE : receive(out, &edit->input.stream);
}
static int source_write(void *context, MMU32 offset, const void *bytes, size_t count)
{
    SourceEdit *edit = (SourceEdit *)context;
    assert(edit->step == 1 && offset <= edit->output.length && count <= edit->output.length - offset);
    if (edit->fail_write) return 0;
    memcpy(edit->output.data + offset, bytes, count);
    return 1;
}
static int source_add(void *context, MMU32 type, MMU32 count, MMU32 *number, MMStorageWriter *writer)
{
    SourceEdit *edit = (SourceEdit *)context;
    assert(type == SOURCE_TYPE && edit->step == 0 && count <= sizeof(edit->output.data));
    edit->step = 1;
    edit->output.length = count;
    *number = 8;
    fixture_chunk_add(&edit->index, type, *number);
    writer->context = edit;
    writer->length = count;
    writer->write_at = source_write;
    return 1;
}
static int insert_source(void *context, MMU32 parent, const MMChunkChild *child)
{
    SourceEdit *edit = (SourceEdit *)context;
    assert(parent == 2 && child->type == SOURCE_TYPE && child->number == 8 && child->slot == 1);
    assert(edit->step == (edit->has_table && !edit->portable ? 2 : 1));
    edit->step = 3;
    return !edit->fail_link;
}
static void unlink_source(void *context, MMU32 parent, const MMChunkChild *child)
{
    SourceEdit *edit = (SourceEdit *)context;
    assert(parent == 2 && child->type == SOURCE_TYPE && child->number == 7 && child->slot == 1);
    assert(edit->step == (edit->portable ? 3 : 1) && edit->has_table);
    edit->step = edit->portable ? 4 : 2;
}

static void erase_source(void *context, const MMChunkEntry *entry)
{
    SourceEdit *edit = (SourceEdit *)context;
    assert(entry->type == SOURCE_TYPE && !entry->parent_count);
    if (entry->number == 8)
    {
        assert(edit->portable);
        ++edit->discards;
    }
    else
        assert(entry->number == 7 && edit->step == (edit->portable ? 4 : 2));
}

static void prepare_source(SourceEdit *source)
{
    const MMChunkChild previous = {SOURCE_TYPE, 7, 1};
    const MMChunkEdit edit = fixture_chunk_edit(&source->index);
    memset(&source->index, 0, sizeof(source->index));
    fixture_chunk_add(&source->index, MOVIE_TYPE, 2);
    if (source->has_table)
    {
        fixture_chunk_add(&source->index, previous.type, previous.number);
        assert(mm_chunk_set_flag(&edit, previous.type, previous.number, MM_CHUNK_PACKED, 1) == MM_CHUNK_OK);
        assert(mm_chunk_adopt(&edit, MOVIE_TYPE, 2, &previous, 1) == MM_CHUNK_OK);
    }
    source->index.observer = source;
    source->index.before_insert = insert_source;
    source->index.before_unlink = unlink_source;
    source->index.before_delete = erase_source;
    source->step = 0;
}

static MMMovieArchiveEditor source_editor(SourceEdit *source)
{
    MMMovieArchiveEditor editor = {0};
    editor.context = source;
    editor.text_unit = 1;
    editor.system = MM_TEXT_WINDOWS;
    editor.add = source_add;
    editor.edit = fixture_chunk_edit(&source->index);
    source->graph.context = source;
    source->graph.access = source_access;
    source->graph.payload = source_payload;
    editor.graph = &source->graph;
    return editor;
}

static void source_row(const MMMovieSourceTable *table, MMU32 index, MMI32 id, const char *expected)
{
    MMMovieSourceName row;
    char name[MM_MOVIE_SOURCE_NAME_BYTES];
    assert(mm_movie_source_table_at(table, index, &row) == MM_MOVIE_OK && row.id == id);
    assert(mm_movie_source_name_utf8(&row, name) == MM_MOVIE_OK && !strcmp(name, expected));
}

static void register_source(void)
{
    SourceEdit edit = {0};
    const MMMovieArchiveEditor editor = source_editor(&edit);
    MMMemoryStream saved;
    MMMovieSourceTable table;
    MMCollectionHeader header = {0};
    static const char names[] = "\0043DMM\006ignore\0073DMOVIE";
    unsigned char input[20 + sizeof(names) - 1 + 24] = {0};
    unsigned char *rows;
    MMI32 id;
    prepare_source(&edit);
    assert(mm_movie_archive_register_source(&editor, NULL, 2, 1, "3dmm", &id) == MM_MOVIE_SOURCE_EDIT_OK);
    assert(id == 1 && edit.step == 3 && mm_memory_stream_init(&saved, edit.output.data, edit.output.length));
    assert(mm_movie_source_table_open(&saved.stream, sizeof(edit.output.data), &table) == MM_MOVIE_OK);
    assert(table.count == 1);
    source_row(&table, 0, 1, "3D Movie Maker/3DMOVIE");
    prepare_source(&edit);
    assert(mm_movie_archive_register_source(&editor, NULL, 2, 2, "Doraemon Character Kit", &id) ==
           MM_MOVIE_SOURCE_EDIT_OK);
    assert(id == 3 && mm_memory_stream_init(&saved, edit.output.data, edit.output.length));
    assert(mm_movie_source_table_open(&saved.stream, sizeof(edit.output.data), &table) == MM_MOVIE_OK);
    assert(table.count == 2);
    source_row(&table, 0, 2, "3D Movie Maker/3DMOVIE");
    source_row(&table, 1, 3, "Doraemon Character Kit");

    header.kind = MM_COLLECTION_STRINGS;
    header.width = 8;
    header.count = 3;
    header.bytes = sizeof(names) - 1;
    header.free_count = -1;
    header.system = MM_TEXT_MAC;
    header.big_endian = 1;
    assert(mm_collection_header_write(&header, input, sizeof(input)) == MM_STORAGE_OK);
    memcpy(input + 20, names, sizeof(names) - 1);
    rows = input + 20 + sizeof(names) - 1;
    word(rows + 4, 17, 1);
    word(rows + 8, 5, 1);
    word(rows + 12, (MMU32)-4, 1);
    word(rows + 16, 12, 1);
    word(rows + 20, 11, 1);
    assert(mm_memory_stream_init(&edit.input, input, sizeof(input)));
    edit.has_table = 1;
    prepare_source(&edit);
    edit.reject_read = 1;
    id = 123;
    assert(mm_movie_archive_register_source(&editor, NULL, 2, 2, NULL, &id) == MM_MOVIE_SOURCE_EDIT_READ);
    assert(id == 123 && edit.step == 0);
    edit.reject_read = 0;
    edit.input.stream.length = 5;
    assert(mm_movie_archive_register_source(&editor, NULL, 2, 2, NULL, &id) == MM_MOVIE_SOURCE_EDIT_INVALID);
    assert(id == 123 && edit.step == 0);
    edit.input.stream.length = sizeof(input);
    assert(mm_movie_archive_register_source(&editor, NULL, 2, 2, NULL, &id) == MM_MOVIE_SOURCE_EDIT_OK);
    assert(id == 11 && edit.step == 3 && mm_memory_stream_init(&saved, edit.output.data, edit.output.length));
    assert(mm_movie_source_table_open(&saved.stream, sizeof(edit.output.data), &table) == MM_MOVIE_OK);
    assert(table.count == 3 && !table.big_endian && table.encoding == MM_TEXT_WINDOWS);
    source_row(&table, 0, 17, "3DMM");
    source_row(&table, 1, -4, "ignore");
    source_row(&table, 2, 11, "3DMOVIE");
    prepare_source(&edit);
    assert(mm_movie_archive_register_source(&editor, NULL, 2, 2, "new", &id) == MM_MOVIE_SOURCE_EDIT_OK);
    assert(id == 18 && edit.step == 3);
    prepare_source(&edit);
    edit.fail_link = 1;
    id = 123;
    assert(mm_movie_archive_register_source(&editor, NULL, 2, 2, "new", &id) == MM_MOVIE_SOURCE_EDIT_LINK);
    assert(id == 123 && edit.step == 3);
    prepare_source(&edit);
    word(rows + 4, 0x7fffffffUL, 1);
    assert(mm_movie_archive_register_source(&editor, NULL, 2, 2, "new", &id) == MM_MOVIE_SOURCE_EDIT_IDS);
    assert(id == 123 && edit.step == 0);
}

static void map_sources(void)
{
    MMMovieArchiveSource sources[] = {{9, "3DMM", 0, 0}, {4, "Doraemon Character Kit", 0, 0},
                                     {9, "other", 0, 0}};
    MMMovieArchiveSourceMap map = {NULL, NULL, NULL, 3, 2, 1, 0};
    SourceEdit edit = {0};
    const MMMovieArchiveEditor editor = source_editor(&edit);
    MMI32 id = 123;
    prepare_source(&edit);
    map.destination = &editor;
    map.sources = sources;
    mm_movie_archive_prepare_source_map(&map);
    assert(!mm_movie_archive_map_source(&map, 5, &id));
    assert(map.result == MM_MOVIE_SOURCE_EDIT_UNKNOWN && id == 123 && edit.step == 0);
    assert(mm_movie_archive_map_source(&map, 9, &id));
    assert(map.result == MM_MOVIE_SOURCE_EDIT_OK && id == 1 && edit.step == 3);
    assert(mm_movie_archive_map_source(&map, 9, &id) && id == 1 && edit.step == 3);
    prepare_source(&edit);
    edit.fail_link = 1;
    assert(!mm_movie_archive_map_source(&map, 4, &id));
    assert(map.result == MM_MOVIE_SOURCE_EDIT_LINK && id == 1 && edit.step == 3);
    edit.fail_link = 0;
    prepare_source(&edit);
    assert(mm_movie_archive_map_source(&map, 4, &id) && id == 3 && edit.step == 3);
}

static void publish_portable_source(void)
{
    SourceEdit edit = {0};
    Output old;
    MMMovieSourceTable table;
    MMMemoryStream output;
    const MMMovieArchiveEditor editor = source_editor(&edit);
    MMChunkAccess index;
    MMU32 number;
    MMI32 id;
    prepare_source(&edit);
    assert(mm_movie_archive_register_source(&editor, NULL, 2, 1, NULL, &id) == MM_MOVIE_SOURCE_EDIT_OK);
    old = edit.output;
    assert(mm_memory_stream_init(&edit.input, old.data, old.length));
    edit.has_table = edit.portable = 1;
    prepare_source(&edit);
    edit.reject_read = 1;
    assert(mm_movie_archive_require_portable_source(&editor) == MM_PORTABLE_SOURCE_READ_FAILED && edit.step == 0);
    edit.reject_read = 0;
    edit.input.stream.length = 5;
    assert(mm_movie_archive_require_portable_source(&editor) == MM_PORTABLE_SOURCE_INVALID && edit.step == 0);
    edit.input.stream.length = old.length;
    edit.fail_write = 1;
    assert(mm_movie_archive_require_portable_source(&editor) == MM_PORTABLE_SOURCE_WRITE_FAILED &&
           edit.step == 1 && edit.discards == 1);
    edit.step = edit.fail_write = 0;
    edit.fail_link = 1;
    assert(mm_movie_archive_require_portable_source(&editor) == MM_PORTABLE_SOURCE_WRITE_FAILED &&
           edit.step == 3 && edit.discards == 2);
    index = fixture_chunk_access(&edit.index);
    assert(index.count == 2 && mm_chunk_link_number(&index, MOVIE_TYPE, 2, 1, SOURCE_TYPE, &number) == MM_CHUNK_OK &&
           number == 7);
    edit.step = edit.fail_link = 0;
    assert(mm_movie_archive_require_portable_source(&editor) == MM_PORTABLE_SOURCE_OK &&
           edit.step == 4 && edit.discards == 2);
    index = fixture_chunk_access(&edit.index);
    assert(index.count == 2 && mm_chunk_link_number(&index, MOVIE_TYPE, 2, 1, SOURCE_TYPE, &number) == MM_CHUNK_OK &&
           number == 8);
    assert(mm_memory_stream_init(&output, edit.output.data, edit.output.length));
    assert(mm_movie_source_table_open(&output.stream, output.stream.length, &table) == MM_MOVIE_OK && table.count == 2);
    source_row(&table, 0, 1, "3D Movie Maker/3DMOVIE");
    source_row(&table, 1, MM_PORTABLE_SOURCE_ID, "Virtual3dmm/v3dmm");
    edit.input = output;
    edit.step = 0;
    assert(mm_movie_archive_require_portable_source(&editor) == MM_PORTABLE_SOURCE_OK && edit.step == 0);
}

typedef struct GeneratedFile
{
    int identity, references;
} GeneratedFile;

typedef struct GeneratedMount
{
    const MMVfs *vfs;
    char calls[32];
    size_t count;
    int reject_dependency, already_mounted;
    unsigned mounted_members;
} GeneratedMount;

static void generated_step(GeneratedMount *mount, char step)
{
    assert(mount->count < sizeof(mount->calls) - 1);
    mount->calls[mount->count++] = step;
    mount->calls[mount->count] = 0;
}
static int same_generated_file(const void *a, const void *b)
{
    return ((const GeneratedFile *)a)->identity == ((const GeneratedFile *)b)->identity;
}
static void retain_generated(void *file) { ++((GeneratedFile *)file)->references; }
static void release_generated(void *file) { --((GeneratedFile *)file)->references; }
static int mount_generated_file(void *context, MMI32 source, const void *file, int *added)
{
    GeneratedMount *mount = context;
    assert(source == 40 && ((const GeneratedFile *)file)->identity == 1);
    generated_step(mount, 'F');
    *added = !mount->already_mounted;
    return 1;
}
static int prepare_generated_source(void *context, const char *name, const MMVfs **vfs)
{
    GeneratedMount *mount = context;
    assert(!strcmp(name, "Doraemon Character Kit") || !strcmp(name, "Nickelodeon"));
    generated_step(mount, *name);
    *vfs = mount->vfs;
    return 1;
}
static int mount_generated_member(void *context, MMI32 source, const char *path, int *added)
{
    GeneratedMount *mount = context;
    const unsigned bit = source == 39 ? 1 : 2;
    assert((source == 39 && !strcmp(path, "d")) || (source == 38 && !strcmp(path, "n")));
    generated_step(mount, *path);
    if (mount->reject_dependency)
        return 0;
    *added = !(mount->mounted_members & bit);
    mount->mounted_members |= bit;
    return 1;
}
static void generated_changed(void *context) { generated_step(context, 'C'); }

static void generated_sources(void)
{
    MMMovieSourceIds ids;
    MMMovieGeneratedSources dependencies;
    const MMVfsMount archives[] = {{"PACK.3CN", "d"}, {"IMAGE.3th", "thumb"}, {"PACK.3cn", "n"}};
    GeneratedFile primary = {1, 1}, same = {1, 1}, other = {2, 1};
    GeneratedMount mount = {0};
    const MMMovieGeneratedMount host = {NULL, same_generated_file, retain_generated, mount_generated_file,
        prepare_generated_source, mount_generated_member, generated_changed};
    MMMovieGeneratedMount services = host;
    MMVfs *vfs = mm_vfs_create(NULL);
    MMI32 source, id;
    void *saved;
    assert(vfs && mm_movie_source_ids_init(&ids, NULL) && mm_movie_generated_sources_init(&dependencies, NULL));
    assert(mm_vfs_mount(vfs, "Doraemon", archives, 2, 0) == MM_VFS_OK);
    assert(mm_vfs_mount(vfs, "N3DMMExp", archives + 2, 1, 0) == MM_VFS_OK);
    mm_movie_source_ids_limit(&ids, 40);
    assert(mm_movie_source_ids_take(&ids, 9, &source) && source == 40);
    assert(mm_movie_source_ids_add(&ids, 7, NULL) == MM_MOVIE_SOURCE_ID_ADDED);
    assert(mm_movie_generated_source_assign(&dependencies, &ids, 9, "Localized/3DMovie", &id) == 1 && id == 9);
    assert(!dependencies.count && ids.next == 39);
    assert(mm_movie_generated_source_assign(&dependencies, &ids, 9, "Doraemon Character Kit", &id) == 1 && id == 39);
    assert(mm_movie_generated_source_assign(&dependencies, &ids, 9, "doraemon", &id) == 1 && id == 39);
    assert(mm_movie_generated_source_assign(&dependencies, &ids, 9, "Nickelodeon", &id) == 1 && id == 38);
    assert(dependencies.count == 2);
    assert(mm_movie_generated_source_assign(&dependencies, &ids, 9, "/", &id) == 0 && id == 38 && ids.next == 37);

    services.context = &mount;
    mount.vfs = vfs;
    mount.reject_dependency = 1;
    assert(mm_movie_content_mount_generated(&ids, 7, &primary, &dependencies, &services) == MM_MOVIE_MOUNT_COLLISION);
    assert(!mount.count && primary.references == 1);
    assert(mm_movie_content_mount_generated(&ids, source, &primary, &dependencies, &services) == MM_MOVIE_MOUNT_FAILED);
    assert(!strcmp(mount.calls, "FDd") && primary.references == 2);
    assert(mm_movie_source_ids_find(&ids, source, &saved) && saved == &primary);
    assert(mm_movie_content_mount_generated(&ids, source, &other, &dependencies, &services) == MM_MOVIE_MOUNT_COLLISION);
    assert(!strcmp(mount.calls, "FDd") && other.references == 1);

    mount.count = 0;
    mount.reject_dependency = 0;
    mount.already_mounted = 1;
    assert(mm_movie_content_mount_generated(&ids, source, &same, &dependencies, &services) == MM_MOVIE_MOUNT_OK);
    assert(!strcmp(mount.calls, "FDdNnC") && same.references == 1 && primary.references == 2);
    mount.count = 0;
    assert(mm_movie_content_mount_generated(&ids, source, &primary, &dependencies, &services) == MM_MOVIE_MOUNT_OK);
    assert(!strcmp(mount.calls, "FDdNn") && primary.references == 2);
    mm_movie_source_ids_clear(&ids, release_generated);
    assert(primary.references == 1 && same.references == 1 && other.references == 1);
    mm_movie_generated_sources_clear(&dependencies);
    mm_vfs_destroy(vfs);
}

typedef struct PackageChoice
{
    const char *id, *name, *path;
    int released;
} PackageChoice;

typedef struct PackageCatalog
{
    PackageChoice *entries;
    size_t count;
} PackageCatalog;

typedef struct PackageDocument
{
    int released, saved, allow_save;
} PackageDocument;

static unsigned package_invalidations, package_refreshes;
static const MMMovieSaveState *package_save_observer;

static MMMoviePackageEntry package_row(PackageChoice *choice)
{
    MMMoviePackageEntry row;
    row.id = choice->id;
    row.name = choice->name;
    row.installation = choice;
    return row;
}

static int package_size(void *context, const char *path, MMVfsPosition *size)
{
    if (context)
        ++*(unsigned *)context;
    size->low = 1;
    size->high = 0;
    return strcmp(path, "missing");
}

static int package_members(void *context, const MMMoviePackageEntry *entry, MMVfsVisit *visit, void *receiver)
{
    const PackageChoice *choice = entry->installation;
    MMVfsMount row;
    (void)context;
    row.name = "prop.3cn";
    row.location = choice->path;
    return visit(receiver, &row) ? MM_VFS_OK : MM_VFS_IO;
}

static int package_resolve(void *context, const char *id, MMMoviePackageEntry *out)
{
    PackageCatalog *catalog = context;
    size_t i;
    for (i = 0; i < catalog->count; ++i)
        if (!strcmp(catalog->entries[i].id, id))
        {
            *out = package_row(catalog->entries + i);
            return 1;
        }
    return 0;
}

static void package_release_choice(void *selection) { ++((PackageChoice *)selection)->released; }
static void package_release_document(void *document) { ++((PackageDocument *)document)->released; }
static MMMovieWorkingArchive package_archive(PackageDocument *document)
{
    MMMovieWorkingArchive archive = {"working.3mm", NULL, package_release_document};
    archive.owner = document;
    return archive;
}

static void package_invalidate(void)
{
    if (package_save_observer)
        assert(!package_save_observer->autosaveDirty && package_invalidations == package_refreshes + 3);
    ++package_invalidations;
}

static void package_refresh_browser(void)
{
    assert(package_save_observer && package_save_observer->autosaveDirty);
    assert(package_invalidations == package_refreshes + 4);
    ++package_refreshes;
}

static MMMoviePublishResult package_publish(const char *working, const char *destination,
    const MMVmmDependencyList *dependencies, const MMVmmRetainedDependency *replacement,
    const struct MMVmmWriteHooks *hooks, MMVmmResult *written)
{
    assert(!strcmp(working, "working.3mm") && !replacement && !hooks);
    assert(mm_vmm_dependency_list_count(dependencies) == 3 &&
           !strcmp(mm_vmm_dependency_list_at(dependencies, 0)->name, "3dmm") &&
           !strcmp(mm_vmm_dependency_list_at(dependencies, 1)->name, "Doraemon") &&
           !strcmp(mm_vmm_dependency_list_at(dependencies, 2)->name, "Nickelodeon"));
    *written = MM_VMM_OK;
    return !strcmp(destination, "allowed.vmm") ? MM_MOVIE_PUBLISH_OK : MM_MOVIE_PUBLISH_REPLACE_FAILED;
}

static int package_save(void *working, void *destination, MMMoviePackageWrite *write, void *context)
{
    PackageDocument *document = working;
    MMMoviePackageSaveFiles files = {"working.3mm", "rejected.vmm", NULL, NULL, NULL, NULL, NULL, package_publish};
    MMMoviePackageSaveResult result;
    int ok;
    assert(working && destination);
    ++document->saved;
    if (document->allow_save)
        files.destination = "allowed.vmm";
    ok = write(context, &files, &result);
    assert(result.plan == MM_VMM_DEPENDENCIES_OK && result.archive == MM_VMM_OK && result.write == MM_VMM_OK);
    assert(result.publish == (document->allow_save ? MM_MOVIE_PUBLISH_OK : MM_MOVIE_PUBLISH_REPLACE_FAILED));
    return ok;
}

static MMMoviePackageSelection *package_selection(PackageChoice *choice)
{
    MMMoviePackageSelection *selection = mm_movie_package_selection_create(package_release_choice);
    const MMMoviePackageEntry row = package_row(choice);
    assert(selection && mm_movie_package_selection_append(selection, &row));
    return selection;
}

static void package_activation(void)
{
    static const MMMoviePackageHost host = {
        {package_members, package_size, 1},
        package_save, package_invalidate, package_refresh_browser};
    MMVfs *vfs = mm_vfs_create(NULL);
    MMMoviePackageState *state = mm_movie_package_state_create(vfs, &host);
    MMMovieContainer candidate = {0}, stale = {0}, newer = {0};
    MMMovieSaveState save = {0};
    MMMovieContainer *current = &save.container;
    PackageChoice defaults = {"stock", "Default", "default", 0}, first = {"a", "First", "first", 0};
    PackageChoice missing = {"missing", "Missing", "missing", 0};
    PackageChoice same = {"stock", "Renamed", "other", 0};
    PackageChoice obsolete = {"obsolete", "Obsolete", "obsolete", 0}, last = {"last", "Last", "last", 0};
    PackageChoice available[] = {
        {"stock", "Default", "default", 0}, {"missing", "Missing", "missing", 0},
        {"b", "Second", "second", 0}, {"a", "First", "first", 0}};
    PackageCatalog available_catalog = {0};
    MMMoviePackageCatalog catalog = {NULL, NULL, package_resolve, package_release_choice};
    unsigned measurements = 0, before;
    MMMoviePackageSelection *failed_selection = package_selection(&missing);
    MMMoviePackageSelection *next;
    MMVmmDependencyList *libraries = mm_vmm_dependency_list_create(NULL);
    const MMMoviePackageSelection *saved;
    const char *ids[2];
    PackageDocument failed = {0}, rejected = {0}, edited = {0}, old = {0}, latest = {0};
    MMMovieWorkingArchive archive = package_archive(&failed);
    MMVfsMount other = {"stock.3cn", "stock"};
    int mount_error = MM_VFS_OK;
    assert(vfs && state && libraries);
    assert(mm_vmm_dependency_list_add_library(libraries, "Doraemon"));
    assert(mm_vmm_dependency_list_add_library(libraries, "Nickelodeon"));
    available_catalog.entries = available;
    available_catalog.count = sizeof(available) / sizeof(*available);
    catalog.context = &available_catalog;
    package_invalidations = 0;
    package_refreshes = 0;
    assert(!mm_movie_package_selection(&save));
    assert(mm_movie_package_apply(&save, &catalog, NULL, 0, &measurements, NULL) == MM_MOVIE_PACKAGE_NO_DOCUMENT);
    assert(!mm_movie_save_dirty(&save) && !package_refreshes);
    assert(mm_movie_package_defaults(state, package_selection(&defaults), &measurements, &mount_error) == MM_MOVIE_PACKAGE_CHANGED);
    assert(mount_error == MM_VFS_OK);
    assert(mm_movie_package_defaults(state, failed_selection, &measurements, &mount_error) == MM_MOVIE_PACKAGE_MOUNT_FAILED);
    assert(mount_error == MM_VFS_IO && mm_movie_package_active_count(state) == 1 && !missing.released);
    mount_error = MM_VFS_OK;
    assert(mm_movie_package_open(state, &archive, 1, &failed_selection, &libraries, &measurements, &candidate,
                                 &mount_error) == MM_MOVIE_PACKAGE_MOUNT_FAILED);
    assert(mount_error == MM_VFS_IO && !candidate.document && !candidate.services && !missing.released && !failed.released);
    assert(archive.owner == &failed && archive.path && archive.release == package_release_document);
    assert(failed_selection && libraries && mm_vmm_dependency_list_count(libraries) == 2);
    mm_movie_working_archive_close(&archive);
    assert(failed.released == 1 && !archive.owner && !archive.path && !archive.release);
    mm_movie_package_selection_close(failed_selection);
    assert(missing.released == 1);
    assert(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "prop.3cn"), "default") && package_invalidations == 1);

    archive = package_archive(&rejected);
    next = package_selection(&first);
    assert(mm_movie_package_open(state, &archive, 1, &next, NULL, &measurements, &candidate, NULL) ==
           MM_MOVIE_PACKAGE_CHANGED);
    assert(!next && !archive.owner && !archive.path && !archive.release && !rejected.released);
    assert(candidate.services->bundled(candidate.document) &&
           !strcmp(mm_vfs_resolve(vfs, "Virtual3DMM", "prop.3cn"), "first"));
    assert(mm_vfs_mount(vfs, "retail", &other, 1, 1) == MM_VFS_OK);
    candidate.services->release(candidate.document);
    assert(rejected.released == 1 && first.released == 1 && package_invalidations == 3);
    assert(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "prop.3cn"), "default"));
    assert(!strcmp(mm_vfs_resolve(vfs, "retail", "stock.3cn"), "stock"));

    archive = package_archive(&edited);
    next = package_selection(&same);
    assert(mm_movie_package_open(state, &archive, 0, &next, &libraries, &measurements, current, NULL) ==
           MM_MOVIE_PACKAGE_UNCHANGED);
    assert(!next && !libraries && !archive.owner && !archive.path && !archive.release && !edited.released);
    assert(!current->services->bundled(current->document) && !current->services->commit(current->document));
    saved = mm_movie_package_selection(&save);
    package_save_observer = &save;
    ids[0] = "stock";
    before = measurements;
    assert(mm_movie_package_apply(&save, &catalog, ids, 1, &measurements, NULL) == MM_MOVIE_PACKAGE_UNCHANGED);
    assert(measurements == before);
    assert(!defaults.released && available[0].released == 1 && mm_movie_package_selection(&save) == saved);
    assert(!mm_movie_save_dirty(&save) && !package_refreshes);
    ids[0] = "missing";
    mount_error = MM_VFS_OK;
    assert(mm_movie_package_apply(&save, &catalog, ids, 1, &measurements, &mount_error) == MM_MOVIE_PACKAGE_MOUNT_FAILED);
    assert(mount_error == MM_VFS_IO && measurements == before + 1);
    assert(available[1].released == 1 && mm_movie_package_selection(&save) == saved);
    ids[0] = "a";
    ids[1] = "A";
    assert(mm_movie_package_apply(&save, &catalog, ids, 2, &measurements, NULL) == MM_MOVIE_PACKAGE_INVALID_ID);
    ids[1] = "a";
    assert(mm_movie_package_apply(&save, &catalog, ids, 2, &measurements, NULL) == MM_MOVIE_PACKAGE_INVALID_ID);
    assert(available[3].released == 2 && mm_movie_package_selection(&save) == saved);
    assert(!mm_movie_save_dirty(&save) && package_invalidations == 3 && !package_refreshes);
    ids[1] = "b";
    assert(mm_movie_package_apply(&save, &catalog, ids, 2, &measurements, NULL) == MM_MOVIE_PACKAGE_CHANGED);
    assert(save.autosaveDirty && !save.documentDirty && package_refreshes == 1);
    assert(current->services->bundled(current->document) && mm_movie_package_active_count(state) == 2);
    assert(defaults.released == 1 && same.released == 1 && !strcmp(mm_vfs_resolve(vfs, "v3dmm", "prop.3cn"), "first"));
    save.autosaveDirty = 0;
    save.documentDirty = 1;
    ids[0] = "b";
    ids[1] = "a";
    assert(mm_movie_package_apply(&save, &catalog, ids, 2, &measurements, NULL) == MM_MOVIE_PACKAGE_CHANGED);
    assert(save.autosaveDirty && save.documentDirty && package_refreshes == 2);
    saved = mm_movie_package_selection(&save);
    assert(!strcmp(mm_movie_package_selection_at(saved, 0)->id, "b") &&
           !strcmp(mm_movie_package_selection_at(saved, 1)->id, "a") &&
           !strcmp(mm_vfs_resolve(vfs, "v3dmm", "prop.3cn"), "second"));
    save.autosaveDirty = 0;
    assert(mm_movie_package_apply(&save, &catalog, NULL, 0, &measurements, NULL) == MM_MOVIE_PACKAGE_CHANGED);
    assert(save.autosaveDirty && save.documentDirty && package_refreshes == 3);
    assert(!current->services->bundled(current->document) && !mm_movie_package_active_count(state));
    assert(available[2].released == 2 && available[3].released == 4);
    package_save_observer = NULL;
    assert(!current->services->package(current->document, &edited, current));
    assert(!current->services->bundled(current->document));
    edited.allow_save = 1;
    assert(current->services->package(current->document, &edited, current));
    assert(current->services->bundled(current->document) && edited.saved == 2);
    current->services->release(current->document);
    assert(edited.released == 1 && !mm_vfs_mounted(vfs, "v3dmm"));

    archive = package_archive(&old);
    next = package_selection(&obsolete);
    assert(mm_movie_package_open(state, &archive, 1, &next, NULL, &measurements, &stale, NULL) ==
           MM_MOVIE_PACKAGE_CHANGED);
    archive = package_archive(&latest);
    next = package_selection(&last);
    assert(mm_movie_package_open(state, &archive, 1, &next, NULL, &measurements, &newer, NULL) ==
           MM_MOVIE_PACKAGE_CHANGED);
    assert(newer.services->commit(newer.document));
    newer.services->release(newer.document);
    stale.services->release(stale.document);
    assert(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "prop.3cn"), "last") && package_invalidations == 8);
    assert(old.released == 1 && latest.released == 1 && obsolete.released == 1 && !last.released);
    mm_movie_package_state_close(state);
    assert(last.released == 1);
    mm_vfs_destroy(vfs);
}

typedef struct PackagePlan
{
    int calls, fail_last, released;
} PackagePlan;

static void release_package_archive(void *archive) { ++*(int *)archive; }

static int retain_package_archive(void *context, const MMMoviePackageEntry *entry, MMVmmDependencyList *dependencies)
{
    PackagePlan *plan = context;
    MMVmmRetainedDependency row = {0};
    assert(plan->calls < 2 && !strcmp(entry->id, plan->calls ? "d" : "a"));
    if (++plan->calls == 2 && plan->fail_last)
        return 0;
    row.name = entry->name;
    row.name_length = strlen(row.name);
    row.archive = &plan->released;
    row.archive_length.low = 1;
    return mm_vmm_dependency_list_append(dependencies, &row);
}

static void package_publication(void)
{
    char first_name[] = "First";
    PackageChoice choices[] = {
        {"a", NULL, "first", 0}, {"b", "fIRST", "duplicate", 0},
        {"c", "doraemon", "shadowed", 0}, {"d", "Last", "last", 0}};
    MMVmmDependencyList *libraries = mm_vmm_dependency_list_create(NULL);
    MMMoviePackageSelection *selection = mm_movie_package_selection_create(package_release_choice);
    MMVmmDependencyList *dependencies = mm_vmm_dependency_list_create(release_package_archive);
    size_t slot;
    PackagePlan plan = {0, 1, 0};
    choices[0].name = first_name;
    assert(selection && libraries && dependencies && mm_vmm_dependency_list_add_library(dependencies, "Before"));
    assert(mm_vmm_dependency_list_add_library(libraries, "3DMM"));
    assert(mm_vmm_dependency_list_add_library_counted(libraries, "Doraemon suffix", sizeof("Doraemon") - 1));
    assert(mm_vmm_dependency_list_add_library(libraries, "doraemon"));
    for (slot = 0; slot < sizeof(choices) / sizeof(*choices); ++slot)
    {
        const MMMoviePackageEntry entry = package_row(choices + slot);
        assert(mm_movie_package_selection_append(selection, &entry));
    }
    first_name[0] = 'x';
    assert(mm_movie_package_save_dependencies(selection, libraries, retain_package_archive, &plan, dependencies) ==
           MM_VMM_DEPENDENCY_IO);
    assert(plan.calls == 2 && plan.released == 1 && mm_vmm_dependency_list_count(dependencies) == 1);
    assert(!strcmp(mm_vmm_dependency_list_at(dependencies, 0)->name, "Before"));
    plan.calls = plan.fail_last = 0;
    assert(mm_movie_package_save_dependencies(selection, libraries, retain_package_archive, &plan, dependencies) ==
           MM_VMM_DEPENDENCIES_OK);
    assert(plan.calls == 2 && mm_vmm_dependency_list_count(dependencies) == 5);
    assert(!strcmp(mm_vmm_dependency_list_at(dependencies, 1)->name, "3dmm") &&
           !strcmp(mm_vmm_dependency_list_at(dependencies, 2)->name, "Doraemon") &&
           !strcmp(mm_vmm_dependency_list_at(dependencies, 3)->name, "First") &&
           !strcmp(mm_vmm_dependency_list_at(dependencies, 4)->name, "Last"));
    mm_vmm_dependency_list_close(dependencies);
    mm_vmm_dependency_list_close(libraries);
    mm_movie_package_selection_close(selection);
    assert(plan.released == 3 && choices[0].released == 1 && choices[1].released == 1 &&
           choices[2].released == 1 && choices[3].released == 1);
}

typedef struct DefaultPackages
{
    PackageChoice *choices;
    PackagePlan plan;
    int fail_resolve, fail_mount, reads, inspections;
} DefaultPackages;

static int default_resolve(void *context, const char *id, MMMoviePackageEntry *entry)
{
    DefaultPackages *defaults = context;
    const size_t slot = !strcmp(id, "a") ? 0 : 2;
    assert(!strcmp(id, defaults->choices[slot].id));
    if (slot == 2 && defaults->fail_resolve)
        return 0;
    *entry = package_row(defaults->choices + slot);
    return 1;
}

static int default_archive(void *context, const MMMoviePackageEntry *entry, MMVmmDependencyList *dependencies)
{
    DefaultPackages *defaults = context;
    return retain_package_archive(&defaults->plan, entry, dependencies);
}

static int default_members(void *context, const MMMoviePackageEntry *entry, MMVfsVisit *visit, void *receiver)
{
    DefaultPackages *defaults = context;
    const PackageChoice *choice = entry->installation;
    MMVfsMount row;
    assert(defaults->plan.calls == 2);
    ++defaults->reads;
    row.name = !strcmp(choice->path, "first") ? "first.3cn" : "last.3cn";
    row.location = choice->path;
    return visit(receiver, &row) ? MM_VFS_OK : MM_VFS_IO;
}

static int default_size(void *context, const char *path, MMVfsPosition *size)
{
    DefaultPackages *defaults = context;
    assert(defaults->plan.calls == 2);
    ++defaults->inspections;
    return !(defaults->fail_mount && !strcmp(path, "last")) && package_size(NULL, path, size);
}

static void package_defaults(void)
{
    PackageChoice available[] = {{"a", "First", "first", 0}, {"b", "Disabled", "off", 0}, {"d", "Last", "last", 0}};
    DefaultPackages defaults = {0};
    MMMoviePackageCatalog catalog = {NULL, NULL, default_resolve, package_release_choice};
    const MMVmmCatalogEntry rows[] = {{"a", "First", "first", 1}, {"b", "Disabled", "off", 0}, {"d", "Last", "last", 1}};
    MMVmmPackageCatalog *installed = mm_vmm_package_catalog_create();
    const MMMoviePackageFiles files = {default_members, default_size, 0};
    MMMoviePackageSelection *selection = NULL;
    MMVmmDependencyList *dependencies = mm_vmm_dependency_list_create(release_package_archive);
    MMVfs *vfs = mm_vfs_create(NULL);
    const MMVfsMount old = {"stock.3cn", "old"};
    size_t slot;
    int mount_error = MM_VFS_OK;
    defaults.choices = available;
    assert(installed);
    for (slot = 0; slot < sizeof(rows) / sizeof(rows[0]); ++slot)
        assert(mm_vmm_package_catalog_append(installed, rows + slot));
    catalog.context = &defaults;
    catalog.entries = installed;
    defaults.fail_resolve = 1;
    assert(mm_movie_package_select_defaults(&catalog, &selection) == MM_MOVIE_PACKAGE_RESOLVE_FAILED);
    assert(!selection && available[0].released == 1 && !available[1].released && !available[2].released);
    defaults.fail_resolve = 0;
    assert(mm_movie_package_select_defaults(&catalog, &selection) == MM_MOVIE_PACKAGE_CHANGED);
    mm_vmm_package_catalog_close(installed);
    assert(mm_movie_package_selection_count(selection) == 2 && dependencies && vfs);
    assert(mm_vmm_dependency_list_add_library(dependencies, "3dmm"));
    assert(mm_vfs_mount(vfs, "v3dmm", &old, 1, 0) == MM_VFS_OK);

    defaults.plan.fail_last = 1;
    assert(mm_movie_package_mount_defaults(vfs, selection, dependencies, &files, default_archive, &defaults, &mount_error) ==
           MM_VMM_DEPENDENCY_IO);
    assert(mount_error == MM_VFS_OK && !defaults.reads && !defaults.inspections && defaults.plan.released == 1 &&
           mm_vmm_dependency_list_count(dependencies) == 1 && mm_vfs_resolve(vfs, "v3dmm", "stock.3cn"));
    defaults.plan.calls = defaults.plan.fail_last = 0;
    defaults.fail_mount = 1;
    assert(mm_movie_package_mount_defaults(vfs, selection, dependencies, &files, default_archive, &defaults, &mount_error) ==
           MM_VMM_DEPENDENCY_IO);
    assert(mount_error == MM_VFS_IO && defaults.reads == 2 && defaults.inspections == 2 && defaults.plan.released == 3 &&
           mm_vmm_dependency_list_count(dependencies) == 1 && mm_vfs_resolve(vfs, "v3dmm", "stock.3cn") &&
           !mm_vfs_resolve(vfs, "v3dmm", "first.3cn"));

    defaults.plan.calls = defaults.fail_mount = 0;
    mount_error = MM_VFS_OK;
    assert(mm_movie_package_mount_defaults(vfs, selection, dependencies, &files, default_archive, &defaults, &mount_error) ==
           MM_VMM_DEPENDENCIES_OK);
    assert(mount_error == MM_VFS_OK && defaults.reads == 4 && defaults.inspections == 4 &&
           mm_vmm_dependency_list_count(dependencies) == 3 && mm_vfs_resolve(vfs, "v3dmm", "first.3cn") &&
           mm_vfs_resolve(vfs, "v3dmm", "last.3cn") && !mm_vfs_resolve(vfs, "v3dmm", "stock.3cn"));
    assert(!strcmp(mm_vmm_dependency_list_at(dependencies, 0)->name, "3dmm") &&
           !strcmp(mm_vmm_dependency_list_at(dependencies, 1)->name, "First") &&
           !strcmp(mm_vmm_dependency_list_at(dependencies, 2)->name, "Last"));
    mm_vmm_dependency_list_close(dependencies);
    mm_movie_package_selection_close(selection);
    mm_vfs_destroy(vfs);
    assert(defaults.plan.released == 5 && available[0].released == 2 && !available[1].released && available[2].released == 1);
}

typedef struct MountedProducts
{
    MMStockProduct rows[3];
    size_t count, reads, fail_index;
    int error;
} MountedProducts;

static int mounted_product_at(void *context, size_t index, MMStockProduct *output)
{
    MountedProducts *products = context;
    ++products->reads;
    if (products->error && index == products->fail_index)
        return products->error;
    if (index >= products->count)
        return 0;
    *output = products->rows[index];
    return 1;
}

static void mounted_archive_lookup(void)
{
    static const MMVfsMount stock[] = {{"Zulu.3CN", "first-path"}, {"Alpha.3cn", "last-path"},
        {"Alpha.3TH", "thumbnail"}};
    static const MMVfsMount older = {"Older.3cn", "older"};
    static const MMVfsMount portable = {"Portable.3cn", "portable"};
    static const unsigned short wide_id[] = {0x0132, '3'};
    static const unsigned short wide_title[] = {'L', 0x012f, 'O', 'L', 'D', 'E', 'R', 0x0100, '/', 'X'};
    static const MMStockProduct wide = {wide_id, wide_title, 2, sizeof(wide_title) / sizeof(*wide_title), 2};
    MountedProducts products = {{{"023", "Older", 3, 5, 1}, {"23", "Localized title/DORAEMON", 2, 24, 1},
        {"23", "Older", 2, 5, 1}}, 3, 0, 0, 0};
    MMVfs *vfs = mm_vfs_create(NULL);
    const char *location = NULL, *before;
    assert(vfs && mm_vfs_mount(vfs, "Doraemon Character Kit", stock, 3, 0) == MM_VFS_OK);
    assert(mm_vfs_mount(vfs, "Older", &older, 1, 0) == MM_VFS_OK);
    assert(mm_vfs_mount(vfs, "Virtual3DMM", &portable, 1, 0) == MM_VFS_OK);
    assert(mm_movie_content_find_archive(vfs, 6, NULL, -1, mounted_product_at, &products, &location) == 1 &&
        !products.reads && !location);
    assert(mm_movie_content_find_archive(vfs, 6, ".3cn", 0, mounted_product_at, &products, &location) == 1 &&
        !products.reads && !strcmp(location, "portable"));
    assert(mm_movie_content_find_archive(vfs, 23, ".3cn", 0, mounted_product_at, &products, &location) == 1 &&
        products.reads == 2 && !strcmp(location, "last-path"));
    assert(mm_movie_content_find_archive(vfs, 23, ".3CN", 1, mounted_product_at, &products, &location) == 1 &&
        !strcmp(location, "first-path"));
    assert(mm_movie_content_find_archive(vfs, 23, ".3th", 0, mounted_product_at, &products, &location) == 1 &&
        !strcmp(location, "thumbnail"));
    before = location;
    assert(!mm_movie_content_find_archive(vfs, 23, ".3th", 1, mounted_product_at, &products, &location) &&
        location == before);
    products.rows[1] = wide;
    assert(mm_movie_content_find_archive(vfs, 23, ".3cn", 0, mounted_product_at, &products, &location) == 1 &&
        !strcmp(location, "older"));
    before = location;
    products.rows[1].title = wide_title + 8;
    products.rows[1].title_length = 2;
    assert(!mm_movie_content_find_archive(vfs, 23, ".3cn", 0, mounted_product_at, &products, &location) &&
        location == before);
    products.error = -1;
    assert(mm_movie_content_find_archive(vfs, 23, ".3cn", 0, mounted_product_at, &products, &location) == -1 &&
        location == before);
    mm_vfs_destroy(vfs);
}

static void mounted_stock_libraries(void)
{
    static const MMI32 sources[] = {23, 23, (-2147483647L - 1L)};
    static const unsigned short wide_id[] = {0x012d, '2', '1', '4', '7', '4', '8', '3', '6', '4', '8'};
    static const MMStockProduct wide = {wide_id, NULL, sizeof(wide_id) / sizeof(*wide_id), 0, 2};
    MountedProducts products = {{{"-02147483648", NULL, 12, 0, 1}, {"23", NULL, 2, 0, 1}, {"23", NULL, 2, 0, 1}},
        3, 0, 0, 0};
    MMVmmStockLibraries stock = 0, before;
    assert(mm_movie_content_stock_libraries(sources, mounted_product_at, &products, &stock) == 1 && products.reads == 4);
    assert(mm_vmm_stock_library_available(stock, MM_VMM_NICKELODEON));
    assert(mm_vmm_stock_library_available(stock, MM_VMM_DORAEMON));
    assert(!mm_vmm_stock_library_available(stock, MM_VMM_EXPANSION_PACK));
    before = stock;
    products.rows[0] = wide;
    products.fail_index = 2;
    products.error = -7;
    assert(mm_movie_content_stock_libraries(sources, mounted_product_at, &products, &stock) == -7 && stock == before);
    products.error = 0;
    assert(mm_movie_content_stock_libraries(sources, mounted_product_at, &products, &stock) == 1 &&
        (stock & before) == before && mm_vmm_stock_library_available(stock, MM_VMM_EXPANSION_PACK));
    products.count = 0;
    assert(mm_movie_content_stock_libraries(sources, mounted_product_at, &products, &stock) == 1 && !stock);
}

int main(void)
{
    start_events(0);
    start_events(1);
    sources(0, MM_TEXT_WINDOWS);
    sources(1, MM_TEXT_UTF16_BE);
    replacement();
    register_source();
    map_sources();
    publish_portable_source();
    generated_sources();
    package_activation();
    package_publication();
    package_defaults();
    mounted_archive_lookup();
    mounted_stock_libraries();
    puts("Portable movie source and background wire edits and link replacement passed.");
    return 0;
}
