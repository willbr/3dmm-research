#include "mm/actor_archive.h"
#include "mm/background_resource.h"
#include "mm/movie_scene_journal.h"
#include "mm/private_archive.h"
#include "mm/scene_data.h"

static int remove_scenes(const MMMovieArchiveEditor *editor, MMU32 root, const MMMovieSceneOrder *original,
                         const MMMovieSceneOrder *order)
{
    const MMMovieSceneSlot *rows = mm_movie_scene_order_data(original);
    MMU32 i;
    for (i = 0; i < original->count; ++i)
        if (mm_movie_scene_order_index(order, rows + i) == order->count)
        {
            MMChunkChild link;
            link.type = MM_SCENE_CHUNK;
            link.number = rows[i].scene.number;
            link.slot = rows[i].slot;
            if (!mm_actor_archive_remove_scene(editor, root, &link))
                return 0;
        }
    return 1;
}

static int append_scene(const MMMovieArchiveEditor *editor, MMU32 root, const MMTextHost *text,
                        const MMPreviewLiveScene *definition, MMChunkChild *link)
{
    MMChunkAccess chunks;
    MMI32 source = definition->source;
    if (source &&
        mm_movie_archive_register_source(editor, text, root, MM_MOVIE_RETAIL_SOURCE_ID, NULL, &source) !=
            MM_MOVIE_SOURCE_EDIT_OK)
        return 0;
    chunks = mm_chunk_edit_access(&editor->edit);
    if (!mm_movie_archive_next_child(&chunks, MM_MOVIE_CHUNK, root, MM_SCENE_CHUNK, &link->slot) ||
        mm_movie_archive_append_scene(editor, root, definition->number, source, definition->background) !=
            MM_MOVIE_SCENE_ARCHIVE_OK)
        return 0;
    if (!source)
    {
        MMChunkChild background = {MM_BACKGROUND, 0, 0};
        background.number = definition->background;
        if (mm_chunk_adopt(&editor->edit, MM_SCENE_CHUNK, definition->number, &background, 0) != MM_CHUNK_OK)
            return 0;
    }
    return 1;
}

static int order_scenes(const MMMovieArchiveEditor *editor, MMU32 root, const MMChunkChild *links, MMU32 count)
{
    const MMChunkAccess chunks = mm_chunk_edit_access(&editor->edit);
    MMChunkChild target;
    MMU32 i, parent, position;
    int status;
    if (mm_chunk_find(&chunks, MM_MOVIE_CHUNK, root, &parent) != MM_CHUNK_OK)
        return 0;
    /* Adopt the final links before dropping the old slots, so no scene loses
     * its last reference during a permutation. Same-chunk aliases can reuse
     * a link that already occupies a destination slot. */
    for (i = 0; i < count; ++i)
    {
        target = links[i];
        target.slot = i;
        status = mm_chunk_find_child(&chunks, parent, i, target.type, target.number, &position);
        if (status != MM_CHUNK_OK &&
            (status != MM_CHUNK_NOT_FOUND || mm_chunk_adopt(&editor->edit, MM_MOVIE_CHUNK, root, &target, 0) != MM_CHUNK_OK))
            return 0;
    }
    for (i = 0; i < count; ++i)
        if ((links[i].slot >= count || links[links[i].slot].number != links[i].number) &&
            mm_chunk_unlink(&editor->edit, MM_MOVIE_CHUNK, root, links + i) != MM_CHUNK_OK)
            return 0;
    return 1;
}

int mm_movie_scene_order_store(const MMMovieSceneJournal *journal, const MMMovieSceneOrder *original,
                               MMPrivateArchive *archive, const MMTextHost *text)
{
    const MMMovieSceneOrder *order = &journal->order;
    const MMMovieArchiveEditor editor = mm_private_archive_editor(archive);
    const MMMovieSceneSlot *rows = mm_movie_scene_order_data(order);
    MMCollectionStorage storage;
    MMMovieArchiveRoot root;
    MMChunkChild *links;
    MMU32 i;
    int result = 0;
    if (!order->ready)
        return 1;
    if (mm_movie_archive_ensure_root(&editor, &root) != MM_MOVIE_SCENE_ARCHIVE_OK || root.created ||
        !remove_scenes(&editor, root.number, original, order))
        return 0;
    mm_storage_init(&storage, NULL);
    if (mm_storage_resize_exact(&storage, 0, order->count * sizeof(*links), MM_STORAGE_NORMAL) != MM_STORAGE_OK)
        goto done;
    links = (MMChunkChild *)storage.buffers[0].data;
    for (i = 0; i < order->count; ++i)
    {
        const MMPreviewLiveScene *definition = mm_movie_scene_added(journal, rows[i].scene.number);
        links[i].type = MM_SCENE_CHUNK;
        links[i].number = rows[i].scene.number;
        links[i].slot = rows[i].slot;
        if (definition && !append_scene(&editor, root.number, text, definition, links + i))
            goto done;
    }
    result = order_scenes(&editor, root.number, links, order->count) && mm_movie_archive_ensure_empty_rollcall(&editor);
done:
    mm_storage_dispose(&storage);
    return result;
}
