/* Licensed under the MIT License. */
#include "mm/font_catalog.h"
#include "mm/text.h"
#include <assert.h>
#include <string.h>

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

int main(void)
{
    static const size_t all[] = {13, 9, 15, 4, 10, 11};
    static const size_t outlines[] = {13, 16, 4, 10, 11};
    FamilyCheck check = {all, sizeof(all) / sizeof(all[0]), 0};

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
    return 0;
}
