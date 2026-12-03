#include "mm/actor_archive.h"
#include "mm/background_resource.h"
#include "mm/movie_scene_journal.h"
#include "mm/private_archive.h"
#include "mm/scene_data.h"

static int remove_scenes(const MMMovieArchiveEditor *editor, MMU32 root, const MMMovieSceneOrder *order)
{
    const MMChunkAccess chunks = mm_chunk_edit_access(&editor->edit);
    MMCollectionStorage storage;
    MMChunkEntry movie;
    MMChunkChild *links, child;
    MMMovieSceneSlot slot = {0};
    MMU32 parent, i, count = 0;
    int result = MM_MOVIE_SCENES_ARCHIVE;
    if (mm_chunk_find(&chunks, MM_MOVIE_CHUNK, root, &parent) != MM_CHUNK_OK ||
        mm_chunk_at(&chunks, parent, &movie) != MM_CHUNK_OK)
        return result;
    mm_storage_init(&storage, NULL);
    if (movie.child_count > (MM_STORAGE_LIMIT - 1) / sizeof(*links) ||
        mm_storage_resize_exact(&storage, 0, movie.child_count * sizeof(*links), MM_STORAGE_NORMAL) != MM_STORAGE_OK)
    {
        result = MM_MOVIE_SCENES_MEMORY;
        goto done;
    }
    links = (MMChunkChild *)storage.buffers[0].data;
    for (i = 0; i < movie.child_count; ++i)
    {
        if (mm_chunk_child_at(&chunks, parent, i, &child) != MM_CHUNK_OK)
            goto done;
        if (child.type == MM_SCENE_CHUNK)
        {
            slot.scene.number = child.number;
            slot.slot = child.slot;
            if (mm_movie_scene_order_index(order, &slot) == order->count)
                links[count++] = child;
        }
    }
    for (i = 0; i < count; ++i)
        if (!mm_actor_archive_remove_scene(editor, root, links + i))
            goto done;
    result = MM_MOVIE_SCENES_STORED;
done:
    mm_storage_dispose(&storage);
    return result;
}

static int append_scene(const MMMovieArchiveEditor *editor, MMU32 root, const MMTextHost *text, MMI32 default_retail,
                        const MMPreviewLiveScene *definition, MMChunkChild *link, int *detail)
{
    MMChunkAccess chunks;
    MMI32 source = definition->source;
    if (source)
    {
        *detail = mm_movie_archive_register_source(editor, text, root, default_retail, NULL, &source);
        if (*detail != MM_MOVIE_SOURCE_EDIT_OK)
            return MM_MOVIE_SCENES_SOURCE;
    }
    chunks = mm_chunk_edit_access(&editor->edit);
    if (!mm_movie_archive_next_child(&chunks, MM_MOVIE_CHUNK, root, MM_SCENE_CHUNK, &link->slot))
    {
        *detail = MM_MOVIE_SCENE_ARCHIVE_SLOT;
        return MM_MOVIE_SCENES_ARCHIVE;
    }
    *detail = mm_movie_archive_append_scene(editor, root, definition->number, source, definition->background);
    if (*detail != MM_MOVIE_SCENE_ARCHIVE_OK)
        return MM_MOVIE_SCENES_ARCHIVE;
    if (!source)
    {
        MMChunkChild background = {MM_BACKGROUND, 0, 0};
        background.number = definition->background;
        if (mm_chunk_adopt(&editor->edit, MM_SCENE_CHUNK, definition->number, &background, 0) != MM_CHUNK_OK)
        {
            *detail = MM_MOVIE_SCENE_ARCHIVE_LINK;
            return MM_MOVIE_SCENES_ARCHIVE;
        }
    }
    return MM_MOVIE_SCENES_STORED;
}

int mm_movie_scene_order_store(const MMMovieSceneOrder *order, const MMMovieSceneDefinitions *added,
                                MMPrivateArchive *archive, const MMTextHost *text, MMI32 legacy_retail, int *detail)
{
    const MMMovieArchiveEditor editor = mm_private_archive_editor(archive);
    const MMMovieSceneSlot *rows = mm_movie_scene_order_data(order);
    MMCollectionStorage storage;
    MMMovieArchiveRoot root;
    MMChunkChild *links;
    MMU32 i;
    MMI32 default_retail;
    int result;
    if (!order->ready)
        return MM_MOVIE_SCENES_STORED;
    *detail = mm_movie_archive_ensure_root(&editor, &root);
    if (*detail != MM_MOVIE_SCENE_ARCHIVE_OK)
        return MM_MOVIE_SCENES_ARCHIVE;
    default_retail = root.created ? legacy_retail : MM_MOVIE_RETAIL_SOURCE_ID;
    *detail = MM_MOVIE_SCENE_ARCHIVE_LINK;
    result = remove_scenes(&editor, root.number, order);
    if (result != MM_MOVIE_SCENES_STORED)
        return result;
    mm_storage_init(&storage, NULL);
    if (mm_storage_resize_exact(&storage, 0, order->count * sizeof(*links), MM_STORAGE_NORMAL) != MM_STORAGE_OK)
    {
        result = MM_MOVIE_SCENES_MEMORY;
        goto done;
    }
    links = (MMChunkChild *)storage.buffers[0].data;
    for (i = 0; i < order->count; ++i)
    {
        const MMPreviewLiveScene *definition = mm_movie_scene_definitions_find(added, rows[i].scene.number);
        links[i].type = MM_SCENE_CHUNK;
        links[i].number = rows[i].scene.number;
        links[i].slot = rows[i].slot;
        if (definition)
        {
            result = append_scene(&editor, root.number, text, default_retail, definition, links + i, detail);
            if (result != MM_MOVIE_SCENES_STORED)
                goto done;
            default_retail = MM_MOVIE_RETAIL_SOURCE_ID;
        }
    }
    *detail = MM_MOVIE_SCENE_ARCHIVE_LINK;
    result = mm_movie_archive_order_scenes(&editor.edit, root.number, links, order->count);
    result = result == MM_CHUNK_OK ? MM_MOVIE_SCENES_STORED :
             result == MM_CHUNK_MEMORY ? MM_MOVIE_SCENES_MEMORY : MM_MOVIE_SCENES_ARCHIVE;
done:
    mm_storage_dispose(&storage);
    return result;
}
