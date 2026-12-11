#include "mm/movie_content_resolver.h"
#include "mm/collections.h"
#include "mm/resource_lookup.h"
#include "movie_session_internal.h"
#include <stdlib.h>
#include <string.h>

typedef struct Archive
{
    const char *location;
    void *handle;
    MMReadStream stream;
    MMChunkIndex *index;
    struct Archive *next;
} Archive;

struct MMMovieContent
{
    const MMMovieSession *movie;
    const MMVfs *vfs;
    MMMovieArchiveProvider provider;
    Archive *archives;
};

MMMovieContent *mm_movie_content_open(const MMMovieSession *movie, const MMVfs *vfs,
                                     const MMMovieArchiveProvider *provider)
{
    MMMovieContent *content;
    if (!movie || !vfs || !provider || !provider->open || !provider->close)
        return NULL;
    content = (MMMovieContent *)malloc(sizeof(*content));
    if (content)
    {
        content->movie = movie;
        content->vfs = vfs;
        content->provider = *provider;
        content->archives = NULL;
    }
    return content;
}

void mm_movie_content_close(MMMovieContent *content)
{
    Archive *archive;
    if (!content)
        return;
    while (content->archives)
    {
        archive = content->archives;
        content->archives = archive->next;
        mm_chunk_index_close(archive->index);
        content->provider.close(content->provider.context, archive->handle);
        free(archive);
    }
    free(content);
}

/* A signed 32-bit decimal ID fits in eleven bytes, including its sign. */
enum { ProductIdBytes = 11 };

static const char *product_bytes(const void *text, size_t length, unsigned unit, char *buffer, size_t capacity)
{
    const unsigned short *wide = text;
    size_t i;
    if (unit == 1)
        return text;
    if (!wide || unit != 2 || length > capacity)
        return NULL;
    for (i = 0; i < length; ++i)
        ((unsigned char *)buffer)[i] = (unsigned char)wide[i];
    return buffer;
}

int mm_movie_content_stock_libraries(const MMI32 *sources, MMMovieContentProductAt *product_at, void *context,
                                     MMVmmStockLibraries *available)
{
    MMStockProduct product;
    MMVmmStockLibraries stock = 0;
    char buffer[ProductIdBytes];
    size_t row = 0;
    int status;
    while ((status = product_at(context, row++, &product)) > 0)
    {
        const char *id = product_bytes(product.id, product.id_length, product.unit, buffer, sizeof(buffer));
        if (id)
            stock |= mm_vmm_stock_product_libraries(sources, id, product.id_length);
    }
    if (status < 0)
        return status;
    *available = stock;
    return 1;
}

int mm_movie_content_find_archive(const MMVfs *vfs, MMI32 source, const char *extension, MMI32 index,
    MMMovieContentProductAt *product_at, void *context, const char **location)
{
    const char *source_key = "v3dmm";
    char *product_key = NULL;
    MMVfsMount file;
    int found;
    if (source != 6)
    {
        MMStockProduct product;
        char buffer[ProductIdBytes];
        const char *id, *title;
        size_t row = 0, capacity;
        int status;
        if (!product_at)
            return 0;
        do
        {
            status = product_at(context, row++, &product);
            if (status <= 0)
                return status;
            id = product_bytes(product.id, product.id_length, product.unit, buffer, sizeof(buffer));
        } while (!id || !mm_vmm_source_id_matches(source, id, product.id_length));
        if (product.title_length > (size_t)-1 - 32)
            return -1;
        capacity = product.title_length + 32;
        product_key = malloc(capacity);
        if (!product_key)
            return -1;
        title = product_bytes(product.title, product.title_length, product.unit, product_key, capacity);
        if (!mm_vfs_source_key_counted(title, product.title_length, product_key, capacity))
        {
            free(product_key);
            return 0;
        }
        source_key = product_key;
    }
    if (index < 0)
        found = mm_vfs_mounted(vfs, source_key);
    else
    {
        found = mm_vfs_at_extension(vfs, source_key, extension, (size_t)index, &file);
        if (found && location)
            *location = file.location;
    }
    free(product_key);
    return found;
}

static int open_archive(MMMovieContent *content, const char *location, Archive **out)
{
    Archive *archive;
    int status;
    for (archive = content->archives; archive; archive = archive->next)
        if (!strcmp(archive->location, location))
        {
            *out = archive;
            return MM_MOVIE_OK;
        }
    archive = (Archive *)malloc(sizeof(*archive));
    if (!archive)
        return MM_MOVIE_MEMORY;
    status = content->provider.open(content->provider.context, location, &archive->handle, &archive->stream);
    if (status == MM_MOVIE_OK)
    {
        status = mm_session_index(&archive->stream, &content->movie->policy, &archive->index);
        if (status != MM_MOVIE_OK)
            content->provider.close(content->provider.context, archive->handle);
    }
    if (status != MM_MOVIE_OK)
    {
        free(archive);
        return status;
    }
    archive->location = location;
    archive->next = content->archives;
    content->archives = archive;
    *out = archive;
    return MM_MOVIE_OK;
}

typedef struct ContentLookup
{
    MMMovieContent *content;
    const MMMovieAsset *asset;
    const char *source;
} ContentLookup;

static int next_archive(void *context, size_t *cursor, void **out)
{
    ContentLookup *search = (ContentLookup *)context;
    MMVfsMount mount;
    Archive *archive;
    int status;
    if (!mm_vfs_next_extension(search->content->vfs, search->source, ".3cn", cursor, &mount))
        return MM_RESOURCE_LOOKUP_MISSING;
    status = open_archive(search->content, mount.location, &archive);
    if (status != MM_MOVIE_OK)
        return status;
    *out = archive;
    return MM_RESOURCE_LOOKUP_OK;
}

static int probe_archive(void *context, void *candidate, void **out)
{
    const ContentLookup *search = (const ContentLookup *)context;
    Archive *archive = (Archive *)candidate;
    MMChunkAccess access = mm_chunk_index_access(archive->index);
    MMU32 position;
    int status = mm_chunk_find(&access, search->asset->type, search->asset->number, &position);
    if (status != MM_CHUNK_OK)
        return status == MM_CHUNK_NOT_FOUND ? MM_RESOURCE_LOOKUP_MISSING : MM_MOVIE_BAD_FILE;
    *out = archive;
    return MM_RESOURCE_LOOKUP_OK;
}

int mm_movie_content_source(void *ctx, const MMMovieAsset *asset, MMReadStream *out)
{
    MMMovieContent *content = (MMMovieContent *)ctx;
    char source[MM_MOVIE_SOURCE_NAME_BYTES];
    ContentLookup search;
    MMResourceLookup lookup;
    void *result;
    int status;
    if (!content || !asset || !out)
        return MM_MOVIE_BAD_FILE;
    status = mm_movie_session_source_name(content->movie, asset->source, source);
    if (status != MM_MOVIE_OK)
        return status;
    search.content = content;
    search.asset = asset;
    search.source = source;
    lookup.context = &search;
    lookup.next = next_archive;
    lookup.probe = probe_archive;
    status = mm_resource_lookup(&lookup, &result);
    if (status == MM_RESOURCE_LOOKUP_OK)
        *out = ((Archive *)result)->stream;
    return status == MM_RESOURCE_LOOKUP_MISSING ? MM_MOVIE_ASSET_NOT_FOUND : status;
}

typedef struct SourceMount
{
    MMMovieArchiveMount *mount;
    void *context;
    MMI32 source;
    int found, added;
} SourceMount;

static int mount_archive(void *context, const MMVfsMount *file)
{
    SourceMount *mount = context;
    int added = 0;
    if (!mount->mount(mount->context, mount->source, file->location, &added))
        return 0;
    mount->found = 1;
    mount->added |= added != 0;
    return 1;
}

MMMovieMountResult mm_movie_content_mount_source(const MMVfs *vfs, const char *name, MMI32 source,
                                                  MMMovieArchiveMount *install, void *context, int *added)
{
    SourceMount mount;
    int status;
    mount.mount = install;
    mount.context = context;
    mount.source = source;
    mount.found = mount.added = 0;
    status = mm_vfs_visit_extension(vfs, name, ".3cn", mount_archive, &mount);
    if (status == MM_VFS_MEMORY)
        return MM_MOVIE_MOUNT_MEMORY;
    if (status != MM_VFS_OK && status != MM_VFS_NAME)
        return MM_MOVIE_MOUNT_FAILED;
    if (added)
        *added = mount.added;
    return mount.found ? MM_MOVIE_MOUNT_OK : MM_MOVIE_MOUNT_EMPTY;
}

typedef struct GeneratedSource
{
    char *name, *key;
    MMI32 id;
} GeneratedSource;

static const GeneratedSource *generated_sources(const MMMovieGeneratedSources *sources)
{
    return (const GeneratedSource *)sources->storage.buffers[0].data;
}

int mm_movie_generated_sources_init(MMMovieGeneratedSources *sources, const MMStorageAllocator *allocator)
{
    sources->count = 0;
    return mm_storage_init(&sources->storage, allocator) == MM_STORAGE_OK;
}

void mm_movie_generated_sources_clear(MMMovieGeneratedSources *sources)
{
    const GeneratedSource *rows = generated_sources(sources);
    MMU32 i;
    for (i = 0; i < sources->count; ++i)
    {
        free(rows[i].name);
        free(rows[i].key);
    }
    mm_storage_dispose(&sources->storage);
    sources->count = 0;
}

int mm_movie_generated_source_assign(MMMovieGeneratedSources *sources, MMMovieSourceIds *ids, MMI32 retail,
                                      const char *name, MMI32 *id)
{
    const GeneratedSource *rows = generated_sources(sources);
    MMArray array = {0};
    GeneratedSource row;
    size_t bytes;
    MMU32 i;
    int result = -1;
    if (!name || !*name)
        return 0;
    bytes = strlen(name);
    if (bytes > (size_t)-1 - 32)
        return -1;
    row.key = malloc(bytes + 32);
    if (!row.key)
        return -1;
    if (!mm_vfs_source_key(name, NULL, row.key, bytes + 32))
    {
        free(row.key);
        return 0;
    }
    if (!strcmp(row.key, MM_MOVIE_RETAIL_SOURCE_NAME))
    {
        free(row.key);
        *id = retail;
        return 1;
    }
    for (i = 0; i < sources->count; ++i)
        if (!strcmp(row.key, rows[i].key))
        {
            free(row.key);
            *id = rows[i].id;
            return 1;
        }
    row.name = malloc(bytes + 1);
    if (row.name)
    {
        memcpy(row.name, name, bytes + 1);
        array.storage = &sources->storage;
        array.count = sources->count;
        array.width = sizeof(row);
        array.free_count = -1;
        sources->storage.min_grow[0] = sources->storage.buffers[0].capacity / 2;
        result = mm_movie_source_ids_take(ids, retail, &row.id);
        if (result && mm_array_add(&array, &row, NULL) == MM_STORAGE_OK)
        {
            sources->count = array.count;
            *id = row.id;
            return 1;
        }
        result = result ? -1 : 0;
    }
    free(row.name);
    free(row.key);
    return result;
}

MMMovieMountResult mm_movie_content_mount_generated(MMMovieSourceIds *ids, MMI32 source, void *file,
                                                     const MMMovieGeneratedSources *dependencies,
                                                     const MMMovieGeneratedMount *host)
{
    const GeneratedSource *rows = generated_sources(dependencies);
    void *previous;
    const MMVfs *vfs;
    int changed = 0, added;
    MMU32 i;
    MMMovieMountResult result;
    if (mm_movie_source_ids_find(ids, source, &previous))
    {
        if (!previous || (previous != file && !host->same_file(previous, file)))
            return MM_MOVIE_MOUNT_COLLISION;
    }
    else
    {
        if (mm_movie_source_ids_add(ids, source, file) != MM_MOVIE_SOURCE_ID_ADDED)
            return MM_MOVIE_MOUNT_MEMORY;
        host->retain_file(file);
    }
    if (!host->mount_file(host->context, source, file, &changed))
        return MM_MOVIE_MOUNT_FAILED;
    for (i = 0; i < dependencies->count; ++i)
    {
        if (!host->prepare_source(host->context, rows[i].name, &vfs))
            return MM_MOVIE_MOUNT_FAILED;
        result = mm_movie_content_mount_source(vfs, rows[i].name, rows[i].id, host->mount_archive, host->context, &added);
        if (result != MM_MOVIE_MOUNT_OK && result != MM_MOVIE_MOUNT_EMPTY)
            return result;
        changed |= added;
    }
    if (changed)
        host->sources_changed(host->context);
    return MM_MOVIE_MOUNT_OK;
}

int mm_movie_content_prepare_source(const char *name, size_t bytes, int bundled, int *defaults_loaded,
                                    MMVmmDependencyList *dependencies, MMMovieLoadDefaults *load_defaults, void *context)
{
    char key[32], library_key[32];
    const char *library;
    const MMVmmRetainedDependency *dependency;
    int id;
    size_t slot, count, library_bytes;
    if (bundled || !mm_vfs_source_key_counted(name, bytes, key, sizeof(key)))
        return 1;
    if (!strcmp(key, "v3dmm"))
    {
        if (*defaults_loaded)
            return 1;
        count = mm_vmm_dependency_list_count(dependencies);
        if (!load_defaults(context, dependencies))
        {
            mm_vmm_dependency_list_truncate(dependencies, count);
            return 0;
        }
        *defaults_loaded = 1;
        return 1;
    }
    for (id = MM_VMM_NICKELODEON; id < MM_VMM_LIBRARY_COUNT; ++id)
    {
        library = mm_vmm_library_name((MMVmmLibrary)id);
        if (!mm_vfs_source_key(library, NULL, library_key, sizeof(library_key)) || strcmp(key, library_key))
            continue;
        library_bytes = strlen(library);
        for (slot = 0; (dependency = mm_vmm_dependency_list_at(dependencies, slot)) != NULL; ++slot)
            if (dependency->name_length == library_bytes && !memcmp(dependency->name, library, library_bytes))
                return 1;
        return mm_vmm_dependency_list_add_library(dependencies, library);
    }
    return 1;
}
