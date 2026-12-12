#include "movie_browser_host.h"
#include "mm/collections.h"
#include "mm/file_diagnostics.h"
#include "mm/native_path.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

typedef struct BrowserListingRow
{
    MarcusBrowserFile file;
    char *strings;
} BrowserListingRow;

struct MarcusBrowserListing
{
    char *path, *folder, *error;
    MMCollectionStorage storage;
    MMArray rows;
};

enum { BROWSER_DIRECTORY_LIMIT = 20000 };

static const BrowserListingRow *rows(const MarcusBrowserListing *listing)
{
    return (const BrowserListingRow *)listing->storage.buffers[0].data;
}

void marcus_browser_listing_destroy(MarcusBrowserListing *listing)
{
    if (listing)
    {
        MMU32 i;
        for (i = 0; i < listing->rows.count; ++i)
            SDL_free(rows(listing)[i].strings);
        mm_storage_dispose(&listing->storage);
        SDL_free(listing->path);
        SDL_free(listing->folder);
        SDL_free(listing->error);
        SDL_free(listing);
    }
}

const char *marcus_browser_listing_path(const MarcusBrowserListing *listing) { return listing->path; }
const char *marcus_browser_listing_folder(const MarcusBrowserListing *listing)
{
    return listing->folder ? listing->folder : listing->path;
}
const char *marcus_browser_listing_error(const MarcusBrowserListing *listing)
{
    return listing->error ? listing->error : "";
}
int marcus_browser_listing_count(const MarcusBrowserListing *listing) { return (int)listing->rows.count; }
void marcus_browser_listing_file(const MarcusBrowserListing *listing, int index, MarcusBrowserFile *row)
{
    *row = rows(listing)[index].file;
}

static int append_row(MarcusBrowserListing *listing, const MarcusBrowserFile *file)
{
    BrowserListingRow row;
    const char **fields[4];
    size_t i, bytes = 0, sizes[4];
    char *target;
    row.file = *file;
    fields[0] = &row.file.name;
    fields[1] = &row.file.path;
    fields[2] = &row.file.member;
    fields[3] = &row.file.basename;
    for (i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i)
    {
        const size_t length = strlen(*fields[i]);
        if (length >= (size_t)-1 - bytes)
            return 0;
        sizes[i] = length + 1;
        bytes += sizes[i];
    }
    row.strings = target = SDL_malloc(bytes);
    if (!target)
        return 0;
    for (i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i)
    {
        memcpy(target, *fields[i], sizes[i]);
        *fields[i] = target;
        target += sizes[i];
    }
    listing->storage.min_grow[0] = listing->storage.buffers[0].capacity / 2;
    if (mm_array_add(&listing->rows, &row, NULL) == MM_STORAGE_OK)
        return 1;
    SDL_free(row.strings);
    return 0;
}

static int set_error(MarcusBrowserListing *listing, const char *error)
{
    listing->error = SDL_strdup(error);
    return listing->error != NULL;
}

static MarcusBrowserFile file_row(const char *path, const char *basename)
{
    MarcusBrowserFile file = {0};
    file.name = file.basename = basename;
    file.path = path;
    file.member = "";
    /* The native filesystem timestamp uses biased signed ordering. Use the
     * biased zero for rows which never inspect a filesystem timestamp. */
    file.modified_high = 0x80000000UL;
    file.entry = -1;
    return file;
}

static double byte_count(MMWide size)
{
    return (double)(MMU32)size.high * 4294967296.0 + size.low;
}

static double file_size(const char *path)
{
    MMWide size;
    return mm_native_path_file_size_utf8(path, &size) ? 0.0 : byte_count(size);
}

static void set_modified(MarcusBrowserFile *file, const MMNativeFileTime *modified)
{
    file->modified_high = (MMU32)modified->count.high ^ 0x80000000UL;
    file->modified_low = modified->count.low;
    file->modified_fraction = modified->nanoseconds;
}

static void read_metadata(MarcusBrowserFile *file)
{
    MMNativeFileTime modified;
    if (!file->directory)
        file->bytes = file_size(file->path);
    if (mm_native_path_modified_utf8(file->path, &modified))
        file->modified_high = 0;
    else
        set_modified(file, &modified);
}

static int append_recent(MarcusBrowserListing *listing, const MarcusBrowserRecent *recent)
{
    char *basename = marcus_browser_path_basename(recent->path), *label = NULL;
    int added = 0;
    if (basename)
    {
        MarcusBrowserFile file = file_row(recent->path, basename);
        file.bytes = file_size(recent->path);
        file.member = recent->member;
        if (!*file.member || SDL_asprintf(&label, "%s  |  %s", file.member, basename) >= 0)
        {
            if (label) file.name = label;
            added = append_row(listing, &file);
        }
    }
    SDL_free(label);
    SDL_free(basename);
    return added;
}

typedef struct BrowserListingRead
{
    MarcusBrowserListing *listing;
    void *context;
    MarcusBrowserCancelled *cancelled;
    int ok;
} BrowserListingRead;

static int read_zip(BrowserListingRead *read, const char *path)
{
    MarcusMovieInput *zip = marcus_input_create();
    int i, count, ok = 1;
    char *basename;
    if (!zip)
        return 0;
    if (!marcus_input_open_cancelled(zip, path, read->context, read->cancelled))
    {
        ok = set_error(read->listing, marcus_input_error(zip));
        marcus_input_destroy(zip);
        return ok;
    }
    basename = marcus_browser_path_basename(path);
    if (!basename)
        ok = 0;
    count = marcus_input_count(zip);
    for (i = 0; ok && i < count && !read->cancelled(read->context); ++i)
    {
        MarcusBrowserFile file = file_row(path, basename);
        MarcusMovieEntry movie;
        if (!marcus_input_entry(zip, i, &movie))
        {
            ok = set_error(read->listing, "Cannot read the ZIP movie entry.");
            break;
        }
        file.name = file.member = movie.name;
        file.bytes = movie.bytes;
        file.entry = i;
        ok = append_row(read->listing, &file);
    }
    SDL_free(basename);
    marcus_input_destroy(zip);
    return ok;
}

static int single_movie(BrowserListingRead *read, const char *path, MarcusMovieEntry *movie)
{
    MarcusMovieInput *zip = marcus_input_create();
    const int single = zip && marcus_input_open_cancelled(zip, path, read->context, read->cancelled) &&
        marcus_input_count(zip) == 1 && marcus_input_entry(zip, 0, movie);
    marcus_input_destroy(zip);
    return single;
}

static int visit_directory(void *p, const MMNativeDirectoryEntry *entry)
{
    BrowserListingRead *read = p;
    MarcusBrowserFile file;
    MarcusMovieEntry movie;
    const int format = marcus_browser_format(entry->name);
    char *path, *name = NULL;
    int error;
    if (read->cancelled(read->context))
        return 0;
    if (entry->metadata && !entry->directory && format == MARCUS_BROWSER_OTHER)
        return 1;
    path = mm_native_child_path_utf8(read->listing->path, entry->name);
    if (!path)
    {
        read->ok = 0;
        return 0;
    }
    file = file_row(path, entry->name);
    file.directory = entry->metadata ? entry->directory : mm_native_path_is_directory_utf8(path, &error) == 1;
    if (file.directory || format != MARCUS_BROWSER_OTHER)
    {
        if (entry->metadata)
        {
            if (!file.directory)
                file.bytes = byte_count(entry->size);
            set_modified(&file, &entry->modified);
        }
        else
            read_metadata(&file);
        if (!file.directory && format == MARCUS_BROWSER_ZIP && single_movie(read, path, &movie))
        {
            name = marcus_browser_path_basename(movie.name);
            if (name)
            {
                file.name = name;
                file.member = movie.name;
                file.entry = 0;
                file.bytes = movie.bytes;
            }
        }
        read->ok = append_row(read->listing, &file);
    }
    SDL_free(name);
    free(path);
    if (read->ok && read->listing->rows.count == BROWSER_DIRECTORY_LIMIT)
    {
        read->ok = set_error(read->listing, "Showing the first 20,000 entries. Choose a smaller folder.");
        return 0;
    }
    return read->ok;
}

static void directory_error(void *context, MMNativeScanOperation operation, const char *leaf, int error)
{
    BrowserListingRead *read = context;
    char *message;
    if (operation == MM_NATIVE_SCAN_OPEN && mm_file_error_is_permission(error))
        return;
    message = mm_file_path_error("directory iterator", error, read->listing->path, leaf);
    read->ok = set_error(read->listing, message ? message : "Cannot enumerate the movie folder.");
    free(message);
}

static int read_path(BrowserListingRead *read, const char *path)
{
    MarcusBrowserListing *listing = read->listing;
    if (marcus_browser_format(path) == MARCUS_BROWSER_ZIP)
    {
        int error;
        const int directory = mm_native_path_is_directory_utf8(path, &error);
        if (directory < 0)
        {
            char *message = mm_file_status_error(path, error);
            const int ok = set_error(listing, message ? message : "Cannot inspect the movie folder.");
            free(message);
            return ok;
        }
        if (!directory)
        {
            listing->folder = marcus_browser_path_parent(path);
            return listing->folder && read_zip(read, path);
        }
    }
    mm_native_visit_directory_utf8(path, visit_directory, directory_error, read);
    return read->ok;
}

MarcusBrowserListing *marcus_browser_read_listing(const MarcusBrowserListingRequest *request, void *context,
                                                   MarcusBrowserCancelled *cancelled)
{
    MarcusBrowserListing *listing = SDL_calloc(1, sizeof(*listing));
    BrowserListingRead read;
    if (!listing)
        return NULL;
    if (mm_storage_init(&listing->storage, NULL) != MM_STORAGE_OK)
    {
        SDL_free(listing);
        return NULL;
    }
    listing->rows.storage = &listing->storage;
    listing->rows.width = sizeof(BrowserListingRow);
    listing->rows.free_count = -1;
    listing->path = SDL_strdup(request->path);
    if (!listing->path)
        goto failed;
    read.listing = listing;
    read.context = context;
    read.cancelled = cancelled;
    read.ok = 1;
    if (*request->path)
    {
        int error;
        if (!read_path(&read, request->path))
            goto failed;
        if (listing->error && !listing->folder && mm_native_path_is_directory_utf8(request->path, &error) != 1)
        {
            listing->folder = marcus_browser_path_parent(request->path);
            if (!listing->folder)
                goto failed;
        }
    }
    else
    {
        int i;
        for (i = 0; i < request->count && !cancelled(context); ++i)
            if (!append_recent(listing, request->recents + i))
                goto failed;
    }
    return listing;
failed:
    marcus_browser_listing_destroy(listing);
    return NULL;
}
