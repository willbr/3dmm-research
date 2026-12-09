#include "mm/bitmap_file.h"
#include "mm/file_owner.h"
#include "mm/masked_bitmap.h"
#include "mm/memory.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct Palette
{
    int kind;
    unsigned char bytes[1024];
} Palette;
typedef struct Test
{
    MMBitmapServices s;
    unsigned char input[1200], output[1200];
    MMI32 bytes, written;
    void *pixels, *palette;
    int phase, fail, files, memory, palettes, locks, opened, created, closed, writes, warning, bad, temporary,
        dimensions, valid;
    MMI32 width, height;
    int upside;
    MMU32 rejected_allocation;
    int allocation_failures, masked_issue;
} Test;
static Test *test(void *p)
{
    return (Test *)p;
}
static int fail(Test *t)
{
    return ++t->phase == t->fail;
}
static void put(unsigned char *p, MMU32 value, unsigned n)
{
    while (n--)
    {
        *p++ = (unsigned char)value;
        value >>= 8;
    }
}
static void *open(void *p, void *filename)
{
    Test *t = test(p);
    (void)filename;
    ++t->opened;
    if (fail(t))
        return NULL;
    ++t->files;
    return p;
}
static void *create(void *p, void *filename)
{
    ++test(p)->created;
    return open(p, filename);
}
static void release(void *p, void *o)
{
    Test *t = test(p);
    if (o == p)
    {
        --t->files;
        ++t->closed;
    }
    else
    {
        --t->palettes;
        free(o);
    }
}
static MMI32 size(void *p, void *f)
{
    (void)f;
    return test(p)->bytes;
}
static int read(void *p, void *f, void *out, MMI32 n, MMI32 at)
{
    Test *t = test(p);
    (void)f;
    assert(at >= 0 && n >= 0 && at <= t->bytes && n <= t->bytes - at);
    if (fail(t))
        return 0;
    if (n)
        memcpy(out, t->input + at, (size_t)n);
    return 1;
}
static int write(void *p, void *f, const void *data, MMI32 n, MMI32 at)
{
    Test *t = test(p);
    (void)f;
    ++t->writes;
    assert(at >= 0 && n >= 0 && at + n <= 1200);
    if (fail(t))
        return 0;
    if (n)
        memcpy(t->output + at, data, (size_t)n);
    if (at + n > t->written)
        t->written = at + n;
    return 1;
}
static int allocate(void *p, MMI32 n, void **out)
{
    Test *t = test(p);
    if (fail(t))
        return 0;
    *out = malloc(n ? (size_t)n : 1);
    assert(*out);
    ++t->memory;
    return 1;
}
static void free_memory(void *p, void **v)
{
    if (*v)
    {
        --test(p)->memory;
        free(*v);
        *v = NULL;
    }
}
static void *palette_create(void *p)
{
    Test *t = test(p);
    Palette *v;
    if (fail(t))
        return NULL;
    v = (Palette *)malloc(sizeof(*v));
    assert(v);
    v->kind = 1;
    ++t->palettes;
    return v;
}
static void *palette_lock(void *p, void *v)
{
    ++test(p)->locks;
    return ((Palette *)v)->bytes;
}
static void palette_unlock(void *p, void *v)
{
    (void)v;
    --test(p)->locks;
}
static void publish(void *p, int kind, void *v)
{
    if (kind == MM_BITMAP_PIXELS)
        test(p)->pixels = v;
    else
        test(p)->palette = v;
}
static void dimensions(void *p, int valid, MMI32 w, MMI32 h, int up)
{
    Test *t = test(p);
    ++t->dimensions;
    t->valid = valid;
    t->width = w;
    t->height = h;
    t->upside = up;
}
static void warning(void *p, int reason)
{
    test(p)->warning = reason + 1;
}
static void bad(void *p)
{
    ++test(p)->bad;
}
static void temporary(void *p, void *f)
{
    (void)f;
    ++test(p)->temporary;
}
static void setup(Test *t, int rle)
{
    int i;
    memset(t, 0, sizeof(*t));
    t->bytes = 1090;
    t->width = 123;
    t->height = 456;
    t->s.context = t;
    t->s.open = open;
    t->s.create = create;
    t->s.release = release;
    t->s.size = size;
    t->s.read = read;
    t->s.write = write;
    t->s.allocate = allocate;
    t->s.free_memory = free_memory;
    t->s.palette_create = palette_create;
    t->s.palette_lock = palette_lock;
    t->s.palette_unlock = palette_unlock;
    t->s.publish = publish;
    t->s.dimensions = dimensions;
    t->s.warning = warning;
    t->s.bad_bitmap = bad;
    t->s.make_temporary = temporary;
    put(t->input, 0x4d42, 2);
    put(t->input + 2, t->bytes, 4);
    put(t->input + 10, 1078, 4);
    put(t->input + 14, 40, 4);
    put(t->input + 18, 3, 4);
    put(t->input + 22, 3, 4);
    put(t->input + 26, 1, 2);
    put(t->input + 28, 8, 2);
    put(t->input + 46, 256, 4);
    for (i = 54; i < 1090; ++i)
        t->input[i] = (unsigned char)(i * 17);
    if (rle)
    {
        t->bytes = 1080;
        put(t->input + 2, t->bytes, 4);
        put(t->input + 30, 1, 4);
        put(t->input + 34, 2, 4);
        t->input[1078] = 0;
        t->input[1079] = 1;
    }
}
static void balanced(Test *t)
{
    assert(!t->files && !t->memory && !t->palettes && !t->locks);
}
static void cleanup(Test *t)
{
    free_memory(t, &t->pixels);
    if (t->palette)
    {
        release(t, t->palette);
        t->palette = NULL;
    }
    balanced(t);
}
static void read_cases(void)
{
    Test t;
    MMBitmapHeader h;
    int reason, n, rle, ok;
    for (rle = 0; rle < 2; ++rle)
        for (n = 0; n < 10; ++n)
        {
            setup(&t, rle);
            t.fail = n;
            ok = mm_bitmap_read(&t, 1, 1, 73, &t.s);
            if (ok)
            {
                assert(t.pixels && t.palette && t.valid && t.width == 3 && t.height == 3 && !t.upside);
                if (rle)
                {
                    int i;
                    for (i = 0; i < 12; ++i)
                        assert(((unsigned char *)t.pixels)[i] == 73);
                }
                assert(!memcmp(((Palette *)t.palette)->bytes, t.input + 54, 1024));
                cleanup(&t);
            }
            else
            {
                assert(!t.pixels && !t.palette);
                if (n == 1)
                    assert(!t.dimensions && !t.bad && t.width == 123);
                else
                    assert(t.dimensions == 1 && !t.valid && t.bad == 1);
                balanced(&t);
            }
        }
    setup(&t, 0);
    put(t.input + 46, 17, 4);
    assert(mm_bitmap_read(&t, 0, 0, 0, &t.s) && t.valid);
    balanced(&t);
    setup(&t, 0);
    put(t.input + 46, 17, 4);
    assert(!mm_bitmap_read(&t, 0, 1, 0, &t.s) && t.warning == MM_BITMAP_COLOURS + 1);
    balanced(&t);
    setup(&t, 0);
    put(t.input + 22, 0xfffffffdUL, 4);
    assert(mm_bitmap_read(&t, 1, 0, 0, &t.s) && t.height == 3 && t.upside);
    cleanup(&t);
    for (n = 0; n <= 54; ++n)
    {
        setup(&t, 0);
        t.bytes = n;
        assert(!mm_bitmap_read(&t, 1, 1, 0, &t.s));
        balanced(&t);
    }
    setup(&t, 0);
    t.bytes = 55;
    put(t.input + 2, 55, 4);
    put(t.input + 10, 54, 4);
    assert(mm_bitmap_read(&t, 0, 0, 0, &t.s));
    balanced(&t);
    assert(!mm_bitmap_read(&t, 1, 0, 0, &t.s));
    balanced(&t);
    setup(&t, 1);
    t.input[1078] = 4;
    t.input[1079] = 9; /* Full row without terminator: destination must be freed. */
    assert(!mm_bitmap_read(&t, 1, 1, 0, &t.s) && t.warning == MM_BITMAP_RLE + 1);
    balanced(&t);
    setup(&t, 0);
    put(t.input + 22, 0x80000000UL, 4);
    assert(!mm_bitmap_header(t.input, t.bytes, &h, &reason));
    setup(&t, 0);
    put(t.input + 18, 0x7fffffffUL, 4);
    assert(!mm_bitmap_header(t.input, t.bytes, &h, &reason));
    setup(&t, 0);
    put(t.input + 18, 0x40000000UL, 4);
    put(t.input + 22, 3, 4);
    assert(!mm_bitmap_header(t.input, t.bytes, &h, &reason));
}
static void rle_cases(void)
{
    unsigned char guarded[20], expected[12], *out = guarded + 4;
    const unsigned char encoded[] = {4, 7, 0, 0, 0, 3, 1, 2, 3, 0, 0, 0, 0, 1};
    const unsigned char delta[] = {1, 9, 0, 2, 1, 1, 2, 8, 0, 1};
    const unsigned char extra_eol[] = {4, 7, 0, 0, 0, 0, 0, 1};
    const unsigned char missing_pad[] = {0, 3, 1, 2, 3};
    const unsigned char too_long[] = {5, 7};
    int i;
    memset(guarded, 0xcc, sizeof(guarded));
    assert(mm_bitmap_rle8(encoded, sizeof(encoded), out, 12, 4, 73));
    memset(expected, 73, 12);
    memset(expected, 7, 4);
    expected[4] = 1;
    expected[5] = 2;
    expected[6] = 3;
    assert(!memcmp(out, expected, 12));
    for (i = 0; i < 4; ++i)
        assert(guarded[i] == 0xcc && guarded[i + 16] == 0xcc);
    assert(mm_bitmap_rle8(delta, sizeof(delta), out, 12, 4, 73));
    memset(expected, 73, 12);
    expected[0] = 9;
    expected[6] = expected[7] = 8;
    assert(!memcmp(out, expected, 12));
    memset(guarded, 0xcc, sizeof(guarded));
    assert(!mm_bitmap_rle8(extra_eol, sizeof(extra_eol), out, 4, 4, 73));
    for (i = 8; i < 20; ++i)
        assert(guarded[i] == 0xcc);
    memset(guarded, 0xcc, sizeof(guarded));
    assert(!mm_bitmap_rle8(missing_pad, sizeof(missing_pad), out, 12, 4, 73));
    assert(!mm_bitmap_rle8(too_long, sizeof(too_long), out, 12, 4, 73));
    for (i = 0; i < 20; ++i)
        assert(guarded[i] == 0xcc);
    for (i = 0; i < 2; ++i)
        assert(!mm_bitmap_rle8(encoded, i, out, 12, 4, 73));
}
static void write_cases(void)
{
    Test t;
    Palette pal;
    unsigned char pixels[12];
    int n, flip, ok, i;
    for (i = 0; i < 1024; ++i)
        pal.bytes[i] = (unsigned char)i;
    for (i = 0; i < 12; ++i)
        pixels[i] = (unsigned char)i;
    for (flip = 0; flip < 2; ++flip)
        for (n = 0; n < 8; ++n)
        {
            setup(&t, 0);
            t.fail = n;
            ok = mm_bitmap_write(&t, pixels, &pal, 3, 3, flip, &t.s);
            if (ok)
            {
                assert(t.written == 1090 && !t.temporary && !memcmp(t.output + 54, pal.bytes, 1024));
                for (i = 0; i < 3; ++i)
                    assert(!memcmp(t.output + 1078 + i * 4, pixels + (flip ? 2 - i : i) * 4, 4));
            }
            else if (n == 1)
                assert(!t.temporary);
            else
                assert(t.temporary == 1);
            balanced(&t);
        }
    setup(&t, 0);
    assert(mm_bitmap_write(&t, NULL, &pal, 0, 2, 1, &t.s) && t.writes == 2 && t.written == 1078);
    balanced(&t);
    setup(&t, 0);
    assert(!mm_bitmap_write(&t, pixels, &pal, 2147483647, 1, 0, &t.s) && !t.created);
}

static void *open_registered(void *context, void *filename, MMU32 flags, int create)
{
    assert(flags == MM_FILE_DENY_WRITE && !create);
    return open(context, filename);
}

static int size_registered(void *context, void *file, MMU32 *bytes)
{
    Test *t = test(context);
    assert(file == context && t->files == 1);
    if (fail(t))
        return 0;
    *bytes = t->bytes;
    return 1;
}

static int read_registered(void *context, void *file, MMU32 offset, void *out, size_t count)
{
    assert(file == context && test(context)->files == 1);
    return read(context, file, out, (MMI32)count, (MMI32)offset);
}

static void import_cases(void)
{
    Test t;
    MMBlockFileNames names = {0};
    MMBlockFileServices files = {0};
    MMMaskedServices masked = {0};
    MMBitmapImportHost host;
    MMBitmapImportOptions options = {MM_BITMAP_IMPORT_MASK, 7, -3, 73};
    MMArchiveWriter bad_archive = {0};
    MMChunkRecordKey key = {0x4d424d50UL, 1};
    int n;
    names.open = open_registered;
    host.files = &files;
    host.input = &t.s;
    host.masked = &masked;
    files.context = &t;
    files.names = &names;
    files.release = release;
    files.size = size_registered;
    files.read = read_registered;
    masked.host_big_endian = mm_masked_native_big_endian();
    masked.system = 0x303;
    for (n = 1; n <= 6; ++n)
    {
        setup(&t, 1);
        t.fail = n;
        assert(mm_bitmap_import_archive(&host, &t, &options, &bad_archive, key, NULL) == MM_BITMAP_IMPORT_INPUT);
        assert(t.bad == (n == 1 ? 0 : 1) && t.closed == t.bad && !t.pixels);
        balanced(&t);
    }
    setup(&t, 0);
    assert(mm_bitmap_import_archive(&host, &t, &options, NULL, key, NULL) == MM_BITMAP_IMPORT_OK);
    assert(mm_bitmap_import_archive(&host, &t, &options, &bad_archive, key, NULL) == MM_BITMAP_IMPORT_OUTPUT);
    balanced(&t);

    setup(&t, 1);
    t.input[1078] = 5;
    t.input[1079] = 9;
    assert(mm_bitmap_import_archive(&host, &t, &options, NULL, key, NULL) == MM_BITMAP_IMPORT_INPUT);
    assert(t.warning == MM_BITMAP_RLE + 1);
    balanced(&t);
    options.kind = MM_BITMAP_IMPORT_PALETTE;
    assert(mm_bitmap_import_archive(&host, &t, &options, NULL, key, NULL) == MM_BITMAP_IMPORT_OK);
    assert(mm_bitmap_import_archive(&host, &t, &options, &bad_archive, key, NULL) == MM_BITMAP_IMPORT_OUTPUT);
    balanced(&t);
}

static void masked_issue(void *context, int reason)
{
    test(context)->masked_issue = reason + 1;
}

static void oversized_allocation(void *context, MMU32 bytes, int resizing)
{
    assert(!resizing);
    test(context)->rejected_allocation = bytes;
}

static void allocation_failed(void *context, int resizing)
{
    assert(!resizing);
    ++test(context)->allocation_failures;
}

static void registered_import_cases(void)
{
    Test t;
    MMBlockFileNames names = {0};
    MMBlockFileServices files = {0};
    MMMemoryHost memory = {0};
    MMBitmapImportDiagnostics diagnostics = {0};
    MMBitmapImportOptions options = {MM_BITMAP_IMPORT_MASK, 7, -3, 73};
    MMArchiveWriter bad_archive = {0};
    MMChunkRecordKey key = {0x4d424d50UL, 1};
    const MMU32 system = 0x303;

    names.open = open_registered;
    files.context = &t;
    files.names = &names;
    files.release = release;
    files.size = size_registered;
    files.read = read_registered;
    memory.context = &t;
    memory.too_large = oversized_allocation;
    memory.failed = allocation_failed;
    diagnostics.context = &t;
    diagnostics.warning = warning;
    diagnostics.bad_bitmap = bad;
    diagnostics.masked = masked_issue;
    diagnostics.memory = &memory;

    setup(&t, 1);
    assert(mm_bitmap_import_registered(&files, system, &diagnostics, &t, &options, NULL, key, NULL) ==
           MM_BITMAP_IMPORT_OK);
    assert(t.closed == 1 && t.masked_issue == MM_MASKED_EMPTY + 1 && !t.bad);
    balanced(&t);

    setup(&t, 1);
    put(t.input + 22, MM_FIXED_MEMORY_LIMIT / 4 + 1, 4);
    assert(mm_bitmap_import_registered(&files, system, &diagnostics, &t, &options, NULL, key, NULL) ==
           MM_BITMAP_IMPORT_INPUT);
    assert(t.rejected_allocation == MM_FIXED_MEMORY_LIMIT + 4 && t.allocation_failures == 1 &&
           t.closed == 1 && t.warning == MM_BITMAP_RLE + 1 && t.bad == 1);
    balanced(&t);

    options.kind = MM_BITMAP_IMPORT_PALETTE;
    assert(mm_bitmap_import_registered(&files, system, NULL, &t, &options, NULL, key, NULL) == MM_BITMAP_IMPORT_OK);
    assert(mm_bitmap_import_registered(&files, system, NULL, &t, &options, &bad_archive, key, NULL) ==
           MM_BITMAP_IMPORT_OUTPUT);
    assert(t.closed == 3 && t.allocation_failures == 1);
    balanced(&t);
}

int main(void)
{
    read_cases();
    rle_cases();
    write_cases();
    import_cases();
    registered_import_cases();
    puts("C89 indexed BMP: conditional outputs/palettes, RLE bounds, ownership failures, row order and exact bytes "
         "passed.");
    return 0;
}
