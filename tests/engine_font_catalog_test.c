/* Licensed under the MIT License. */
#include "mm/font_catalog.h"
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
    return 0;
}
