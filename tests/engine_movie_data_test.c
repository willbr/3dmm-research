#include "mm/movie_data.h"
#include "mm/text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(int condition, int line)
{
    if (!condition)
    {
        fprintf(stderr, "Movie C89 check failed at line %d\n", line);
        exit(1);
    }
}
#define CHECK(value) check((value), __LINE__)

static void put16(unsigned char *bytes, unsigned int value, int big)
{
    bytes[big ? 1 : 0] = (unsigned char)value;
    bytes[big ? 0 : 1] = (unsigned char)(value >> 8);
}
static void put32(unsigned char *bytes, MMU32 value, int big)
{
    int index;
    for (index = 0; index < 4; ++index)
        bytes[big ? 3 - index : index] = (unsigned char)(value >> (index * 8));
}
typedef struct ReadProbe
{
    int calls, fail;
    unsigned char bytes[64];
} ReadProbe;
static int read_probe(void *context, MMU32 offset, void *bytes, size_t count)
{
    ReadProbe *probe = (ReadProbe *)context;
    ++probe->calls;
    if (probe->fail)
        return 0;
    memcpy(bytes, probe->bytes + offset, count);
    return 1;
}
static void streams(void)
{
    ReadProbe probe;
    MMReadStream stream;
    MMReadSlice slice, nested;
    MMMemoryStream memory;
    unsigned char bytes[4];
    memset(&probe, 0, sizeof(probe));
    probe.bytes[13] = 42;
    stream.context = &probe;
    stream.length = 64;
    stream.read_at = read_probe;
    CHECK(!mm_read_exact(&stream, 65, bytes, 0));
    CHECK(!mm_read_exact(&stream, 0xffffffffUL, bytes, 4));
    CHECK(!mm_read_exact(&stream, 63, bytes, 4));
    CHECK(!mm_read_exact(&stream, 0, NULL, 1));
    CHECK(mm_read_exact(&stream, 64, NULL, 0));
    CHECK(probe.calls == 0);
    CHECK(mm_read_slice_init(&slice, &stream, 10, 8));
    CHECK(mm_read_slice_init(&nested, &slice.stream, 2, 4));
    CHECK(mm_read_exact(&nested.stream, 1, bytes, 1) && bytes[0] == 42);
    CHECK(!mm_read_exact(&nested.stream, 3, bytes, 2));
    CHECK(probe.calls == 1);
    CHECK(!mm_read_slice_init(&nested, &stream, 0xfffffff0UL, 32));
    CHECK(nested.stream.length == 4 && nested.offset == 2);
    CHECK(!mm_read_slice_init(&nested, &nested.stream, 0, 1));
    probe.fail = 1;
    CHECK(!mm_read_exact(&nested.stream, 0, bytes, 1));
    CHECK(probe.calls == 2);
    CHECK(mm_memory_stream_init(&memory, probe.bytes, sizeof(probe.bytes)));
    CHECK(!mm_memory_stream_init(&memory, NULL, 1));
    CHECK(memory.stream.length == sizeof(probe.bytes));
}
static void headers(void)
{
    int big, current, back, result;
    const int versions[] = {-32768, -1, 0, 1, 2, 3, 32767};
    unsigned char bytes[9];
    MMMemoryStream memory;
    MMMovieHeader header;
    ReadProbe probe;
    MMReadStream failing;
    for (big = 0; big <= 1; ++big)
        for (current = 0; current < 7; ++current)
            for (back = 0; back < 7; ++back)
            {
                put16(bytes, 1, big);
                put16(bytes + 2, 0x0303, big);
                put16(bytes + 4, (unsigned int)versions[current], big);
                put16(bytes + 6, (unsigned int)versions[back], big);
                CHECK(mm_memory_stream_init(&memory, bytes, 8));
                header.system = 1234;
                result = mm_movie_read_header(&memory.stream, &header);
                CHECK(result ==
                      (versions[current] >= 1 && versions[back] <= 2 ? MM_MOVIE_OK : MM_MOVIE_BAD_VERSION));
                if (result == MM_MOVIE_OK)
                    CHECK(header.current_version == versions[current] && header.backward_version == versions[back] &&
                          header.big_endian == big && header.system == 0x0303);
                else
                    CHECK(header.system == 1234);
            }
    CHECK(mm_memory_stream_init(&memory, bytes, 7));
    CHECK(mm_movie_read_header(&memory.stream, &header) == MM_MOVIE_BAD_FILE);
    CHECK(mm_memory_stream_init(&memory, bytes, 9));
    CHECK(mm_movie_read_header(&memory.stream, &header) == MM_MOVIE_BAD_FILE);
    CHECK(mm_memory_stream_init(&memory, bytes, 8));
    bytes[0] = bytes[1] = 0;
    CHECK(mm_movie_read_header(&memory.stream, &header) == MM_MOVIE_BAD_FILE);
    memset(&probe, 0, sizeof(probe));
    probe.fail = 1;
    failing.context = &probe;
    failing.length = 8;
    failing.read_at = read_probe;
    CHECK(mm_movie_read_header(&failing, &header) == MM_MOVIE_IO);
}
static void actors(void)
{
    const MMI32 ids[] = {-1, -2, -749027345L, (-2147483647L - 1), 0, 2147483646L, 2147483647L};
    unsigned char bytes[28];
    MMMemoryStream memory;
    MMMovieActor actor;
    MMU32 reserved;
    MMI32 limit;
    int big, index, bad_source, result;
    for (big = 0; big <= 1; ++big)
        for (index = 0; index < 7; ++index)
            for (bad_source = 0; bad_source <= 1; ++bad_source)
            {
                put32(bytes, (MMU32)ids[index], big);
                put32(bytes + 4, (MMU32)-3, big);
                put32(bytes + 8, 0xabcdef01UL, big);
                put32(bytes + 12, bad_source ? 0xffffffffUL : 0, big);
                put32(bytes + 16, 0xdeadbeefUL, big);
                put32(bytes + 20, 0x544d504cUL, big);
                put32(bytes + 24, 0x12345678UL, big);
                mm_movie_actor_fields(bytes, big, &actor, &reserved);
                CHECK(actor.actor_id == ids[index] && actor.source_id == (bad_source ? -1 : 0) &&
                      actor.reference_count == -3 && reserved == 0xdeadbeefUL);
                CHECK(mm_memory_stream_init(&memory, bytes, sizeof(bytes)));
                actor.actor_id = 123;
                limit = 7;
                result = mm_movie_read_actor(&memory.stream, big, &actor, &limit);
                if (bad_source || ids[index] == -1 || ids[index] == 2147483647L)
                    CHECK(result == MM_MOVIE_BAD_FILE && limit == 7 && actor.actor_id == 123);
                else
                {
                    CHECK(result == MM_MOVIE_OK && actor.actor_id == ids[index] && actor.reference_count == -3);
                    CHECK(actor.browser_flags == 0xabcdef01UL && actor.source_id == 0 &&
                          actor.template_type == 0x544d504cUL && actor.template_number == 0x12345678UL);
                    CHECK(limit == (ids[index] >= 7 ? ids[index] + 1 : 7));
                }
            }
}
static size_t convert_to_ansi(void *context, const void *input, size_t bytes, int encoding,
                              void *output, size_t capacity)
{
    (void)context;
    return mm_text_ansi(NULL, input, bytes, encoding, (char *)output, capacity);
}

static void strings(void)
{
    unsigned char bytes[64];
    MMMemoryStream memory;
    MMReadStream failing;
    ReadProbe probe;
    MMMovieStringTable *table = NULL;
    MMMovieStringPage page;
    MMMovieStringRow row;
    int big, encoding, wide;
    unsigned int encodings[] = {0x0202, 0x0303, 0x0404, 0x0505};
    MMU32 string_bytes;
    for (big = 0; big <= 1; ++big)
        for (encoding = 0; encoding < 4; ++encoding)
        {
            memset(bytes, 0, sizeof(bytes));
            wide = encoding >= 2;
            string_bytes = wide ? 4 : 2;
            put16(bytes, 1, big);
            put16(bytes + 2, encodings[encoding], big);
            put32(bytes + 4, 32, big);
            put32(bytes + 8, 1, big);
            put32(bytes + 12, string_bytes, big);
            put32(bytes + 16, 0xffffffffUL, big);
            if (wide)
            {
                put16(bytes + 20, 1, encoding == 2);
                put16(bytes + 22, 'A', encoding == 2);
            }
            else
            {
                bytes[20] = 1;
                bytes[21] = 'A';
            }
            put32(bytes + 20 + string_bytes, 0, big);
            CHECK(mm_memory_stream_init(&memory, bytes, 20 + string_bytes + 32));
            CHECK(mm_movie_validate_strings(&memory.stream, 64) == MM_MOVIE_OK);
            CHECK(mm_movie_validate_strings(&memory.stream, 20) == MM_MOVIE_BAD_FILE);
            bytes[20 + string_bytes + 4] = 0xff;
            CHECK(mm_movie_string_table_open(&memory.stream, 64, MM_TEXT_WINDOWS, convert_to_ansi, NULL, &table) ==
                  MM_MOVIE_OK);
            /* An entry pointing into a string must not reach the legacy reader. */
            put32(bytes + 20 + string_bytes, wide ? 2 : 1, big);
            CHECK(mm_movie_validate_strings(&memory.stream, 64) == MM_MOVIE_BAD_FILE);
            put32(bytes + 20 + string_bytes, 0, big);
            bytes[wide && encoding == 2 ? 23 : wide ? 22 : 21] = 0;
            CHECK(mm_movie_validate_strings(&memory.stream, 64) == MM_MOVIE_BAD_FILE);
            CHECK(mm_movie_string_table_row(table, 0, &row) && row.units == 1 && *(const char *)row.text == 'A');
            CHECK(row.extra[0] == 0xff);
            CHECK(!mm_movie_string_table_row(table, 1, &row));
            mm_movie_string_table_page(table, 0, 128, &page);
            CHECK(page.total == 1 && page.extra_bytes == 28 && page.first == 0 && page.count == 1);
            mm_movie_string_table_page(table, (MMU32)0xffffffffUL, (MMU32)0xffffffffUL, &page);
            CHECK(page.first == 1 && page.count == 0);
            mm_movie_string_table_close(table);
            table = NULL;
        }
    /* Overflowing index counts/strides and truncated strings are rejected. */
    put32(bytes + 4, 0xfffffffcUL, 1);
    CHECK(mm_movie_validate_strings(&memory.stream, 64) == MM_MOVIE_BAD_FILE);
    memset(bytes, 0, sizeof(bytes));
    put16(bytes, 1, 0);
    put16(bytes + 2, 0x0303, 0);
    put32(bytes + 4, 4, 0);
    put32(bytes + 16, 0xffffffffUL, 0);
    CHECK(mm_memory_stream_init(&memory, bytes, 20));
    CHECK(mm_movie_validate_strings(&memory.stream, 64) == MM_MOVIE_OK);
    CHECK(mm_movie_string_table_open(&memory.stream, 64, MM_TEXT_WINDOWS, NULL, NULL, &table) == MM_MOVIE_OK);
    mm_movie_string_table_page(table, 0, 128, &page);
    CHECK(page.total == 0 && page.extra_bytes == 0 && page.count == 0);
    mm_movie_string_table_close(table);
    table = NULL;
    memset(&probe, 0, sizeof(probe));
    probe.fail = 1;
    failing.context = &probe;
    failing.length = 20;
    failing.read_at = read_probe;
    CHECK(mm_movie_validate_strings(&failing, 64) == MM_MOVIE_IO);
    CHECK(mm_movie_string_table_open(&failing, 64, MM_TEXT_WINDOWS, NULL, NULL, &table) == MM_MOVIE_IO && !table);
}
int main(void)
{
    streams();
    headers();
    actors();
    strings();
    return 0;
}
