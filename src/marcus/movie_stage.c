/* Licensed under the MIT License. */
#include "movie_stage.h"
#include "journal_owner.h"
#include "mm/vmm_file.h"

static MMVmmResult copy_file(const char *source, const char *path)
{
    const MMWide start = {0, 0};
    MMNativeInput input = {0};
    MMNativeInputRange range;
    MMVmmReader reader;
    MMVmmResult result = MM_VMM_INVALID_RANGE;
    if (!mm_native_input_open(&input, source))
        return MM_VMM_OPEN_FAILED;
    if (mm_native_input_range(&input, start, input.length, &range))
    {
        reader.length = range.length;
        reader.context = &range;
        reader.read_at = mm_native_input_read_at;
        result = mm_vmm_copy_file(path, &reader);
    }
    mm_native_input_close(&input);
    return result;
}

MMVmmResult marcus_stage_open(int kind, const char *parent, const char *leaf, const char *source, MarcusWorkingFile *out)
{
    static const struct
    {
        const char *prefix, *leaf;
    } names[] = {
        {"marcus-edit-", "movie.3mm"},
        {"marcus-board-", "background.3cn"},
        {"marcus-timing-", "timing.bin"},
        {"marcus-preview-", "scene.bin"},
        {"marcus-movie-", "movie.3mm"},
        {"marcus-edit-", "Recording.wav"}
    };
    MarcusWorkingFile staged;
    MMVmmResult result;
    if (kind < 0 || (size_t)kind >= sizeof(names) / sizeof(names[0]))
        return MM_VMM_WORK_DIRECTORY;
    staged.work = mm_vmm_work_create(parent, names[kind].prefix, &result);
    if (!staged.work)
        return result == MM_VMM_NO_MEMORY ? result : MM_VMM_WORK_DIRECTORY;
    staged.path = mm_vmm_work_reserve_file(staged.work, leaf ? leaf : names[kind].leaf, &result);
    if (staged.path && source)
        result = copy_file(source, staged.path);
    if (result == MM_VMM_OK)
        *out = staged;
    else
        mm_vmm_work_close(staged.work);
    return result;
}

MMVmmResult marcus_stage_lease(int kind, const char *parent, const char *leaf, const char *source,
                               MarcusFileLease **out)
{
    MarcusWorkingFile staged;
    MarcusFileLease *lease;
    MMVmmResult status = marcus_stage_open(kind, parent, leaf, source, &staged);
    if (status != MM_VMM_OK)
        return status;
    lease = marcus_file_lease_take_work(staged.work, staged.path);
    if (!lease)
        return MM_VMM_NO_MEMORY;
    *out = lease;
    return MM_VMM_OK;
}

const char *marcus_event_file_stage(const MarcusEventFiles *files, const char *source, void **file)
{
    MarcusFileLease *lease;
    if (marcus_stage_lease(MARCUS_WORKING_MOVIE, files->temporary_parent, NULL, source, &lease) != MM_VMM_OK)
        return NULL;
    marcus_file_lease_release(*files->pending);
    *files->pending = lease;
    if (file)
        *file = lease;
    return marcus_file_lease_path(lease);
}
