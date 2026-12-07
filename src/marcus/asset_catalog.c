#include "asset_catalog.h"
#include "archive_file.h"
#include "mm/background_resource.h"
#include "mm/font_resource.h"
#include "mm/material_resource.h"
#include "mm/native_text.h"
#include "mm/template_create.h"
#include <SDL3/SDL.h>
#include <limits.h>
#include <string.h>

typedef struct AssetKind
{
    const char *file, *label;
    MMU32 type;
} AssetKind;

static const AssetKind kinds[MARCUS_ASSET_KIND_COUNT] = {
    {"tmpls.3cn", "Prop", MM_TMPL},
    {"tmpls.3cn", "Actor", MM_TMPL},
    {"tdfs.3cn", "3D font", MM_FONT_TYPE},
    {"mtrls.3cn", "Material", MM_MATERIAL_CHUNK},
    {"bkgds.3cn", "Background", MM_BACKGROUND}
};

static int compare_assets(const void *left, const void *right)
{
    const MarcusProp *a = left, *b = right;
    const int order = strcmp(a->name, b->name);
    if (order || a->chunk == b->chunk)
        return order;
    return a->chunk < b->chunk ? -1 : 1;
}

static int match_template(MMArchiveReader *reader, MMU32 position, int prop, int *matches)
{
    const unsigned short one = 1;
    const int big = *(const unsigned char *)&one == 0;
    unsigned char bytes[MM_TEMPLATE_HEADER_BYTES];
    MMTemplateState tmpl;
    MMReadStream stream;
    const int status = mm_archive_reader_payload(reader, position, &stream);
    if (status != MM_ARCHIVE_READ_OK)
        return status;
    *matches = 0;
    if (stream.length < sizeof(bytes))
        return MM_ARCHIVE_READ_OK;
    if (!mm_read_exact(&stream, 0, bytes, sizeof(bytes)))
        return MM_ARCHIVE_MISSING_PAYLOAD;
    if (mm_template_decode_header(bytes, big, &tmpl))
        *matches = !(tmpl.flags & MM_TEMPLATE_TEXT) && ((tmpl.flags & MM_TEMPLATE_PROP) != 0) == prop;
    return MM_ARCHIVE_READ_OK;
}

static int read_assets(MarcusAssetCatalog *catalog, MarcusAssetKind kind, MMArchiveReader *reader,
                       const MMPrivateArchiveProfile *profile, const MMTextHost *text)
{
    const AssetKind *info = kinds + kind;
    const MMChunkAccess chunks = mm_archive_reader_access(reader);
    MMU32 first, end, i;
    size_t capacity;
    if (mm_chunk_find(&chunks, info->type, 0, &first) > MM_CHUNK_NOT_FOUND ||
        mm_chunk_find(&chunks, info->type + 1, 0, &end) > MM_CHUNK_NOT_FOUND)
        return MM_ARCHIVE_INVALID_PAYLOAD;
    capacity = end - first;
    if (!capacity)
        return MM_ARCHIVE_READ_OK;
    if (capacity > INT_MAX || sizeof(*catalog->rows) > (size_t)-1 / capacity ||
        !(catalog->rows = SDL_calloc(capacity, sizeof(*catalog->rows))))
        return MM_ARCHIVE_MEMORY;
    for (i = first; i < end; ++i)
    {
        MMChunkEntry entry;
        MarcusProp *asset;
        if (mm_chunk_at(&chunks, i, &entry) != MM_CHUNK_OK)
            return MM_ARCHIVE_INVALID_PAYLOAD;
        if (info->type == MM_TMPL)
        {
            int matches;
            const int status = match_template(reader, i, kind == MARCUS_ASSET_PROP, &matches);
            if (status != MM_ARCHIVE_READ_OK)
                return status;
            if (!matches)
                continue;
        }
        asset = catalog->rows + catalog->count++;
        asset->chunk = entry.number;
        if (!marcus_archive_name_utf8(reader, i, profile, text, asset->name, sizeof(asset->name), 1))
            SDL_snprintf(asset->name, sizeof(asset->name), "%s %lu", info->label, asset->chunk);
    }
    if (kind != MARCUS_ASSET_BACKGROUND && catalog->count > 1)
        SDL_qsort(catalog->rows, catalog->count, sizeof(*catalog->rows), compare_assets);
    return MM_ARCHIVE_READ_OK;
}

int marcus_asset_catalog_load(MarcusAssetCatalog *catalog, MarcusAssetKind kind, const char *directory,
                              const MMPrivateArchiveProfile *profile)
{
    MarcusAssetCatalog next = {0};
    MMNativeArchiveInput input = {0};
    char *path;
    int status;
    if (!directory || (unsigned)kind >= MARCUS_ASSET_KIND_COUNT)
        return MM_ARCHIVE_PATH_ARGUMENT;
    path = marcus_archive_child_path(directory, kinds[kind].file);
    if (!path)
        return MM_ARCHIVE_MEMORY;
    status = marcus_archive_input_open_profile(&input, path, profile);
    SDL_free(path);
    if (status != MM_ARCHIVE_READ_OK)
        return status;
    status = read_assets(&next, kind, input.reader, profile, mm_native_text_host());
    mm_native_archive_input_close(&input);
    if (status == MM_ARCHIVE_READ_OK && !(next.directory = SDL_strdup(directory)))
        status = MM_ARCHIVE_MEMORY;
    if (status == MM_ARCHIVE_READ_OK)
    {
        marcus_asset_catalog_clear(catalog);
        *catalog = next;
    }
    else
        marcus_asset_catalog_clear(&next);
    return status;
}

void marcus_asset_catalog_clear(MarcusAssetCatalog *catalog)
{
    SDL_free(catalog->rows);
    SDL_free(catalog->directory);
    memset(catalog, 0, sizeof(*catalog));
}

const MarcusProp *marcus_asset_catalog_row(const MarcusAssetCatalog *catalog, int index)
{
    return index >= 0 && index < catalog->count ? catalog->rows + index : NULL;
}

static const MarcusProp *find_asset(const MarcusAssetCatalog *catalog, unsigned long chunk)
{
    int i;
    for (i = 0; i < catalog->count; ++i)
        if (catalog->rows[i].chunk == chunk)
            return catalog->rows + i;
    return NULL;
}

int marcus_asset_catalog_resolve(MarcusAssetCatalog *catalog, const char *directory, MarcusAssetKind kind,
                                 unsigned long chunk, MarcusAssetCatalogAccess *access, const MarcusProp **asset)
{
    access->status = MM_ARCHIVE_READ_OK;
    *asset = NULL;
    if (!directory || !catalog->count || strcmp(catalog->directory, directory))
        access->status = marcus_asset_catalog_load(catalog, kind, directory, &access->profile);
    if (access->status != MM_ARCHIVE_READ_OK)
        return -1;
    *asset = find_asset(catalog, chunk);
    return *asset != NULL;
}
