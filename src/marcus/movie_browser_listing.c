#include "movie_browser_host.h"
#include "mm/collections.h"
#include <SDL3/SDL.h>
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

static int append_recent(MarcusBrowserListing *listing, const MarcusBrowserRecent *recent)
{
    char *basename = marcus_browser_path_basename(recent->path), *label = NULL;
    int added = 0;
    if (basename)
    {
        MarcusBrowserFile file = file_row(recent->path, basename);
        file.bytes = marcus_browser_host_file_size(recent->path);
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
    if (!marcus_browser_host_open_listing(zip, path, read->context, read->cancelled))
    {
        ok = set_error(read->listing, SDL_GetError());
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
    const int single = zip && marcus_browser_host_open_listing(zip, path, read->context, read->cancelled) &&
        marcus_input_count(zip) == 1 && marcus_input_entry(zip, 0, movie);
    marcus_input_destroy(zip);
    return single;
}

static int visit_directory(void *p, const MarcusBrowserDirectoryEntry *entry)
{
    BrowserListingRead *read = p;
    MarcusBrowserFile file = file_row(entry->path, entry->basename);
    MarcusMovieEntry movie;
    const int format = marcus_browser_format(entry->basename);
    char *name = NULL;
    if (read->cancelled(read->context))
        return 0;
    if (!entry->directory && format == MARCUS_BROWSER_OTHER)
        return 1;
    file.directory = entry->directory;
    marcus_browser_host_metadata(entry, &file);
    if (!entry->directory && format == MARCUS_BROWSER_ZIP && single_movie(read, entry->path, &movie))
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
    SDL_free(name);
    if (read->ok && read->listing->rows.count == BROWSER_DIRECTORY_LIMIT)
    {
        read->ok = set_error(read->listing, "Showing the first 20,000 entries. Choose a smaller folder.");
        return 0;
    }
    return read->ok;
}

static int read_path(BrowserListingRead *read, const char *path)
{
    MarcusBrowserListing *listing = read->listing;
    if (marcus_browser_format(path) == MARCUS_BROWSER_ZIP)
    {
        const int directory = marcus_browser_host_is_directory(path);
        if (directory < 0)
            return set_error(listing, SDL_GetError());
        if (!directory)
        {
            listing->folder = marcus_browser_path_parent(path);
            return listing->folder && read_zip(read, path);
        }
    }
    if (!marcus_browser_host_directory(path, read, visit_directory))
        return set_error(listing, SDL_GetError());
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
        if (!read_path(&read, request->path))
            goto failed;
        if (listing->error && !listing->folder && marcus_browser_host_is_directory(request->path) != 1)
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
