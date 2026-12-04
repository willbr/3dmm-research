#include "movie_open.h"
#include "mm/collections.h"
#include "mm/content_vfs.h"
#include "mm/movie_scene.h"
#include "mm/scene_data.h"
#include "mm/string_wire.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct MovieRead
{
    MarcusMovieOpen *movie;
    MMMovieSourceIds *source_ids;
    const MMPrivateArchiveProfile *profile;
    const struct MMTextHost *text;
    MarcusActorNames *names;
    int memory;
} MovieRead;

void marcus_movie_open_init(MarcusMovieOpen *movie)
{
    memset(movie, 0, sizeof(*movie));
    mm_storage_init(&movie->sources, NULL);
    movie->retail_source = MM_MOVIE_RETAIL_SOURCE_ID;
}

const MarcusMovieSource *marcus_movie_open_sources(const MarcusMovieOpen *movie)
{
    return (const MarcusMovieSource *)movie->sources.buffers[0].data;
}

int marcus_movie_open_admit(const MarcusMovieOpen *movie, MarcusMovieOpenMode mode, MMI32 scene,
                            const MarcusMovieAdmission *host)
{
    const MarcusMovieSource *sources = marcus_movie_open_sources(movie);
    unsigned flags = MM_MOVIE_SCENE_INITIAL;
    MMU32 i;
    if (mode == MARCUS_OPEN_SNAPSHOT_BASE)
        return 1;
    for (i = 0; i < movie->source_count; ++i)
        if (!host->mount(host->context, sources + i))
            return 0;
    if (mode == MARCUS_RELOAD_MOVIE)
    {
        if (!host->apply_edits(host->context))
            return 0;
    }
    else if (!host->mount_boards(host->context))
        return 0;
    if (mode == MARCUS_RESTORE_BASE)
        flags |= MM_MOVIE_SCENE_KEEP_FRAMING;
    return scene < 0 || host->select(host->context, scene, flags);
}

void marcus_movie_open_dispose(MarcusMovieOpen *movie)
{
    const MarcusMovieSource *sources = marcus_movie_open_sources(movie);
    MMU32 i;
    for (i = 0; i < movie->source_count; ++i)
        free(sources[i].name);
    mm_storage_dispose(&movie->sources);
    movie->source_count = 0;
}

static int read_source(void *context, const MMMovieSourceName *source)
{
    MovieRead *read = context;
    MarcusMovieOpen *movie = read->movie;
    const MMPrivateArchiveProfile *profile = read->profile;
    MMArray array = {0};
    MarcusMovieSource row;
    char name[MM_MOVIE_SOURCE_NAME_BYTES], key[MM_MOVIE_SOURCE_NAME_BYTES];
    if (!marcus_archive_source_utf8(source, profile, read->text, name, &row.name_bytes))
        return 0;
    if (mm_movie_source_ids_add(read->source_ids, source->id, NULL) == MM_MOVIE_SOURCE_ID_MEMORY ||
        !(row.name = malloc(row.name_bytes + 1)))
    {
        read->memory = 1;
        return 0;
    }
    row.id = source->id;
    memcpy(row.name, name, row.name_bytes + 1);
    array.storage = &movie->sources;
    array.width = sizeof(row);
    array.count = movie->source_count;
    array.free_count = -1;
    movie->sources.min_grow[0] = movie->sources.buffers[0].capacity / 2;
    if (mm_array_add(&array, &row, NULL) != MM_STORAGE_OK)
    {
        free(row.name);
        read->memory = 1;
        return 0;
    }
    movie->source_count = array.count;
    if (!movie->retail_prepared && mm_vfs_source_key(name, NULL, key, sizeof(key)) &&
        !strcmp(key, MM_MOVIE_RETAIL_SOURCE_NAME))
    {
        movie->retail_prepared = 1;
        movie->retail_source = source->id;
    }
    return 1;
}

static int read_actor(void *context, MMI32 actor, const void *text, MMU32 units)
{
    MovieRead *read = context;
    const MMPrivateArchiveProfile *profile = read->profile;
    char name[MM_MOVIE_SOURCE_NAME_BYTES];
    size_t bytes;
    if (!marcus_archive_text_utf8(read->text, text, units * profile->unit, profile->encoding,
                                  name, sizeof(name), &bytes))
        return 0;
    if (marcus_actor_names_set(read->names, actor, name, bytes))
        return 1;
    read->memory = 1;
    return 0;
}

const char *marcus_movie_open_read(MarcusMovieOpen *movie, MMArchiveReader *reader, MMMovieSceneOrder *order,
                                  MarcusSceneRows *scenes, MMMovieSourceIds *source_ids, const MMPrivateArchiveProfile *profile,
                                  const struct MMTextHost *text, MarcusActorNames *names)
{
    static const MMArchiveMovieOpenSink callbacks = {{NULL, NULL, NULL, read_source}, read_actor};
    MMArchiveMovieOpenSink sink = callbacks;
    MMArchiveDirectoryError detail;
    const MMChunkAccess chunks = mm_archive_reader_access(reader);
    MovieRead read;
    const MMMovieSceneSlot *slots;
    MarcusScene *rows;
    MMU32 position;
    size_t i;
    int status;
    read.movie = movie;
    read.source_ids = source_ids;
    read.profile = profile;
    read.text = text;
    read.names = names;
    read.memory = 0;
    sink.directory.context = &read;
    status = mm_archive_reader_scene_order(reader, &sink, order, &movie->ids, &detail);
    if (read.memory || status == MM_ARCHIVE_DIRECTORY_MEMORY)
        return "Insufficient memory to read the movie directory.";
    if (status != MM_ARCHIVE_DIRECTORY_OK)
        return marcus_archive_directory_error(status, detail.payload_status);
    if (!movie->retail_prepared && !mm_movie_source_ids_retail_alias(source_ids, &movie->retail_source))
        return "No retail source ID is available.";
    if (!marcus_scene_rows_resize(scenes, order->count))
        return "Insufficient memory to read the movie directory.";
    slots = mm_movie_scene_order_data(order);
    rows = (MarcusScene *)scenes->storage.buffers[0].data;
    for (i = 0; i < scenes->count; ++i)
    {
        const MMMovieSessionScene *scene = &slots[i].scene;
        memset(rows + i, 0, sizeof(*rows));
        rows[i].chunk = scene->number;
        rows[i].first_frame = scene->first_frame;
        rows[i].last_frame = scene->last_frame;
        rows[i].transition = scene->transition;
        if (mm_chunk_find(&chunks, MM_SCENE_CHUNK, scene->number, &position) != MM_CHUNK_OK)
            return "Movie scene is missing from the index.";
        if (!marcus_archive_name_utf8(reader, position, profile, text, rows[i].name, sizeof(rows[i].name), 1))
            sprintf(rows[i].name, "Scene %lu", (unsigned long)(i + 1));
    }
    return NULL;
}
