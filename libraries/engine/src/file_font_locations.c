/* Licensed under the MIT License. */
#include "mm/file_font_locations.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#endif

struct MMOwnedFileFontLocations
{
    MMFileFontLocations view;
    MMFileFontRoot *roots;
    size_t capacity;
};

static MMNativePathChar *append_path(const MMNativePathChar *path, size_t length, const char *suffix)
{
    const size_t extra = strlen(suffix);
    MMNativePathChar *result;
    size_t i;
    if (length >= (size_t)-1 / sizeof(*result) - extra)
        return NULL;
    result = malloc((length + extra + 1) * sizeof(*result));
    if (!result)
        return NULL;
    memcpy(result, path, length * sizeof(*result));
    for (i = 0; i <= extra; ++i)
        result[length + i] = (MMNativePathChar)(unsigned char)suffix[i];
    return result;
}

static int add_root(MMOwnedFileFontLocations *owner, const MMNativePathChar *path, size_t length,
                    const char *suffix, int recursive)
{
    MMFileFontRoot *roots, *root;
    size_t capacity;
    if (owner->view.root_count == owner->capacity)
    {
        capacity = owner->capacity ? owner->capacity * 2 : 8;
        if (capacity <= owner->capacity || capacity > (size_t)-1 / sizeof(*roots))
            return 0;
        roots = realloc(owner->roots, capacity * sizeof(*roots));
        if (!roots)
            return 0;
        owner->roots = roots;
        owner->capacity = capacity;
    }
    root = &owner->roots[owner->view.root_count];
    root->path = append_path(path, length, suffix);
    if (!root->path)
        return 0;
    root->recursive = recursive;
    ++owner->view.root_count;
    return 1;
}

static int add_roots(MMOwnedFileFontLocations *owner, const MMNativePathChar *list, MMNativePathChar separator,
                     const char *suffix)
{
    const MMNativePathChar *begin, *end;
    if (!list)
        return 1;
    for (begin = end = list; ; ++end)
    {
        if (*end && *end != separator)
            continue;
        if (end != begin && !add_root(owner, begin, (size_t)(end - begin), suffix, 1))
            return 0;
        if (!*end)
            return 1;
        begin = end + 1;
    }
}

#ifdef _WIN32
static const char *system_bitmap_suffix(MMI32 cell_height)
{
    return cell_height > 18 ? "\\Fonts\\8514sys.fon" : "\\Fonts\\vgasys.fon";
}

int mm_file_font_read_system_bitmap(const wchar_t *family, MMI32 cell_height, MMFontBytes *out)
{
    wchar_t path[MAX_PATH], *end;
    const char *suffix;
    UINT length;
    if (!family || _wcsicmp(family, L"System") != 0)
        return 0;
    length = GetWindowsDirectoryW(path, MAX_PATH);
    if (!length || length >= MAX_PATH - 32)
        return 0;
    end = path + length;
    suffix = system_bitmap_suffix(cell_height);
    while (*suffix)
        *end++ = (unsigned char)*suffix++;
    *end = 0;
    return mm_font_bytes_read_utf16(path, out);
}

static int discover(MMOwnedFileFontLocations *owner)
{
    MMNativePathChar path[32768];
    DWORD length;
    length = GetEnvironmentVariable(TEXT("KAUAI_FONT_PATH"), (TCHAR *)path, 32768);
    if (length && length < 32768 && !add_roots(owner, path, ';', ""))
        return 0;
    length = GetEnvironmentVariable(TEXT("LOCALAPPDATA"), (TCHAR *)path, 32768);
    if (length && length < 32768 && !add_root(owner, path, length, "\\Microsoft\\Windows\\Fonts", 0))
        return 0;
    length = GetWindowsDirectory((TCHAR *)path, 32768);
    if (length && length < 32760)
    {
        if (!add_root(owner, path, length, "\\Fonts", 0))
            return 0;
        owner->view.system_bitmap = append_path(path, length, system_bitmap_suffix(MM_FILE_FONT_DEFAULT_PIXELS));
        if (!owner->view.system_bitmap)
            return 0;
    }
    return 1;
}
#else
#define FONT_NAME(value) {value, sizeof(value) - 1}
static int discover(MMOwnedFileFontLocations *owner)
{
    const char *home = getenv("HOME");
#ifdef __APPLE__
    static const MMFileFontName families[] = {
        FONT_NAME("Helvetica"), FONT_NAME("Helvetica Neue"), FONT_NAME("Arial"),
        FONT_NAME("DejaVu Sans"), FONT_NAME("Liberation Sans")
    };
    static const char shared[] = "/Library/Fonts", system[] = "/System/Library/Fonts";
#else
    static const MMFileFontName families[] = {
        FONT_NAME("DejaVu Sans"), FONT_NAME("Liberation Sans"), FONT_NAME("Noto Sans"),
        FONT_NAME("Arial"), FONT_NAME("Helvetica")
    };
    const char *data = getenv("XDG_DATA_HOME"), *directories = getenv("XDG_DATA_DIRS");
#endif
    if (!add_roots(owner, getenv("KAUAI_FONT_PATH"), ':', ""))
        return 0;
#ifdef __APPLE__
    if ((home && *home && !add_root(owner, home, strlen(home), shared, 1)) ||
        !add_root(owner, shared, sizeof(shared) - 1, "", 1) ||
        !add_root(owner, system, sizeof(system) - 1, "", 1))
        return 0;
#else
    if (data && *data)
    {
        if (!add_root(owner, data, strlen(data), "/fonts", 1))
            return 0;
    }
    else if (home && *home && !add_root(owner, home, strlen(home), "/.local/share/fonts", 1))
        return 0;
    if (home && *home && !add_root(owner, home, strlen(home), "/.fonts", 1))
        return 0;
    if (!add_roots(owner, directories && *directories ? directories : "/usr/local/share:/usr/share", ':', "/fonts"))
        return 0;
#endif
    owner->view.system_families = families;
    owner->view.system_family_count = sizeof(families) / sizeof(families[0]);
    return 1;
}
#undef FONT_NAME
#endif

MMOwnedFileFontLocations *mm_file_font_locations_default(void)
{
    MMOwnedFileFontLocations *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    if (!discover(owner))
    {
        mm_file_font_locations_destroy(owner);
        return NULL;
    }
    owner->view.roots = owner->roots;
    return owner;
}

const MMFileFontLocations *mm_file_font_locations_get(const MMOwnedFileFontLocations *owner)
{
    return &owner->view;
}

void mm_file_font_locations_destroy(MMOwnedFileFontLocations *owner)
{
    size_t i;
    if (!owner)
        return;
    for (i = 0; i < owner->view.root_count; ++i)
        free((MMNativePathChar *)owner->roots[i].path);
    free(owner->roots);
    free((MMNativePathChar *)owner->view.system_bitmap);
    free(owner);
}
