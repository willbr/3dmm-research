#include "movie_session_internal.h"
#include "mm/string_ops.h"
#include "mm/text.h"
#include "mm/wide.h"
#include <stdlib.h>
#include <string.h>

typedef struct Utf8Name
{
    char bytes[MM_MOVIE_SOURCE_NAME_BYTES];
    size_t written;
} Utf8Name;

static int append_name(void *context, const char *bytes, size_t count)
{
    Utf8Name *name = context;
    if (count >= sizeof(name->bytes) - name->written)
        return 0;
    memcpy(name->bytes + name->written, bytes, count);
    name->written += count;
    return 1;
}

int mm_movie_source_table_open(const MMReadStream *stream, MMU32 max_bytes, MMMovieSourceTable *out)
{
    MMCollectionHeader header;
    MMMovieSourceTable table;
    int status;
    if (!out)
        return MM_MOVIE_BAD_FILE;
    status = mm_movie_validate_strings(stream, max_bytes);
    if (status != MM_MOVIE_OK)
        return status;
    status = mm_collection_header_read(stream, MM_COLLECTION_STRINGS, 0, &header);
    if (status != MM_STORAGE_OK || header.width != 8)
        return status == MM_STORAGE_IO ? MM_MOVIE_IO : MM_MOVIE_BAD_FILE;
    table.stream = stream;
    table.count = header.count;
    table.strings_offset = header.header_bytes;
    table.rows_offset = header.header_bytes + header.first_bytes;
    table.unit = header.system == MM_TEXT_UTF16_BE || header.system == MM_TEXT_UTF16_LE ? 2 : 1;
    table.big_endian = header.big_endian;
    table.encoding = header.system;
    *out = table;
    return MM_MOVIE_OK;
}

static int row_header(const MMMovieSourceTable *table, MMU32 row, MMU32 *offset, MMI32 *sid)
{
    unsigned char bytes[8];
    if (!table || row >= table->count)
        return MM_MOVIE_ASSET_NOT_FOUND;
    if (!mm_read_exact(table->stream, table->rows_offset + row * sizeof(bytes), bytes, sizeof(bytes)))
        return MM_MOVIE_IO;
    *offset = table->strings_offset + mm_session_word(bytes, table->big_endian);
    *sid = mm_signed_word(mm_session_word(bytes + 4, table->big_endian));
    return MM_MOVIE_OK;
}

static int read_name(const MMMovieSourceTable *table, MMU32 offset, MMI32 sid, MMMovieSourceName *out)
{
    MMMovieSourceName name;
    unsigned char length[2];
    MMU32 count;
    if (!mm_read_exact(table->stream, offset, length, table->unit))
        return MM_MOVIE_IO;
    count = table->unit == 1 ? length[0] : table->encoding == MM_TEXT_UTF16_BE
                                          ? (MMU32)length[0] * 256 + length[1]
                                          : (MMU32)length[1] * 256 + length[0];
    if (count > 255)
        return MM_MOVIE_BAD_FILE;
    memset(&name, 0, sizeof(name));
    name.id = sid;
    name.encoding = table->encoding;
    name.size = count * table->unit;
    if (!mm_read_exact(table->stream, offset + table->unit, name.bytes, name.size))
        return MM_MOVIE_IO;
    *out = name;
    return MM_MOVIE_OK;
}

int mm_movie_source_table_at(const MMMovieSourceTable *table, MMU32 row, MMMovieSourceName *out)
{
    MMU32 offset;
    MMI32 sid;
    int status;
    if (!out)
        return MM_MOVIE_BAD_FILE;
    status = row_header(table, row, &offset, &sid);
    return status == MM_MOVIE_OK ? read_name(table, offset, sid, out) : status;
}

int mm_movie_source_table_visit(const MMMovieSourceTable *table, void *context, MMMovieSourceVisitor visit)
{
    MMMovieSourceName row;
    MMU32 i;
    int status = MM_MOVIE_OK;
    if (!table || !visit)
        return MM_MOVIE_BAD_FILE;
    for (i = 0; status == MM_MOVIE_OK && i < table->count; ++i)
    {
        status = mm_movie_source_table_at(table, i, &row);
        if (status == MM_MOVIE_OK)
            status = visit(context, &row);
    }
    return status;
}

static int visit_source_payload(void *context, const MMReadStream *stream)
{
    MMMovieSourceVisit *sources = context;
    MMMovieSourceTable table;
    int status;
    if (stream && stream->length > sources->max_bytes)
    {
        sources->stage = MM_MOVIE_SOURCES_LIMIT;
        return MM_MOVIE_BAD_FILE;
    }
    sources->stage = MM_MOVIE_SOURCES_TABLE;
    status = mm_movie_source_table_open(stream, sources->max_bytes, &table);
    if (status != MM_MOVIE_OK)
        return status;
    sources->stage = MM_MOVIE_SOURCES_ROWS;
    return mm_movie_source_table_visit(&table, sources->context, sources->visit);
}

int mm_movie_session_visit_source_rows(const MMMovieSession *movie, MMMovieSourceVisit *sources)
{
    MMChunkEntry entry;
    MMU32 position;
    int status;
    if (!sources)
        return MM_MOVIE_BAD_FILE;
    sources->stage = MM_MOVIE_SOURCES_LINK;
    if (!movie || !sources->visit)
        return MM_MOVIE_BAD_FILE;
    status = mm_movie_session_source_table(movie, &entry, &position);
    if (status != MM_MOVIE_OK)
        return status;
    sources->stage = MM_MOVIE_SOURCES_PAYLOAD;
    if (sources->read)
        return sources->read(sources->context, position, &entry, visit_source_payload, sources);
    return movie->graph.payload ? movie->graph.payload(movie->graph.context, &entry, visit_source_payload, sources) :
                                 MM_MOVIE_BAD_FILE;
}

int mm_movie_session_visit_sources(const MMMovieSession *movie, MMU32 max_bytes, void *context,
                                   MMMovieSourceVisitor visit)
{
    MMMovieSourceVisit sources = {0};
    sources.context = context;
    sources.visit = visit;
    sources.max_bytes = max_bytes;
    return mm_movie_session_visit_source_rows(movie, &sources);
}

int mm_movie_source_name_utf8(const MMMovieSourceName *row, char out[MM_MOVIE_SOURCE_NAME_BYTES])
{
    unsigned short units[255];
    Utf8Name name;
    size_t count;
    if (!row || !out || row->size > sizeof(row->bytes))
        return MM_MOVIE_BAD_FILE;
    count = mm_text_utf16(NULL, row->bytes, row->size, row->encoding, units, sizeof(units) / sizeof(units[0]));
    name.written = 0;
    if (!count || !mm_text_encode_utf8(units, count, &name, append_name))
        return MM_MOVIE_BAD_FILE;
    name.bytes[name.written] = 0;
    memcpy(out, name.bytes, strlen(name.bytes) + 1);
    return MM_MOVIE_OK;
}

MMU32 mm_movie_source_name_text(const MMMovieSourceName *row, int encoding, unsigned unit,
                                 MMStringConvert convert, void *context, void *text, MMU32 capacity)
{
    size_t count;
    unsigned source_unit;
    if (!row || row->size > sizeof(row->bytes) || (unit != 1 && unit != 2) || !text)
        return 0;
    source_unit = row->encoding == MM_TEXT_UTF16_BE || row->encoding == MM_TEXT_UTF16_LE ? 2 :
                  row->encoding == MM_TEXT_MAC || row->encoding == MM_TEXT_WINDOWS ? 1 : 0;
    if (source_unit == unit)
    {
        count = row->size / unit;
        if (count > capacity)
            count = capacity;
        memcpy(text, row->bytes, count * unit);
        mm_string_translate(text, (MMU32)count, unit, row->encoding, encoding, 1);
        return (MMU32)count;
    }
    count = convert ? convert(context, row->bytes, row->size, row->encoding, text, capacity) : 0;
    return count <= capacity ? (MMU32)count : 0;
}

typedef struct FindSource
{
    MMI32 id;
    char *name;
} FindSource;

static int find_source(void *context, const MMReadStream *stream)
{
    const FindSource *source = context;
    MMMovieSourceTable table;
    MMMovieSourceName row;
    MMU32 offset, i;
    MMI32 id;
    int status = mm_movie_source_table_open(stream, 0x7fffffffUL, &table);
    if (status != MM_MOVIE_OK)
        return status;
    for (i = 0; i < table.count; ++i)
    {
        status = row_header(&table, i, &offset, &id);
        if (status != MM_MOVIE_OK)
            return status;
        if (id != source->id)
            continue;
        status = read_name(&table, offset, id, &row);
        if (status != MM_MOVIE_OK)
            return status;
        return mm_movie_source_name_utf8(&row, source->name);
    }
    return MM_MOVIE_ASSET_NOT_FOUND;
}

int mm_movie_session_source_name(const MMMovieSession *movie, MMI32 source, char *name)
{
    MMChunkEntry entry;
    MMU32 position;
    FindSource lookup;
    int status;
    if (!movie || !movie->graph.payload || !name || source <= 0)
        return MM_MOVIE_BAD_FILE;
    status = mm_movie_session_source_table(movie, &entry, &position);
    if (status == MM_MOVIE_ASSET_NOT_FOUND)
    {
        if (source != MM_MOVIE_RETAIL_SOURCE_ID)
            return MM_MOVIE_ASSET_NOT_FOUND;
        memcpy(name, MM_MOVIE_RETAIL_SOURCE_NAME, sizeof(MM_MOVIE_RETAIL_SOURCE_NAME));
        return MM_MOVIE_OK;
    }
    if (status != MM_MOVIE_OK)
        return status;
    lookup.id = source;
    lookup.name = name;
    return movie->graph.payload(movie->graph.context, &entry, find_source, &lookup);
}
