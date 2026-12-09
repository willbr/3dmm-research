/* Chunky archive assembly converted from Kauai chcm.cpp by ShonK.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/chunky_assembly.h"
#include "mm/chunky_collection.h"
#include "mm/codec.h"
#include "mm/file_owner.h"
#include "mm/sound_payload.h"
#include "mm/studio_resource.h"
#include "mm/string_wire.h"
#include "chunky_diagnostics.h"
#include <string.h>

typedef struct Subfile
{
    const MMChunkOwnerRead *parent;
    MMChunkArchive *archive;
    MMChunkRecordKey key;
    int pack;
} Subfile;

typedef struct Assembly
{
    const MMChunkySource *source;
    const MMChunkyAssemblyHost *host;
    const MMChunkyDiagnosticSource *diagnostics;
    int standalone;
    MMI32 pack_format;
    MMCodecIssue codec_issue;
    const MMChunkOwnerRead *current;
    MMPieceTable payload;
    MMCollectionStorage subfile_storage, loner_storage;
    MMArray subfiles, loners;
} Assembly;

static void report(const Assembly *a, int error)
{
    a->source->report(a->source->context, error);
}

static void report_detail(const Assembly *a, int error, const char *detail)
{
    if (a->diagnostics)
        mm_chunky_diagnostic_report(a->diagnostics, error, detail, NULL);
    else
        a->host->error_detail(a->host->context, error, detail);
}

static MMU32 error_count(const MMChunkyAssemblyHost *host, const MMChunkyDiagnosticSource *diagnostics)
{
    return diagnostics ? *diagnostics->sink->error_count : host->error_count(host->context);
}

static int failed(const Assembly *a)
{
    return error_count(a->host, a->diagnostics) != 0;
}

static int next(const Assembly *a, MMChunkySourceToken *token, int mode)
{
    return a->source->next(a->source->context, token, mode);
}

static void skip_end(const Assembly *a)
{
    MMChunkySourceToken token;
    while (next(a, &token, MM_CHUNKY_READ_CLEAN) && token.kind != ttEndChunk)
        ;
}

static MMChunkRecordKey read_key(const MMChunkyHeaderField *fields)
{
    MMChunkRecordKey key;
    key.ctg = (MMU32)fields[0].number;
    key.cno = (MMU32)fields[1].number;
    return key;
}

static int set_chunk_name(const MMArchiveWriter *archive, const MMChunkySource *source,
                          MMChunkRecordKey key, const MMLexText *name)
{
    union
    {
        unsigned char narrow[MM_STRING_MAX + 2];
        unsigned short wide[MM_STRING_MAX + 2];
    } counted;
    unsigned char wire[2 + (MM_STRING_MAX + 2) * 2];
    MMStringValue value = {0};
    MMChunkNameValue encoded;
    value.buffer = &counted;
    value.unit = source->unit_bytes;
    mm_string_value_set(&value, &name->units, (MMI32)name->length);
    return mm_chunk_name_encode(&value, source->native_encoding, wire, sizeof(wire), &encoded) &&
           mm_chunk_name_set_key(&archive->edit, &archive->names, key.ctg, key.cno, &encoded) == MM_CHUNK_OK;
}

static MMChunkRecordKey chunk_header(const Assembly *a)
{
    MMChunkyHeaderField fields[3] = {{0, NULL}, {0, NULL}, {0, NULL}};
    MMLexText name;
    MMChunkRecordKey key = {0, 0};
    MMArchiveWriter archive;
    MMChunkAccess access;
    MMU32 position;
    name.length = 0;
    fields[2].text = &name;
    if (mm_chunky_parse_header(a->source, fields, 3) < 2)
    {
        report(a, ertChunkHead);
        skip_end(a);
        return key;
    }
    key = read_key(fields);
    archive = mm_chunk_owner_writer(a->current);
    access = mm_chunk_edit_access(&archive.edit);
    if (mm_chunk_find(&access, key.ctg, key.cno, &position) == MM_CHUNK_OK)
    {
        report(a, ertDupChunk);
        skip_end(a);
        key.ctg = key.cno = 0;
        return key;
    }
    if (mm_chunk_put_bytes(&archive.edit, NULL, key.ctg, key.cno, NULL, 0) != MM_CHUNK_OK ||
        (name.length && !failed(a) && !set_chunk_name(&archive, a->source, key, &name)))
        report(a, ertOom);
    return key;
}

static void link_chunks(const Assembly *a, int kind, MMChunkRecordKey key)
{
    const MMChunkyAssemblyHost *host = a->host;
    MMChunkyHeaderField fields[5];
    MMChunkRecordKey parent, child;
    MMArchiveWriter archive;
    MMChunkAccess access;
    MMChunkGraph graph;
    MMChunkEntry parent_entry;
    MMChunkChild link;
    MMU32 slot, position, references = 0;
    int parent_found;
    int error;
    memset(fields, 0, sizeof(fields));
    if (kind == ttAdopt)
    {
        if (mm_chunky_parse_header(a->source, fields, 5) < 4)
        {
            report(a, ertAdoptHead);
            return;
        }
        parent = read_key(fields);
        child = read_key(fields + 2);
        slot = (MMU32)fields[4].number;
    }
    else
    {
        if (mm_chunky_parse_header(a->source, fields, 3) < 2)
        {
            error = kind == ttChild ? ertBodyChildHead : ertBodyParentHead;
            report(a, error);
            return;
        }
        parent = kind == ttChild ? key : read_key(fields);
        child = kind == ttChild ? read_key(fields) : key;
        slot = (MMU32)fields[2].number;
    }

    archive = mm_chunk_owner_writer(a->current);
    access = mm_chunk_edit_access(&archive.edit);
    parent_found = mm_chunk_find(&access, parent.ctg, parent.cno, &position) == MM_CHUNK_OK;
    if (kind != ttChild && !parent_found)
    {
        report(a, ertParentMissing);
        return;
    }
    if (parent_found && mm_chunk_at(&access, position, &parent_entry) == MM_CHUNK_OK)
        references = parent_entry.parent_count;
    if (kind != ttParent && mm_chunk_find(&access, child.ctg, child.cno, &position) != MM_CHUNK_OK)
    {
        report(a, ertChildMissing);
        return;
    }
    graph = mm_chunk_edit_graph(&archive.edit);
    /* The native check rejected an uncertain traversal as a potential cycle. */
    link.type = child.ctg;
    link.number = child.cno;
    link.slot = slot;
    if (mm_chunk_reaches(&graph, host->payload_files->copy_allocator, child.ctg, child.cno,
                         parent.ctg, parent.cno, references))
        report(a, ertCycle);
    else if (!failed(a) && mm_chunk_adopt(&archive.edit, parent.ctg, parent.cno, &link, 1) != MM_CHUNK_OK)
        report(a, ertOom);
}

static int pack_builtin(void *context, void **handle)
{
    const Assembly *a = context;
    return mm_codec_builtin_handle(a->current->payloads.handles, handle, a->pack_format, a->codec_issue);
}

static MMArchivePayloadOptions payload_options(const Assembly *a, int pack, MMU32 flags)
{
    MMArchivePayloadOptions options;
    options.pack = pack ? (a->standalone ? pack_builtin : a->host->pack) : NULL;
    options.pack_context = a->standalone ? (void *)a : a->host->context;
    options.flags = flags;
    return options;
}

static void pack_format(Assembly *a)
{
    const MMChunkyAssemblyHost *host = a->host;
    MMChunkyHeaderField field = {0, NULL};
    if (mm_chunky_parse_header(a->source, &field, 1) != 1)
        report(a, ertSyntax);
    else if (a->standalone)
    {
        if (mm_codec_registry_can_code(NULL, 1, field.number))
            a->pack_format = field.number;
        else
            report(a, ertBadPackFmt);
    }
    else if (!host->pack_format(host->context, field.number))
        report(a, ertBadPackFmt);
}

static void packed_file(Assembly *a, int *prepacked)
{
    const MMChunkySource *source = a->source;
    MMChunkySourceToken token;
    unsigned char prefix[4];
    const char *error = NULL;
    mm_chunky_import_file(source, &a->payload);
    if (a->payload.length < sizeof(prefix) ||
        mm_piece_table_read(&a->payload, 0, prefix, sizeof(prefix)) != MM_DATA_OK)
        error = "bad packed file";
    else if (!memcmp(prefix, "kapa", 4) || !memcmp(prefix, "apak", 4))
        *prepacked = 1;
    else if (!memcmp(prefix, "kaup", 4) || !memcmp(prefix, "puak", 4))
        *prepacked = 0;
    else
        error = "not a packed file";
    if (error)
    {
        report_detail(a, ertPackedFile, error);
        skip_end(a);
        return;
    }

    if (mm_piece_table_replace(&a->payload, 0, sizeof(prefix), NULL, 0) != MM_DATA_OK)
        report(a, ertOom);
    if (!next(a, &token, MM_CHUNKY_READ_CLEAN) || token.kind != ttEndChunk)
    {
        report(a, ertNeedEndChunk);
        skip_end(a);
    }
}

static MMChunkArchive *open_subfile(const Assembly *a)
{
    const MMChunkyAssemblyHost *host = a->host;
    const MMChunkOwnerRead *parent = a->current;
    const MMChunkOwnerStorage *storage = parent->storage;
    const MMBlockFileServices *files = storage->block_files;
    void *scratch = host->archive_path_scratch;
    MMChunkArchiveProfile profile;

    if (!mm_block_file_temp_name(files, NULL, scratch))
    {
        if (host->subfile_issue)
            host->subfile_issue(host->context, MM_CONTAINER_CREATE_FAILED);
        return NULL;
    }
    profile.expanded = storage->owner->expanded_runtime;
    profile.allocator = storage->allocator;
    profile.io = a->standalone ? storage->io : host->subfile_io;
    profile.payloads = &parent->payloads;
    profile.max_name_bytes = parent->max_name_bytes;
    profile.index = parent->index;
    profile.write = parent->write;
    return mm_chunk_archive_create_named(&profile, scratch, MM_CHUNK_TEMP, host->context, host->subfile_issue);
}

static void begin_subfile(Assembly *a, MMChunkRecordKey key, int pack)
{
    Subfile subfile = {0};
    Subfile *entry;
    MMU32 position;
    subfile.parent = a->current;
    subfile.key = key;
    subfile.pack = pack;
    if (mm_array_add(&a->subfiles, &subfile, &position) != MM_STORAGE_OK)
    {
        report(a, ertOom);
        return;
    }
    entry = mm_array_at(&a->subfiles, position);
    entry->archive = open_subfile(a);
    if (!entry->archive)
    {
        mm_array_pop(&a->subfiles, NULL);
        report(a, ertOom);
        return;
    }
    a->current = mm_chunk_archive_reader(entry->archive);
}

static void end_subfile(Assembly *a, int finish)
{
    Subfile subfile;
    if (mm_array_pop(&a->subfiles, &subfile) != MM_STORAGE_OK)
    {
        report(a, ertSyntax);
        return;
    }
    if (finish && !failed(a))
    {
        const MMArchivePayloadOptions options = payload_options(a, subfile.pack, 0);
        if (mm_chunk_reader_write_subfile(a->current, subfile.parent, subfile.key, options.pack,
                                         options.pack_context) != MM_CHUNK_OK)
            report(a, ertOom);
    }
    a->current = subfile.parent;
    mm_chunk_archive_close(subfile.archive);
}

static const char *body_label(int kind)
{
    switch (kind)
    {
    case ttPackedFile: return "Packed File";
    case ttMeta: return "Metafile";
    case ttBitmap:
    case ttMask: return "Bitmap";
    case ttPalette: return "Palette";
    case ttMidi: return "Midi";
    case ttCursor: return "Cursor";
    case ttAl:
    case ttGl: return "List";
    case ttAg:
    case ttGg: return "Group";
    case ttAst:
    case ttGst: return "String Table";
    case ttScript:
    case ttScriptP: return "Script";
    case ttSubFile: return "Sub File";
    default: return NULL;
    }
}

static int write_payload(void *context, MMOwnedBlock *block)
{
    MMPieceTable *payload = context;
    return mm_piece_table_write(payload, 0, block, payload->block_files->copy_allocator) == MM_DATA_OK;
}

static void finish_data(Assembly *a, MMChunkRecordKey key, int pack, int prepacked)
{
    if (!failed(a))
    {
        const MMArchiveWriter archive = mm_chunk_owner_writer(a->current);
        const MMArchivePayloadOptions options = payload_options(a, pack, prepacked ? MM_CHUNK_PACKED : 0);
        if (mm_archive_write_block(&archive, key, a->payload.length, &options, NULL, write_payload, &a->payload) !=
            MM_CHUNK_OK)
            report(a, ertOom);
    }
    mm_chunky_clear_payload(a->source, &a->payload);
}

typedef struct CollectionTarget
{
    MMArchiveWriter archive;
    MMArchivePayloadOptions options;
    MMChunkRecordKey key;
} CollectionTarget;

static int publish_collection(void *context, MMU32 bytes, MMChunkyCollectionWrite write, void *collection)
{
    const CollectionTarget *target = context;
    return mm_archive_write_payload(&target->archive, target->key, bytes, &target->options, write, collection) ==
           MM_CHUNK_OK;
}

static void collection_body(Assembly *a, MMChunkRecordKey key, int kind, int pack)
{
    const MMChunkyAssemblyHost *host = a->host;
    CollectionTarget target;
    MMChunkyCollectionHost collection = {0};
    target.archive = mm_chunk_owner_writer(a->current);
    target.key = key;
    target.options = payload_options(a, pack, 0);
    collection.context = &target;
    collection.allocator = host->allocator;
    collection.trash_unused = host->trash_unused;
    collection.save = publish_collection;
    mm_chunky_parse_collection(a->source, &a->payload, &collection, kind);
}

static void script_body(const Assembly *a, MMChunkRecordKey key, int infix, int pack)
{
    const MMChunkyAssemblyHost *host = a->host;
    const MMArchiveWriter archive = mm_chunk_owner_writer(a->current);
    const MMArchivePayloadOptions payload = payload_options(a, pack, 0);
    MMScriptInput input = host->script_input;
    MMScriptCompileOptions options = host->script_options;
    input.dialect = MM_SCRIPT_KIDSPACE;
    options.infix = infix;
    options.end_kind = ttEndChunk;
    switch (mm_script_compile_archive(host->script_host, &input, &options, &archive, key.ctg, key.cno,
                                      payload.pack, payload.pack_context))
    {
    case MM_SCRIPT_ARCHIVE_COMPILE_FAILED: report(a, ertScript); break;
    case MM_SCRIPT_ARCHIVE_SAVE_FAILED: report(a, ertOom); break;
    }
}

static void finish_import_body(const Assembly *a)
{
    MMChunkySourceToken token;
    if (next(a, &token, MM_CHUNKY_READ_CLEAN) && token.kind != ttEndChunk)
    {
        report(a, ertNeedEndChunk);
        skip_end(a);
    }
}

static void stream_import_body(const Assembly *a, MMChunkRecordKey key, int kind, int pack)
{
    const MMChunkySource *source = a->source;
    const MMChunkyAssemblyHost *host = a->host;
    MMBlockFileView input = {0};
    MMArchiveWriter archive;
    const MMArchiveWriter *output;
    const MMArchivePayloadOptions options = payload_options(a, pack, 0);
    int opened, status;

    input.files = host->payload_files->files;
    status = source->open_file(source->context, &input.extent);
    if (status == MM_CHUNKY_FILE_BAD_PATH)
    {
        report(a, ertBodyFile);
        skip_end(a);
        return;
    }
    opened = status == MM_CHUNKY_FILE_OPENED && input.extent.file;
    archive = mm_chunk_owner_writer(a->current);
    output = failed(a) ? NULL : &archive;
    if (kind == ttMidi)
    {
        status = opened ? mm_midi_import_archive(&input, output, key, &options) : MM_MIDI_IMPORT_FILE;
        if (status == MM_MIDI_IMPORT_FILE)
        {
            report(a, ertReadMidi);
            skip_end(a);
            return;
        }
        if (status == MM_MIDI_IMPORT_WRITE)
            report(a, ertOom);
    }
    else
    {
        MMReadStream stream;
        status = MM_CURSOR_IMPORT_INVALID;
        if (opened)
        {
            if (mm_block_file_reader(&input, &stream) == MM_DATA_OK)
                status = mm_studio_cursor_import(&stream, host->allocator, output, key, &options);
            input.files->release(input.files->context, input.extent.file);
        }
        if (status != MM_CURSOR_IMPORT_OK)
            report(a, status == MM_CURSOR_IMPORT_INVALID ? ertReadCursor : ertOom);
    }
    finish_import_body(a);
}

static void metafile_import_body(const Assembly *a, MMChunkRecordKey key, int pack)
{
    const MMChunkyAssemblyHost *host = a->host;
    const int registered = a->standalone && host->registered_picture_host != NULL;
    const MMPictureImportHost *pictures = registered ? host->registered_picture_host : host->picture_host;
    const MMChunkyImportPath path = host->resolve_import_path(host->import_path_context);
    void *filename = registered ? path.file : path.native;
    MMArchiveWriter archive;
    const MMArchivePayloadOptions options = payload_options(a, pack, 0);
    int status;

    if (!filename)
    {
        report(a, ertBodyFile);
        skip_end(a);
        return;
    }

    archive = mm_chunk_owner_writer(a->current);
    status = pictures ? mm_picture_import_archive(pictures, filename, failed(a) ? NULL : &archive, key, &options)
                      : MM_PICTURE_IMPORT_INPUT;
    if (status == MM_PICTURE_IMPORT_INPUT)
    {
        /* The outer parser handles the next token after a failed native read. */
        report(a, ertReadMeta);
        return;
    }
    if (status == MM_PICTURE_IMPORT_OUTPUT)
        report(a, ertOom);
    finish_import_body(a);
}

static void bitmap_import_body(const Assembly *a, MMChunkRecordKey key, int kind, int pack)
{
    const MMChunkyAssemblyHost *host = a->host;
    MMBitmapImportOptions bitmap = {MM_BITMAP_IMPORT_PALETTE, 0, 0, 0};
    MMArchiveWriter archive;
    const MMArchivePayloadOptions options = payload_options(a, pack, 0);
    const MMArchiveWriter *target;
    MMChunkyImportPath path;
    int status;

    if (kind != ttPalette)
    {
        MMChunkyHeaderField fields[3] = {{0, NULL}, {0, NULL}, {0, NULL}};
        if (mm_chunky_parse_header(a->source, fields, 3) < 0)
        {
            report(a, ertBodyBitmapHead);
            return;
        }
        bitmap.kind = kind == ttMask ? MM_BITMAP_IMPORT_MASK : MM_BITMAP_IMPORT_IMAGE;
        bitmap.transparent = (unsigned char)fields[0].number;
        bitmap.x = fields[1].number;
        bitmap.y = fields[2].number;
    }
    path = host->resolve_import_path(host->import_path_context);
    if (!path.file)
    {
        report(a, ertBodyFile);
        skip_end(a);
        return;
    }

    archive = mm_chunk_owner_writer(a->current);
    target = failed(a) ? NULL : &archive;
    if (a->standalone)
        status = mm_bitmap_import_registered(host->payload_files->files, a->source->native_encoding,
                                             host->bitmap_diagnostics, path.file, &bitmap, target, key, &options);
    else
    {
        const MMBitmapImportHost *decoder = host->bitmap_host(host->context);
        status = decoder ? mm_bitmap_import_archive(decoder, path.file, &bitmap, target, key, &options)
                         : MM_BITMAP_IMPORT_INPUT;
    }
    if (status == MM_BITMAP_IMPORT_INPUT)
    {
        if (kind != ttPalette && a->diagnostics && path.display_path)
            mm_chunky_diagnostic_report(a->diagnostics, ertReadBitmap, NULL, path.display_path);
        else if (kind != ttPalette && !a->diagnostics && path.native && host->import_path_error)
            host->import_path_error(host->context, ertReadBitmap, path.native);
        else
            report(a, ertReadBitmap);
        skip_end(a);
        return;
    }
    if (status == MM_BITMAP_IMPORT_OUTPUT)
        report(a, ertOom);
    finish_import_body(a);
}

static void chunk_body(Assembly *a, MMChunkRecordKey key)
{
    const MMChunkySource *source = a->source;
    MMChunkySourceToken token;
    const char *label;
    int fetch = 1, pack = 0, prepacked = 0;
    mm_chunky_clear_payload(source, &a->payload);
    for (;;)
    {
        if (fetch && !next(a, &token, MM_CHUNKY_READ_CLEAN))
            return;
        fetch = 1;
        label = body_label(token.kind);
        if (label)
        {
            if (a->payload.length)
            {
                report_detail(a, ertBufData, label);
                mm_chunky_clear_payload(source, &a->payload);
            }
            switch (token.kind)
            {
            case ttSubFile: begin_subfile(a, key, pack); break;
            case ttPackedFile:
                packed_file(a, &prepacked);
                finish_data(a, key, 0, prepacked);
                break;
            case ttAl:
            case ttGl:
            case ttAg:
            case ttGg:
            case ttAst:
            case ttGst: collection_body(a, key, token.kind, pack); break;
            case ttScript:
            case ttScriptP: script_body(a, key, token.kind == ttScript, pack); break;
            case ttMidi:
            case ttCursor: stream_import_body(a, key, token.kind, pack); break;
            case ttBitmap:
            case ttMask:
            case ttPalette: bitmap_import_body(a, key, token.kind, pack); break;
            case ttMeta: metafile_import_body(a, key, pack); break;
            }
            return;
        }

        switch (token.kind)
        {
        case ttChild:
        case ttParent: link_chunks(a, token.kind, key); break;
        case ttLoner:
            if (a->subfiles.count)
                report(a, ertLonerInSub);
            else if (mm_array_add(&a->loners, &key, NULL) != MM_STORAGE_OK)
                report(a, ertOom);
            break;
        case ttPrePacked: prepacked = 1; break;
        case ttPack: pack = 1; break;
        case ttPackFmt: pack_format(a); break;
        case ttEndChunk:
            finish_data(a, key, pack, prepacked);
            return;
        default:
            if (!mm_chunky_parse_data(source, &a->payload, &token))
            {
                report(a, ertBadToken);
                skip_end(a);
                return;
            }
            fetch = 0;
            break;
        }
    }
}

static void init_array(MMArray *array, MMCollectionStorage *storage, MMU32 width)
{
    array->storage = storage;
    array->width = width;
    array->free_count = -1;
    storage->min_grow[0] = width * 8;
}

static void assemble(const MMChunkySource *source, const MMChunkyAssemblyHost *host, const MMChunkOwnerRead *root,
                     const MMChunkyDiagnosticSource *diagnostics, const MMChunkyArchiveOutput *output)
{
    Assembly a;
    MMChunkySourceToken token;
    MMChunkRecordKey key = {0, 0};
    int report_bad = 1;
    memset(&a, 0, sizeof(a));
    a.source = source;
    a.host = host;
    a.diagnostics = diagnostics;
    a.standalone = output != NULL;
    a.pack_format = MM_CODEC_KCD2;
    a.codec_issue = output ? output->codec_issue : NULL;
    a.current = root;
    if (mm_piece_table_init_block_files(&a.payload, host->allocator, host->payload_files, host->trash_unused) !=
        MM_DATA_OK)
    {
        report(&a, ertOom);
        return;
    }
    if (mm_storage_init(&a.subfile_storage, host->allocator) != MM_STORAGE_OK ||
        mm_storage_init(&a.loner_storage, host->allocator) != MM_STORAGE_OK)
    {
        mm_storage_dispose(&a.subfile_storage);
        mm_piece_table_dispose(&a.payload);
        report(&a, ertOom);
        return;
    }
    init_array(&a.subfiles, &a.subfile_storage, sizeof(Subfile));
    init_array(&a.loners, &a.loner_storage, sizeof(MMChunkRecordKey));

    while (next(&a, &token, MM_CHUNKY_READ_CLEAN_EOF))
    {
        switch (token.kind)
        {
        case ttChunk:
            key = chunk_header(&a);
            chunk_body(&a, key);
            report_bad = 1;
            break;
        case ttEndChunk: end_subfile(&a, 1); report_bad = 1; break;
        case ttAdopt: link_chunks(&a, ttAdopt, key); report_bad = 1; break;
        case ttPackFmt: pack_format(&a); report_bad = 1; break;
        default:
            if (report_bad)
                report(&a, ertNeedChunk);
            report_bad = 0;
            break;
        }
        if (error_count(host, diagnostics) > 100)
        {
            if (diagnostics)
                mm_chunky_diagnostic_limit(diagnostics);
            else
                host->error_limit(host->context);
            break;
        }
    }

    mm_chunky_clear_payload(source, &a.payload);
    if (a.subfiles.count)
        report(&a, ertNoEndSubFile);
    while (a.subfiles.count)
        end_subfile(&a, 0);
    if (!failed(&a))
    {
        const MMArchiveWriter writer = mm_chunk_owner_writer(root);
        while (a.loners.count && mm_array_pop(&a.loners, &key) == MM_STORAGE_OK)
            mm_chunk_set_flag(&writer.edit, key.ctg, key.cno, MM_CHUNK_LONER, 1);
        if (mm_chunk_owner_save(root->storage, NULL, host->archive_path_scratch, host->creator, root->write.system) !=
            MM_CHUNK_OK)
        {
            if (host->save_error)
                host->save_error(host->context, root->storage->owner->files.invalid_main);
            report(&a, ertOom);
        }
    }
    mm_storage_dispose(&a.loner_storage);
    mm_storage_dispose(&a.subfile_storage);
    mm_piece_table_dispose(&a.payload);
}

void mm_chunky_assemble(const MMChunkySource *source, const MMChunkyAssemblyHost *host, const MMChunkOwnerRead *root)
{
    assemble(source, host, root, NULL, NULL);
}

typedef struct CompileSource
{
    MMChunkyInput *input;
    const MMChunkyCompileHost *host;
    const MMChunkyDiagnosticSource *diagnostics;
} CompileSource;

static int compile_next(void *context, MMChunkySourceToken *token, int mode)
{
    const CompileSource *source = context;
    return mm_chunky_input_next(source->input, token, mode);
}

static void compile_report(void *context, int error)
{
    const CompileSource *source = context;
    if (source->diagnostics)
        mm_chunky_diagnostic_report(source->diagnostics, error, NULL, NULL);
    else
        source->host->report(source->host->assembly.context, error);
}

static int compile_has_error(void *context)
{
    const CompileSource *source = context;
    return error_count(&source->host->assembly, source->diagnostics) != 0;
}

static MMChunkyImportPath compile_resolve_path(void *context)
{
    const CompileSource *source = context;
    const MMChunkyCompileHost *host = source->host;
    MMChunkyImportPath path = {0};
    MMLexText text;
    if (mm_chunky_input_path(source->input, host->import_separator, &text) && host->resolve_import_filename)
        path = host->resolve_import_filename(host->import_filename_workspace, &text);
    return path;
}

static int compile_open_file(void *context, MMBlockFile *extent)
{
    const CompileSource *source = context;
    const MMBlockFileServices *files = source->host->assembly.payload_files->files;
    const MMChunkyImportPath path = compile_resolve_path(context);
    if (!path.file)
        return MM_CHUNKY_FILE_BAD_PATH;
    return mm_block_file_open_extent(files, path.file, MM_FILE_DENY_WRITE, extent) ? MM_CHUNKY_FILE_OPENED
                                                                                 : MM_CHUNKY_FILE_OPEN_FAILED;
}

static void *compile_stream(MMChunkyCompileWorkspace *workspace, const MMReadStream *stream, void *path,
                            const MMChunkyCompileHost *host, const MMChunkyArchiveOutput *output)
{
    MMLexer lexer;
    MMChunkyInput *input = &workspace->input;
    MMChunkyAssemblyHost assembly = host->assembly;
    MMPieceBlockFiles payload_files;
    CompileSource binding;
    MMChunkyDiagnosticSource diagnostics;
    MMChunkySource source;
    MMChunkyDestination destination;

    if (!mm_lexer_init(&lexer, stream, host->unit_bytes, 1) ||
        !mm_chunky_input_init(input, &lexer, output ? NULL : host->lexer_allocator))
    {
        mm_chunky_diagnostic_setup(host, MM_CHUNKY_COMPILE_SOURCE_SETUP);
        return NULL;
    }

    if (output)
    {
        payload_files = *assembly.payload_files;
        payload_files.copy_allocator = NULL;
        assembly.payload_files = &payload_files;
        assembly.allocator = NULL;
        destination.owner = mm_chunk_archive_create_named(output->profile, path, 0, assembly.context, output->issue);
        destination.reader = destination.owner ? mm_chunk_archive_reader(destination.owner) : NULL;
    }
    else
        destination = host->create_destination(assembly.context, path);
    if (destination.owner)
    {
        workspace->root = output ? NULL : destination.owner;
        workspace->reader = destination.reader;
        input->format = host->format;
        input->codes = host->codes;
        input->context = &binding;
        input->report = host->diagnostics || host->report ? compile_report : NULL;

        diagnostics.sink = host->diagnostics;
        diagnostics.lexer = &lexer;
        binding.input = input;
        binding.host = host;
        binding.diagnostics = host->diagnostics ? &diagnostics : NULL;
        source.context = &binding;
        source.next = compile_next;
        source.report = compile_report;
        source.has_error = compile_has_error;
        source.open_file = compile_open_file;
        source.format = &input->format;
        source.unit_bytes = host->unit_bytes;
        source.native_encoding = host->format.os_kind;
        source.native_order = host->format.byte_order;
        assembly.script_input.context = input;
        assembly.script_input.next = mm_chunky_input_script;
        if (binding.diagnostics)
        {
            assembly.script_options.diagnostic = mm_chunky_diagnostic_script;
            assembly.script_options.diagnostic_context = &diagnostics;
        }
        assembly.import_path_context = &binding;
        assembly.resolve_import_path = compile_resolve_path;
        assemble(&source, &assembly, destination.reader, binding.diagnostics, output);
        if (compile_has_error(&binding))
        {
            if (output)
                mm_chunk_archive_close(destination.owner);
            else
                host->release_destination(assembly.context, destination.owner);
            workspace->root = destination.owner = NULL;
            workspace->reader = NULL;
            if (output)
                mm_filename_delete(path, output->paths);
            else
                host->delete_destination(assembly.context, path);
        }
    }
    else
        mm_chunky_diagnostic_setup(host, MM_CHUNKY_COMPILE_DESTINATION_CREATE);

    mm_chunky_input_dispose(input);
    workspace->root = NULL;
    workspace->reader = NULL;
    return destination.owner;
}

void *mm_chunky_compile(MMChunkyCompileWorkspace *workspace, const MMReadStream *stream, void *path,
                        const MMChunkyCompileHost *host)
{
    memset(workspace, 0, sizeof(*workspace));
    return compile_stream(workspace, stream, path, host, NULL);
}

static void *compile_file(MMChunkyCompileWorkspace *workspace, void *source_path, void *destination_path,
                          const MMFileTextConverter *converter, const MMChunkyCompileHost *host,
                          const MMChunkyArchiveOutput *output)
{
    const MMPieceBlockFiles *provider = host->assembly.payload_files;
    MMChunkyFileInput input = {0};
    MMReadStream stream;
    void *archive = NULL;
    int translated;

    memset(workspace, 0, sizeof(*workspace));
    input.view.files = provider->files;
    if (!mm_block_file_open_extent(input.view.files, source_path, MM_FILE_DENY_WRITE, &input.view.extent))
    {
        mm_chunky_diagnostic_setup(host, MM_CHUNKY_COMPILE_SOURCE_OPEN);
        return NULL;
    }
    workspace->source_file = &input.view;
    translated = mm_file_text_translate(&input.view.extent, input.view.files, converter,
                                        output ? NULL : provider->copy_allocator, 0);
    if (translated == MM_DATA_WRONG_SIZE)
        mm_chunky_diagnostic_setup(host, MM_CHUNKY_COMPILE_SOURCE_TRANSLATION_SIZE);
    if (translated == MM_DATA_OK && mm_chunky_file_stream(&input, &stream) == MM_DATA_OK)
        archive = compile_stream(workspace, &stream, destination_path, host, output);
    mm_chunky_file_dispose(&input);
    workspace->source_file = NULL;
    return archive;
}

void *mm_chunky_compile_file(MMChunkyCompileWorkspace *workspace, void *source_path, void *destination_path,
                            const MMFileTextConverter *converter, const MMChunkyCompileHost *host)
{
    return compile_file(workspace, source_path, destination_path, converter, host, NULL);
}

int mm_chunky_compile_archive_file(MMChunkyCompileWorkspace *workspace, MMFilenameValue *source_path,
                                  MMFilenameValue *destination_path, const MMFileTextConverter *converter,
                                  const MMChunkyCompileHost *host, const MMChunkyArchiveOutput *output)
{
    MMChunkArchive *archive;
    if (!source_path || !destination_path || !output || !output->profile || !output->paths || !output->paths->remove)
    {
        memset(workspace, 0, sizeof(*workspace));
        return 0;
    }
    archive = compile_file(workspace, source_path, destination_path, converter, host, output);
    return archive && mm_chunk_archive_close(archive) == MM_CHUNK_OK;
}

int mm_chunky_write_roots(const MMChunkyForestHost *host, MMU32 offset, MMU32 *bytes)
{
    MMU32 index, references, tree_bytes, end = offset;
    MMChunkRecordKey key;
    if (offset > 0x7fffffffUL)
        return 0;
    for (index = 0; host->entry(host->context, index, &key, &references); ++index)
    {
        if (references)
            continue;
        if (!host->tree(host->context, key, end, &tree_bytes) || tree_bytes > 0x7fffffffUL - end)
            return 0;
        end += tree_bytes;
    }
    *bytes = end - offset;
    return 1;
}
