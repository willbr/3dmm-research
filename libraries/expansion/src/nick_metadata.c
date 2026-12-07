/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "nick_metadata.h"
#include "nick_images.h"
#include "mm/chunk_graph.h"
#include "mm/material_resource.h"
#include <stdio.h>

/* Historical numeric labels for existing texture IDs. */
typedef struct NickTextureLabels
{
    MMU32 first, last, label;
} NickTextureLabels;
static const NickTextureLabels texture_labels[] = {
    {0x2c, 0x55, 1},        {0x56, 0x57, 42},       {0x58, 0x80, 1},        {0x96, 0x99, 1},
    {0xa2, 0xa2, 3},        {0xa3, 0xa7, 1},        {0xb2, 0xb2, 1},        {0xb3, 0xb3, 1},
    {0xb4, 0xb6, 1},        {0xb7, 0xb7, 2},        {0xb8, 0xb8, 1},        {0xbe, 0xc2, 2},
    {0xc3, 0xc8, 1},        {0xcb, 0xcb, 1},        {0x21034, 0x21034, 1},  {0x2104b, 0x2104d, 5},
    {0x21052, 0x21052, 1},  {0x2105d, 0x2105e, 1},  {0x21060, 0x21061, 1},  {0x21072, 0x21072, 1},
    {0x21073, 0x21073, 1},  {0x21074, 0x2107a, 1},  {0x220b4, 0x220b5, 1},  {0x220b6, 0x220b6, 4},
    {0x220b7, 0x220b7, 3},  {0x220b8, 0x220dc, 5},  {0x220fa, 0x220fa, 1},  {0x220fb, 0x220fb, 4},
    {0x220fc, 0x220fd, 6},  {0x220fe, 0x220fe, 2},  {0x220ff, 0x220ff, 5},  {0x22100, 0x22100, 3},
    {0x22101, 0x22101, 9},  {0x22102, 0x22102, 8},  {0x22103, 0x22103, 10}, {0x22104, 0x22104, 12},
    {0x22105, 0x22105, 11}, {0x22106, 0x22106, 13}, {0x22107, 0x22107, 15}, {0x22108, 0x22108, 14},
    {0x22109, 0x22109, 16}, {0x2210a, 0x2210a, 18}, {0x2210b, 0x2210b, 17}, {0x2210c, 0x2210c, 19},
    {0x2210d, 0x2210d, 21}, {0x2210e, 0x2210e, 20}, {0x2210f, 0x2210f, 22}, {0x22110, 0x22110, 24},
    {0x22111, 0x22111, 23}, {0x22112, 0x22112, 25}, {0x22113, 0x22113, 27}, {0x22114, 0x22114, 26},
    {0x22115, 0x22115, 28}, {0x22116, 0x22116, 30}, {0x22117, 0x22117, 29}, {0x22118, 0x22118, 31},
    {0x22119, 0x22119, 33}, {0x2211a, 0x2211a, 35}, {0x2211b, 0x2211b, 34}, {0x2211c, 0x2211c, 32},
    {0x2211d, 0x22122, 36}, {0x22123, 0x22138, 1},  {0x22236, 0x22265, 1},  {0x222d0, 0x222d0, 1},
    {0x222d1, 0x222d1, 3},  {0x222d2, 0x222d2, 2},  {0x222d3, 0x222ec, 4},  {0x222fd, 0x22301, 1},
    {0x22302, 0x22302, 11}, {0x22303, 0x22307, 6},  {0x22308, 0x22308, 14}, {0x22309, 0x2230a, 12},
    {0x2230b, 0x2230c, 15}, {0x2230d, 0x2230d, 19}, {0x2230e, 0x2230f, 17}, {0x22310, 0x22310, 22},
    {0x22311, 0x22312, 20}, {0x22313, 0x22313, 25}, {0x22314, 0x22315, 23}, {0x22316, 0x22316, 28},
    {0x22317, 0x22318, 26}, {0x22319, 0x22319, 31}, {0x2231a, 0x2231b, 29}, {0x2231c, 0x2231d, 32},
    {0x2231e, 0x2231e, 36}, {0x2231f, 0x22320, 34}, {0x22321, 0x22328, 37},
};

#define GRAPHICAL_OBJECT 0x474f4b44UL /* GOKD */
#define MATERIAL_THUMBNAIL 0x4d545448UL /* MTTH */
#define PROP_THUMBNAIL 0x50525448UL /* PRTH */
#define CUSTOM_MATERIAL 0x434d544cUL /* CMTL */
#define TEXTURE 0x544d4150UL /* TMAP */

static MMU32 children(void *context, MMU32 type, MMU32 number)
{
    const MMChunkAccess *access = (const MMChunkAccess *)context;
    MMChunkEntry entry;
    MMU32 row;
    if (mm_chunk_find(access, type, number, &row) != MM_CHUNK_OK || mm_chunk_at(access, row, &entry) != MM_CHUNK_OK)
        return 0;
    return entry.child_count;
}

static int child(void *context, MMU32 type, MMU32 number, MMU32 index, MMChunkChild *out)
{
    const MMChunkAccess *access = (const MMChunkAccess *)context;
    MMU32 row;
    return mm_chunk_find(access, type, number, &row) == MM_CHUNK_OK &&
           mm_chunk_child_at(access, row, index, out) == MM_CHUNK_OK;
}

static const char *mark_tree(const MMChunkAccess *access, MMNickBrowserRow *rows, MMU32 type, MMU32 number)
{
    MMChunkWalk walk;
    MMChunkGraph graph;
    MMChunkChild node, link;
    MMChunkEntry entry;
    MMU32 flags, row, position, target;
    const char *error = NULL;
    int skip = 0;

    graph.context = (void *)access;
    graph.children = children;
    graph.child = child;
    if (mm_chunk_walk_init(&walk, NULL) != MM_CHUNK_OK)
        return "Cannot traverse browser entries";
    if (mm_chunk_walk_reset(&walk, &graph, type, number) != MM_CHUNK_OK)
        error = "Cannot traverse browser entries";
    while (!error && mm_chunk_walk_next(&walk, skip, &node, NULL, &flags))
    {
        if (!(flags & MM_WALK_PRE))
            continue;
        skip = 1;
        if (mm_chunk_find(access, node.type, node.number, &row) != MM_CHUNK_OK)
        {
            error = "Expected browser entry is missing";
            break;
        }
        if (!(flags & MM_WALK_ROOT) && rows[row].incoming)
            continue;
        if (rows[row].removed)
        {
            error = "Expected browser entry is missing";
            break;
        }
        if ((flags & MM_WALK_ERROR) || mm_chunk_at(access, row, &entry) != MM_CHUNK_OK)
        {
            error = "Cannot traverse browser entries";
            break;
        }
        rows[row].removed = 1;
        /* Dropping a node removes all its outgoing links before visiting any
         * descendants. Shared descendants survive while another link remains. */
        for (position = 0; position < entry.child_count; ++position)
        {
            if (mm_chunk_child_at(access, row, position, &link) != MM_CHUNK_OK ||
                mm_chunk_find(access, link.type, link.number, &target) != MM_CHUNK_OK || !rows[target].incoming)
            {
                error = "Cannot read browser entry link";
                break;
            }
            --rows[target].incoming;
        }
        skip = 0;
    }
    mm_chunk_walk_dispose(&walk);
    return error;
}

int mm_nick_has_browser_plan(MMNickArchiveRole role)
{
    return role == MM_NICK_BACKGROUND_BROWSER || role == MM_NICK_MATERIAL_BROWSER || role == MM_NICK_PROP_BROWSER;
}

const char *mm_nick_browser_plan(const MMChunkAccess *access, MMNickArchiveRole role, MMNickBrowserRow *rows)
{
    static const MMU32 removed_materials[] = {
        0x1eba0, 0x1eba3, 0x1eba4, 0x1eba8, 0x1ebac, 0x1ebb0, 0x1ebb1,
        0x1ebbc, 0x1ebbe, 0x1ebc1, 0x1ebc8, 0x1ebc9, 0x1ebcf
    };
    const char *error;
    MMChunkEntry entry;
    MMChunkChild link;
    MMU32 i, child_index, target;
    for (i = 0; i < access->count; ++i)
    {
        if (mm_chunk_at(access, i, &entry) != MM_CHUNK_OK)
            return "Cannot read browser entry";
        rows[i].number = entry.type == GRAPHICAL_OBJECT && role == MM_NICK_BACKGROUND_BROWSER ?
                         entry.number + 0xd6d8 : entry.number;
        rows[i].incoming = 0;
        rows[i].removed = 0;
    }
    if (role != MM_NICK_MATERIAL_BROWSER && role != MM_NICK_PROP_BROWSER)
        return NULL;

    /* Count actual links. Old indexes can carry stale per-node reference counts. */
    for (i = 0; i < access->count; ++i)
    {
        if (mm_chunk_at(access, i, &entry) != MM_CHUNK_OK)
            return "Cannot read browser entry";
        for (child_index = 0; child_index < entry.child_count; ++child_index)
        {
            if (mm_chunk_child_at(access, i, child_index, &link) != MM_CHUNK_OK ||
                mm_chunk_find(access, link.type, link.number, &target) != MM_CHUNK_OK)
                return "Cannot read browser entry link";
            ++rows[target].incoming;
        }
    }
    if (role == MM_NICK_PROP_BROWSER)
        return mark_tree(access, rows, PROP_THUMBNAIL, 0x11010);
    for (i = 0x1e99c; i <= 0x1e9a8; ++i)
        if ((error = mark_tree(access, rows, MATERIAL_THUMBNAIL, i)) != NULL)
            return error;
    for (i = 0; i < sizeof(removed_materials) / sizeof(removed_materials[0]); ++i)
        if ((error = mark_tree(access, rows, MATERIAL_THUMBNAIL, removed_materials[i])) != NULL)
            return error;

    for (i = 0; i < access->count; ++i)
    {
        if (rows[i].removed)
            continue;
        if (mm_chunk_at(access, i, &entry) != MM_CHUNK_OK)
            return "Cannot read browser entry";
        if (entry.type != MATERIAL_THUMBNAIL)
            continue;
        for (child_index = 0; child_index < entry.child_count; ++child_index)
        {
            if (mm_chunk_child_at(access, i, child_index, &link) != MM_CHUNK_OK)
                return "Cannot read browser entry link";
            /* A shared object uses the number of the last retained thumbnail. */
            if (link.type == GRAPHICAL_OBJECT && mm_chunk_find(access, link.type, link.number, &target) == MM_CHUNK_OK)
                rows[target].number = entry.number;
        }
    }
    return NULL;
}

static int solid_material(MMU32 type, MMU32 id)
{
    return type == MM_MATERIAL_CHUNK && id >= 0x1e99c && id <= 0x1e9a8;
}

const char *mm_nick_rewrite_material(MMNickArchiveRole role, MMU32 type, MMU32 id, unsigned char *bytes, size_t size)
{
    static const unsigned char material_bases[] = {87, 23, 15, 127, 111, 143, 95, 79, 71, 39, 87, 79, 103};
    static const unsigned char costume_bases[] = {87, 23, 15, 127, 111, 143, 95, 79, 31, 39, 63, 79, 103};
    const unsigned char *bases;
    const char *error;
    if (!solid_material(type, id) || (role != MM_NICK_MATERIAL_CONTENT && role != MM_NICK_TEMPLATE_CONTENT))
        return NULL;
    error = mm_nick_image_error(mm_nick_windows_header(bytes, size));
    if (error)
        return error;
    if (size != 20)
        return "Invalid solid material header";
    bases = role == MM_NICK_MATERIAL_CONTENT ? material_bases : costume_bases;
    bytes[14] = bases[id - 0x1e99c];
    bytes[15] = 7;
    return NULL;
}

const char *mm_nick_rewrite_name(MMNickArchiveRole role, MMU32 type, MMU32 id, char *name, size_t length,
                                 char numeric_name[16])
{
    static const char *const material_names[] = {
        "Orange", "Grey", "Black", "Green", "Dark Yellow", "Teal", "Purple", "Maroon", "Blue",
        "Light Blue", "Bright Red", "Pink", "Yellow"
    };
    static const char *const costume_names[] = {
        "Orange", "White", "Grey/Black", "Green", "Aqua", "Purple", "Violet Red", "Blue", "Bright Aqua", "Red",
        "Pink", "Green Yellow"
    };
    size_t i;
    if (role == MM_NICK_SOUND_BROWSER)
        for (i = 0; i < length; ++i)
            if ((unsigned char)name[i] == 0x92)
                name[i] = '\'';
    if (role == MM_NICK_MATERIAL_CONTENT && solid_material(type, id))
        return material_names[id - 0x1e99c];
    if (role != MM_NICK_TEMPLATE_CONTENT)
        return name;
    if (type == CUSTOM_MATERIAL)
    {
        if (id == 0x11024)
            return "Yellow";
        if (id >= 0x421b2 && id <= 0x421c8 && !(id % 2))
            return costume_names[(id - 0x421b2) / 2];
    }
    if (type == TEXTURE && !length)
        for (i = 0; i < sizeof(texture_labels) / sizeof(texture_labels[0]); ++i)
            if (id >= texture_labels[i].first && id <= texture_labels[i].last)
            {
                sprintf(numeric_name, "%lu", (unsigned long)(texture_labels[i].label + id - texture_labels[i].first));
                return numeric_name;
            }
    return name;
}

void mm_nick_rewrite_link(MMNickArchiveRole role, MMU32 type, MMU32 id, MMChunkChild *link)
{
    if (role == MM_NICK_TEMPLATE_CONTENT && type == MM_MATERIAL_CHUNK && id == 0x22221 &&
        link->type == TEXTURE && link->number == 0x222e3)
        link->number = 0x222d2;
}
