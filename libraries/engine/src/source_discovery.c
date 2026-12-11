/* Source discovery converted from engine tagman.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/source_discovery.h"
#include "mm/filename_frame.h"
#include <string.h>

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

static int descend_aliases(const MMFilenameValue *candidate, const MMStringValue *long_name,
                          const MMStringValue *short_name, const MMFilenamePathHost *host,
                          const MMFilenameValue *scratch)
{
    return mm_filename_down(candidate, host, long_name, MM_FILENAME_MOVE_TO_DIR, scratch) ||
           mm_filename_down(candidate, host, short_name, MM_FILENAME_MOVE_TO_DIR, scratch);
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
    if (!descend_aliases(&candidate, &directories.long_name, &directories.short_name, host, &scratch))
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

static int probe_product_chunk(const MMFilenameValue *directory, const MMStringValue *name, MMI32 type,
                               const MMFilenameCaseHost *host, const MMFilenameValue *output)
{
    const void *leaf = (const unsigned char *)name->buffer + name->unit;
    mm_filename_owned_copy(output, directory, 1, NULL);
    return mm_filename_set_leaf(output, &host->path.value, leaf, mm_string_value_count(name), type) &&
           mm_filename_resolve_case(output, host);
}

int mm_source_product_chunk(const MMFilenameValue *directory, const MMStringValue *long_name,
                            const MMStringValue *short_name, MMI32 type, const MMFilenameCaseHost *host,
                            const MMFilenameValue *output)
{
    return probe_product_chunk(directory, long_name, type, host, output) ||
           (short_name && probe_product_chunk(directory, short_name, type, host, output));
}

MMSourceProductPath mm_source_discover_product(const MMFilenameValue *root, const MMStringValue *long_name,
    const MMStringValue *short_name, MMI32 type, const MMStringValue *marker, const MMFilenameCaseHost *host,
    const MMFilenameValue *directory)
{
    MMSourcePath scratch_buffer;
    MMFilenameValue scratch = mm_source_path_view(&scratch_buffer, root->path.unit);
    mm_filename_owned_init(&scratch, NULL);
    mm_filename_owned_copy(directory, root, 1, NULL);
    if (!descend_aliases(directory, long_name, short_name, &host->path, &scratch))
        return MM_SOURCE_PRODUCT_NO_DIRECTORY;
    if (mm_source_product_chunk(directory, marker ? marker : long_name, marker ? NULL : short_name,
        marker ? MM_FILENAME_NIL : type, host, &scratch))
        return MM_SOURCE_PRODUCT_FOUND;
    mm_filename_value_clear(directory, &host->path.value);
    return MM_SOURCE_PRODUCT_NO_CHUNK;
}

typedef struct SourceRootProbe
{
    const MMSourceRootSearch *search;
    const MMFilenameCaseHost *host;
    MMStringValue kids, short_kids, marker;
    unsigned short kids_buffer[257], short_kids_buffer[257], marker_buffer[257];
} SourceRootProbe;

static MMStringValue root_text(unsigned short *buffer, unsigned unit, const char *ascii)
{
    MMStringValue value = {NULL, 0, NULL, NULL};
    unsigned short wide[257];
    size_t i, count = strlen(ascii);
    const void *text = ascii;
    if (unit == 2)
    {
        for (i = 0; i < count; ++i)
            wide[i] = (unsigned char)ascii[i];
        text = wide;
    }
    value.buffer = buffer;
    value.unit = unit;
    mm_string_value_set(&value, text, (MMI32)count);
    return value;
}

static int complete_root(const SourceRootProbe *probe, const MMFilenameValue *root)
{
    MMSourcePath directory_buffer;
    MMFilenameValue directory = mm_source_path_view(&directory_buffer, root->path.unit);
    mm_filename_owned_init(&directory, NULL);
    return mm_source_discover_product(root, probe->search->product_title, probe->search->product_folder,
        MM_FILENAME_NIL, &probe->marker, probe->host, &directory) == MM_SOURCE_PRODUCT_FOUND;
}

static int discover_loose_root(const SourceRootProbe *probe, const MMFilenameValue *output)
{
    MMSourcePath candidate_buffer, installed_buffer, scratch_buffer;
    const MMFilenamePathHost *host = &probe->host->path;
    MMFilenameValue candidate = mm_source_path_view(&candidate_buffer, output->path.unit);
    MMFilenameValue installed = mm_source_path_view(&installed_buffer, output->path.unit);
    MMFilenameValue scratch = mm_source_path_view(&scratch_buffer, output->path.unit);
    int source, parent;
    mm_filename_owned_init(&scratch, NULL);
    for (source = 0; source < 2; ++source)
    {
        mm_filename_owned_copy(&candidate, source ? probe->search->executable : probe->search->current, 0, NULL);
        if (source && !mm_filename_set_leaf(&candidate, &host->value, NULL, 0, MM_FILENAME_DIRECTORY))
            continue;
        for (parent = 0; parent < 3; ++parent)
        {
            if (complete_root(probe, &candidate))
            {
                mm_filename_owned_copy(output, &candidate, 1, NULL);
                return 1;
            }
            mm_filename_owned_copy(&installed, &candidate, 0, NULL);
            if (mm_filename_down(&installed, host, &probe->kids, MM_FILENAME_MOVE_TO_DIR, &scratch) &&
                complete_root(probe, &installed))
            {
                mm_filename_owned_copy(output, &installed, 1, NULL);
                return 1;
            }
            if (!mm_filename_up(&candidate, host, NULL, MM_FILENAME_MOVE_TO_DIR))
                break;
        }
    }
    return 0;
}

static MMSourceRootResult discover_installed_root(const SourceRootProbe *probe, const MMFilenameValue *output)
{
    MMSourcePath parents[4], scratch_buffer;
    MMFilenameValue entries[4];
    const MMFilenamePathHost *host = &probe->host->path;
    MMFilenameValue scratch = mm_source_path_view(&scratch_buffer, output->path.unit);
    const MMFilenameValue *first = NULL;
    size_t i, count = 0;
    mm_filename_owned_init(&scratch, NULL);
    for (i = 0; i < 4; ++i)
        entries[i] = mm_source_path_view(parents + i, output->path.unit);

    mm_filename_owned_copy(entries + count, probe->search->executable, 0, NULL);
    if (mm_filename_set_leaf(entries + count, &host->value, NULL, 0, MM_FILENAME_DIRECTORY))
        ++count;
    mm_filename_owned_copy(entries + count, probe->search->current, 0, NULL);
    if (mm_filename_set_leaf(entries + count, &host->value, NULL, 0, MM_FILENAME_DIRECTORY))
        ++count;
    for (i = 0; i < 2; ++i)
        if (probe->search->installed[i])
        {
            mm_filename_owned_init(entries + count, NULL);
            if (mm_filename_build(entries + count, host, probe->search->installed[i], MM_FILENAME_DIRECTORY) &&
                mm_filename_exists(entries + count, host) == MM_FILENAME_YES)
                ++count;
        }

    for (i = 0; i < count; ++i)
    {
        const MMFilenameValue *candidate = entries + i;
        if (!descend_aliases(candidate, &probe->kids, &probe->short_kids, host, &scratch))
            continue;
        if (!first)
            first = candidate;
        if (complete_root(probe, candidate))
        {
            mm_filename_owned_copy(output, candidate, 1, NULL);
            return MM_SOURCE_ROOT_FOUND;
        }
    }
    if (!first)
        return MM_SOURCE_ROOT_NOT_FOUND;
    mm_filename_owned_copy(output, first, 1, NULL);
    return MM_SOURCE_ROOT_FOUND;
}

static MMSourceRootResult read_iso_root(const MMSourceRootMedia *media, int automatic,
                                        const MMFilenamePathHost *host, const MMFilenameValue *output,
                                        const MMStringValue *path)
{
    const int status = media->read_iso(media->context, automatic, path);
    if (status < 0 || (!status && !automatic))
        return MM_SOURCE_ROOT_ISO_FAILED;
    if (!status)
        return MM_SOURCE_ROOT_NOT_FOUND;
    return mm_filename_build(output, host, path, MM_FILENAME_DIRECTORY) ?
        MM_SOURCE_ROOT_FOUND : MM_SOURCE_ROOT_ISO_PATH_FAILED;
}

MMSourceRootResult mm_source_discover_root(const MMSourceRootSearch *search, const MMSourceRootMedia *media,
                                           const MMFilenameCaseHost *host, const MMFilenameValue *output)
{
    SourceRootProbe probe;
    probe.search = search;
    probe.host = host;
    probe.kids = root_text(probe.kids_buffer, output->path.unit, "Microsoft Kids");
    probe.short_kids = root_text(probe.short_kids_buffer, output->path.unit, "MSKIDS");
    probe.marker = root_text(probe.marker_buffer, output->path.unit, "BLDGDATA.CHK");
    if (media)
    {
        unsigned short path_buffer[257];
        MMStringValue path = {NULL, 0, NULL, NULL};
        MMSourceRootResult iso;
        int status;
        path.buffer = path_buffer;
        path.unit = output->path.unit;
        if (media->requested_iso(media->context))
            return read_iso_root(media, 0, &host->path, output, &path);
        status = media->configured_root(media->context, &path);
        if (status < 0)
            return MM_SOURCE_ROOT_CONFIG_INVALID;
        if (status > 0)
        {
            MMSourcePath candidate_buffer;
            MMFilenameValue candidate = mm_source_path_view(&candidate_buffer, output->path.unit);
            mm_filename_owned_init(&candidate, NULL);
            if (!mm_filename_build(&candidate, &host->path, &path, MM_FILENAME_DIRECTORY) ||
                !complete_root(&probe, &candidate))
                return MM_SOURCE_ROOT_CONFIG_INCOMPLETE;
            mm_filename_owned_copy(output, &candidate, 1, NULL);
            return MM_SOURCE_ROOT_FOUND;
        }
        if (discover_loose_root(&probe, output))
            return MM_SOURCE_ROOT_FOUND;
        iso = read_iso_root(media, 1, &host->path, output, &path);
        if (iso != MM_SOURCE_ROOT_NOT_FOUND)
            return iso;
    }
    return discover_installed_root(&probe, output);
}

MMSourceIsoInput mm_source_select_iso_input(int command_line, int automatic, MMSourceIsoEnvironment *environment,
                                             void *context)
{
    MMSourceIsoInput selected = {MM_SOURCE_ISO_INPUT_COMMAND_LINE, NULL};
    const char *path;
    if (command_line)
        return selected;
    path = environment(context, "THREEDMM_ISO");
    if (path && *path)
    {
        selected.kind = MM_SOURCE_ISO_INPUT_ENVIRONMENT;
        selected.environment_path = path;
    }
    else
        selected.kind = automatic ? MM_SOURCE_ISO_INPUT_DISCOVERY : MM_SOURCE_ISO_INPUT_NONE;
    return selected;
}

static int configure_iso_asset(const MMSourceIsoBootstrap *host, const char *variable, const char *relative_path)
{
    const char *configured = host->environment(host->context, variable);
    return (configured && *configured) || host->configure_asset(host->context, variable, relative_path);
}

int mm_source_bootstrap_iso(int command_line, int automatic, const MMSourceIsoBootstrap *host)
{
    void *context = host->context;
    const MMSourceIsoInput input = mm_source_select_iso_input(command_line, automatic, host->environment, context);
    const char *cache;
    int selected;
    if (input.kind == MM_SOURCE_ISO_INPUT_NONE)
        return 0;
    selected = host->select_image(context, &input);
    if (selected <= 0)
        return selected;
    cache = host->environment(context, "THREEDMM_CACHE_DIR");
    if (!(cache && *cache ? host->configured_cache(context, cache) : host->preference_cache(context, "iso-cache")))
        return -1;
    if (!host->prepare(context) || !host->read_root(context) ||
        !configure_iso_asset(host, "KAUAI_SOUNDFONT", "assets/GeneralUserGS.sf2") ||
        !configure_iso_asset(host, "KAUAI_FONT_PATH", "fonts"))
        return -1;
    return host->publish(context) ? 1 : -1;
}

static int visit_iso(void *context, const char *extension, MMSourceIsoCandidate *check, void *entry)
{
    int *matches = context;
    int regular;
    if (extension[0] != '.' || (extension[1] != 'i' && extension[1] != 'I') ||
        (extension[2] != 's' && extension[2] != 'S') || (extension[3] != 'o' && extension[3] != 'O') ||
        extension[4] != 0)
        return 1;
    regular = check(entry, *matches == 0);
    if (regular < 0)
        return 0;
    if (regular && *matches < 2)
        ++*matches;
    return 1;
}

MMSourceIsoResult mm_source_discover_iso(MMSourceIsoScan *scan, void *context)
{
    int directory;
    for (directory = MM_SOURCE_ISO_EXECUTABLE; directory <= MM_SOURCE_ISO_CURRENT; ++directory)
    {
        int matches = 0;
        if (!scan(context, (MMSourceIsoDirectory)directory, visit_iso, &matches))
            return MM_SOURCE_ISO_ERROR;
        if (matches == 1)
            return MM_SOURCE_ISO_FOUND;
        if (matches == 2)
            return MM_SOURCE_ISO_AMBIGUOUS;
    }
    return MM_SOURCE_ISO_NONE;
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
