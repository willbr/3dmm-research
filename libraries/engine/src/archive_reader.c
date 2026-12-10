/* Archive read policy converted from libraries/archive/src/archive.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/archive_reader.h"
#include "mm/actor_data.h"
#include "mm/chunk_owner.h"
#include "mm/movie_scene_journal.h"
#include "mm/scene_data.h"
#include "mm/string_ops.h"
#include "mm/string_wire.h"
#include "mm/text.h"
#include "mm/text_store.h"
#include <stdlib.h>
#include <string.h>

#define ACTOR_TYPE 0x41435452UL
#define CAPTION_TYPE 0x54424f58UL
#define RICH_TEXT_TYPE 0x52545854UL
#define STRING_TABLE_TYPE 0x47535420UL

struct MMArchiveReader
{
    MMU32 references;
    MMArchiveBacking backing;
    void *archive;
    MMChunkAccess chunks;
    MMArchiveReaderOptions options;
    MMChunkPayloadCache payload;
    MMBlockIO io;
    MMChunkIndex *index;
    MMReadStream wire;
    MMChunkStreamPayload decoded;
    MMU32 decoded_position;
    MMMovieStringTable *strings;
    int string_status;
    MMMovieSession *movie;
};

static void clear_strings(void *context)
{
    MMArchiveReader *reader = (MMArchiveReader *)context;
    mm_movie_string_table_close(reader->strings);
    reader->strings = NULL;
    reader->string_status = -1;
}

static int accept_read(void *context)
{
    const MMArchiveReader *reader = (const MMArchiveReader *)context;
    return !reader->options.accept || reader->options.accept(reader->options.context);
}

static MMArchiveReader *allocate_reader(const MMArchiveReaderOptions *options)
{
    MMArchiveReader *reader = (MMArchiveReader *)calloc(1, sizeof(*reader));
    if (reader)
    {
        reader->references = 1;
        reader->options = *options;
        reader->string_status = -1;
        reader->decoded_position = 0xffffffffUL;
    }
    return reader;
}

int mm_archive_reader_open(const MMChunkAccess *chunks, void *archive, const MMChunkPayloadServices *services,
                           const MMArchiveReaderOptions *options, MMArchiveReader **out)
{
    MMArchiveReader *reader;
    if (!chunks || !archive || !options || !out || !mm_chunk_keys_ordered(chunks))
        return MM_ARCHIVE_INVALID_PAYLOAD;
    reader = allocate_reader(options);
    if (!reader)
        return MM_ARCHIVE_MEMORY;
    if (mm_chunk_payload_cache_init(&reader->payload, services) != MM_CHUNK_PAYLOAD_OK)
    {
        free(reader);
        return MM_ARCHIVE_INVALID_PAYLOAD;
    }
    reader->archive = archive;
    reader->chunks = *chunks;
    *out = reader;
    return MM_ARCHIVE_READ_OK;
}

int mm_archive_reader_open_owner(MMChunkOwnerRead *owner, const MMArchiveReaderOptions *options,
                                 const MMArchiveBacking *backing, MMArchiveReader **out)
{
    MMArchiveReaderOptions bound;
    MMChunkAccess access;
    int status;
    if (!owner || !owner->storage || !options)
        return MM_ARCHIVE_INVALID_PAYLOAD;
    access = mm_chunk_owner_access(owner->storage);
    bound = *options;
    bound.name = mm_movie_owner_graph(owner).name;
    status = mm_archive_reader_open(&access, owner, &owner->payloads, &bound, out);
    if (status == MM_ARCHIVE_READ_OK)
        (*out)->backing = mm_archive_backing_retain(backing);
    return status;
}

int mm_archive_read_index(const MMReadStream *stream, const MMChunkPolicy *policy, MMChunkIndex **out)
{
    MMChunkIndex *index;
    MMChunkAccess chunks;
    int status;
    if (!out)
        return MM_ARCHIVE_INVALID_PAYLOAD;
    status = mm_chunk_index_open(stream, policy, &index);
    if (status != MM_CHUNK_OK)
        return status == MM_CHUNK_MEMORY ? MM_ARCHIVE_MEMORY : MM_ARCHIVE_INVALID_PAYLOAD;
    chunks = mm_chunk_index_access(index);
    status = mm_chunk_keys_ordered(&chunks) ?
                 mm_chunk_validate_graph(&chunks, policy->expanded_runtime ? MM_STORAGE_LIMIT : 65535UL) :
                 MM_CHUNK_BAD_FILE;
    if (status != MM_CHUNK_OK)
    {
        mm_chunk_index_close(index);
        return status == MM_CHUNK_MEMORY ? MM_ARCHIVE_MEMORY : MM_ARCHIVE_INVALID_PAYLOAD;
    }
    *out = index;
    return MM_ARCHIVE_READ_OK;
}

int mm_archive_reader_open_stream(const MMReadStream *stream, const MMChunkPolicy *policy,
                                  const MMArchiveReaderOptions *options, MMArchiveReader **out)
{
    MMChunkIndex *index;
    int status;
    if (!options || !out)
        return MM_ARCHIVE_INVALID_PAYLOAD;
    status = mm_archive_read_index(stream, policy, &index);
    if (status != MM_ARCHIVE_READ_OK)
        return status;
    status = mm_archive_reader_open_wire(index, stream, options, NULL, out);
    mm_chunk_index_close(index);
    return status;
}

int mm_archive_reader_open_wire(const MMChunkIndex *index, const MMReadStream *stream,
                                const MMArchiveReaderOptions *options, const MMArchiveBacking *backing,
                                MMArchiveReader **out)
{
    MMArchiveReader *reader;
    if (!index || !stream || !stream->read_at || !options || !out)
        return MM_ARCHIVE_INVALID_PAYLOAD;
    reader = allocate_reader(options);
    if (!reader)
        return MM_ARCHIVE_MEMORY;
    reader->index = mm_chunk_index_retain(index);
    if (!reader->index)
    {
        free(reader);
        return MM_ARCHIVE_MEMORY;
    }
    reader->wire = *stream;
    reader->chunks = mm_chunk_index_access(reader->index);
    reader->backing = mm_archive_backing_retain(backing);
    *out = reader;
    return MM_ARCHIVE_READ_OK;
}

const MMChunkIndex *mm_archive_reader_wire_index(const MMArchiveReader *reader)
{
    return reader->index;
}

MMArchiveReader *mm_archive_reader_retain(MMArchiveReader *reader)
{
    if (!reader || reader->references == 0xffffffffUL)
        return NULL;
    ++reader->references;
    return reader;
}

void mm_archive_reader_close(MMArchiveReader *reader)
{
    if (reader && !--reader->references)
    {
        mm_movie_session_unbind(&reader->movie);
        clear_strings(reader);
        if (reader->index)
        {
            free(reader->decoded.decoded);
            mm_chunk_index_close(reader->index);
        }
        else
            mm_chunk_payload_cache_clear(&reader->payload);
        mm_archive_backing_release(&reader->backing);
        free(reader);
    }
}

MMChunkAccess mm_archive_reader_access(const MMArchiveReader *reader)
{
    return reader->chunks;
}

int mm_archive_reader_read_stored(const MMArchiveReader *reader, const MMChunkEntry *entry,
                                  void *bytes, MMU32 count)
{
    MMReadSlice slice;
    if (reader->index)
        return mm_chunk_stored_slice(&reader->wire, mm_chunk_index_header(reader->index), entry, &slice) &&
               mm_read_exact(&slice.stream, 0, bytes, count);
    return mm_chunk_read_stored(reader->payload.services, reader->archive, entry->type, entry->number, bytes, count);
}

static int read_wire_payload(MMArchiveReader *reader, MMU32 position, const MMChunkEntry *entry, MMReadStream *out)
{
    MMU32 limit = reader->options.max_packed_bytes;
    unsigned char prefix[8];
    int packed = (entry->flags & MM_CHUNK_PACKED) != 0, status;
    if (reader->decoded_position != position)
    {
        clear_strings(reader);
        free(reader->decoded.decoded);
        reader->decoded.decoded = NULL;
        reader->decoded_position = 0xffffffffUL;
        if (packed)
        {
            if (!mm_archive_reader_read_stored(reader, entry, prefix, sizeof(prefix)))
                return MM_ARCHIVE_BAD_PACKED_HEADER;
            if (entry->bytes > limit || mm_chunk_packed_decoded_length(prefix) > limit)
                return MM_ARCHIVE_PACKED_LIMIT;
        }
        status = mm_chunk_payload_open(&reader->wire, mm_chunk_index_header(reader->index), entry, 0, limit,
                                       &reader->decoded);
        if (status == MM_CHUNK_MEMORY)
            return MM_ARCHIVE_MEMORY;
        if (status != MM_CHUNK_OK)
            return packed ? MM_ARCHIVE_DECODE_FAILED : MM_ARCHIVE_INVALID_PAYLOAD;
        if (!accept_read(reader))
        {
            free(reader->decoded.decoded);
            reader->decoded.decoded = NULL;
            return MM_ARCHIVE_INVALID_PAYLOAD;
        }
        reader->decoded_position = position;
    }
    *out = *reader->decoded.stream;
    return MM_ARCHIVE_READ_OK;
}

static int read_payload(MMArchiveReader *reader, MMU32 position, const MMChunkEntry *entry, MMReadStream *out)
{
    MMChunkPayloadCacheCallbacks callbacks;
    int status;
    if (reader->index)
        return read_wire_payload(reader, position, entry, out);
    callbacks.context = reader;
    callbacks.invalidate = clear_strings;
    callbacks.accept = accept_read;
    status = mm_chunk_payload_cache_load(&reader->payload, reader->archive, position, entry,
                                         reader->options.max_packed_bytes, &callbacks);
    switch (status)
    {
    case MM_CHUNK_PAYLOAD_OK:
        if (mm_chunk_payload_cache_stream(&reader->payload, &reader->io, out))
            return MM_ARCHIVE_READ_OK;
        return MM_ARCHIVE_INVALID_PAYLOAD;
    case MM_CHUNK_PAYLOAD_MISSING:
        return MM_ARCHIVE_MISSING_PAYLOAD;
    case MM_CHUNK_PAYLOAD_BAD_HEADER:
        return MM_ARCHIVE_BAD_PACKED_HEADER;
    case MM_CHUNK_PAYLOAD_LIMIT:
        return MM_ARCHIVE_PACKED_LIMIT;
    case MM_CHUNK_PAYLOAD_DECODE_FAILED:
        return MM_ARCHIVE_DECODE_FAILED;
    default:
        return MM_ARCHIVE_INVALID_PAYLOAD;
    }
}

int mm_archive_reader_payload(MMArchiveReader *reader, MMU32 position, MMReadStream *out)
{
    MMChunkEntry entry;
    if (mm_chunk_at(&reader->chunks, position, &entry) != MM_CHUNK_OK)
        return MM_ARCHIVE_INVALID_POSITION;
    return read_payload(reader, position, &entry, out);
}

static int decode_record(const MMChunkAccess *chunks, MMU32 position, const MMChunkEntry *entry,
                         const MMReadStream *stream, MMArchiveRecord *out)
{
    MMArchiveRecord record = {0};
    switch (entry->type)
    {
    case MM_MOVIE_CHUNK:
    {
        MMMovieHeader movie;
        if (mm_movie_read_header(stream, &movie) != MM_MOVIE_OK)
            return MM_ARCHIVE_INVALID_RECORD;
        record.kind = MM_ARCHIVE_MOVIE;
        record.value.movie.version = movie.current_version;
        record.value.movie.backward_version = movie.backward_version;
        break;
    }
    case MM_SCENE_CHUNK:
    {
        MMSceneState scene;
        mm_scene_init(&scene, 1);
        if (!mm_scene_decode_header(stream, &scene))
            return MM_ARCHIVE_INVALID_RECORD;
        record.kind = MM_ARCHIVE_SCENE;
        record.value.scene.first = scene.firstFrame;
        record.value.scene.last = scene.lastFrame;
        record.value.scene.transition = scene.transition;
        break;
    }
    case ACTOR_TYPE:
    {
        MMActorHeader actor;
        if (!mm_actor_read_header(stream, &actor))
            return MM_ARCHIVE_INVALID_RECORD;
        record.kind = MM_ARCHIVE_ACTOR;
        record.value.actor.id = actor.actor_id;
        record.value.actor.first = actor.first_frame;
        record.value.actor.last = actor.last_frame;
        break;
    }
    case CAPTION_TYPE:
    {
        MMTextBoxState caption;
        if (!mm_text_box_decode(stream, &caption) ||
            mm_chunk_child_exact(chunks, position, caption.child, RICH_TEXT_TYPE,
                                 &record.value.caption.text) != MM_CHUNK_OK)
            return MM_ARCHIVE_INVALID_RECORD;
        record.kind = MM_ARCHIVE_CAPTION;
        record.value.caption.first = caption.first;
        record.value.caption.end = caption.end;
        record.value.caption.story = caption.story;
        record.value.caption.left = caption.left;
        record.value.caption.top = caption.top;
        record.value.caption.right = caption.right;
        record.value.caption.bottom = caption.bottom;
        break;
    }
    default:
        record.kind = MM_ARCHIVE_OPAQUE;
        break;
    }
    *out = record;
    return MM_ARCHIVE_READ_OK;
}

int mm_archive_decode_record(const MMChunkAccess *chunks, MMU32 position, const MMReadStream *stream,
                             MMArchiveRecord *out)
{
    MMChunkEntry entry;
    if (mm_chunk_at(chunks, position, &entry) != MM_CHUNK_OK)
        return MM_ARCHIVE_INVALID_POSITION;
    if (!stream || !out)
        return MM_ARCHIVE_INVALID_RECORD;
    return decode_record(chunks, position, &entry, stream, out);
}

int mm_archive_reader_record(MMArchiveReader *reader, MMU32 position, MMArchiveRecord *out)
{
    MMChunkEntry entry;
    MMReadStream stream;
    int status;
    if (mm_chunk_at(&reader->chunks, position, &entry) != MM_CHUNK_OK)
        return MM_ARCHIVE_INVALID_POSITION;
    status = read_payload(reader, position, &entry, &stream);
    if (status != MM_ARCHIVE_READ_OK)
        return status;
    return decode_record(&reader->chunks, position, &entry, &stream, out);
}

static int read_strings(MMArchiveReader *reader, const MMReadStream *stream, const MMMovieStringTable **out)
{
    int status;
    if (reader->string_status < 0)
    {
        const MMArchiveReaderOptions *options = &reader->options;
        if (stream->length > options->max_string_bytes)
            reader->string_status = MM_ARCHIVE_STRING_LIMIT;
        else
        {
            status = mm_movie_string_table_open(stream, options->max_string_bytes, options->encoding,
                                                options->convert, options->context, &reader->strings);
            if (status == MM_MOVIE_MEMORY)
                return MM_ARCHIVE_MEMORY;
            reader->string_status = status == MM_MOVIE_OK && accept_read(reader) ?
                                        MM_ARCHIVE_READ_OK : MM_ARCHIVE_INVALID_STRINGS;
        }
    }
    if (reader->string_status == MM_ARCHIVE_READ_OK)
        *out = reader->strings;
    return reader->string_status;
}

int mm_archive_reader_strings(MMArchiveReader *reader, MMU32 position, const MMMovieStringTable **out)
{
    MMChunkEntry entry;
    MMReadStream stream;
    int status;
    if (mm_chunk_at(&reader->chunks, position, &entry) != MM_CHUNK_OK)
        return MM_ARCHIVE_INVALID_POSITION;
    if (entry.type != STRING_TABLE_TYPE)
        return MM_ARCHIVE_WRONG_TYPE;
    status = read_payload(reader, position, &entry, &stream);
    return status == MM_ARCHIVE_READ_OK ? read_strings(reader, &stream, out) : status;
}

static void graph_access(void *context, MMChunkAccess *out)
{
    *out = ((const MMArchiveReader *)context)->chunks;
}

static int directory_payload(MMArchiveReader *reader, MMU32 position, const MMChunkEntry *entry,
                              MMReadStream *stream, MMArchiveDirectoryError *error)
{
    const int status = read_payload(reader, position, entry, stream);
    if (status == MM_ARCHIVE_READ_OK)
        return MM_ARCHIVE_DIRECTORY_OK;
    if (error)
    {
        error->position = position;
        error->payload_status = status;
    }
    return MM_ARCHIVE_DIRECTORY_PAYLOAD;
}

static int graph_read(void *context, void *request, MMU32 position, const MMChunkEntry *entry,
                      void *out, MMU32 size)
{
    MMReadStream stream;
    if (directory_payload((MMArchiveReader *)context, position, entry, &stream,
                          (MMArchiveDirectoryError *)request) != MM_ARCHIVE_DIRECTORY_OK)
        return MM_MOVIE_IO;
    return mm_movie_read_fixed(&stream, out, size);
}

static int graph_payload(void *context, const MMChunkEntry *entry, MMMovieReceiveBytes receive, void *out)
{
    MMArchiveReader *reader = (MMArchiveReader *)context;
    MMReadStream stream;
    MMU32 position;
    int status;
    if (mm_chunk_find(&reader->chunks, entry->type, entry->number, &position) != MM_CHUNK_OK)
        return MM_MOVIE_BAD_FILE;
    status = read_payload(reader, position, entry, &stream);
    if (status == MM_ARCHIVE_MISSING_PAYLOAD)
        return MM_MOVIE_ASSET_NOT_FOUND;
    if (status != MM_ARCHIVE_READ_OK)
        return status == MM_ARCHIVE_MEMORY ? MM_MOVIE_MEMORY : MM_MOVIE_BAD_FILE;
    return receive(out, &stream);
}

static int graph_stored(void *context, const MMChunkEntry *entry, MMMovieReceiveBytes receive, void *out)
{
    const MMArchiveReader *reader = (const MMArchiveReader *)context;
    MMReadSlice slice;
    int result;
    if (reader->index)
        return mm_chunk_stored_slice(&reader->wire, mm_chunk_index_header(reader->index), entry, &slice) ?
                   receive(out, &slice.stream) : MM_MOVIE_BAD_FILE;
    return mm_chunk_visit_stored(reader->payload.services, reader->archive, entry->type, entry->number,
                                  receive, out, &result) == MM_CHUNK_OK ? result : MM_MOVIE_BAD_FILE;
}

static int legacy_name(void *context, const char *text, void *out, MMU32 capacity, MMU32 *count)
{
    const MMArchiveReader *reader = (const MMArchiveReader *)context;
    return mm_string_wire_encode_ansi(NULL, reader->options.encoding, text, out, capacity, count);
}

int mm_archive_reader_name(MMArchiveReader *reader, MMU32 position, MMReadReceiver receive, void *out)
{
    MMChunkEntry entry;
    if (reader->index)
    {
        unsigned char scratch[MM_CHUNK_NAME_WIRE_BYTES];
        const unsigned char *bytes;
        MMU32 count;
        MMMemoryStream stream;
        MMChunkLegacyName convert = reader->options.legacy_name ? reader->options.legacy_name : legacy_name;
        void *context = reader->options.legacy_name ? reader->options.context : reader;
        if (mm_chunk_serialized_name(reader->index, position, convert, context, scratch, &bytes, &count) != MM_CHUNK_OK ||
            !count || !mm_memory_stream_init(&stream, bytes, count))
            return MM_MOVIE_BAD_FILE;
        return receive(out, &stream.stream);
    }
    if (!reader->options.name || mm_chunk_at(&reader->chunks, position, &entry) != MM_CHUNK_OK)
        return MM_MOVIE_BAD_FILE;
    return reader->options.name(reader->archive, &entry, receive, out);
}

typedef struct EncodedName
{
    unsigned char bytes[MM_CHUNK_NAME_WIRE_BYTES];
    MMU32 count;
} EncodedName;

static int read_encoded_name(void *context, const MMReadStream *stream)
{
    EncodedName *name = context;
    if (stream->length > sizeof(name->bytes) || !mm_read_exact(stream, 0, name->bytes, stream->length))
        return MM_MOVIE_BAD_FILE;
    name->count = stream->length;
    return MM_MOVIE_OK;
}

int mm_archive_reader_title(MMArchiveReader *reader, MMU32 position, MMMovieTitle *title, const MMChunkTitleIO *codec)
{
    EncodedName name;
    name.count = 0;
    return mm_archive_reader_name(reader, position, read_encoded_name, &name) == MM_MOVIE_OK && name.count &&
           mm_movie_title_read_wire(title, name.bytes, name.count, codec);
}

static int display_utf8(const MMArchiveNameProfile *profile, const void *text, size_t units,
                         char *out, size_t capacity, size_t *written)
{
    if (profile->display_encoding)
        return mm_string_encoded_utf8(profile->text, text, units * profile->unit, profile->display_encoding,
                                      out, capacity, written);
    return mm_string_text_utf8(profile->text, text, units, profile->unit, out, capacity, written);
}

int mm_archive_reader_display_name(MMArchiveReader *reader, MMU32 position, const MMArchiveNameProfile *profile,
                                    MMArchiveName *name)
{
    if (!name || !profile || !profile->titles || !mm_movie_title_init(&name->native, profile->unit))
        return 0;
    name->utf8_bytes = 0;
    if (!mm_archive_reader_title(reader, position, &name->native, profile->titles))
        return 1;
    return display_utf8(profile, mm_movie_title_text(&name->native), name->native.count, name->utf8,
                         sizeof(name->utf8), &name->utf8_bytes) >= 0;
}

static int compare_catalog_links(const void *first, const void *second)
{
    const MMArchiveCatalogLink *a = first, *b = second;
    return mm_chunk_child_compare(&a->child, &b->child);
}

int mm_archive_reader_catalog(MMArchiveReader *reader, const MMArchiveNameProfile *profile, MMArchiveCatalogVisit visit,
                               void *context, MMChunkEntry *failed_parent)
{
    const MMChunkAccess *chunks = &reader->chunks;
    MMArchiveCatalogLink *links = NULL, *grown;
    MMArchiveCatalogRow row;
    MMU32 i, j, target, capacity = 0;
    int status = MM_ARCHIVE_CATALOG_OK;
    for (i = 0; i < chunks->count; ++i)
    {
        status = MM_ARCHIVE_CATALOG_ENTRY;
        if (mm_chunk_at(chunks, i, &row.entry) != MM_CHUNK_OK)
            goto done;
        if (visit && capacity < row.entry.child_count)
        {
            status = MM_ARCHIVE_CATALOG_MEMORY;
            if ((size_t)row.entry.child_count != row.entry.child_count ||
                (size_t)row.entry.child_count > (size_t)-1 / sizeof(*links))
                goto done;
            grown = realloc(links, (size_t)row.entry.child_count * sizeof(*links));
            if (!grown)
                goto done;
            links = grown;
            capacity = row.entry.child_count;
        }
        for (j = 0; j < row.entry.child_count; ++j)
        {
            MMChunkChild child;
            if (mm_chunk_child_at(chunks, i, j, &child) != MM_CHUNK_OK)
            {
                if (failed_parent)
                    *failed_parent = row.entry;
                status = MM_ARCHIVE_CATALOG_CHILD;
                goto done;
            }
            if (visit)
            {
                links[j].child = child;
                links[j].target_present = mm_chunk_find(chunks, child.type, child.number, &target) == MM_CHUNK_OK;
            }
        }
        status = MM_ARCHIVE_CATALOG_OK;
        if (!visit)
            continue;
        if (row.entry.child_count > 1)
            qsort(links, row.entry.child_count, sizeof(*links), compare_catalog_links);
        status = MM_ARCHIVE_CATALOG_TEXT;
        if (!mm_archive_reader_display_name(reader, i, profile, &row.name))
            goto done;
        row.links = links;
        status = MM_ARCHIVE_CATALOG_STOPPED;
        if (!visit(context, &row))
            goto done;
        status = MM_ARCHIVE_CATALOG_OK;
    }
    if (visit && !accept_read(reader))
        status = MM_ARCHIVE_CATALOG_REJECTED;
done:
    free(links);
    return status;
}

static int graph_name(void *context, const MMChunkEntry *entry, MMMovieReceiveBytes receive, void *out)
{
    MMArchiveReader *reader = (MMArchiveReader *)context;
    MMU32 position;
    if (mm_chunk_find(&reader->chunks, entry->type, entry->number, &position) != MM_CHUNK_OK)
        return MM_MOVIE_BAD_FILE;
    return mm_archive_reader_name(reader, position, receive, out);
}

MMMovieSessionGraph mm_archive_reader_graph(MMArchiveReader *reader)
{
    MMMovieSessionGraph graph;
    graph.context = reader;
    graph.access = graph_access;
    graph.read = graph_read;
    graph.payload = graph_payload;
    graph.name = graph_name;
    graph.stored = graph_stored;
    return graph;
}

static int directory_text(const MMArchiveNameProfile *profile, const void *text, MMU32 units,
                          char buffer[MM_STRING_UTF8_MAX + 1], MMArchiveNameView *name)
{
    name->text = buffer;
    name->bytes = 0;
    if (display_utf8(profile, text, units, buffer, MM_STRING_UTF8_MAX, &name->bytes) < 0)
        return 0;
    buffer[name->bytes] = '\0';
    return 1;
}

static size_t convert_source_name(void *context, const void *text, size_t bytes, int encoding,
                                  void *out, size_t capacity)
{
    const MMChunkTitleIO *titles = context;
    return titles->convert ? (size_t)titles->convert(titles->context, text, (MMU32)bytes, encoding, out, (MMU32)capacity)
                           : 0;
}

static int directory_source(MMArchiveReader *reader, const MMArchiveDirectorySink *sink, const MMMovieSourceName *row)
{
    const MMArchiveNameProfile *profile = sink->names;
    MMArchiveNameView name = {"", 0};
    unsigned short native[MM_STRING_MAX];
    char buffer[MM_STRING_UTF8_MAX + 1];
    if (!sink->source)
        return MM_ARCHIVE_DIRECTORY_OK;
    if (profile)
    {
        const MMArchiveReaderOptions *options = &reader->options;
        const MMChunkTitleIO *titles = profile->titles;
        const MMU32 units = mm_movie_source_name_text(row, titles ? titles->encoding : options->encoding, profile->unit,
                                                     titles ? convert_source_name : options->convert,
                                                     titles ? (void *)titles : options->context, native, MM_STRING_MAX);
        if (!directory_text(profile, native, units, buffer, &name))
            return MM_ARCHIVE_DIRECTORY_TEXT;
    }
    return sink->source(sink->context, row, &name) > 0 ? MM_ARCHIVE_DIRECTORY_OK : MM_ARCHIVE_DIRECTORY_CANCELLED;
}

static int default_source(MMArchiveReader *reader, const MMArchiveDirectorySink *sink, MMI32 id)
{
    MMMovieSourceName row = {0};
    row.id = id;
    row.encoding = MM_TEXT_WINDOWS;
    row.size = sizeof(MM_MOVIE_RETAIL_SOURCE_NAME) - 1;
    memcpy(row.bytes, MM_MOVIE_RETAIL_SOURCE_NAME, row.size);
    return directory_source(reader, sink, &row);
}

typedef struct DirectorySources
{
    MMArchiveReader *reader;
    const MMArchiveDirectorySink *sink;
    MMArchiveDirectoryError *error;
    int status;
} DirectorySources;

static int read_directory_sources(void *context, MMU32 position, const MMChunkEntry *entry,
                                  MMMovieReceiveBytes receive, void *out)
{
    DirectorySources *sources = context;
    MMReadStream stream;
    if (directory_payload(sources->reader, position, entry, &stream, sources->error) != MM_ARCHIVE_DIRECTORY_OK)
        return MM_MOVIE_IO;
    sources->error->position = position;
    return receive(out, &stream);
}

static int visit_directory_source(void *context, const MMMovieSourceName *row)
{
    DirectorySources *sources = context;
    sources->status = directory_source(sources->reader, sources->sink, row);
    return sources->status == MM_ARCHIVE_DIRECTORY_OK ? MM_MOVIE_OK : MM_MOVIE_IO;
}

static int directory_sources(MMArchiveReader *reader, const MMMovieSession *movie, const MMArchiveDirectorySink *sink,
                              MMArchiveDirectoryError *error)
{
    DirectorySources sources;
    MMMovieSourceVisit visit = {0};
    int status;
    sources.reader = reader;
    sources.sink = sink;
    sources.error = error;
    sources.status = MM_ARCHIVE_DIRECTORY_OK;
    visit.context = &sources;
    visit.visit = visit_directory_source;
    visit.read = read_directory_sources;
    visit.max_bytes = reader->options.max_string_bytes;
    status = mm_movie_session_visit_source_rows(movie, &visit);
    if (status == MM_MOVIE_OK || sources.status != MM_ARCHIVE_DIRECTORY_OK)
        return sources.status;
    switch (visit.stage)
    {
    case MM_MOVIE_SOURCES_LINK:
        return status == MM_MOVIE_ASSET_NOT_FOUND ? default_source(reader, sink, MM_MOVIE_RETAIL_SOURCE_ID) :
                                                   MM_ARCHIVE_DIRECTORY_SOURCE_LINK;
    case MM_MOVIE_SOURCES_PAYLOAD: return MM_ARCHIVE_DIRECTORY_PAYLOAD;
    case MM_MOVIE_SOURCES_LIMIT: return MM_ARCHIVE_DIRECTORY_SOURCE_LIMIT;
    case MM_MOVIE_SOURCES_TABLE:
        return status == MM_MOVIE_MEMORY ? MM_ARCHIVE_DIRECTORY_MEMORY : MM_ARCHIVE_DIRECTORY_SOURCE_TABLE;
    default: return MM_ARCHIVE_DIRECTORY_SOURCE_ROW;
    }
}

static int directory_scene(MMArchiveReader *reader, const MMArchiveDirectorySink *sink, MMMovieSceneOrder *order,
                           MMU32 slot, const MMMovieSessionScene *scene)
{
    const MMArchiveNameProfile *profile = sink->names;
    MMArchiveNameView name = {"", 0};
    MMArchiveName decoded;
    if (order)
    {
        MMMovieSceneSlot row;
        row.scene = *scene;
        row.slot = slot;
        order->storage.min_grow[0] = order->storage.buffers[0].capacity / 2;
        if (!mm_movie_scene_order_append(order, &row))
            return MM_ARCHIVE_DIRECTORY_MEMORY;
    }
    if (!sink->scene)
        return MM_ARCHIVE_DIRECTORY_OK;
    if (sink->scene_name_at || (profile && profile->titles))
    {
        MMU32 position;
        if (mm_chunk_find(&reader->chunks, MM_SCENE_CHUNK, scene->number, &position) != MM_CHUNK_OK)
            return MM_ARCHIVE_DIRECTORY_SCENE_NAME;
        if (sink->scene_name_at)
        {
            if (!sink->scene_name_at(sink->context, position, &name))
                return MM_ARCHIVE_DIRECTORY_SCENE_NAME;
        }
        else if (mm_archive_reader_display_name(reader, position, profile, &decoded))
        {
            name.text = decoded.utf8;
            name.bytes = decoded.utf8_bytes;
        }
    }
    return sink->scene(sink->context, slot, scene, &name) > 0 ? MM_ARCHIVE_DIRECTORY_OK : MM_ARCHIVE_DIRECTORY_CANCELLED;
}

static int directory_rows(MMArchiveReader *reader, const MMMovieSession *movie, const MMArchiveDirectorySink *sink,
                           MMMovieSceneOrder *order, MMU32 *scene_count, MMArchiveDirectoryError *error)
{
    MMMovieSessionScene scene;
    MMU32 cursor = 0, slot;
    int status;
    error->root = mm_movie_session_root(movie)->number;
    if (sink->root && sink->root(sink->context, error->root) <= 0)
        return MM_ARCHIVE_DIRECTORY_CANCELLED;
    while ((status = mm_movie_session_next_scene(movie, error, &cursor, &scene, &slot)) == MM_MOVIE_OK)
    {
        status = directory_scene(reader, sink, order, slot, &scene);
        if (status != MM_ARCHIVE_DIRECTORY_OK)
            return status;
        ++*scene_count;
    }
    if (status == MM_MOVIE_MEMORY)
        return MM_ARCHIVE_DIRECTORY_MEMORY;
    if (error->payload_status != MM_ARCHIVE_READ_OK)
        return MM_ARCHIVE_DIRECTORY_PAYLOAD;
    if (status != MM_MOVIE_SCENE_NOT_FOUND)
        return MM_ARCHIVE_DIRECTORY_SCENE;
    return directory_sources(reader, movie, sink, error);
}

static int admission_record_error(MMArchiveDirectoryError *error, MMU32 position, int status)
{
    error->position = position;
    error->payload_status = status;
    return MM_ARCHIVE_DIRECTORY_PAYLOAD;
}

static int rootless_scenes(MMArchiveReader *reader, const MMArchiveDirectorySink *sink, MMMovieSceneOrder *order, MMU32 *count,
                           MMArchiveDirectoryError *error)
{
    MMChunkEntry entry;
    MMU32 position;
    int status;
    while ((status = mm_chunk_type_at(&reader->chunks, MM_SCENE_CHUNK, *count, &entry, &position)) == MM_CHUNK_OK)
    {
        MMMovieSessionScene scene;
        MMArchiveRecord record;
        const int read = mm_archive_reader_record(reader, position, &record);
        if (read != MM_ARCHIVE_READ_OK)
            return admission_record_error(error, position, read);
        scene.number = entry.number;
        scene.first_frame = record.value.scene.first;
        scene.last_frame = record.value.scene.last;
        scene.transition = record.value.scene.transition;
        status = directory_scene(reader, sink, order, *count, &scene);
        if (status != MM_ARCHIVE_DIRECTORY_OK)
            return status;
        ++*count;
    }
    if (status != MM_CHUNK_NOT_FOUND)
        return MM_ARCHIVE_DIRECTORY_INDEX;
    return default_source(reader, sink, 1);
}

static void advance_actor_id(MMArchiveMovieIds *ids, MMI32 actor)
{
    if (actor >= 0 && (MMU32)actor >= ids->next_actor_id)
        ids->next_actor_id = (MMU32)actor + 1;
}

typedef struct DirectoryRollCall
{
    MMArchiveReader *reader;
    const MMArchiveMovieOpenSink *sink;
    MMArchiveMovieIds *ids;
    MMArchiveDirectoryError *error;
    MMU32 position;
    int status;
} DirectoryRollCall;

static int rollcall_names(const DirectoryRollCall *call, const MMReadStream *stream)
{
    const MMArchiveMovieOpenSink *sink = call->sink;
    MMArchiveDirectoryError *error = call->error;
    const MMU32 position = call->position;
    const MMMovieStringTable *table;
    MMMovieStringPage page;
    unsigned char order;
    MMU32 i;
    int status;
    if (!mm_read_exact(stream, 0, &order, 1))
        return admission_record_error(error, position, MM_ARCHIVE_INVALID_STRINGS);
    status = read_strings(call->reader, stream, &table);
    if (status != MM_ARCHIVE_READ_OK)
        return admission_record_error(error, position, status);
    mm_movie_string_table_page(table, 0, 0, &page);
    error->position = position;
    /* The previous reader admitted one final 128-entry page after 65536 rows. */
    if (page.total > 65536UL + 128)
        return MM_ARCHIVE_DIRECTORY_ROLLCALL_LIMIT;
    if (page.extra_bytes != MM_MOVIE_ACTOR_BYTES)
        return MM_ARCHIVE_DIRECTORY_OK;
    for (i = 0; i < page.total; ++i)
    {
        MMMovieStringRow row;
        MMMovieActor actor;
        if (!mm_movie_string_table_row(table, i, &row) ||
            mm_movie_decode_actor_row(row.extra, page.extra_bytes, !order, &actor, NULL) != MM_MOVIE_OK)
            return MM_ARCHIVE_DIRECTORY_ROLLCALL;
        advance_actor_id(call->ids, actor.actor_id);
        if (sink->actor_name)
        {
            MMArchiveNameView name = {"", 0};
            char buffer[MM_STRING_UTF8_MAX + 1];
            if (sink->directory.names && !directory_text(sink->directory.names, row.text, row.units, buffer, &name))
                return MM_ARCHIVE_DIRECTORY_TEXT;
            if (sink->actor_name(sink->directory.context, actor.actor_id, row.text, row.units, &name) <= 0)
                return MM_ARCHIVE_DIRECTORY_CANCELLED;
        }
    }
    return MM_ARCHIVE_DIRECTORY_OK;
}

static int receive_rollcall(void *context, const MMReadStream *stream)
{
    DirectoryRollCall *call = context;
    call->status = rollcall_names(call, stream);
    return call->status == MM_ARCHIVE_DIRECTORY_OK ? MM_MOVIE_OK : MM_MOVIE_IO;
}

static int read_rollcall(void *context, MMU32 position, const MMChunkEntry *entry, MMMovieReceiveBytes receive)
{
    DirectoryRollCall *call = context;
    MMReadStream stream;
    const int status = read_payload(call->reader, position, entry, &stream);
    if (status != MM_ARCHIVE_READ_OK)
    {
        call->status = admission_record_error(call->error, position, status);
        return MM_MOVIE_IO;
    }
    call->position = position;
    return receive(context, &stream);
}

static int movie_rollcall(MMArchiveReader *reader, const MMMovieSession *movie, const MMArchiveMovieOpenSink *sink,
                           MMArchiveMovieIds *ids, MMArchiveDirectoryError *error)
{
    DirectoryRollCall call;
    MMU32 cursor = 0;
    int status;
    call.reader = reader;
    call.sink = sink;
    call.ids = ids;
    call.error = error;
    call.status = MM_ARCHIVE_DIRECTORY_OK;
    do
    {
        status = mm_movie_session_visit_rollcall(movie, &cursor, &call, read_rollcall, receive_rollcall);
    } while (status == MM_MOVIE_OK);
    if (call.status != MM_ARCHIVE_DIRECTORY_OK)
        return call.status;
    if (status == MM_MOVIE_ROLLCALL_NOT_FOUND)
        return MM_ARCHIVE_DIRECTORY_ROLLCALL;
    return status == MM_MOVIE_ASSET_NOT_FOUND ? MM_ARCHIVE_DIRECTORY_OK : MM_ARCHIVE_DIRECTORY_INDEX;
}

static void advance_chunk_number(MMU32 number, MMU32 *next, int *exhausted)
{
    if (number == 0xffffffffUL)
        *exhausted = 1;
    else if (number >= *next)
        *next = number + 1;
}

void mm_archive_movie_ids_merge(MMArchiveMovieIds *ids, const MMArchiveMovieIds *floor)
{
    if (floor->next_scene > ids->next_scene)
        ids->next_scene = floor->next_scene;
    if (floor->next_actor_chunk > ids->next_actor_chunk)
        ids->next_actor_chunk = floor->next_actor_chunk;
    if (floor->next_actor_id > ids->next_actor_id)
        ids->next_actor_id = floor->next_actor_id;
    ids->scene_exhausted |= floor->scene_exhausted;
    ids->actor_chunk_exhausted |= floor->actor_chunk_exhausted;
}

void mm_archive_movie_ids_note_scene(MMArchiveMovieIds *ids, MMU32 number)
{
    advance_chunk_number(number, &ids->next_scene, &ids->scene_exhausted);
}

int mm_archive_movie_ids_peek_scene(const MMArchiveMovieIds *ids, MMU32 *number)
{
    if (ids->scene_exhausted)
        return 0;
    *number = ids->next_scene;
    return 1;
}

int mm_archive_movie_ids_peek_actor(const MMArchiveMovieIds *ids, MMU32 *number, MMI32 *actor)
{
    if (ids->actor_chunk_exhausted || ids->next_actor_id > 0x7fffffffUL)
        return 0;
    *number = ids->next_actor_chunk;
    *actor = (MMI32)ids->next_actor_id;
    return 1;
}

void mm_archive_movie_ids_note_actor(MMArchiveMovieIds *ids, MMU32 number, MMI32 actor)
{
    advance_chunk_number(number, &ids->next_actor_chunk, &ids->actor_chunk_exhausted);
    advance_actor_id(ids, actor);
}

static int movie_ids(MMArchiveReader *reader, MMArchiveMovieIds *ids, MMArchiveDirectoryError *error)
{
    MMU32 i;
    for (i = 0; i < reader->chunks.count; ++i)
    {
        MMChunkEntry entry;
        if (mm_chunk_at(&reader->chunks, i, &entry) != MM_CHUNK_OK)
            return MM_ARCHIVE_DIRECTORY_INDEX;
        if (entry.type == MM_SCENE_CHUNK)
            mm_archive_movie_ids_note_scene(ids, entry.number);
        if (entry.type == ACTOR_TYPE)
        {
            MMArchiveRecord record;
            const int status = mm_archive_reader_record(reader, i, &record);
            if (status != MM_ARCHIVE_READ_OK)
                return admission_record_error(error, i, status);
            mm_archive_movie_ids_note_actor(ids, entry.number, record.value.actor.id);
        }
    }
    return MM_ARCHIVE_DIRECTORY_OK;
}

typedef struct DirectoryAdmission
{
    MMArchiveReader *reader;
    const MMArchiveDirectorySink *sink;
    const MMArchiveMovieOpenSink *open;
    MMArchiveDirectoryError *error;
    MMMovieSceneOrder *order;
    MMArchiveMovieIds ids;
    int allow_empty, status;
} DirectoryAdmission;

static int prepare_directory(void *context, const MMMovieSession *movie)
{
    DirectoryAdmission *directory = context;
    MMArchiveReader *reader = directory->reader;
    MMU32 scenes = 0;
    int status;
    if (movie)
        status = directory_rows(reader, movie, directory->sink, directory->order, &scenes, directory->error);
    else if (directory->open)
        status = rootless_scenes(reader, directory->sink, directory->order, &scenes, directory->error);
    else
        status = directory->order ? MM_ARCHIVE_DIRECTORY_ROOT : MM_ARCHIVE_DIRECTORY_OK;
    if (directory->open && status == MM_ARCHIVE_DIRECTORY_OK)
    {
        if (movie)
            status = movie_rollcall(reader, movie, directory->open, &directory->ids, directory->error);
        if (status == MM_ARCHIVE_DIRECTORY_OK)
            status = (scenes || (directory->allow_empty && movie)) ? movie_ids(reader, &directory->ids, directory->error) :
                                                                    MM_ARCHIVE_DIRECTORY_NO_SCENES;
    }
    directory->status = status;
    return status == MM_ARCHIVE_DIRECTORY_OK;
}

static int read_directory(MMArchiveReader *reader, const MMArchiveDirectorySink *sink,
                          const MMArchiveMovieOpenSink *open, MMArchiveMovieIds *ids, MMArchiveDirectoryError *error,
                          int allow_empty, MMMovieSceneOrder *order)
{
    const MMMovieSessionGraph graph = mm_archive_reader_graph(reader);
    DirectoryAdmission directory = {0};
    MMMovieSessionAdmission admission = {NULL, prepare_directory, 1, {0}};
    int status;
    directory.reader = reader;
    directory.sink = sink;
    directory.open = open;
    directory.error = error;
    directory.order = order;
    directory.allow_empty = allow_empty;
    admission.context = &directory;
    error->root = error->position = 0xffffffffUL;
    error->payload_status = MM_ARCHIVE_READ_OK;
    /* The reader owns the backing and the session borrows it from the reader. */
    status = mm_movie_session_bind_graph(&reader->movie, &graph, error, reader->movie ? NULL : &error->root, &admission);
    switch (status)
    {
    case MM_MOVIE_OK:
        if (ids)
            *ids = directory.ids;
        return MM_ARCHIVE_DIRECTORY_OK;
    case MM_MOVIE_SESSION_REJECTED:
        return directory.status;
    case MM_MOVIE_MEMORY:
        return MM_ARCHIVE_DIRECTORY_MEMORY;
    default:
        return error->payload_status == MM_ARCHIVE_READ_OK ? MM_ARCHIVE_DIRECTORY_ROOT : MM_ARCHIVE_DIRECTORY_PAYLOAD;
    }
}

int mm_archive_reader_directory(MMArchiveReader *reader, const MMArchiveDirectorySink *sink,
                                MMArchiveDirectoryError *error)
{
    return read_directory(reader, sink, NULL, NULL, error, 0, NULL);
}

int mm_archive_reader_movie_open(MMArchiveReader *reader, const MMArchiveMovieOpenSink *sink, MMArchiveMovieIds *ids,
                                 MMArchiveDirectoryError *error)
{
    return read_directory(reader, &sink->directory, sink, ids, error, 0, NULL);
}

int mm_archive_reader_scene_order(MMArchiveReader *reader, const MMArchiveMovieOpenSink *open,
                                  MMMovieSceneOrder *out, MMArchiveMovieIds *ids, MMArchiveDirectoryError *error)
{
    const MMArchiveDirectorySink ignore = {0};
    MMMovieSceneOrder staged;
    int status;
    if (!mm_movie_scene_order_init(&staged, &out->storage.allocator))
        return MM_ARCHIVE_DIRECTORY_MEMORY;
    status = read_directory(reader, open ? &open->directory : &ignore, open, open ? ids : NULL, error, 0, &staged);
    if (status == MM_ARCHIVE_DIRECTORY_OK)
    {
        const MMMovieSceneOrder previous = *out;
        staged.ready = 1;
        *out = staged;
        staged = previous;
    }
    mm_movie_scene_order_dispose(&staged);
    return status;
}

int mm_archive_reader_movie_edit_ids(MMArchiveReader *reader, MMArchiveMovieIds *ids, MMArchiveDirectoryError *error)
{
    const MMArchiveMovieOpenSink sink = {0};
    return read_directory(reader, &sink.directory, &sink, ids, error, 1, NULL);
}

MMMovieSession *mm_archive_reader_movie(const MMArchiveReader *reader)
{
    return reader ? reader->movie : NULL;
}
