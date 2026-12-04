/* Licensed under the MIT License. */
#include "mm/vmm_wire.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const unsigned char fixture[] = {
    'v', '3', 'd', 'm', 'm', 1, 2, 0, 0, 0,
    0, 0, 0, 0, 4, 0, 'b', 'a', 's', 'e',
    3, 0, 0, 0, 2, 0, 'V', 0xe9,
    0xf0, 0x0b, 7, 8, 9, 0xfe, 0xeb, 'C', 'H', 'N', '2', 1, 2
};
enum { ARCHIVE_START = 30, ARCHIVE_END = 33, MOVIE_START = 35 };

static int read_fixture(void *context, MMWide offset, void *bytes, size_t count)
{
    assert(offset.high == 0 && offset.low < sizeof(fixture) && count <= sizeof(fixture) - offset.low);
    memcpy(bytes, (const unsigned char *)context + offset.low, count);
    return 1;
}

static int read_probe(void *context, MMWide offset, void *bytes, size_t count)
{
    unsigned *signature_reads = context;
    if (!offset.high && !offset.low && ++*signature_reads != 1)
        return 0;
    if (offset.high || offset.low > sizeof(fixture) || count > sizeof(fixture) - offset.low)
        return 0;
    memcpy(bytes, fixture + offset.low, count);
    return 1;
}

static int read_sparse(void *context, MMWide offset, void *bytes, size_t count)
{
    if (offset.high == 0 && offset.low < ARCHIVE_START && count <= ARCHIVE_START - offset.low)
        return read_fixture(context, offset, bytes, count);
    /* The only reads in the second word are the end marker and the movie magic. */
    assert(offset.high == 1 && offset.low >= ARCHIVE_START - 1 && offset.low <= ARCHIVE_START + 1);
    memcpy(bytes, fixture + ARCHIVE_END + (offset.low - (ARCHIVE_START - 1)), count);
    return 1;
}

typedef struct Output
{
    unsigned char bytes[sizeof(fixture)];
    size_t length, limit;
    int begins, archives, movies;
} Output;

static int begin(void *context)
{
    Output *out = (Output *)context;
    ++out->begins;
    out->length = 0;
    return 1;
}

static int write_bytes(void *context, const void *bytes, size_t count)
{
    Output *out = (Output *)context;
    if (count > out->limit - out->length) return 0;
    memcpy(out->bytes + out->length, bytes, count);
    out->length += count;
    return 1;
}

static int copy_archive(void *context, size_t index)
{
    Output *out = (Output *)context;
    assert(index == 1);
    ++out->archives;
    return write_bytes(context, fixture + ARCHIVE_START, ARCHIVE_END - ARCHIVE_START);
}

static int copy_movie(void *context)
{
    Output *out = (Output *)context;
    ++out->movies;
    return write_bytes(context, fixture + MOVIE_START, sizeof(fixture) - MOVIE_START);
}

typedef struct TransferTrace
{
    MMWide start;
    MMU32 read_bytes, written_bytes;
    int reads, writes, fail_read, fail_write, stop_after_write;
} TransferTrace;

static int read_block(void *context, MMWide offset, void *bytes, size_t count)
{
    TransferTrace *trace = context;
    MMWide progress;
    unsigned char *block = bytes;
    size_t i;
    progress.low = trace->read_bytes;
    progress.high = 0;
    assert(mm_wide_compare(offset, mm_wide_add(trace->start, progress)) == 0);
    if (++trace->reads == trace->fail_read)
        return 0;
    for (i = 0; i < count; ++i)
        block[i] = (unsigned char)(offset.low + i);
    trace->read_bytes += (MMU32)count;
    return 1;
}

static int write_block(void *context, const void *bytes, size_t count)
{
    TransferTrace *trace = context;
    const unsigned char *block = bytes;
    size_t i;
    if (++trace->writes == trace->fail_write)
        return 0;
    for (i = 0; i < count; ++i)
        assert(block[i] == (unsigned char)(trace->start.low + trace->written_bytes + i));
    trace->written_bytes += (MMU32)count;
    return 1;
}

static int stop_transfer(void *context)
{
    const TransferTrace *trace = context;
    return trace->stop_after_write && trace->writes;
}

static void range_transfers(void)
{
    const MMWide start = {0xfffffff0UL, 1}, amount = {65536UL + 19, 0}, negative = {0, -1}, empty = {0, 0};
    const MMWide end = mm_wide_add(start, amount);
    const MMWide too_long = mm_wide_add(amount, mm_wide_i32(1));
    const TransferTrace initial = {{0xfffffff0UL, 1}, 0, 0, 0, 0, 0, 0, 0};
    TransferTrace trace = initial;
    MMVmmReader reader = {NULL, {0, 0}, read_block};
    MMVmmTransfer transfer = {NULL, write_block, stop_transfer};
    reader.context = transfer.context = &trace;
    reader.length = end;
    assert(mm_vmm_transfer(&reader, start, too_long, &transfer) == MM_VMM_INVALID_RANGE);
    assert(mm_vmm_transfer(&reader, negative, amount, &transfer) == MM_VMM_INVALID_RANGE);
    assert(mm_vmm_transfer(&reader, start, negative, &transfer) == MM_VMM_INVALID_RANGE);
    assert(mm_vmm_transfer(&reader, end, empty, &transfer) == MM_VMM_OK);
    assert(!trace.reads && !trace.writes);
    assert(mm_vmm_transfer(&reader, start, amount, &transfer) == MM_VMM_OK);
    assert(trace.reads == 2 && trace.writes == 2 && trace.written_bytes == amount.low);

    trace = initial;
    trace.fail_read = 2;
    assert(mm_vmm_transfer(&reader, start, amount, &transfer) == MM_VMM_READ_FAILED);
    assert(trace.reads == 2 && trace.writes == 1 && trace.written_bytes == 65536UL);
    trace = initial;
    trace.fail_write = 2;
    assert(mm_vmm_transfer(&reader, start, amount, &transfer) == MM_VMM_WRITE_FAILED);
    assert(trace.reads == 2 && trace.writes == 2 && trace.written_bytes == 65536UL);
    trace = initial;
    trace.stop_after_write = 1;
    assert(mm_vmm_transfer(&reader, start, amount, &transfer) == MM_VMM_CANCELLED);
    assert(trace.reads == 1 && trace.writes == 1 && trace.written_bytes == 65536UL);
}

int main(void)
{
    unsigned char input[sizeof(fixture)];
    MMVmmReader reader = {0};
    MMVmmDirectory directory = {0};
    MMVmmEntry malformed;
    Output output = {0};
    MMVmmWriter writer = {NULL, begin, write_bytes, copy_archive, copy_movie};
    MMU32 truncated;
    unsigned signature_reads = 0;
    writer.context = &output;
    memcpy(input, fixture, sizeof(input));
    reader.context = input;
    reader.length.low = sizeof(input);
    reader.read_at = read_fixture;
    assert(mm_vmm_read(&reader, 1, &directory) == MM_VMM_DEPENDENCY_COUNT);
    assert(mm_vmm_read(&reader, 2, &directory) == MM_VMM_OK);
    assert(directory.count == 2 && strcmp(directory.entries[0].name, "base") == 0);
    assert(directory.entries[0].archive_length == 0 && directory.entries[0].archive_offset.low == 0);
    assert(directory.entries[1].name_length == 2 && strcmp(directory.entries[1].name, "V\xe9") == 0);
    assert(directory.entries[1].archive_length == 3 && directory.entries[1].archive_offset.low == ARCHIVE_START);
    assert(directory.movie_offset.low == MOVIE_START && directory.movie_length.low == sizeof(fixture) - MOVIE_START);
    output.limit = sizeof(fixture);
    malformed = directory.entries[0];
    malformed.name = "a\0b";
    malformed.name_length = 3;
    assert(mm_vmm_write(&writer, &malformed, 1) == MM_VMM_OUTPUT_ENTRY && output.begins == 0);
    assert(mm_vmm_write(&writer, directory.entries, directory.count) == MM_VMM_OK);
    assert(output.begins == 1 && output.archives == 1 && output.movies == 1);
    assert(output.length == sizeof(fixture) && memcmp(output.bytes, fixture, sizeof(fixture)) == 0);
    output.limit = ARCHIVE_START + 1;
    assert(mm_vmm_write(&writer, directory.entries, directory.count) == MM_VMM_WRITE_FAILED);
    assert(output.archives == 2 && output.movies == 1);
    mm_vmm_dispose(&directory);
    reader.context = &signature_reads;
    reader.read_at = read_probe;
    assert(mm_vmm_read_input(&reader, 2, &directory) == MM_VMM_OK && signature_reads == 1);
    assert(directory.count == 2 && directory.movie_offset.low == MOVIE_START);
    mm_vmm_dispose(&directory);
    assert(mm_vmm_read_input(&reader, 2, &directory) == MM_VMM_READ_FAILED && !directory.entries);
    reader.context = input;
    reader.read_at = read_fixture;
    for (truncated = 0; truncated < MOVIE_START + 4; ++truncated)
    {
        MMVmmResult status;
        reader.length.low = truncated;
        status = mm_vmm_read(&reader, 2, &directory);
        assert(status != MM_VMM_OK);
        assert(mm_vmm_read_input(&reader, 2, &directory) ==
               (truncated < MM_VMM_SIGNATURE_BYTES ? MM_VMM_NOT_BUNDLE : status));
        assert(!directory.entries && directory.count == 0);
    }
    reader.length.low = sizeof(input);
    input[5] = 2;
    assert(mm_vmm_read(&reader, 2, &directory) == MM_VMM_SIGNATURE);
    assert(mm_vmm_read_input(&reader, 2, &directory) == MM_VMM_NOT_BUNDLE && !directory.entries);
    input[5] = fixture[5];
    input[27] = 0;
    assert(mm_vmm_read(&reader, 2, &directory) == MM_VMM_INVALID_NAME);
    input[27] = fixture[27];
    input[28] = 0;
    assert(mm_vmm_read(&reader, 2, &directory) == MM_VMM_START_MARKER);
    input[28] = fixture[28];
    input[ARCHIVE_END] = 0;
    assert(mm_vmm_read(&reader, 2, &directory) == MM_VMM_END_MARKER);
    input[ARCHIVE_END] = fixture[ARCHIVE_END];
    input[MOVIE_START] = 0;
    assert(mm_vmm_read(&reader, 2, &directory) == MM_VMM_MOVIE_MAGIC);

    /* A maximum-sized embedded range carries into the high word. The reader
     * skips its payload and publishes offsets without staging a large file. */
    memset(input + 20, 0xff, 4);
    reader.length.high = 1;
    reader.length.low = ARCHIVE_START + 1 + sizeof(fixture) - MOVIE_START;
    reader.read_at = read_sparse;
    assert(mm_vmm_read(&reader, 2, &directory) == MM_VMM_OK);
    assert(directory.entries[1].archive_length == (MMU32)0xffffffffUL);
    assert(directory.entries[1].archive_offset.high == 0 && directory.entries[1].archive_offset.low == ARCHIVE_START);
    assert(directory.movie_offset.high == 1 && directory.movie_offset.low == ARCHIVE_START + 1);
    assert(directory.movie_length.high == 0 && directory.movie_length.low == sizeof(fixture) - MOVIE_START);
    mm_vmm_dispose(&directory);
    range_transfers();
    puts("VMM v1 streaming directory, byte layout, output failure and wide ranges passed.");
    return 0;
}
