/* Licensed under the MIT License. */
#include "movie_font_files.h"
#include "movie_zip.h"
#include "mm/native_files.h"
#include "mm/native_input.h"
#include <SDL3/SDL.h>
#include <string.h>

typedef struct FontMounts
{
    const char *directory;
    MMVfsMount *entries;
    size_t count, capacity;
    int allocation_failed;
} FontMounts;

static int collect_font(void *context, const char *name)
{
    FontMounts *mounts = context;
    char separator[2] = {0}, *path = NULL;
    MMVfsMount *entries;
    size_t capacity, length;
    if (!marcus_zip_is_font(name))
        return 1;
    if (mounts->count == mounts->capacity)
    {
        capacity = mounts->capacity ? mounts->capacity * 2 : 8;
        if (capacity <= mounts->capacity || capacity > (size_t)-1 / sizeof(*entries))
            goto failed;
        entries = SDL_realloc(mounts->entries, capacity * sizeof(*entries));
        if (!entries)
            goto failed;
        mounts->entries = entries;
        mounts->capacity = capacity;
    }
    length = strlen(mounts->directory);
    if (!mm_native_is_separator(mounts->directory[length - 1]))
        separator[0] = (char)mm_native_separator();
    if (SDL_asprintf(&path, "%s%s%s", mounts->directory, separator, name) < 0)
        goto failed;
    mounts->entries[mounts->count].location = path;
    mounts->entries[mounts->count++].name = path + length + !!separator[0];
    return 1;
failed:
    mounts->allocation_failed = 1;
    return 0;
}

static const char *read_font(const MMVfsMount *font, const MarcusBundledFontSink *sink)
{
    static const MMWide start = {0, 0};
    MMNativeInput input = {0};
    MMNativeInputRange range;
    void *bytes;
    const char *error = NULL;
    if (!mm_native_input_open_nofollow(&input, font->location))
        return "Cannot open bundled font: ";
    if (input.length.high || !input.length.low || input.length.low > MARCUS_ZIP_FONT_FILE_BYTES)
        error = "Invalid bundled font size: ";
    else if (!mm_native_input_range(&input, start, input.length, &range) ||
             !(bytes = sink->buffer(sink->context, input.length.low)) ||
             !mm_native_input_read_at(&range, start, bytes, input.length.low) || !sink->add(sink->context))
        error = "Cannot decode bundled font: ";
    mm_native_input_close(&input);
    return error;
}

const char *marcus_read_bundled_fonts(const char *directory, MMVfs *vfs, const MarcusBundledFontSink *sink,
                                     const char **detail)
{
    static const char source[] = "movie-fonts";
    FontMounts mounts = {0};
    MMVfsMount font;
    size_t cursor = 0, i;
    const char *error;
    int status = MM_VFS_OK;
    mounts.directory = directory;
    *detail = NULL;
    if (!directory || !*directory)
        return "Cannot enumerate bundled fonts.";
    if (mm_native_visit_regular_files_utf8(directory, collect_font, &mounts))
        status = mm_vfs_mount(vfs, source, mounts.entries, mounts.count, 0);
    else
        status = mounts.allocation_failed ? MM_VFS_MEMORY : MM_VFS_IO;
    for (i = 0; i < mounts.count; ++i)
        SDL_free((void *)mounts.entries[i].location);
    SDL_free(mounts.entries);
    if (status != MM_VFS_OK)
        return mm_vfs_error(status);
    while (mm_vfs_next(vfs, source, &cursor, &font))
    {
        error = read_font(&font, sink);
        if (error)
        {
            *detail = font.name;
            return error;
        }
    }
    return NULL;
}
