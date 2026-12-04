/* Licensed under the MIT License. */
#include "mm/font_files.h"
#include <stdlib.h>
#include <string.h>

typedef struct FontEntry
{
    MMNativePathChar *path;
    int directory;
} FontEntry;

static size_t path_length(const MMNativePathChar *path)
{
    const MMNativePathChar *end = path;
    while (*end)
        ++end;
    return (size_t)(end - path);
}

static int font_extension(const MMNativePathChar *name)
{
    static const char *const extensions[] = {"ttf", "otf", "ttc", "otc", "fon", "fnt", "dfont"};
    const MMNativePathChar *suffix = NULL, *p;
    const char *expected;
    size_t i;
    unsigned ch;
    for (p = name; *p; ++p)
        if (*p == '.')
            suffix = p + 1;
    if (!suffix)
        return 0;
    for (i = 0; i < sizeof(extensions) / sizeof(extensions[0]); ++i)
    {
        p = suffix;
        for (expected = extensions[i]; *expected; ++expected, ++p)
        {
            ch = (unsigned)*p;
            if (ch >= 'A' && ch <= 'Z')
                ch += 'a' - 'A';
            if (ch != (unsigned)*expected)
                break;
        }
        if (!*expected && !*p)
            return 1;
    }
    return 0;
}

static int compare_entries(const void *a, const void *b)
{
    const FontEntry *left = a, *right = b;
    if (left->directory != right->directory)
        return left->directory - right->directory;
#ifdef UNICODE
    {
        const MMNativePathChar *l = left->path, *r = right->path;
        while (*l && *l == *r)
        {
            ++l;
            ++r;
        }
        return (int)*l - (int)*r;
    }
#else
    return strcmp(left->path, right->path);
#endif
}

static MMNativePathChar *append_path(const MMNativePathChar *prefix, size_t prefix_length,
                                    const MMNativePathChar *leaf, size_t leaf_length)
{
    MMNativePathChar *path;
    if (prefix_length >= (size_t)-1 / sizeof(*path) - leaf_length)
        return NULL;
    path = malloc((prefix_length + leaf_length + 1) * sizeof(*path));
    if (path)
    {
        memcpy(path, prefix, prefix_length * sizeof(*path));
        memcpy(path + prefix_length, leaf, (leaf_length + 1) * sizeof(*path));
    }
    return path;
}

static int visit_directory(const MMNativePathChar *root, unsigned depth,
                           int (*visit)(void *, const MMNativePathChar *), void *context)
{
    MMNativePathChar name[1024], suffix[3] = {0, '*', 0}, *pattern, *path;
    MMNativePathInfo info;
    FontEntry *entries = NULL, *larger;
    void *directory = NULL;
    size_t prefix_length = path_length(root), capacity = 0, count = 0, i, next;
    int separator = !mm_native_is_separator(root[prefix_length - 1]);
    int status, complete;

    suffix[0] = mm_native_separator();
    pattern = append_path(root, prefix_length, suffix + !separator, (size_t)separator + 1);
    if (!pattern)
        return 0;
    prefix_length += (size_t)separator;
    for (status = mm_native_directory_first(pattern, &directory, name, &info);
         status == MM_NATIVE_ENTRY; status = mm_native_directory_next(directory, name, &info))
    {
        if (info.link || (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]))) ||
            (info.directory ? !depth : !font_extension(name)))
            continue;
        if (count == capacity)
        {
            next = capacity ? capacity * 2 : 8;
            if (next <= capacity || next > (size_t)-1 / sizeof(*entries))
                break;
            larger = realloc(entries, next * sizeof(*entries));
            if (!larger)
                break;
            entries = larger;
            capacity = next;
        }
        path = append_path(pattern, prefix_length, name, path_length(name));
        if (!path)
            break;
        entries[count].path = path;
        entries[count++].directory = info.directory;
    }
    mm_native_directory_close(directory);
    free(pattern);
    complete = status == MM_NATIVE_END;
    if (complete && count)
    {
        qsort(entries, count, sizeof(*entries), compare_entries);
        for (i = 0; i < count; ++i)
            if (!(entries[i].directory ? visit_directory(entries[i].path, depth - 1, visit, context)
                                       : visit(context, entries[i].path)))
                complete = 0;
    }
    for (i = 0; i < count; ++i)
        free(entries[i].path);
    free(entries);
    return complete;
}

int mm_font_files_visit(const MMNativePathChar *root, unsigned depth,
                        int (*visit)(void *, const MMNativePathChar *), void *context)
{
    return root && *root && depth <= 32 && visit && visit_directory(root, depth, visit, context);
}
