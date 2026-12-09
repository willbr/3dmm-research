/* Source discovery converted from engine tagman.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/source_discovery.h"
#include "mm/filename_frame.h"

typedef struct SourceDirectories
{
    unsigned short long_buffer[257], short_buffer[257];
    MMStringValue long_name, short_name;
} SourceDirectories;

static int directory_names(MMSourceNames *names, MMI32 sid, SourceDirectories *directories)
{
    const void *text;
    MMU32 count;
    MMSourceNameParts parts;
    if (!mm_source_names_merged(names, sid, &text, &count))
        return 0;
    parts = mm_source_name_split(text, count, names->unit);
    directories->long_name.buffer = directories->long_buffer;
    directories->long_name.unit = names->unit;
    directories->long_name.context = NULL;
    directories->long_name.check_copy = NULL;
    directories->short_name = directories->long_name;
    directories->short_name.buffer = directories->short_buffer;
    mm_string_value_set(&directories->long_name, text, parts.long_count);
    mm_string_value_set(&directories->short_name, (const unsigned char *)text + parts.short_offset * names->unit,
                        parts.short_count);
    return 1;
}

static int media_probe(const MMSourceDiscovery *s, const MMFilenameValue *path, const MMStringValue *leaf,
                       const MMFilenameValue *scratch)
{
    const MMFilenamePathHost *host = &s->filesystem->path;
    int found;
    if (s->media_errors)
        s->media_errors(s->context, 1);
    found = leaf ? mm_filename_down(path, host, leaf, MM_FILENAME_MOVE_TO_DIR, scratch) :
                   mm_filename_exists(path, host) == MM_FILENAME_YES;
    if (s->media_errors)
        s->media_errors(s->context, 0);
    return found;
}

int mm_source_discover_local(MMSourceNames *names, MMI32 sid, const MMFilenameValue *root,
                             const MMFilenameValue *output, const MMSourceDiscovery *s, int *exists)
{
    MMSourcePath candidate_buffer, scratch_buffer;
    SourceDirectories directories;
    MMFilenameValue candidate = mm_source_path_view(&candidate_buffer, output->path.unit);
    MMFilenameValue scratch = mm_source_path_view(&scratch_buffer, output->path.unit);
    const MMFilenamePathHost *host = &s->filesystem->path;
    int access = s->access(s->context, sid, output);
    *exists = 0;
    if (access != MM_SOURCE_LEGACY)
    {
        *exists = access == MM_SOURCE_AVAILABLE;
        return 1;
    }
    if (!directory_names(names, sid, &directories))
        return 0;
    mm_filename_owned_init(&scratch, NULL);
    mm_filename_owned_copy(&candidate, root, 0, NULL);
    if (!mm_filename_down(&candidate, host, &directories.long_name, MM_FILENAME_MOVE_TO_DIR, &scratch) &&
        !mm_filename_down(&candidate, host, &directories.short_name, MM_FILENAME_MOVE_TO_DIR, &scratch))
        return 1;
    mm_filename_owned_copy(output, &candidate, 1, NULL);
    *exists = 1;
    return 1;
}
int mm_source_discover_media(MMSourceNames *names, MMI32 sid, const MMFilenameValue *output,
                             const MMSourceDiscovery *s, int *changed)
{
    MMSourcePath candidate_buffer, scratch_buffer;
    SourceDirectories directories;
    MMFilenameValue candidate = mm_source_path_view(&candidate_buffer, output->path.unit);
    MMFilenameValue scratch = mm_source_path_view(&scratch_buffer, output->path.unit);
    MMFilenameScan drives;
    const MMFilenameEnumHost *filesystem = s->filesystem;
    int access;
    mm_filename_owned_copy(&candidate, output, 0, NULL);
    access = s->access(s->context, sid, &candidate);
    if (access != MM_SOURCE_LEGACY)
    {
        *changed = access == MM_SOURCE_AVAILABLE;
        if (*changed)
            mm_filename_owned_copy(output, &candidate, 1, NULL);
        return *changed;
    }
    *changed = 0;
    if (candidate.state->type != MM_FILENAME_NIL)
        return media_probe(s, &candidate, NULL, NULL);
    if (!directory_names(names, sid, &directories) || !mm_filename_scan_init(&drives, output->path.unit))
        return 0;
    if (!mm_filename_scan_begin(&drives, filesystem, NULL, MM_FILENAME_DIRECTORY))
    {
        mm_filename_scan_close(&drives, filesystem);
        return 0;
    }
    mm_filename_owned_init(&scratch, NULL);
    while (mm_filename_scan_next(&drives, filesystem, &candidate))
    {
        if (mm_filename_volume(&candidate, &filesystem->path) & s->floppy_mask)
            continue;
        if (!media_probe(s, &candidate, &directories.short_name, &scratch) &&
            !media_probe(s, &candidate, &directories.long_name, &scratch))
            continue;
        *changed = 1;
        mm_filename_owned_copy(output, &candidate, 1, NULL);
        break;
    }
    mm_filename_scan_close(&drives, filesystem);
    return *changed;
}

typedef struct SourcePrompt
{
    void *context;
    MMI32 sid;
    const struct MMTag *asset;
    int (*access)(void *, MMI32);
    int (*prompt)(void *, const MMMissingSourceRequest *);
} SourcePrompt;

static int prompt_source(void *context, const void *title, MMU32 title_count, const void *folder, MMU32 folder_count,
                         const MMFilenameValue *root)
{
    SourcePrompt *source = (SourcePrompt *)context;
    MMMissingSourceRequest request;
    request.sid = source->sid;
    request.title = title;
    request.folder = folder;
    request.title_count = title_count;
    request.folder_count = folder_count;
    request.content_root = root;
    request.asset = source->asset;
    request.disabled = source->access(source->context, request.sid) == MM_SOURCE_DISABLED;
    return source->prompt(source->context, &request) ? MM_SOURCE_PROMPT_RETRY : MM_SOURCE_PROMPT_CANCEL;
}

int mm_source_prompt(MMSourceNames *names, MMI32 sid, const MMFilenameValue *content_root, const struct MMTag *asset,
                     int (*access)(void *, MMI32), int (*prompt)(void *, const MMMissingSourceRequest *), void *context)
{
    SourcePrompt source;
    source.context = context;
    source.sid = sid;
    source.asset = asset;
    source.access = access;
    source.prompt = prompt;
    return mm_source_names_resolve(names, sid, content_root, prompt_source, &source);
}
