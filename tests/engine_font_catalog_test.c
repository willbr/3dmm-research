/* Licensed under the MIT License. */
#include "mm/font_catalog.h"
#include "mm/glyph_bitmap.h"
#include "mm/font_metrics.h"
#include "mm/font_face.h"
#include "mm/font_face_cache.h"
#include "mm/font_paint.h"
#include "mm/font_sfnt.h"
#include "mm/text.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static const unsigned char rebuilt_sfnt[] = {
    0, 1, 0, 0, 0, 4, 0, 64, 0, 2, 0, 0,
    'n', 'a', 'm', 'e', 6, 2, 3, 4, 0, 0, 0, 76, 0, 0, 0, 5,
    'h', 'e', 'a', 'd', 0x40, 0x26, 0x28, 0x2a, 0, 0, 0, 84, 0, 0, 0, 13,
    'c', 'v', 't', ' ', 0, 0, 0, 0, 0, 0, 0, 100, 0, 0, 0, 0,
    'c', 'm', 'a', 'p', 0xfa, 0xfb, 0xfc, 0, 0, 0, 0, 100, 0, 0, 0, 3,
    1, 2, 3, 4, 5, 0, 0, 0,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x91, 0xb6, 0xbb, 0x48, 0x1c, 0, 0, 0,
    0xfa, 0xfb, 0xfc, 0
};

typedef struct TestSfnt
{
    unsigned char output[2][sizeof(rebuilt_sfnt)];
    size_t length;
    unsigned reads, grows, active;
    int fail_read, zero_tables, change_count, overflow, fail_grow;
} TestSfnt;

static unsigned char *resize_sfnt(void *context, size_t bytes)
{
    TestSfnt *test = context;
    const unsigned next = test->active ^ 1;
    ++test->grows;
    if (test->fail_grow == (int)test->grows || bytes > sizeof(test->output[next]))
        return NULL;
    memset(test->output[next], 0xa5, sizeof(test->output[next]));
    memcpy(test->output[next], test->output[test->active], test->length);
    memset(test->output[test->active], 0xee, sizeof(test->output[test->active]));
    test->active = next;
    test->length = bytes;
    return test->output[next];
}

static MMU32 read_sfnt(void *context, const unsigned char *tag, unsigned char *buffer, MMU32 bytes)
{
    static const unsigned char head[] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                                         0x18, 0x19, 0x1a, 0x1b, 0x1c};
    TestSfnt *test = context;
    const unsigned char *data;
    MMU32 count, i;
    ++test->reads;
    if (test->fail_read == (int)test->reads)
        return buffer ? bytes - 1 : MM_FONT_SFNT_READ_ERROR;
    if (!tag)
    {
        assert(buffer && (bytes == 12 || bytes == 76));
        memcpy(buffer, rebuilt_sfnt, bytes);
        if (test->zero_tables || (test->change_count && bytes == 76))
            buffer[5] = 0;
        if (bytes == 76)
            for (i = 0; i < 4; ++i)
                memset(buffer + 16 + i * 16, 0xa1, 12);
        return bytes;
    }
    if (test->overflow)
        return 0x7fffffffUL - 76;
    if (memcmp(tag, "name", 4) == 0)
    {
        data = rebuilt_sfnt + 76;
        count = 5;
    }
    else if (memcmp(tag, "head", 4) == 0)
    {
        data = head;
        count = sizeof(head);
    }
    else if (memcmp(tag, "cmap", 4) == 0)
    {
        data = rebuilt_sfnt + 100;
        count = 3;
    }
    else
    {
        assert(memcmp(tag, "cvt ", 4) == 0 && !buffer && !bytes);
        return 0;
    }
    if (buffer)
    {
        assert(count == bytes);
        memcpy(buffer, data, bytes);
    }
    else
        assert(!bytes);
    return count;
}

static void check_sfnt_rebuild(void)
{
    TestSfnt test = {0};
    MMFontSfntHost host = {NULL, read_sfnt, resize_sfnt};
    int i;
    host.context = &test;

    assert(mm_font_sfnt_rebuild(&host));
    assert(test.reads == 9 && test.grows == 4 && test.length == sizeof(rebuilt_sfnt));
    assert(memcmp(test.output[test.active], rebuilt_sfnt, sizeof(rebuilt_sfnt)) == 0);

    for (i = 1; i <= 9; ++i)
    {
        memset(&test, 0, sizeof(test));
        test.fail_read = i;
        assert(!mm_font_sfnt_rebuild(&host) && test.reads == (unsigned)i);
    }
    for (i = 1; i <= 4; ++i)
    {
        memset(&test, 0, sizeof(test));
        test.fail_grow = i;
        assert(!mm_font_sfnt_rebuild(&host) && test.grows == (unsigned)i);
    }
    memset(&test, 0, sizeof(test));
    test.zero_tables = 1;
    assert(!mm_font_sfnt_rebuild(&host) && test.reads == 1 && !test.grows);
    memset(&test, 0, sizeof(test));
    test.change_count = 1;
    assert(!mm_font_sfnt_rebuild(&host) && test.reads == 2 && test.grows == 1);
    memset(&test, 0, sizeof(test));
    test.overflow = 1;
    assert(!mm_font_sfnt_rebuild(&host) && test.reads == 3 && test.grows == 1);
}

static const MMFontCatalogFace faces[] = {
    {"Stage", 5, 0, 1, 1}, {"stage", 5, 8, 1, 0}, {"STAGE", 5, 20, 1, 0},
    {"Stage", 5, 20, 1, 0}, {"sTage", 5, 0, 0, 0}, {"Stage", 5, 16, 0, 0},
    {"Stage", 5, -2147483647L - 1, 0, 0}, {"Stage", 5, 0, 0, 1}, {"Stage", 5, 24, 1, 0},
    {"apple", 5, 12, 0, 0}, {"\xc3\x89" "ta", 4, 0, 0, 0}, {"\xc3\xa9" "ta", 4, 0, 0, 0},
    {"Alpha", 5, 0, 0, 1}, {"alpha", 5, 0, 0, 0}, {"ALPHA", 5, 0, 0, 0},
    {"Bar", 3, 12, 0, 0}, {"bAr", 3, 0, 0, 0}
};

static void read_face(const void *context, size_t index, MMFontCatalogFace *face)
{
    const MMFontCatalogFace *entries = context;
    *face = entries[index];
}

static const MMFontCatalogSource source = {faces, sizeof(faces) / sizeof(faces[0]), read_face};

static void check_selection(const char *family, MMI32 pixels, int bold, int italic, size_t expected)
{
    size_t selected = (size_t)-1;
    const int found = mm_font_catalog_select(&source, family, strlen(family), pixels, bold, italic, &selected);
    assert(found == (expected != (size_t)-1));
    assert(selected == expected);
}

typedef struct FamilyCheck
{
    const size_t *expected;
    size_t count, visited;
} FamilyCheck;

static int check_family(void *context, size_t index)
{
    FamilyCheck *check = context;
    assert(check->visited < check->count);
    assert(index == check->expected[check->visited]);
    ++check->visited;
    return 1;
}

static int stop_at_family(void *context, size_t index)
{
    check_family(context, index);
    return 0;
}

typedef struct TextBuffer
{
    unsigned char bytes[1200];
    size_t count;
} TextBuffer;

static int write_text(void *context, const void *bytes, size_t count)
{
    TextBuffer *buffer = context;
    if (count > sizeof(buffer->bytes) - buffer->count)
        return 0;
    memcpy(buffer->bytes + buffer->count, bytes, count);
    buffer->count += count;
    return 1;
}

static int write_utf8(void *context, const char *bytes, size_t count)
{
    return write_text(context, bytes, count);
}

static MMI32 strike_height(const void *context, size_t index)
{
    const MMI32 *heights = context;
    return heights[index];
}

static int read_name_record(void *context, size_t index, MMFontNameRecord *record)
{
    const MMFontNameRecord *records = context;
    *record = records[index];
    return record->platform != 0;
}

static int reject_name_write(void *context, const char *bytes, size_t count)
{
    size_t *calls = context;
    (void)bytes;
    (void)count;
    ++*calls;
    return 0;
}

static void check_freetype_face_selection(void)
{
    static const MMI32 strikes[] = {18, 14, 14, -2147483647L - 1, 2147483647L};
    static const unsigned char one[] = {0, 'A'};
    static const unsigned char embedded_zero[] = {0, 'X', 0, 0};
    static const unsigned char qualified[] = {0, 'A', 0xd8, 0, 0xd8, 1, 0xdc, 0, 0xdc, 0, 7, 255, 8, 0};
    static const char expected[] = "A\xef\xbf\xbd\xf0\x90\x90\x80\xef\xbf\xbd\xdf\xbf\xe0\xa0\x80";
    MMFontNameRecord records[] = {
        {0, 1, 0x409, 1, one, 2}, {3, 10, 0x409, 16, one, 2}, {1, 1, 0x409, 1, one, 2},
        {3, 1, 0x809, 1, one, 2}, {3, 0, 0x409, 1, one, 2}, {3, 1, 0x409, 1, one, 0},
        {3, 1, 0x409, 1, one, 1}, {3, 1, 0x409, 1, embedded_zero, 4},
        {3, 10, 0x409, 1, qualified, sizeof(qualified)}, {3, 1, 0x409, 1, one, 2}
    };
    MMFontFaceNames names = {NULL, sizeof(records) / sizeof(records[0]), read_name_record, "\x80" "Legacy"};
    TextBuffer buffer = {0};
    size_t i, calls = 0;
    unsigned char long_name[600];

    assert(mm_font_bitmap_strike(16, 5, strikes, strike_height) == 0);
    assert(mm_font_bitmap_strike(14, 5, strikes, strike_height) == 1);
    assert(mm_font_bitmap_strike(1, 2, strikes + 3, strike_height) == 1);
    assert(mm_font_bitmap_strike(12, 0, NULL, NULL) == 0);
    assert(mm_font_bitmap_strike(0, 5, strikes, strike_height) == 5);
    assert(mm_font_bitmap_strike(32768, 5, strikes, strike_height) == 5);

    names.context = records;
    assert(mm_font_legacy_family(&names, &buffer, write_utf8));
    assert(buffer.count == sizeof(expected) - 1 && !memcmp(buffer.bytes, expected, buffer.count));
    assert(!mm_font_legacy_family(&names, &calls, reject_name_write) && calls == 1);
    buffer.count = 0;
    names.count = 8;
    assert(mm_font_legacy_family(&names, &buffer, write_utf8));
    assert(buffer.count == 7 && !memcmp(buffer.bytes, names.fallback, buffer.count));
    buffer.count = 0;
    names.fallback = NULL;
    assert(mm_font_legacy_family(&names, &buffer, write_utf8) && !buffer.count);

    for (i = 0; i < sizeof(long_name); i += 2)
    {
        long_name[i] = 0;
        long_name[i + 1] = 'Z';
    }
    names.context = &records[9];
    names.count = 1;
    records[9].bytes = long_name;
    records[9].length = sizeof(long_name);
    assert(mm_font_legacy_family(&names, &buffer, write_utf8));
    assert(buffer.count == sizeof(long_name) / 2);
    for (i = 0; i < buffer.count; ++i)
        assert(buffer.bytes[i] == 'Z');
}

static size_t decode_test_page(void *context, const void *bytes, size_t count, int encoding,
                               unsigned short *out, size_t capacity)
{
    static const unsigned char double_byte[] = {0x81, 0x40};
    unsigned short unit;
    (void)context;
    assert(encoding == MM_TEXT_WINDOWS);
    if (count == sizeof(double_byte) && !memcmp(bytes, double_byte, count))
        unit = 0x6f22;
    else if (count == 1 && *(const unsigned char *)bytes == '?')
        unit = '?';
    else
        return 0;
    if (out)
    {
        if (!capacity)
            return 0;
        *out = unit;
    }
    return 1;
}

static size_t encode_test_page(void *context, const unsigned short *units, size_t count, char *out, size_t capacity)
{
    size_t bytes;
    (void)context;
    if (count != 1)
        return 0;
    bytes = *units == 0x6f22 ? 2 : 1;
    if (out)
    {
        if (capacity < bytes)
            return 0;
        out[0] = bytes == 2 ? (char)0x81 : '?';
        if (bytes == 2)
            out[1] = 0x40;
    }
    return bytes;
}

typedef struct Characters
{
    MMU32 codes[8];
    size_t count, capacity;
} Characters;

static int write_character(void *context, MMU32 value)
{
    Characters *run = context;
    if (run->count == run->capacity)
        return 0;
    run->codes[run->count++] = value;
    return 1;
}

static void check_font_characters(void)
{
    static const MMTextHost code_page = {NULL, decode_test_page, encode_test_page};
    static const unsigned char ansi[] = {0, 0x81, 0x40, 0xe9};
    static const unsigned short wide[] = {0, 0xd800, 'A', 0xdbff, 0xd83c, 0xdfac, 0xdc00};
    static const unsigned short mapped[] = {0x6f22}, substituted[] = {0x263a};
    static const MMU32 expected[] = {0, 0xfffd, 'A', 0xfffd, 0x1f3ac, 0xfffd};
    Characters run = {{0}, 0, 8};
    unsigned short aligned[8];
    unsigned char *unaligned = (unsigned char *)aligned + 1;
    size_t i;

    assert(mm_text_host_characters(&code_page, ansi, sizeof(ansi), 1, 1, &run, write_character));
    assert(run.count == sizeof(ansi));
    for (i = 0; i < run.count; ++i)
        assert(run.codes[i] == ansi[i]);
    run.count = 0;
    assert(mm_text_host_characters(&code_page, ansi + 1, 2, 1, 0, &run, write_character));
    assert(run.count == 1 && run.codes[0] == 0x6f22);
    run.count = 0;
    assert(!mm_text_host_characters(&code_page, ansi, sizeof(ansi), 1, 0, &run, write_character) && !run.count);
    assert(mm_text_host_characters(&code_page, mapped, 1, 2, 1, &run, write_character));
    assert(run.count == 2 && run.codes[0] == 0x81 && run.codes[1] == 0x40);
    assert(mm_text_host_characters(&code_page, substituted, 1, 2, 1, &run, write_character));
    assert(run.count == 3 && run.codes[2] == '?');

    run.count = 0;
    memcpy(unaligned, wide, sizeof(wide));
    assert(mm_text_host_characters(NULL, unaligned, sizeof(wide) / sizeof(wide[0]), 2, 0, &run, write_character));
    assert(run.count == sizeof(expected) / sizeof(expected[0]) && !memcmp(run.codes, expected, sizeof(expected)));
    run.count = 0;
    run.capacity = 2;
    assert(!mm_text_host_characters(NULL, wide, sizeof(wide) / sizeof(wide[0]), 2, 0, &run, write_character));
    assert(run.count == 2 && run.codes[0] == 0 && run.codes[1] == 0xfffd);
    run.count = 0;
    assert(mm_text_host_characters(NULL, NULL, 0, 2, 0, &run, write_character) && !run.count);
    assert(!mm_text_host_characters(NULL, NULL, 1, 1, 1, &run, write_character));
    assert(!mm_text_host_characters(NULL, ansi, sizeof(ansi), 0, 1, &run, write_character));
}

static void check_font_names(void)
{
    static const MMTextHost code_page = {NULL, decode_test_page, encode_test_page};
    static const char multibyte[] = "\xe6\xbc\xa2";
    static const char supplementary[] = "\xf0\x9f\x8e\xac";
    static const unsigned short pair[] = {0xd83c, 0xdfac};
    static const char zero[] = {'A', 0, 'B'};
    static const unsigned short malformed[] = {'A', 0xd800};
    TextBuffer output, native;
    unsigned short aligned[3];
    unsigned char *unaligned = (unsigned char *)aligned + 1;
    char long_name[600];

    native.count = output.count = 0;
    assert(mm_text_name_from_utf8(&code_page, multibyte, sizeof(multibyte) - 1, 1, &native, write_text));
    assert(native.count == 2 && native.bytes[0] == 0x81 && native.bytes[1] == 0x40);
    assert(mm_text_host_to_utf8(&code_page, native.bytes, native.count, 1, 1, &output, write_utf8));
    assert(output.count == sizeof(multibyte) - 1 && !memcmp(output.bytes, multibyte, output.count));

    native.count = output.count = 0;
    assert(!mm_text_name_from_utf8(&code_page, "A", 1, 1, &native, write_text) && !native.count);
    assert(!mm_text_name_from_utf8(NULL, multibyte, sizeof(multibyte) - 1, 1, &native, write_text) && !native.count);
    assert(mm_text_name_from_utf8(NULL, supplementary, sizeof(supplementary) - 1, 2, &native, write_text));
    assert(native.count == sizeof(pair) && !memcmp(native.bytes, pair, sizeof(pair)));
    memcpy(unaligned, pair, sizeof(pair));
    assert(mm_text_host_to_utf8(NULL, unaligned, 2, 2, 1, &output, write_utf8));
    assert(output.count == sizeof(supplementary) - 1 && !memcmp(output.bytes, supplementary, output.count));

    native.count = output.count = 0;
    assert(!mm_text_name_from_utf8(NULL, zero, sizeof(zero), 2, &native, write_text) && !native.count);
    assert(!mm_text_name_from_utf8(NULL, "\xc0\xaf", 2, 2, &native, write_text) && !native.count);
    assert(!mm_text_host_to_utf8(NULL, zero, sizeof(zero), 1, 1, &output, write_utf8) && !output.count);
    assert(mm_text_host_to_utf8(NULL, zero, sizeof(zero), 1, 0, &output, write_utf8));
    assert(output.count == sizeof(zero) && !memcmp(output.bytes, zero, sizeof(zero)));
    assert(mm_text_host_to_utf8(NULL, NULL, 0, 2, 0, &output, write_utf8) && output.count == sizeof(zero));
    assert(!mm_text_host_to_utf8(NULL, NULL, 0, 2, 1, &output, write_utf8));
    output.count = 0;
    assert(!mm_text_host_to_utf8(NULL, malformed, 2, 2, 1, &output, write_utf8));
    assert(output.count == 1 && output.bytes[0] == 'A');

    native.count = output.count = 0;
    memset(long_name, 'x', sizeof(long_name));
    assert(mm_text_name_from_utf8(NULL, long_name, sizeof(long_name), 1, &native, write_text));
    assert(native.count == sizeof(long_name));
    assert(mm_text_host_to_utf8(NULL, native.bytes, native.count, 1, 1, &output, write_utf8));
    assert(output.count == sizeof(long_name) && !memcmp(output.bytes, long_name, sizeof(long_name)));
    assert(!mm_text_name_from_utf8(NULL, long_name, sizeof(long_name), 0, &native, write_text));
    native.count = sizeof(native.bytes);
    assert(!mm_text_name_from_utf8(NULL, long_name, sizeof(long_name), 1, &native, write_text));
}

static void check_glyph_bitmaps(void)
{
    static const unsigned char mono[] = {0xa0, 0xcc, 0x40, 0xdd};
    static const unsigned char reversed[] = {0x40, 0xdd, 0xa0, 0xcc};
    static const unsigned char expanded[] = {
        255, 255, 0, 0, 255, 255, 255, 255, 0, 0, 255, 255,
        0, 0, 255, 255, 0, 0, 0, 0, 255, 255, 0, 0
    };
    static const unsigned char gray[] = {1, 3, 2, 1, 0, 0, 3, 2, 2, 1};
    static const unsigned char styled[] = {
        0, 85, 255, 255, 170, 170, 85, 0, 0, 0, 0, 0, 255, 255, 170, 0, 170, 170, 85, 0
    };
    MMGlyphBitmap bitmap = {mono, 3, 2, 2, MM_GLYPH_BITMAP_MONO, 2};
    MMGlyphMask mask = {0};
    unsigned char *previous;
    size_t i;

    assert(mm_glyph_bitmap_prepare(&bitmap, 2, 0, 0, &mask));
    assert(mask.width == 6 && mask.height == 4 && !memcmp(mask.coverage, expanded, sizeof(expanded)));
    bitmap.pixels = reversed;
    bitmap.pitch = -2;
    assert(mm_glyph_bitmap_prepare(&bitmap, 2, 0, 0, &mask));
    assert(mask.width == 6 && mask.height == 4 && !memcmp(mask.coverage, expanded, sizeof(expanded)));

    bitmap.pixels = gray;
    bitmap.width = 2;
    bitmap.rows = 5;
    bitmap.pitch = 2;
    bitmap.mode = MM_GLYPH_BITMAP_GRAY;
    bitmap.grays = 4;
    assert(mm_glyph_bitmap_prepare(&bitmap, 1, 1, 1, &mask));
    assert(mask.width == 4 && mask.height == 5 && !memcmp(mask.coverage, styled, sizeof(styled)));
    previous = mask.coverage;
    bitmap.pitch = 1;
    assert(!mm_glyph_bitmap_prepare(&bitmap, 1, 0, 0, &mask));
    bitmap.pitch = 2;
    assert(!mm_glyph_bitmap_prepare(&bitmap, 0, 0, 0, &mask));
    assert(!mm_glyph_bitmap_prepare(&bitmap, 1, 0, 2147483647L, &mask));
    bitmap.width = 2147483647UL;
    assert(!mm_glyph_bitmap_prepare(&bitmap, 2, 0, 0, &mask));
    bitmap.width = 2;
    bitmap.mode = 0;
    assert(!mm_glyph_bitmap_prepare(&bitmap, 1, 0, 0, &mask));
    assert(mask.coverage == previous && mask.width == 4 && mask.height == 5);
    assert(!memcmp(mask.coverage, styled, sizeof(styled)));

    bitmap.mode = MM_GLYPH_BITMAP_GRAY;
    bitmap.grays = 1;
    assert(mm_glyph_bitmap_prepare(&bitmap, 1, 0, 0, &mask));
    assert(mask.width == 2 && mask.height == 5);
    for (i = 0; i < 10; ++i)
        assert(!mask.coverage[i]);
    bitmap.pixels = NULL;
    bitmap.width = 0;
    assert(mm_glyph_bitmap_prepare(&bitmap, 1, 1, 1, &mask));
    assert(mask.width == 2 && mask.height == 5);
    for (i = 0; i < 10; ++i)
        assert(!mask.coverage[i]);
    assert(mm_glyph_bitmap_prepare(&bitmap, 1, 0, 1, &mask));
    assert(!mask.coverage && !mask.width && mask.height == 5);
    bitmap.width = 3;
    bitmap.rows = 0;
    assert(mm_glyph_bitmap_prepare(&bitmap, 2, 1, 1, &mask));
    assert(!mask.coverage && mask.width == 6 && !mask.height);
    mm_glyph_mask_clear(&mask);
    assert(!mask.coverage && !mask.width && !mask.height);
}

static void check_glyph_layout(void)
{
    const MMI32 maximum = 2147483647L, minimum = -2147483647L - 1;
    MMGlyphLayout layout = {0, 8, 2, 0};
    MMGlyphPosition position;

    assert(mm_glyph_layout_step(&layout, 31, -3, 5, &position));
    assert(!layout.pen && position.x == -6 && position.y == -2);
    assert(mm_glyph_layout_step(&layout, 32, 1, 3, &position));
    assert(layout.pen == 2 && position.x == 2 && position.y == 2);
    layout.legacy_bold = 1;
    assert(mm_glyph_layout_step(&layout, 95, -1, -1, &position));
    assert(layout.pen == 6 && !position.x && position.y == 10);
    assert(mm_glyph_layout_step(&layout, -95, 0, 0, NULL) && layout.pen == 8);
    assert(mm_glyph_layout_step(&layout, -96, 0, 0, NULL) && layout.pen == 8);
    assert(mm_glyph_layout_step(&layout, -160, 0, 0, NULL) && layout.pen == 6);
    assert(!mm_glyph_layout_step(&layout, -352, 0, 0, &position));
    assert(layout.pen == 6 && !position.x && position.y == 10);

    layout.pen = layout.ascent = maximum;
    layout.legacy_bold = 0;
    assert(mm_glyph_layout_step(&layout, 0, -maximum, maximum, &position));
    assert(layout.pen == maximum && position.x == -maximum && position.y == -maximum);
    assert(!mm_glyph_layout_step(&layout, 0, minimum, 0, &position));
    assert(!mm_glyph_layout_step(&layout, 0, 0, minimum, &position));
    assert(!mm_glyph_layout_step(&layout, 32, 0, 0, &position));
    assert(layout.pen == maximum && position.x == -maximum && position.y == -maximum);
    assert(mm_glyph_layout_step(&layout, -96, minimum, minimum, NULL) && layout.pen == maximum - 2);
    assert(!mm_glyph_layout_step(&layout, LONG_MAX, 0, 0, &position));
    assert(layout.pen == maximum - 2 && position.x == -maximum && position.y == -maximum);
    layout.pen = 0;
    assert(!mm_glyph_layout_step(&layout, LONG_MIN, 0, 0, &position));
    assert(!layout.pen && position.x == -maximum && position.y == -maximum);

    layout.scale = 1;
    assert(mm_glyph_layout_step(&layout, 0, minimum, 0, &position));
    assert(!layout.pen && position.x == minimum && position.y == maximum);
}

static void check_font_cell_metrics(void)
{
    static const unsigned char vdmx[] = {
        0, 1, 0, 2, 0, 2,
        0, 2, 1, 1, 0, 0, 0, 0,
        255, 255, 0, 18,
        0, 2, 12, 16,
        0, 12, 0, 10, 255, 254,
        0, 16, 0, 15, 255, 252
    };
    static const MMFontCellMetrics override = {6, 13, 2}, winfnt = {9, 12, 2};
    static const MMFontCellMetrics overflowing = {6, 2147483647L, 1};
    MMFontMetricInput input = {449, -129, 900, 1, NULL, NULL, NULL};
    MMFontOutlineMetrics outline = {16, 1000, 800, 200, 900, -250, 100, vdmx, sizeof(vdmx)};
    MMFontCellMetrics cell;
    unsigned char invalid[sizeof(vdmx)];
    size_t length;

    assert(mm_font_cell_metrics(&input, &cell));
    assert(cell.ascent == 8 && cell.cell_height == 11 && cell.leading == 4);
    input.bitmap_scale = 2;
    assert(mm_font_cell_metrics(&input, &cell));
    assert(cell.ascent == 16 && cell.cell_height == 22 && cell.leading == 8);
    input.winfnt = &winfnt;
    assert(mm_font_cell_metrics(&input, &cell));
    assert(cell.ascent == 18 && cell.cell_height == 24 && cell.leading == 4);
    input.override_cell = &override;
    assert(mm_font_cell_metrics(&input, &cell));
    assert(cell.ascent == 6 && cell.cell_height == 13 && cell.leading == 2);
    input.override_cell = &overflowing;
    assert(!mm_font_cell_metrics(&input, &cell));
    assert(cell.ascent == 6 && cell.cell_height == 13 && cell.leading == 2);

    input.override_cell = NULL;
    input.winfnt = NULL;
    input.bitmap_scale = 1;
    input.outline = &outline;
    assert(mm_font_cell_metrics(&input, &cell));
    assert(cell.ascent == 15 && cell.cell_height == 19 && cell.leading == 4);
    for (length = 0; length < sizeof(vdmx); ++length)
    {
        outline.vdmx_size = length;
        assert(mm_font_cell_metrics(&input, &cell));
        assert(cell.ascent == 13 && cell.cell_height == 16 && cell.leading == 4);
    }
    memcpy(invalid, vdmx, sizeof(vdmx));
    invalid[32] = 0; /* Make the last record's lower extent positive. */
    outline.vdmx = invalid;
    outline.vdmx_size = sizeof(invalid);
    assert(mm_font_cell_metrics(&input, &cell));
    assert(cell.ascent == 13 && cell.cell_height == 16 && cell.leading == 4);

    input.outline = NULL;
    input.ascender = -64;
    input.descender = 63;
    input.height = -63;
    assert(mm_font_cell_metrics(&input, &cell));
    assert(!cell.ascent && !cell.cell_height && !cell.leading);
    input.ascender = LONG_MAX;
    input.bitmap_scale = 32767;
    assert(!mm_font_cell_metrics(&input, &cell));
    assert(!cell.ascent && !cell.cell_height && !cell.leading);
}

static int same_placement(const MMFontPlacement *left, const MMFontPlacement *right)
{
    return left->logical.left == right->logical.left && left->logical.top == right->logical.top &&
           left->logical.right == right->logical.right && left->logical.bottom == right->logical.bottom &&
           left->cell.left == right->cell.left && left->cell.top == right->cell.top &&
           left->cell.right == right->cell.right && left->cell.bottom == right->cell.bottom;
}

static void check_font_placement(void)
{
    static const MMFontCellMetrics cell = {9, 12, 3}, tall = {1, 2, 2147483645L};
    static const MMFontCellMetrics invalid = {1, 2, 2147483647L};
    static const MMI32 maximum = 2147483647L, minimum = -2147483647L - 1L;
    static const MMFontPlacement centered = {{20, 31, 41, 46}, {19, 31, 40, 43}};
    static const MMFontPlacement bottom = {{9, 25, 30, 40}, {9, 28, 30, 40}};
    MMFontPlacement result;

    assert(mm_font_place(&cell, 21, 30, 40, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_BASELINE, &result));
    assert(same_placement(&result, &centered));
    assert(!mm_font_place(&invalid, 21, 30, 40, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_BASELINE, &result));
    assert(!mm_font_place(&cell, 21, maximum, 0, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP, &result));
    assert(!mm_font_place(&cell, 21, 0, 0, -1, MM_FONT_ALIGN_TOP, &result));
    assert(!mm_font_place(&cell, 21, 0, 0, MM_FONT_ALIGN_LEFT, -1, &result));
    assert(same_placement(&result, &centered));

    assert(mm_font_place(&cell, 21, 30, 40, MM_FONT_ALIGN_RIGHT, MM_FONT_ALIGN_BOTTOM, &result));
    assert(same_placement(&result, &bottom));
    assert(!mm_font_place(&cell, maximum, -1073741825L, 0, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_TOP, &result));
    assert(same_placement(&result, &bottom));
    assert(mm_font_place(&cell, maximum, -1073741824L, 0, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_TOP, &result));
    assert(result.logical.left == minimum + 1 && result.logical.right == 0);
    assert(result.cell.left == minimum && result.cell.right == -1);

    assert(mm_font_place(&tall, 0, minimum, 0, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_MIDDLE, &result));
    assert(result.logical.top == -1073741823L && result.logical.bottom == 1073741824L);
    assert(result.cell.top == result.logical.top && result.cell.bottom == -1073741821L);
}

static void check_native_font_bounds(void)
{
    static const MMFontCellMetrics cell = {9, 12, 3};
    static const MMFontCellMetrics negative_height = {2, -12, -3};
    MMPixelRect bounds;
    MMFontPlacement placement;
    int h, v;
    for (h = MM_FONT_ALIGN_LEFT; h <= MM_FONT_ALIGN_RIGHT; ++h)
        for (v = MM_FONT_ALIGN_TOP; v <= MM_FONT_ALIGN_BOTTOM; ++v)
        {
            assert(!mm_font_native_bounds(&cell, 21, 30, 40, h, v, &bounds));
            assert(mm_font_place(&cell, 21, 30, 40, h, v, &placement));
            assert(bounds.left == placement.logical.left && bounds.right == placement.logical.right &&
                   bounds.top == placement.logical.top && bounds.bottom == placement.logical.bottom);
        }
    assert(mm_font_native_bounds(&cell, 21, 30, 40, -1, -1, &bounds) ==
           (MM_FONT_INVALID_HORIZONTAL | MM_FONT_INVALID_VERTICAL));
    assert(bounds.left == 30 && bounds.top == 40 && bounds.right == 51 && bounds.bottom == 55);
    assert(!mm_font_native_bounds(&negative_height, -21, 30, 40, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_MIDDLE, &bounds));
    assert(bounds.left == 40 && bounds.right == 19 && bounds.top == 47 && bounds.bottom == 32);
    assert(!mm_font_native_bounds(&cell, 21, 2147483647L, 0, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP, &bounds));
    assert(bounds.left == 2147483647L && bounds.right == -2147483628L);
}

typedef struct TestFontRun
{
    MMFontPlacement placement;
    MMI32 expected_bottom;
    int measured, rasterized, opaque;
    int reject_measure, reject_raster;
} TestFontRun;

static int measure_font_run(void *context, MMFontText text, MMFontFaceMetrics *metrics)
{
    TestFontRun *run = context;
    assert(text.count == 3 && text.unit == 1 && !memcmp(text.data, "A\0V", 3));
    ++run->measured;
    if (run->reject_measure)
        return 0;
    metrics->cell.ascent = 9;
    metrics->cell.cell_height = 12;
    metrics->cell.leading = 3;
    metrics->advance = 21;
    return 1;
}

static int rasterize_font_run(void *context, MMFontText text, int opaque, MMFontMaskBuffer *mask)
{
    TestFontRun *run = context;
    MMGlyphPlanes planes;
    assert(text.count == 3 && text.unit == 1 && !memcmp(text.data, "A\0V", 3));
    assert(run->measured > run->rasterized);
    assert(run->placement.logical.left == 20 && run->placement.cell.left == 19);
    assert(run->placement.logical.bottom == run->expected_bottom);
    ++run->rasterized;
    run->opaque = opaque;
    mm_font_mask_clear(mask);
    if (run->reject_raster || !mm_font_mask_allocate(mask, 1, opaque, &planes))
        return 0;
    mask->bounds.width = mask->bounds.height = 1;
    return 1;
}

static void check_font_layout_run(void)
{
    TestFontRun run = {0};
    static const MMFontFaceOps ops = {NULL, measure_font_run, rasterize_font_run, NULL};
    const MMFontText text = {"A\0V", 3, 1};
    MMFontFace face = {NULL, &ops};
    MMFontMaskBuffer mask = {0};
    face.context = &run;
    assert(mm_font_face_layout(&face, text, 30, 40, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_BASELINE, 1, &run.placement, NULL));
    assert(run.measured == 1 && run.rasterized == 0);
    assert(run.placement.logical.left == 20 && run.placement.logical.bottom == 46);
    assert(run.placement.cell.left == 19 && run.placement.cell.bottom == 43);
    run.reject_measure = 1;
    assert(!mm_font_face_layout(&face, text, 0, 0, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP, 0, &run.placement, &mask));
    assert(run.measured == 2 && run.rasterized == 0 && run.placement.logical.bottom == 46);
    run.reject_measure = 0;
    assert(!mm_font_face_layout(&face, text, 2147483647L, 0, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP, 0, &run.placement, &mask));
    assert(run.measured == 3 && run.rasterized == 0 && run.placement.logical.bottom == 46);
    run.expected_bottom = 56;
    assert(mm_font_face_layout(&face, text, 30, 50, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_BASELINE, 1, &run.placement, &mask));
    assert(run.measured == 4 && run.rasterized == 1 && run.opaque == 1 && run.placement.logical.bottom == 56);
    assert(mask.planes.coverage && mask.planes.background && mask.bounds.width == 1);
    run.reject_raster = 1;
    run.expected_bottom = 71;
    assert(!mm_font_face_layout(&face, text, 30, 65, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_BASELINE, 0, &run.placement, &mask));
    assert(run.measured == 5 && run.rasterized == 2 && run.opaque == 0 && run.placement.logical.bottom == 71);
    assert(!mask.planes.coverage && !mask.planes.background);
    mm_font_mask_clear(&mask);
}

typedef struct TestFaceCache
{
    MMFontFaceCache cache;
    MMFontFaceKey opened;
    unsigned attempts, made, released, native_releases, releases_on_open;
    int deny, had_active_on_open;
} TestFaceCache;

typedef struct TestCachedFace
{
    TestFaceCache *owner;
    int released;
} TestCachedFace;

static void *open_cached_face(void *context, const MMFontFaceKey *key)
{
    TestFaceCache *test = context;
    TestCachedFace *face;
    ++test->attempts;
    test->opened = *key;
    test->had_active_on_open = test->cache.face != NULL;
    test->releases_on_open = test->released;
    if (test->deny)
        return NULL;
    face = malloc(sizeof(*face));
    assert(face);
    face->owner = test;
    face->released = 0;
    ++test->made;
    return face;
}

static void close_cached_face(void *context)
{
    TestCachedFace *face = context;
    assert(!face->released && face->owner->cache.face == face);
    ++face->owner->released;
    face->released = 1;
    free(face);
}

static void close_native_cached_face(void *context)
{
    TestCachedFace *face = context;
    ++face->owner->native_releases;
    close_cached_face(face);
}

static void check_font_face_cache(void)
{
    static int first_handle, second_handle;
    TestFaceCache test = {0};
    MMFontFaceProvider portable = {NULL, open_cached_face, close_cached_face};
    MMFontFaceProvider native = {NULL, open_cached_face, close_native_cached_face};
    MMFontFaceKey key = {12, 16, 4, NULL}, other;
    void *first, *second;
    portable.context = native.context = &test;

    first = mm_font_face_cache_select(&test.cache, &key, &portable);
    assert(first && !test.had_active_on_open && test.attempts == 1 && test.opened.family == 12);
    assert(mm_font_face_cache_select(&test.cache, &key, &portable) == first && test.attempts == 1);
    other = key;
    other.style |= 8;
    test.deny = 1;
    assert(!mm_font_face_cache_select(&test.cache, &other, &portable));
    assert(test.cache.face == first && test.cache.key.style == 4 && test.attempts == 2 && !test.released);
    assert(mm_font_face_cache_select(&test.cache, &key, &portable) == first && test.attempts == 2);
    test.deny = 0;
    second = mm_font_face_cache_select(&test.cache, &other, &portable);
    assert(second && test.had_active_on_open && !test.releases_on_open && test.released == 1 && test.cache.key.style == 12);
    ++other.family;
    assert(mm_font_face_cache_select(&test.cache, &other, &portable) && test.released == 2);
    ++other.pixels;
    assert(mm_font_face_cache_select(&test.cache, &other, &portable) && test.released == 3);

    other.native = &first_handle;
    first = mm_font_face_cache_select(&test.cache, &other, &native);
    assert(first && test.released == 4 && !test.native_releases);
    other.family = other.pixels = 0;
    other.style = 0;
    assert(mm_font_face_cache_select(&test.cache, &other, &native) == first && test.attempts == 6);
    other.native = &second_handle;
    assert(mm_font_face_cache_select(&test.cache, &other, &native) && test.native_releases == 1);
    assert(mm_font_face_cache_select(&test.cache, &key, &portable) && test.native_releases == 2);
    mm_font_face_cache_clear(&test.cache);
    mm_font_face_cache_clear(&test.cache);
    assert(!test.cache.face && !test.cache.key.native && test.released == test.made && test.attempts == 8);
}

typedef struct TestPaintPatch
{
    MMU32 pixels[6];
    size_t count;
    unsigned calls;
    int deny;
} TestPaintPatch;

static void *allocate_paint_patch(void *context, size_t count)
{
    TestPaintPatch *patch = context;
    ++patch->calls;
    patch->count = count;
    return patch->deny || count > sizeof(patch->pixels) / sizeof(*patch->pixels) ? NULL : patch->pixels;
}

static void check_font_paint(void)
{
    static const unsigned char ink[] = {0, 0, 0, 0, 99, 0, 0, 128, 255, 99, 0, 0, 0, 0, 99};
    static const unsigned char paper[] = {0, 0, 0, 0, 99, 0, 255, 0, 128, 99, 0, 0, 0, 0, 99};
    static const MMU32 sample = 0xab102030UL;
    static MMU32 pixels[] = {0xab102030UL, 0xab102030UL, 0xab102030UL, 0x55,
                             0xab102030UL, 0xab102030UL, 0xab102030UL, 0x55};
    const MMPixelSurface source = {pixels, 3, 2, 16, 32};
    MMFontPlacement placement = {{0, 0, 3, 2}, {1, 0, 3, 1}};
    MMFontPaintMask mask = {{-2, -1, 4, 3}, 5, ink, paper, sizeof(ink), sizeof(paper)};
    TestPaintPatch patch = {{0}, 0, 0, 0};
    MMPixelRect bounds;

    assert(mm_font_paint32(&source, &placement, &mask, 0xff0000, MM_FONT_PAINT_TRANSPARENT, 0,
                           &patch, allocate_paint_patch, &bounds));
    assert(patch.count == 6 && bounds.left == 0 && bounds.top == 0 && bounds.right == 3 && bounds.bottom == 2);
    assert(patch.pixels[0] == sample && patch.pixels[1] == 0x881018 && patch.pixels[2] == 0xff0000);
    assert(patch.pixels[3] == sample && patch.pixels[4] == sample && patch.pixels[5] == sample);
    assert(mm_font_paint32(&source, &placement, &mask, 0xff0000, MM_FONT_PAINT_OPAQUE, 0xff,
                           &patch, allocate_paint_patch, &bounds));
    assert(patch.pixels[0] == 0xff && patch.pixels[1] == 0x881018 && patch.pixels[2] == 0xff0000);
    assert(mm_font_paint32(&source, &placement, &mask, 0xff0000, MM_FONT_PAINT_INVERT, 0,
                           &patch, allocate_paint_patch, &bounds));
    assert(patch.pixels[0] == 0xabefdfcfUL && patch.pixels[3] == 0xabefdfcfUL);

    mask.paper_bytes = sizeof(paper) - 1;
    assert(!mm_font_paint32(&source, &placement, &mask, 0, MM_FONT_PAINT_OPAQUE, 0,
                            &patch, allocate_paint_patch, &bounds));
    assert(patch.calls == 3);
    mask.paper_bytes = 0;
    patch.deny = 1;
    assert(!mm_font_paint32(&source, &placement, &mask, 0, MM_FONT_PAINT_OPAQUE, 0,
                            &patch, allocate_paint_patch, &bounds));
    assert(patch.calls == 4 && bounds.left == 0 && bounds.top == 0 && bounds.right == 3 && bounds.bottom == 2);
    assert(pixels[0] == sample && pixels[1] == sample && pixels[3] == 0x55);

    mask.bounds.left = placement.cell.left = 2147483647L;
    assert(mm_font_paint32(&source, &placement, &mask, 0, MM_FONT_PAINT_TRANSPARENT, 0,
                           &patch, allocate_paint_patch, &bounds));
    assert(patch.calls == 4 && !bounds.left && !bounds.top && !bounds.right && !bounds.bottom);
}

typedef struct TestPackedPaint
{
    MMU32 snapshot[6], patch[6];
    unsigned char words[16];
    int deny_paint, deny_words, paints, buffers;
} TestPackedPaint;

static int packed_scratch(void *context, MMI32 width, MMI32 height, MMI32 depth, MMPixelSurface *out)
{
    TestPackedPaint *test = context;
    assert(width == 3 && height == 2 && (depth == 32 || depth == 16));
    ++test->buffers;
    if (depth == 16 && test->deny_words)
        return 0;
    out->pixels = depth == 32 ? (void *)test->snapshot : (void *)test->words;
    out->width = width;
    out->height = height;
    out->pitch = depth == 32 ? 12 : 8;
    out->depth = depth;
    return 1;
}

static int packed_paint(void *context, const MMPixelSurface *source, MMFontPaintImage *out)
{
    TestPackedPaint *test = context;
    ++test->paints;
    assert(source->pixels == test->snapshot && source->depth == 32);
    assert(test->snapshot[0] == 0x800000ffUL && test->snapshot[1] == 0x8000ff00UL &&
           test->snapshot[2] == 0x80ff0000UL);
    if (test->deny_paint)
        return 0;
    memcpy(test->patch, test->snapshot, sizeof(test->patch));
    test->patch[0] = 0xff0000UL; /* Outside the clip. */
    test->patch[2] = 0xff0000UL; /* Repainting drops the reserved bit. */
    out->pixels = test->patch;
    out->count = 6;
    out->left = out->top = 0;
    out->width = 3;
    out->height = 2;
    return 1;
}

static void check_packed_font_paint(void)
{
    static const unsigned char original[] = {31, 128, 224, 131, 0, 252, 93, 94,
                                             31, 128, 224, 131, 0, 252, 95, 96};
    unsigned char pixels[sizeof(original)];
    MMPixelSurface target = {NULL, 3, 2, 8, 16};
    static const MMPixelRect clip = {1, 0, 3, 1};
    TestPackedPaint test = {{0}, {0}, {0}, 0, 0, 0, 0};
    MMFontPackedPaint services = {NULL, packed_scratch, packed_paint};

    memcpy(pixels, original, sizeof(pixels));
    target.pixels = pixels;
    services.context = &test;
    test.deny_paint = 1;
    assert(!mm_font_draw_packed(&target, &clip, NULL, &services));
    assert(test.buffers == 1 && test.paints == 1 && !memcmp(pixels, original, sizeof(pixels)));
    test.deny_paint = 0;
    test.deny_words = 1;
    assert(!mm_font_draw_packed(&target, &clip, NULL, &services));
    assert(test.buffers == 3 && test.paints == 2 && !memcmp(pixels, original, sizeof(pixels)));
    test.deny_words = 0;
    assert(mm_font_draw_packed(&target, &clip, NULL, &services));
    assert(test.buffers == 5 && test.paints == 3);
    assert(!memcmp(pixels, original, 5) && pixels[5] == 124 &&
           !memcmp(pixels + 6, original + 6, sizeof(pixels) - 6));
}

typedef struct TestIndexedPaint
{
    const MMPixelSurface *target;
    const MMPixelRect *clip;
    MMU32 background;
    int sequence;
} TestIndexedPaint;

static void indexed_fill(void *context, const MMPixelRect *bounds)
{
    TestIndexedPaint *test = context;
    MMPixelBrush brush = {{15, 15}, {0, 0}, {255, 255, 255, 255, 255, 255, 255, 255}};
    assert(test->sequence == 0 && bounds->right == 4 && bounds->bottom == 2);
    test->sequence = 1;
    mm_pixel_fill_rect(test->target, &brush, bounds, test->clip, NULL, -1, -1);
}

static void indexed_prepare(void *context, MMPixelMono *mono, unsigned char *paper_reference)
{
    TestIndexedPaint *test = context;
    test->sequence = test->sequence * 10 + 2;
    mono->foreground_reference = 1;
    *paper_reference = 2;
}

static void indexed_background(void *context, MMU32 background)
{
    TestIndexedPaint *test = context;
    test->sequence = test->sequence * 10 + 3;
    test->background = background;
}

static void check_indexed_font_paint(void)
{
    static const unsigned char ink[] = {255, 127, 128, 255, 255}, paper[] = {255, 255, 255, 255, 255};
    static const unsigned char mono_palette[] = {0, 0, 0, 0, 255, 255, 255, 0};
    static const MMPixelRect clip = {1, 0, 4, 1};
    unsigned char pixels[] = {0x66, 0x66, 0x77, 0x66, 0x66, 0x88};
    unsigned char palette[64] = {0};
    MMPixelImage target = {{NULL, 4, 2, 3, 4}, NULL, 16};
    MMFontPlacement placement = {{0, 0, 4, 2}, {0, 0, 4, 1}};
    MMFontPaintMask mask = {{0, 0, 4, 1}, 5, ink, paper, sizeof(ink), sizeof(paper)};
    TestIndexedPaint test = {NULL, &clip, 0, 0};
    MMFontIndexedPaint services = {NULL, indexed_fill, indexed_prepare, indexed_background};

    palette[2 * 4 + 2] = palette[3 * 4 + 2] = 153; /* First index wins a tie. */
    palette[7 * 4] = 255;
    target.surface.pixels = pixels;
    target.palette = palette;
    test.target = &target.surface;
    services.context = &test;
    assert(mm_font_draw_indexed(&target, &placement, &mask, 0x990000, MM_FONT_PAINT_OPAQUE, 0xff,
                                &clip, NULL, &services));
    assert(test.sequence == 2 && pixels[0] == 0x67 && pixels[1] == 0x22 && pixels[2] == 0x77 && pixels[5] == 0x88);

    memset(pixels, 0x66, sizeof(pixels));
    test.sequence = 0;
    assert(mm_font_draw_indexed(&target, &placement, &mask, 0x990000, MM_FONT_PAINT_INVERT, 0,
                                &clip, NULL, &services));
    assert(test.sequence == 12 && pixels[0] == 0x69 && pixels[1] == 0x22 && pixels[2] == 0x66);

    memset(pixels, 0xff, sizeof(pixels));
    test.sequence = 0;
    target.surface.depth = 1;
    target.colours = 2;
    target.palette = mono_palette;
    assert(mm_font_draw_indexed(&target, &placement, &mask, 0x103050, MM_FONT_PAINT_OPAQUE, 0x103050,
                                &clip, NULL, &services));
    assert(test.sequence == 23 && test.background == 0x02503010UL && pixels[0] == 0xbf && pixels[1] == 0xff);

    placement.cell.left = 2147483647L;
    mask.bounds.left = 1;
    assert(!mm_font_draw_indexed(&target, &placement, &mask, 0, MM_FONT_PAINT_TRANSPARENT, 0,
                                 &clip, NULL, &services));
    assert(test.sequence == 23 && pixels[0] == 0xbf);
}

typedef struct TestDrawRun
{
    char events[8], fail;
    size_t count;
    int mask, opaque, mode;
    MMI32 x, y;
} TestDrawRun;

static int draw_run_event(TestDrawRun *run, char event)
{
    assert(run->count + 1 < sizeof(run->events));
    run->events[run->count++] = event;
    return event != run->fail;
}

static int draw_run_rgb555(void *context)
{
    return draw_run_event(context, '5');
}

static int draw_run_rgb(void *context, int paper, MMU32 *rgb)
{
    *rgb = paper ? 0x123456UL : 0x432100UL;
    return draw_run_event(context, paper ? 'B' : 'F');
}

static int draw_run_layout(void *context, int mask, int opaque, MMFontPlacement *placement)
{
    static const MMFontPlacement placed = {{1, 2, 9, 10}, {0, 2, 8, 9}};
    TestDrawRun *run = context;
    run->mask = mask;
    run->opaque = opaque;
    *placement = placed;
    return draw_run_event(run, 'L');
}

static int draw_run_paint(TestDrawRun *run, const MMFontPlacement *placement, MMU32 ink, int mode,
                          MMU32 paper, char route)
{
    assert(placement->logical.left == 1 && placement->cell.left == 0);
    assert(run->mask == (route == 'I') && run->opaque == (mode == MM_FONT_PAINT_OPAQUE));
    assert(ink == 0x432100UL && paper == (run->opaque ? 0x123456UL : 0));
    run->mode = mode;
    return draw_run_event(run, route);
}

static int draw_run_indexed(void *context, const MMFontPlacement *placement, MMU32 ink, int mode, MMU32 paper)
{
    return draw_run_paint(context, placement, ink, mode, paper, 'I');
}

static int draw_run_packed(void *context, const MMFontPlacement *placement, MMU32 ink, int mode, MMU32 paper)
{
    return draw_run_paint(context, placement, ink, mode, paper, 'P');
}

static void draw_run_outline(void *context, const MMPixelRect *bounds)
{
    assert(bounds->left == 1 && bounds->top == 2 && bounds->right == 9 && bounds->bottom == 10);
    draw_run_event(context, 'O');
}

static void check_font_draw_run(void)
{
    static const struct
    {
        MMI32 depth;
        int ink, paper, boxed, ok, mode;
        char fail;
        const char *events;
    } cases[] = {
        {0,  MM_PIXEL_COLOR, MM_PIXEL_COLOR,  1, 0, -1,  0,  ""},
        {15, MM_PIXEL_COLOR, MM_PIXEL_CLEAR,  0, 0, -1,  0,  ""},
        {16, MM_PIXEL_CLEAR, MM_PIXEL_COLOR,  0, 0, -1,  0,  ""},
        {8,  MM_PIXEL_INVERT, MM_PIXEL_COLOR, 1, 0, -1,  0,  ""},
        {16, MM_PIXEL_COLOR, MM_PIXEL_CLEAR,  1, 0, -1,  '5', "5"},
        {4,  MM_PIXEL_COLOR, MM_PIXEL_COLOR,  1, 0, -1,  'F', "F"},
        {4,  MM_PIXEL_COLOR, MM_PIXEL_COLOR,  1, 0, -1,  'L', "FL"},
        {4,  MM_PIXEL_COLOR, MM_PIXEL_COLOR,  1, 0, -1,  'B', "FLB"},
        {4,  MM_PIXEL_COLOR, MM_PIXEL_COLOR,  1, 0, MM_FONT_PAINT_OPAQUE, 'I', "FLBI"},
        {32, MM_PIXEL_COLOR, MM_PIXEL_INVERT, 1, 0, MM_FONT_PAINT_INVERT, 'P', "FLP"},
        {1,  MM_PIXEL_COLOR, MM_PIXEL_COLOR,  1, 1, MM_FONT_PAINT_OPAQUE, 0, "FLBIO"},
        {4,  MM_PIXEL_COLOR, MM_PIXEL_CLEAR,  0, 1, MM_FONT_PAINT_TRANSPARENT, 0, "FLI"},
        {8,  MM_PIXEL_COLOR, MM_PIXEL_INVERT, 1, 1, MM_FONT_PAINT_INVERT, 0, "FLIO"},
        {16, MM_PIXEL_COLOR, MM_PIXEL_COLOR,  0, 1, MM_FONT_PAINT_OPAQUE, 0, "5FLBP"},
        {24, MM_PIXEL_COLOR, MM_PIXEL_CLEAR,  1, 1, MM_FONT_PAINT_TRANSPARENT, 0, "FLPO"},
        {32, MM_PIXEL_COLOR, MM_PIXEL_INVERT, 0, 1, MM_FONT_PAINT_INVERT, 0, "FLP"}
    };
    MMFontDrawRun services = {NULL, draw_run_rgb555, draw_run_rgb, draw_run_layout,
                              draw_run_indexed, draw_run_packed, NULL};
    size_t i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        TestDrawRun run = {0};
        run.fail = cases[i].fail;
        run.mode = -1;
        services.context = &run;
        services.outline = cases[i].boxed ? draw_run_outline : NULL;
        assert(mm_font_draw_run(cases[i].depth, cases[i].ink, cases[i].paper, &services) == cases[i].ok);
        assert(strcmp(run.events, cases[i].events) == 0 && run.mode == cases[i].mode);
    }
}

static int native_text_clip(void *context) { return draw_run_event(context, 'C'); }
static int native_text_select(void *context) { return draw_run_event(context, 'S'); }

static int native_text_bounds(void *context, MMPixelRect *bounds)
{
    bounds->left = 1;
    bounds->top = 2;
    bounds->right = 9;
    bounds->bottom = 10;
    return draw_run_event(context, 'M');
}

static int native_text_invert(void *context, const MMPixelRect *bounds)
{
    assert(bounds->left == 1 && bounds->top == 2 && bounds->right == 9 && bounds->bottom == 10);
    return draw_run_event(context, 'I');
}

static int native_text_output(void *context, MMI32 x, MMI32 y, int opaque, int black_ink)
{
    TestDrawRun *run = context;
    run->x = x;
    run->y = y;
    run->opaque = opaque;
    run->mode = black_ink;
    return draw_run_event(run, 'T');
}

static void check_native_font_draw(void)
{
    static const struct
    {
        int vertical, ink, paper, boxed, ok;
        char fail;
        const char *events;
    } cases[] = {
        {MM_FONT_ALIGN_TOP,      MM_PIXEL_COLOR,  MM_PIXEL_CLEAR,  0, 1, 0,   "CST"},
        {MM_FONT_ALIGN_BASELINE, MM_PIXEL_COLOR,  MM_PIXEL_COLOR,  0, 1, 0,   "CST"},
        {MM_FONT_ALIGN_BOTTOM,   MM_PIXEL_CLEAR,  MM_PIXEL_CLEAR,  1, 1, 0,   "CMTO"},
        {MM_FONT_ALIGN_MIDDLE,   MM_PIXEL_COLOR,  MM_PIXEL_COLOR,  0, 1, 0,   "CMT"},
        {MM_FONT_ALIGN_BASELINE, MM_PIXEL_INVERT, MM_PIXEL_INVERT, 0, 1, 0,   "CMIT"},
        {MM_FONT_ALIGN_MIDDLE,   MM_PIXEL_INVERT, MM_PIXEL_INVERT, 1, 1, 0,   "CMITO"},
        {MM_FONT_ALIGN_MIDDLE,   MM_PIXEL_COLOR,  MM_PIXEL_INVERT, 1, 0, 'C', "C"},
        {MM_FONT_ALIGN_TOP,      MM_PIXEL_COLOR,  MM_PIXEL_CLEAR,  0, 0, 'S', "CS"},
        {MM_FONT_ALIGN_MIDDLE,   MM_PIXEL_COLOR,  MM_PIXEL_INVERT, 1, 0, 'M', "CM"},
        {MM_FONT_ALIGN_MIDDLE,   MM_PIXEL_COLOR,  MM_PIXEL_INVERT, 1, 0, 'I', "CMI"},
        {MM_FONT_ALIGN_MIDDLE,   MM_PIXEL_COLOR,  MM_PIXEL_INVERT, 1, 0, 'T', "CMIT"}
    };
    MMFontNativeDraw services = {NULL, native_text_clip, native_text_select, native_text_bounds,
                                 native_text_invert, native_text_output, NULL};
    size_t i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        TestDrawRun run = {0};
        run.fail = cases[i].fail;
        services.context = &run;
        services.outline = cases[i].boxed ? draw_run_outline : NULL;
        assert(mm_font_draw_native(30, 40, cases[i].vertical, cases[i].ink, cases[i].paper, &services) == cases[i].ok);
        assert(strcmp(run.events, cases[i].events) == 0);
        if (strchr(run.events, 'T'))
        {
            assert(run.x == 30 && run.y == (cases[i].vertical == MM_FONT_ALIGN_MIDDLE ? 2 : 40));
            assert(run.opaque == (cases[i].paper == MM_PIXEL_COLOR) && run.mode == (cases[i].ink != MM_PIXEL_COLOR));
        }
    }
}

typedef struct TestGdiMask
{
    unsigned char pixels[4 * 28], ink[24], paper[24];
    int drawn, allocated, deny_pass, deny_allocation, blank;
} TestGdiMask;

static int draw_gdi_mask(void *context, int opaque)
{
    TestGdiMask *mask = context;
    size_t i;
    assert(opaque == mask->drawn);
    ++mask->drawn;
    for (i = 0; i < sizeof(mask->pixels); ++i)
        assert(mask->pixels[i] == 0);
    if (mask->deny_pass == mask->drawn)
        return 0;
    mask->pixels[3] = 255; /* The reserved byte contributes no coverage. */
    if (mask->blank)
        return 1;
    if (opaque)
    {
        mask->pixels[28 + 2 * 4] = 1;
        mask->pixels[28 + 4 * 4 + 1] = 2;
        mask->pixels[56 + 2 * 4 + 2] = 3;
        mask->pixels[56 + 4 * 4] = 4;
    }
    else
    {
        mask->pixels[1 * 4 + 1] = 1;
        mask->pixels[28 + 3 * 4 + 2] = 2;
        mask->pixels[84 + 5 * 4] = 3;
    }
    return 1;
}

static int allocate_gdi_mask(void *context, size_t bytes, int opaque, MMGlyphPlanes *planes)
{
    TestGdiMask *mask = context;
    assert(bytes == (opaque ? 6 : 20));
    ++mask->allocated;
    if (mask->deny_allocation)
        return 0;
    planes->coverage = mask->ink;
    planes->background = opaque ? mask->paper : NULL;
    return 1;
}

static void check_gdi_font_mask(void)
{
    static const unsigned char expected_ink[] = {
        255, 0, 0, 0, 0,
        0, 0, 255, 0, 0,
        0, 0, 0, 0, 0,
        0, 0, 0, 0, 255
    };
    static const unsigned char opaque_ink[] = {0, 255, 0, 0, 0, 0};
    static const unsigned char opaque_paper[] = {255, 0, 255, 255, 0, 255};
    MMPixelSurface surface = {NULL, 0, 0, 0, 0};
    MMGlyphBounds bounds;
    MMI32 origin;
    TestGdiMask mask = {0};
    MMFontGdiMask services = {NULL, draw_gdi_mask, allocate_gdi_mask};
    services.context = &mask;

    assert(mm_font_gdi_mask_surface(21, 12, &surface, &origin));
    assert(!surface.pixels && surface.width == 45 && surface.height == 36 &&
           surface.pitch == 180 && surface.depth == 32 && origin == 12);
    assert(!mm_font_gdi_mask_surface(2147483647L, 2, &surface, &origin));
    assert(!mm_font_gdi_mask_surface(0, 2147483647L, &surface, &origin));
    assert(!mm_font_gdi_mask_surface(-4, 1, &surface, &origin));
    assert(!mm_font_gdi_mask_surface(0, -4, &surface, &origin));
    assert(surface.width == 45 && origin == 12);
    assert(mm_font_gdi_mask_surface(-3, 1, &surface, &origin));
    assert(surface.width == 1 && surface.height == 5 && origin == 2);

    surface.pixels = mask.pixels;
    surface.width = 6;
    surface.height = 4;
    surface.pitch = 28;
    memset(mask.pixels, 0xcc, sizeof(mask.pixels));
    assert(mm_font_gdi_raster_mask(&surface, 3, 0, &services, &bounds));
    assert(mask.drawn == 1 && mask.allocated == 1);
    assert(bounds.left == -2 && bounds.top == -3 && bounds.width == 5 && bounds.height == 4);
    assert(memcmp(mask.ink, expected_ink, sizeof(expected_ink)) == 0);
    mask.drawn = mask.allocated = 0;
    assert(mm_font_gdi_raster_mask(&surface, 3, 1, &services, &bounds));
    assert(mask.drawn == 2 && mask.allocated == 1);
    assert(bounds.left == -1 && bounds.top == -2 && bounds.width == 3 && bounds.height == 2);
    assert(memcmp(mask.ink, opaque_ink, sizeof(opaque_ink)) == 0);
    assert(memcmp(mask.paper, opaque_paper, sizeof(opaque_paper)) == 0);

    mask.drawn = mask.allocated = 0;
    mask.deny_pass = 1;
    assert(!mm_font_gdi_raster_mask(&surface, 3, 1, &services, &bounds));
    assert(mask.drawn == 1 && mask.allocated == 0 && bounds.left == -1 && bounds.width == 3);
    mask.drawn = 0;
    mask.deny_pass = 2;
    assert(!mm_font_gdi_raster_mask(&surface, 3, 1, &services, &bounds));
    assert(mask.drawn == 2 && mask.allocated == 0 && bounds.top == -2 && bounds.height == 2);
    mask.drawn = mask.deny_pass = 0;
    mask.deny_allocation = 1;
    assert(!mm_font_gdi_raster_mask(&surface, 3, 0, &services, &bounds));
    assert(mask.drawn == 1 && mask.allocated == 1 && bounds.left == -1 && bounds.width == 3);

    mask.drawn = mask.allocated = 0;
    mask.blank = 1;
    assert(mm_font_gdi_raster_mask(&surface, 3, 1, &services, &bounds));
    assert(mask.drawn == 2 && mask.allocated == 0);
    assert(!bounds.left && !bounds.top && !bounds.width && !bounds.height);
    surface.pitch = 20;
    assert(!mm_font_gdi_raster_mask(&surface, 3, 1, &services, &bounds));
    assert(mask.drawn == 2 && mask.allocated == 0);
}

typedef struct TestGdiColour
{
    MMU32 pixels[35], bitmap[30], output[30];
    int steps, reject, invert, opaque;
} TestGdiColour;

static void *allocate_gdi_colour(void *context, size_t count)
{
    TestGdiColour *test = context;
    assert(count == 25);
    test->steps = test->steps * 10 + 1;
    return test->reject == 1 ? NULL : test->output;
}

static int scratch_gdi_colour(void *context, MMI32 width, MMI32 height, MMPixelSurface *bitmap)
{
    TestGdiColour *test = context;
    assert(width == 5 && height == 5);
    test->steps = test->steps * 10 + 2;
    bitmap->pixels = test->bitmap;
    bitmap->width = width;
    bitmap->height = height;
    bitmap->pitch = test->reject == 4 ? 24 : 20;
    bitmap->depth = 32;
    return test->reject != 2;
}

static int draw_gdi_colour(void *context, MMI32 x, MMI32 y, int opaque)
{
    TestGdiColour *test = context;
    int col, row;
    MMU32 expected;
    assert(x == 2 && y == 1 && opaque == test->opaque);
    test->steps = test->steps * 10 + 3;
    for (row = 0; row < 5; ++row)
        for (col = 0; col < 5; ++col)
        {
            expected = test->pixels[row * 7 + col + 1];
            if (test->invert && col >= 1 && col < 3 && row >= 1 && row < 3)
                expected ^= 0xffffffUL;
            assert(test->bitmap[row * 5 + col] == expected);
        }
    test->bitmap[5 + 2] = 0x420000abUL;
    return test->reject != 3;
}

static void check_gdi_font_colour(void)
{
    TestGdiColour test = {0};
    MMU32 original[35];
    MMPixelSurface source = {NULL, 6, 5, 28, 32};
    const MMFontPlacement placement = {{2, 1, 4, 3}, {3, 1, 5, 2}};
    const MMFontPlacement offscreen = {{0, 0, 0, 0}, {-2147483647L - 1, 0, -2147483647L, 0}};
    MMFontGdiPaint services = {NULL, allocate_gdi_colour, scratch_gdi_colour, draw_gdi_colour};
    MMPixelRect bounds;
    int i, mode;
    source.pixels = test.pixels;
    services.context = &test;
    for (i = 0; i < 35; ++i)
        original[i] = test.pixels[i] = 0x81010101UL * (MMU32)(i + 1);
    for (mode = MM_FONT_PAINT_TRANSPARENT; mode <= MM_FONT_PAINT_INVERT; ++mode)
    {
        test.steps = 0;
        test.invert = mode == MM_FONT_PAINT_INVERT;
        test.opaque = mode == MM_FONT_PAINT_OPAQUE;
        assert(mm_font_gdi_paint32(&source, &placement, 2, 1, mode, &services, &bounds));
        assert(test.steps == 123 && bounds.left == 1 && bounds.top == 0 && bounds.right == 6 && bounds.bottom == 5);
        assert(!memcmp(test.bitmap, test.output, 25 * sizeof(MMU32)) && test.output[7] == 0x420000abUL);
        assert(!memcmp(original, test.pixels, sizeof(original)));
    }

    for (i = 1; i <= 4; ++i)
    {
        test.reject = i;
        test.steps = 0;
        test.output[7] = 0x12345678UL;
        assert(!mm_font_gdi_paint32(&source, &placement, 2, 1, MM_FONT_PAINT_INVERT, &services, &bounds));
        assert(test.steps == (i == 1 ? 1 : i == 3 ? 123 : 12));
        assert(test.output[7] == 0x12345678UL && bounds.left == 1 && bounds.bottom == 5);
        assert(!memcmp(original, test.pixels, sizeof(original)));
    }
    test.steps = 0;
    assert(mm_font_gdi_paint32(&source, &offscreen, 2147483647L, 1, MM_FONT_PAINT_OPAQUE, &services, &bounds));
    assert(!test.steps && !bounds.left && !bounds.top && !bounds.right && !bounds.bottom);
    source.pitch = 23;
    assert(!mm_font_gdi_paint32(&source, &placement, 2, 1, MM_FONT_PAINT_INVERT, &services, &bounds));
    assert(!test.steps);
}

typedef struct TestGlyphPlanes
{
    unsigned char ink[32], paper[32];
    size_t bytes, calls;
    int opaque, deny;
} TestGlyphPlanes;

static void read_glyph_position(const void *context, size_t index, MMPositionedGlyph *out)
{
    const MMPositionedGlyph *positions = context;
    *out = positions[index];
}

static int allocate_test_planes(void *context, size_t size, int opaque, MMGlyphPlanes *planes)
{
    TestGlyphPlanes *test = context;
    ++test->calls;
    if (test->deny || size > sizeof(test->ink))
        return 0;
    test->bytes = size;
    test->opaque = opaque;
    memset(test->ink, 0, size);
    planes->coverage = test->ink;
    if (opaque)
    {
        memset(test->paper, 0, size);
        planes->background = test->paper;
    }
    return 1;
}

static void check_glyph_composition(void)
{
    static unsigned char first[] = {10, 80, 20, 90, 40, 70};
    static unsigned char second[] = {120, 30, 15, 55};
    static const MMGlyphMask shapes[] = {{first, 3, 2}, {second, 2, 2}, {NULL, 0, 0}};
    static const MMPositionedGlyph original[] = {{-2, -1, &shapes[0]}, {-1, 0, &shapes[1]}, {4, 3, &shapes[2]}};
    static const unsigned char ink[] = {
        10, 80, 20, 0, 0, 0,
        90, 120, 70, 0, 0, 0,
        0, 15, 55, 0, 0, 0,
        0, 0, 0, 0, 0, 0,
        0, 0, 255, 255, 255, 0
    };
    static const unsigned char paper[] = {
        0, 0, 0, 0, 0, 0,
        0, 0, 255, 255, 255, 0,
        0, 0, 255, 255, 255, 0,
        0, 0, 255, 255, 255, 0,
        0, 0, 0, 0, 0, 0
    };
    TestGlyphPlanes planes = {0};
    MMGlyphBounds bounds = {0};
    MMPositionedGlyph positions[3];
    MMGlyphRun run = {3, 2, 3, 1, 1, 3, NULL, read_glyph_position};

    memcpy(positions, original, sizeof(positions));
    run.context = positions;
    assert(mm_glyph_run_compose(&run, &bounds, &planes, allocate_test_planes));
    assert(bounds.left == -2 && bounds.top == -1 && bounds.width == 6 && bounds.height == 5);
    assert(planes.opaque && planes.bytes == sizeof(ink));
    assert(!memcmp(planes.ink, ink, sizeof(ink)) && !memcmp(planes.paper, paper, sizeof(paper)));

    run.opaque = run.underline = 0;
    assert(mm_glyph_run_compose(&run, &bounds, &planes, allocate_test_planes));
    assert(bounds.left == -2 && bounds.top == -1 && bounds.width == 6 && bounds.height == 4);
    assert(!planes.opaque && planes.bytes == 24 && !memcmp(planes.ink, ink, 24));
    planes.deny = 1;
    assert(!mm_glyph_run_compose(&run, &bounds, &planes, allocate_test_planes));
    assert(planes.calls == 3 && bounds.left == -2 && bounds.top == -1 && bounds.width == 6 && bounds.height == 4);

    planes.deny = 0;
    positions[0].x = 2147483647L;
    assert(!mm_glyph_run_compose(&run, &bounds, &planes, allocate_test_planes));
    positions[0].x = -2147483647L - 1;
    assert(!mm_glyph_run_compose(&run, &bounds, &planes, allocate_test_planes));
    assert(planes.calls == 3 && bounds.width == 6 && bounds.height == 4);

    positions[0].y = 0;
    positions[0].mask = &shapes[2];
    run.count = 1;
    assert(mm_glyph_run_compose(&run, &bounds, &planes, allocate_test_planes));
    assert(planes.calls == 3 && !bounds.left && !bounds.top && !bounds.width && !bounds.height);

    run.count = 0;
    run.underline = 1;
    assert(mm_glyph_run_compose(&run, &bounds, &planes, allocate_test_planes));
    assert(planes.calls == 4 && !planes.opaque && bounds.width == 3 && bounds.height == 4);
    assert(!memcmp(planes.ink, "\0\0\0\0\0\0\0\0\0\xff\xff\xff", 12));
}

static void check_owned_font_buffers(void)
{
    MMFontMaskBuffer mask = {0};
    MMFontImageBuffer image = {0};
    MMGlyphPlanes planes;
    MMFontPaintMask view;
    const MMPixelRect patch = {2, 3, 5, 5};
    void *pixels;

    assert(mm_font_mask_allocate(&mask, 4, 1, &planes));
    assert(planes.background == planes.coverage + 4 && mask.bytes == 4);
    assert(!memcmp(planes.coverage, "\0\0\0\0\0\0\0\0", 8));
    mask.bounds.width = mask.bounds.height = 2;
    planes.coverage[0] = 128;
    planes.background[0] = 255;
    assert(!mm_font_mask_allocate(&mask, (size_t)-1, 1, &planes));
    view = mm_font_mask_view(&mask);
    assert(view.pitch == 2 && view.ink_bytes == 4 && view.paper_bytes == 4 &&
           view.ink[0] == 128 && view.paper[0] == 255);
    assert(mm_font_mask_allocate(&mask, 2, 0, &planes));
    assert(!planes.background && !planes.coverage[0] && !mask.bounds.width);
    mm_font_mask_clear(&mask);
    mm_font_mask_clear(&mask);
    assert(!mask.bytes && !mask.planes.coverage && !mask.planes.background);

    pixels = mm_font_image_allocate(&image, 6);
    assert(pixels && image.view.pixels == pixels && image.view.count == 6);
    mm_font_image_set_bounds(&image, &patch);
    assert(!mm_font_image_allocate(&image, (size_t)-1));
    assert(image.view.left == 2 && image.view.top == 3 && image.view.width == 3 && image.view.height == 2 &&
           image.view.pixels == pixels && image.view.count == 6);
    mm_font_image_clear(&image);
    mm_font_image_clear(&image);
    assert(!image.view.pixels && !image.view.count && !image.view.width);
}

int main(void)
{
    static const size_t all[] = {13, 9, 15, 4, 10, 11};
    static const size_t outlines[] = {13, 16, 4, 10, 11};
    FamilyCheck check = {all, sizeof(all) / sizeof(all[0]), 0};

    check_sfnt_rebuild();
    check_selection("stAGe", 14, 1, 0, 1);
    check_selection("Stage", 20, 1, 0, 2);
    check_selection("Stage", 22, 1, 0, 2);
    check_selection("Stage", 16, 1, 0, 2);
    check_selection("Stage", 16, 0, 0, 4);
    check_selection("Stage", 16, 0, 1, 7);
    check_selection("Stage", 16, 1, 1, 0);
    check_selection("\xc3\x89" "TA", 16, 0, 0, 10);
    check_selection("\xc3\xa9" "TA", 16, 0, 0, 11);
    check_selection("Stag", 16, 0, 0, (size_t)-1);
    check_selection("", 16, 0, 0, (size_t)-1);
    check_selection("Stage", 0, 0, 0, (size_t)-1);
    check_selection("Stage", 32768, 0, 0, (size_t)-1);

    assert(mm_font_catalog_families(&source, 1, check_family, &check));
    assert(check.visited == check.count);
    check.expected = outlines;
    check.count = sizeof(outlines) / sizeof(outlines[0]);
    check.visited = 0;
    assert(mm_font_catalog_families(&source, 0, check_family, &check));
    assert(check.visited == check.count);
    check.visited = 0;
    assert(!mm_font_catalog_families(&source, 0, stop_at_family, &check));
    assert(check.visited == 1);
    check_font_names();
    check_freetype_face_selection();
    check_font_characters();
    check_glyph_bitmaps();
    check_glyph_layout();
    check_font_cell_metrics();
    check_font_placement();
    check_native_font_bounds();
    check_font_layout_run();
    check_font_face_cache();
    check_font_paint();
    check_packed_font_paint();
    check_indexed_font_paint();
    check_font_draw_run();
    check_native_font_draw();
    check_gdi_font_mask();
    check_gdi_font_colour();
    check_glyph_composition();
    check_owned_font_buffers();
    return 0;
}
