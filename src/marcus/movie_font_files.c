/* Licensed under the MIT License. */
#include "movie_fonts.h"
#include "movie_zip.h"
#include "mm/native_files.h"
#include "mm/native_input.h"
#include "mm/freetype_face.h"
#include "studio_caption_fonts.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

struct MarcusBundledFonts
{
    MMVfs *vfs;
    MMFontSources sources;
};

struct MarcusMovieFonts
{
    MarcusBundledFonts *bundle;
    MMCaptionFontHost *provider;
};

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

static const char *read_font(MMFontSources *sources, const MMVfsMount *font, int *memory)
{
    static const MMWide start = {0, 0};
    MMNativeInput input = {0};
    MMNativeInputRange range;
    MMFontBytes bytes = {0};
    const char *error = "Cannot decode bundled font: ";
    if (!mm_native_input_open_nofollow(&input, font->location))
        return "Cannot open bundled font: ";
    if (input.length.high || !input.length.low || input.length.low > MARCUS_ZIP_FONT_FILE_BYTES)
        error = "Invalid bundled font size: ";
    else if (mm_native_input_range(&input, start, input.length, &range))
    {
        if (!mm_font_bytes_allocate(&bytes, input.length.low))
            *memory = 1;
        else if (mm_native_input_read_at(&range, start, bytes.data, input.length.low) &&
                 mm_font_sources_add_memory(sources, &bytes, mm_freetype_inspect))
            error = NULL;
    }
    mm_font_bytes_clear(&bytes);
    mm_native_input_close(&input);
    return error;
}

static int mount_fonts(MMVfs *vfs, const char *source, const char *directory)
{
    FontMounts mounts = {0};
    size_t i;
    int status;
    mounts.directory = directory;
    if (mm_native_visit_regular_files_utf8(directory, collect_font, &mounts))
        status = mm_vfs_mount(vfs, source, mounts.entries, mounts.count, 0);
    else
        status = mounts.allocation_failed ? MM_VFS_MEMORY : MM_VFS_IO;
    for (i = 0; i < mounts.count; ++i)
        SDL_free((void *)mounts.entries[i].location);
    SDL_free(mounts.entries);
    return status;
}

static void diagnostic(MarcusBundledFontError *failure, const char *message, const char *member, int memory)
{
    if (failure)
    {
        failure->message = message;
        failure->memory = memory;
        if (member && !memory)
        {
            failure->member = SDL_strdup(member);
            if (!failure->member)
                failure->memory = 1;
        }
    }
}

void marcus_bundled_font_error_clear(MarcusBundledFontError *failure)
{
    SDL_free(failure->member);
    memset(failure, 0, sizeof(*failure));
}

void marcus_bundled_fonts_close(MarcusBundledFonts *fonts)
{
    if (fonts)
    {
        mm_font_sources_clear(&fonts->sources);
        mm_vfs_destroy(fonts->vfs);
        free(fonts);
    }
}

MarcusBundledFonts *marcus_bundled_fonts_open(const char *directory, MarcusBundledFontError *failure)
{
    static const char source[] = "movie-fonts";
    MarcusBundledFonts *fonts = NULL;
    MMVfsMount font;
    size_t cursor = 0;
    const char *error;
    int status, memory = 0;
    if (failure)
        marcus_bundled_font_error_clear(failure);
    if (!directory || !*directory)
    {
        diagnostic(failure, "Cannot enumerate bundled fonts.", NULL, 0);
        return NULL;
    }
    fonts = calloc(1, sizeof(*fonts));
    if (!fonts || !(fonts->vfs = mm_vfs_create(NULL)))
    {
        diagnostic(failure, NULL, NULL, 1);
        goto failed;
    }
    status = mount_fonts(fonts->vfs, source, directory);
    if (status != MM_VFS_OK)
    {
        diagnostic(failure, mm_vfs_error(status), NULL, 0);
        goto failed;
    }
    while (mm_vfs_next(fonts->vfs, source, &cursor, &font))
    {
        error = read_font(&fonts->sources, &font, &memory);
        if (error)
        {
            diagnostic(failure, error, font.name, memory);
            goto failed;
        }
    }
    return fonts;
failed:
    marcus_bundled_fonts_close(fonts);
    return NULL;
}

const MMFontSources *marcus_bundled_fonts_sources(const MarcusBundledFonts *fonts)
{
    return fonts ? &fonts->sources : NULL;
}

const MMVfs *marcus_bundled_fonts_mounts(const MarcusBundledFonts *fonts)
{
    return fonts ? fonts->vfs : NULL;
}

MarcusMovieFonts *marcus_movie_fonts_open(const char *directory, MMCaptionFonts *out)
{
    MarcusMovieFonts *fonts = calloc(1, sizeof(*fonts));
    if (!fonts)
        return NULL;
    fonts->provider = mm_studio_caption_font_host_create();
    if (!fonts->provider)
        goto failed;
    if (directory && *directory)
    {
        fonts->bundle = marcus_bundled_fonts_open(directory, NULL);
        if (!fonts->bundle)
            goto failed;
        mm_caption_font_host_catalog(fonts->provider, marcus_bundled_fonts_sources(fonts->bundle));
    }
    *out = mm_caption_font_host_services(fonts->provider);
    return fonts;
failed:
    marcus_movie_fonts_close(fonts);
    return NULL;
}

void marcus_movie_fonts_close(MarcusMovieFonts *fonts)
{
    if (fonts)
    {
        mm_caption_font_host_destroy(fonts->provider);
        marcus_bundled_fonts_close(fonts->bundle);
        free(fonts);
    }
}
