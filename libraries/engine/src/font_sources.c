/* Licensed under the MIT License. */
#include "mm/font_sources.h"
#include "mm/font_files.h"
#include <stdlib.h>
#include <string.h>

struct MMFontSourceAsset
{
    MMFontSourceAsset *next;
    MMNativePathChar *path;
    size_t path_length;
    MMFontBytes bytes;
};

int mm_font_bytes_allocate(MMFontBytes *out, size_t size)
{
    unsigned char *bytes = size ? malloc(size) : NULL;
    if (!bytes)
        return 0;
    free(out->data);
    out->data = bytes;
    out->size = size;
    return 1;
}

void mm_font_bytes_clear(MMFontBytes *bytes)
{
    free(bytes->data);
    bytes->data = NULL;
    bytes->size = 0;
}

static void free_asset(MMFontSourceAsset *asset)
{
    free(asset->path);
    mm_font_bytes_clear(&asset->bytes);
    free(asset);
}

void mm_font_sources_clear(MMFontSources *sources)
{
    MMFontSourceAsset *asset, *next;
    size_t i;
    for (i = 0; i < sources->count; ++i)
        free((char *)sources->faces[i].info.face.family);
    free(sources->faces);
    for (asset = sources->assets; asset; asset = next)
    {
        next = asset->next;
        free_asset(asset);
    }
    memset(sources, 0, sizeof(*sources));
}

static int read_open_file(void *file, MMFontBytes *out)
{
    MMFontBytes bytes = {0};
    MMU32 size;
    int ok;
    if (!file)
        return 0;
    ok = mm_native_file_size(file, &size) && size <= 2147483647UL &&
         mm_font_bytes_allocate(&bytes, size) && mm_native_file_read(file, bytes.data, size);
    mm_native_file_close(file);
    if (!ok)
    {
        mm_font_bytes_clear(&bytes);
        return 0;
    }
    mm_font_bytes_clear(out);
    *out = bytes;
    return 1;
}

static int read_file(const MMNativePathChar *path, MMFontBytes *out)
{
    MMNativeOpenOptions options;
    mm_native_open_options_init(&options);
    options.deny_write = 0;
    return read_open_file(mm_native_file_open(path, &options), out);
}

#ifdef _WIN32
int mm_font_bytes_read_utf16(const wchar_t *path, MMFontBytes *out)
{
    MMNativeOpenOptions options;
    mm_native_open_options_init(&options);
    return read_open_file(mm_native_file_open_utf16(path, &options), out);
}
#endif

static int reserve_faces(MMFontSources *sources, size_t extra)
{
    const size_t limit = (size_t)-1 / sizeof(*sources->faces);
    size_t wanted, capacity;
    MMFontSource *faces;
    if (extra > limit - sources->count)
        return 0;
    wanted = sources->count + extra;
    if (wanted <= sources->capacity)
        return 1;
    capacity = sources->capacity <= limit / 2 ? sources->capacity * 2 : limit;
    if (capacity < wanted)
        capacity = wanted;
    faces = realloc(sources->faces, capacity * sizeof(*faces));
    if (!faces)
        return 0;
    sources->faces = faces;
    sources->capacity = capacity;
    return 1;
}

typedef struct Registration
{
    const MMFontSources *catalogue;
    MMFontSources pending;
    MMFontSourceAsset *asset;
} Registration;

static int has_file_face(const MMFontSources *sources, const MMFontSourceAsset *asset, MMI32 index)
{
    const MMFontSource *source;
    size_t i;
    for (i = 0; i < sources->count; ++i)
    {
        source = &sources->faces[i];
        if (source->path && source->info.face_index == index && source->asset->path_length == asset->path_length &&
            !memcmp(source->path, asset->path, asset->path_length * sizeof(*asset->path)))
            return 1;
    }
    return 0;
}

static int register_face(void *context, const MMFontSourceInfo *info)
{
    Registration *state = context;
    MMFontSource *row;
    char *family;
    if (state->asset->path &&
        (has_file_face(state->catalogue, state->asset, info->face_index) ||
         has_file_face(&state->pending, state->asset, info->face_index)))
        return 1;
    if (!info->face.family_length || info->face.family_length == (size_t)-1 ||
        !reserve_faces(&state->pending, 1))
        return 0;
    family = malloc(info->face.family_length + 1);
    if (!family)
        return 0;
    memcpy(family, info->face.family, info->face.family_length);
    family[info->face.family_length] = 0;
    row = &state->pending.faces[state->pending.count++];
    row->info = *info;
    row->info.face.family = family;
    row->path = state->asset->path;
    row->asset = state->asset;
    return 1;
}

static int register_asset(MMFontSources *sources, MMFontSourceAsset *asset, const MMFontBytes *bytes,
                          MMFontInspect inspect)
{
    Registration state = {0};
    int ok;
    state.catalogue = sources;
    state.asset = asset;
    ok = inspect(bytes->data, bytes->size, register_face, &state) && reserve_faces(sources, state.pending.count);
    if (ok && state.pending.count)
    {
        memcpy(sources->faces + sources->count, state.pending.faces, state.pending.count * sizeof(*sources->faces));
        sources->count += state.pending.count;
        state.pending.count = 0;
        asset->next = sources->assets;
        sources->assets = asset;
    }
    else
        free_asset(asset);
    mm_font_sources_clear(&state.pending);
    return ok;
}

int mm_font_sources_add_file(MMFontSources *sources, const MMNativePathChar *path, MMFontInspect inspect)
{
    MMFontSourceAsset *asset;
    const MMNativePathChar *end = path;
    MMFontBytes bytes = {0};
    size_t length;
    int ok;
    if (!path || !*path || !read_file(path, &bytes))
        return 0;
    while (*end)
        ++end;
    length = (size_t)(end - path);
    asset = calloc(1, sizeof(*asset));
    ok = 0;
    if (asset)
    {
        asset->path = length < (size_t)-1 / sizeof(*path) ? malloc((length + 1) * sizeof(*path)) : NULL;
        if (asset->path)
        {
            memcpy(asset->path, path, (length + 1) * sizeof(*path));
            asset->path_length = length;
            ok = register_asset(sources, asset, &bytes, inspect);
        }
        else
            free_asset(asset);
    }
    mm_font_bytes_clear(&bytes);
    return ok;
}

int mm_font_sources_add_memory(MMFontSources *sources, MMFontBytes *bytes, MMFontInspect inspect)
{
    MMFontSourceAsset *asset = bytes->size ? calloc(1, sizeof(*asset)) : NULL;
    if (!asset)
    {
        mm_font_bytes_clear(bytes);
        return 0;
    }
    asset->bytes = *bytes;
    bytes->data = NULL;
    bytes->size = 0;
    return register_asset(sources, asset, &asset->bytes, inspect);
}

typedef struct TreeRegistration
{
    MMFontSources *sources;
    MMFontInspect inspect;
} TreeRegistration;

static int add_tree_file(void *context, const MMNativePathChar *path)
{
    const TreeRegistration *tree = context;
    mm_font_sources_add_file(tree->sources, path, tree->inspect);
    return 1;
}

int mm_font_sources_add_tree(MMFontSources *sources, const MMNativePathChar *root, unsigned depth,
                             MMFontInspect inspect)
{
    TreeRegistration tree;
    tree.sources = sources;
    tree.inspect = inspect;
    return mm_font_files_visit(root, depth, add_tree_file, &tree);
}

static void get_face(const void *context, size_t index, MMFontCatalogFace *out)
{
    const MMFontSources *sources = context;
    *out = sources->faces[index].info.face;
}

MMFontCatalogSource mm_font_sources_catalog(const MMFontSources *sources)
{
    MMFontCatalogSource view;
    view.context = sources;
    view.count = sources->count;
    view.face = get_face;
    return view;
}

int mm_font_source_read(const MMFontSource *source, MMFontBytes *out)
{
    const MMFontBytes *stored;
    if (source->path)
        return read_file(source->path, out);
    if (!source->asset)
        return 0;
    stored = &source->asset->bytes;
    if (!mm_font_bytes_allocate(out, stored->size))
        return 0;
    memcpy(out->data, stored->data, stored->size);
    return 1;
}
