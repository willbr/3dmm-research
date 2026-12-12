#include "storyboard_export.h"
#include "archive_file.h"
#include "mm/background_resource.h"
#include "mm/chunk_loading.h"
#include "mm/content_vfs.h"
#include "mm/movie_data.h"
#include "mm/movie_portable.h"
#include "mm/native_input.h"
#include "mm/vmm_work.h"
#include <stdlib.h>
#include <string.h>

typedef struct BackgroundLink
{
    MMU32 scene, background;
} BackgroundLink;

static int read_at(void *context, MMU32 offset, void *bytes, size_t count)
{
    MMWide position;
    position.low = offset;
    position.high = 0;
    return mm_native_input_read_at(context, position, bytes, count);
}

static MMChunkIndex *read_index(const char *path)
{
    const unsigned short one = 1;
    const MMWide start = {0, 0};
    MMNativeInput input = {0};
    MMNativeInputRange range;
    MMReadStream stream;
    MMChunkPolicy policy;
    MMChunkIndex *index = NULL;
    if (!mm_native_input_open(&input, path))
        return NULL;
    if (!input.length.high && mm_native_input_range(&input, start, input.length, &range))
    {
        policy.expanded_runtime = 0;
        policy.native_big_endian = *(const unsigned char *)&one == 0;
        policy.max_name_bytes = MM_CHUNK_NAME_WIRE_BYTES;
        stream.context = &range;
        stream.length = input.length.low;
        stream.read_at = read_at;
        mm_chunk_index_open(&stream, &policy, &index);
    }
    mm_native_input_close(&input);
    return index;
}

static int write_rekey(void *file, MMU32 offset, const unsigned char *bytes, MMU32 count)
{
    return mm_native_file_seek(file, offset) && mm_native_file_write(file, bytes, count);
}

typedef struct PortableIndexes
{
    MMChunkIndex **indexes;
    MMChunkAccess *occupied;
    size_t loaded;
} PortableIndexes;

static int count_archive(void *context, const MMVfsMount *file)
{
    size_t *count = context;
    (void)file;
    ++*count;
    return 1;
}

static int open_archive_index(void *context, const MMVfsMount *file)
{
    PortableIndexes *portable = context;
    MMChunkIndex *index = read_index(file->location);
    if (!index)
        return 0;
    portable->indexes[portable->loaded] = index;
    portable->occupied[portable->loaded++] = mm_chunk_index_access(index);
    return 1;
}

static const char *rekey_backgrounds(const MarcusStoryboardExport *export, const char *path, BackgroundLink *links,
                                     MarcusStoryboardExportResult *result)
{
    const char *error = "Cannot allocate storyboard background indexes.";
    PortableIndexes portable = {0};
    MMChunkIndex *content = NULL;
    MMChunkAccess access;
    MMNativeOpenOptions open;
    void *file = NULL;
    MMU32 *numbers = NULL, words[2], position;
    size_t i, count = 0;
    if (export->content &&
        mm_vfs_visit_extension(export->content, "v3dmm", ".3cn", count_archive, &count) != MM_VFS_OK)
        goto done;
    if (count)
    {
        if (count > (size_t)-1 / sizeof(*portable.indexes) || count > (size_t)-1 / sizeof(*portable.occupied))
            goto done;
        portable.indexes = malloc(count * sizeof(*portable.indexes));
        portable.occupied = malloc(count * sizeof(*portable.occupied));
        if (!portable.indexes || !portable.occupied)
            goto done;
        error = "Cannot inspect existing portable content.";
        if (mm_vfs_visit_extension(export->content, "v3dmm", ".3cn", open_archive_index, &portable) != MM_VFS_OK)
            goto done;
    }
    error = "Cannot inspect packaged storyboard content.";
    content = read_index(path);
    if (!content)
        goto done;
    access = mm_chunk_index_access(content);
    error = "Cannot allocate storyboard background indexes.";
    if ((size_t)access.count > (size_t)-1 / sizeof(*numbers))
        goto done;
    numbers = malloc((size_t)access.count * sizeof(*numbers));
    if (access.count && !numbers)
        goto done;
    error = "Cannot assign storyboard package chunk numbers.";
    result->entropy = mm_native_entropy_words(words, &result->entropy_error);
    if (result->entropy != MM_NATIVE_ENTROPY_OK)
        goto done;
    mm_native_open_options_init(&open);
    open.write = 1;
    file = mm_native_file_open_utf8(path, &open);
    if (!file || mm_movie_rekey_portable_chunks(content, portable.occupied, portable.loaded, words[0], words[1],
                                                numbers, write_rekey, file) != MM_CHUNK_OK)
        goto done;
    error = "Cannot locate packaged storyboard background.";
    for (i = 0; i < export->boards->count; ++i)
    {
        if (mm_chunk_find(&access, MM_BACKGROUND, links[i].background, &position) != MM_CHUNK_OK)
            goto done;
        links[i].background = numbers[position];
    }
    error = NULL;
done:
    if (!mm_native_file_close_checked(file) && !error)
        error = "Cannot assign storyboard package chunk numbers.";
    free(numbers);
    mm_chunk_index_close(content);
    while (portable.loaded)
        mm_chunk_index_close(portable.indexes[--portable.loaded]);
    free(portable.occupied);
    free(portable.indexes);
    return error;
}

static const char *collect_backgrounds(const MarcusStoryboardExport *export, MMPrivateArchive *contents,
                                        BackgroundLink *links)
{
    const MarcusStoredBoard *rows = marcus_board_store_data(export->boards);
    const MarcusArchiveDrafts *drafts = export->drafts;
    MMU32 i;
    for (i = 0; i < export->boards->count; ++i)
    {
        const MarcusStoredBoard *board = rows + i;
        MMPrivateArchive *source = marcus_archive_open_draft(drafts, marcus_stored_board_file(board));
        int copied;
        if (!source)
            return "Cannot open storyboard export staging file.";
        copied = mm_private_archive_copy(source, contents, MM_BACKGROUND, board->background, 0, &links[i].background);
        mm_private_archive_close(source);
        if (!copied)
            return "Cannot package storyboard background.";
        links[i].scene = board->scene;
    }
    return mm_private_archive_save(contents, MM_MOVIE_CREATOR) ? NULL : "Cannot finish portable storyboard content.";
}

static const char *retarget_movie(MMPrivateArchive *inner, const BackgroundLink *links, MMU32 count)
{
    const MMMovieArchiveEditor editor = mm_private_archive_editor(inner);
    MMU32 i;
    for (i = 0; i < count; ++i)
        if (!mm_movie_archive_retarget_background(&editor, links[i].scene, MM_PORTABLE_SOURCE_ID, links[i].background))
            return "Cannot write storyboard background references.";
    switch (mm_movie_archive_require_portable_source(&editor))
    {
    case MM_PORTABLE_SOURCE_MISSING_ROOT: return "Missing movie root.";
    case MM_PORTABLE_SOURCE_READ_FAILED: return "Cannot read movie sources.";
    case MM_PORTABLE_SOURCE_CONFLICT: return "Source ID 6 is already used by a different library.";
    case MM_PORTABLE_SOURCE_INVALID: return "Invalid movie sources.";
    case MM_PORTABLE_SOURCE_OK: break;
    default: return "Cannot write movie sources.";
    }
    return mm_private_archive_save(inner, MM_MOVIE_CREATOR) ? NULL : "Cannot finish portable storyboard movie.";
}

const char *marcus_storyboard_export(const MarcusStoryboardExport *export, MarcusStoryboardExportResult *result)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    const char *error = "Cannot reserve storyboard export staging.";
    MMVmmResult status;
    MMVmmWork *work = mm_vmm_work_create(NULL, "marcus-export-", &status);
    MMPrivateArchive *inner = NULL, *temporary = NULL;
    BackgroundLink *links = NULL;
    MMVmmRetainedDependency replacement = {0};
    MMVmmSource *source = NULL;
    const char *content, *thumbnails, *archive;
    char name[MM_VXP_STORYBOARD_NAME_CAPACITY];
    MMU32 words[2];
    MMVxpResult zip;
    memset(result, 0, sizeof(*result));
    if (!work)
        goto done;
    content = mm_vmm_work_reserve_file(work, "backgrounds.3cn", &status);
    thumbnails = mm_vmm_work_reserve_file(work, "backgrounds.3th", &status);
    archive = mm_vmm_work_reserve_file(work, "backgrounds.vxp", &status);
    if (!content || !thumbnails || !archive)
        goto done;
    error = "Cannot open storyboard export staging file.";
    inner = mm_native_private_archive_open_utf8(export->inner_movie, MM_PRIVATE_ARCHIVE_EDIT, &profile);
    if (!inner)
        goto done;
    temporary = mm_native_private_archive_open_utf8(content, MM_PRIVATE_ARCHIVE_CREATE, &profile);
    if (!temporary)
        goto done;
    error = "Cannot allocate storyboard background links.";
    if ((size_t)export->boards->count > (size_t)-1 / sizeof(*links))
        goto done;
    links = malloc((size_t)export->boards->count * sizeof(*links));
    if (export->boards->count && !links)
        goto done;
    error = collect_backgrounds(export, temporary, links);
    mm_private_archive_close(temporary);
    temporary = NULL;
    if (error)
        goto done;
    error = rekey_backgrounds(export, content, links, result);
    if (!error)
        error = retarget_movie(inner, links, export->boards->count);
    if (error)
        goto done;
    mm_private_archive_close(inner);
    inner = NULL;
    error = "Cannot open storyboard export staging file.";
    temporary = mm_native_private_archive_open_utf8(thumbnails, MM_PRIVATE_ARCHIVE_CREATE, &profile);
    if (!temporary)
        goto done;
    error = "Cannot write storyboard thumbnail archive.";
    if (!mm_private_archive_save(temporary, MM_MOVIE_CREATOR))
        goto done;
    mm_private_archive_close(temporary);
    temporary = NULL;
    error = "Cannot create a storyboard package identifier.";
    result->entropy = mm_native_entropy_words(words, &result->entropy_error);
    if (result->entropy != MM_NATIVE_ENTROPY_OK)
        goto done;
    zip = mm_vxp_zip_write_storyboard(archive, content, thumbnails, words[0], words[1], name);
    if (zip != MM_VXP_OK)
    {
        error = mm_vxp_error(zip);
        goto done;
    }
    error = "Cannot open v3dmm input";
    if (mm_vmm_source_open(archive, &source) != MM_VMM_OK)
        goto done;
    replacement.name = name;
    replacement.name_length = strlen(name);
    replacement.archive = source;
    replacement.archive_length = mm_vmm_source_length(source);
    result->written = mm_vmm_write_movie_candidate(export->inner_movie, export->candidate, export->destination,
                                                   export->dependencies, &replacement, export->write_checks);
    error = NULL;
done:
    mm_vmm_source_close(source);
    mm_private_archive_close(temporary);
    mm_private_archive_close(inner);
    free(links);
    mm_vmm_work_close(work);
    return error;
}
