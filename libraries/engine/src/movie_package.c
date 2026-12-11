/* Licensed under the MIT License. */
#include "mm/movie_package.h"
#include "mm/vxp_package.h"
#include <stdlib.h>
#include <string.h>

struct MMMoviePackageSelection
{
    MMCollectionStorage storage;
    MMU32 count;
    size_t references;
    void (*release_installation)(void *);
};

struct MMMoviePackageState
{
    MMVfs *vfs;
    MMMoviePackageHost host;
    MMMoviePackageSelection *active;
    MMWide revision;
    size_t references;
};

typedef struct MMMoviePackageDocument
{
    MMMoviePackageState *state;
    MMMovieWorkingArchive archive;
    MMMoviePackageSelection *selection, *previous;
    MMVmmDependencyList *libraries;
    MMVfsPortableMounts *previous_mounts;
    MMWide activated;
    int bundled, changed, explicit_selection;
} MMMoviePackageDocument;

MMMoviePackageSelection *mm_movie_package_selection_create(void (*release_installation)(void *))
{
    MMMoviePackageSelection *selection = calloc(1, sizeof(*selection));
    if (!selection)
        return NULL;
    if (mm_storage_init(&selection->storage, NULL) != MM_STORAGE_OK)
    {
        free(selection);
        return NULL;
    }
    selection->references = 1;
    selection->release_installation = release_installation;
    return selection;
}

size_t mm_movie_package_selection_count(const MMMoviePackageSelection *selection)
{
    return selection ? selection->count : 0;
}

const MMMoviePackageEntry *mm_movie_package_selection_at(const MMMoviePackageSelection *selection, size_t slot)
{
    const MMMoviePackageEntry *rows = (const MMMoviePackageEntry *)selection->storage.buffers[0].data;
    return slot < selection->count ? rows + slot : NULL;
}

int mm_movie_package_selection_append(MMMoviePackageSelection *selection, const MMMoviePackageEntry *entry)
{
    MMMoviePackageEntry row = *entry;
    MMArray records = {0};
    size_t id_length, name_length;
    char *strings;
    if (!row.id || !row.name || !row.installation || !selection->release_installation)
        return 0;
    id_length = strlen(row.id) + 1;
    name_length = strlen(row.name) + 1;
    if (name_length > (size_t)-1 - id_length)
        return 0;
    strings = malloc(id_length + name_length);
    if (!strings)
        return 0;
    memcpy(strings, row.id, id_length);
    memcpy(strings + id_length, row.name, name_length);
    row.id = strings;
    row.name = strings + id_length;
    records.storage = &selection->storage;
    records.width = sizeof(row);
    records.count = selection->count;
    records.free_count = -1;
    if (mm_array_add(&records, &row, NULL) != MM_STORAGE_OK)
    {
        free(strings);
        return 0;
    }
    selection->count = records.count;
    return 1;
}

void mm_movie_package_selection_close(MMMoviePackageSelection *selection)
{
    if (selection && !--selection->references)
    {
        while (selection->count)
        {
            const MMMoviePackageEntry *entry = mm_movie_package_selection_at(selection, selection->count - 1);
            --selection->count;
            selection->release_installation(entry->installation);
            free((void *)entry->id);
        }
        mm_storage_dispose(&selection->storage);
        free(selection);
    }
}

typedef struct SelectedMounts
{
    const MMMoviePackageSelection *selection;
    MMMoviePackageReadMembers *read;
    void *context;
} SelectedMounts;

static int read_selected_mounts(void *context, MMVfsVisit *visit, void *receiver)
{
    const SelectedMounts *mounts = context;
    size_t slot;
    for (slot = 0; slot < mounts->selection->count; ++slot)
    {
        const MMMoviePackageEntry *entry = mm_movie_package_selection_at(mounts->selection, slot);
        const int status = mounts->read(mounts->context, entry, visit, receiver);
        if (status != MM_VFS_OK)
            return status;
    }
    return MM_VFS_OK;
}

int mm_movie_package_mount(MMVfs *vfs, const MMMoviePackageSelection *selection, const MMMoviePackageFiles *files,
                           void *context, MMVfsPortableMounts **previous)
{
    SelectedMounts mounts;
    MMVfsPortableCheck check;
    if (!selection || !files || !files->read)
        return MM_VFS_NAME;
    mounts.selection = selection;
    mounts.read = files->read;
    mounts.context = context;
    check.context = context;
    check.file_size = files->file_size;
    check.budget.high = MM_VXP_DEFAULT_EXPANDED_HIGH;
    check.budget.low = 0;
    check.archives_first = files->archives_first;
    return mm_vfs_stage_portable_from(vfs, read_selected_mounts, &mounts, &check, previous);
}

static int activate(MMVfs *vfs, const MMMoviePackageSelection *selection, const MMMoviePackageFiles *files,
                    void *context, MMVfsPortableMounts **previous, int *mount_error)
{
    const int status = mm_movie_package_mount(vfs, selection, files, context, previous);
    if (status != MM_VFS_OK && mount_error)
        *mount_error = status;
    return status == MM_VFS_OK;
}

MMMoviePackageResult mm_movie_package_select_defaults(const MMMoviePackageCatalog *catalog, MMMoviePackageSelection **out)
{
    MMMoviePackageSelection *selection = mm_movie_package_selection_create(catalog->release_installation);
    MMMoviePackageResult result = MM_MOVIE_PACKAGE_CHANGED;
    const size_t count = mm_vmm_package_catalog_count(catalog->entries);
    size_t slot;
    if (!selection)
        return MM_MOVIE_PACKAGE_MEMORY;
    for (slot = 0; slot < count; ++slot)
    {
        MMMoviePackageEntry row = {0};
        const MMVmmCatalogEntry *entry = mm_vmm_package_catalog_at(catalog->entries, slot);
        if (!entry)
        {
            result = MM_MOVIE_PACKAGE_RESOLVE_FAILED;
            break;
        }
        if (!entry->enabled)
            continue;
        if (catalog->resolve(catalog->context, entry->id, &row) <= 0)
        {
            result = MM_MOVIE_PACKAGE_RESOLVE_FAILED;
            break;
        }
        if (!mm_movie_package_selection_append(selection, &row))
        {
            catalog->release_installation(row.installation);
            result = MM_MOVIE_PACKAGE_MEMORY;
            break;
        }
    }
    if (result == MM_MOVIE_PACKAGE_CHANGED)
        *out = selection;
    else
        mm_movie_package_selection_close(selection);
    return result;
}

static int same_selection(const MMMoviePackageSelection *a, const MMMoviePackageSelection *b)
{
    size_t i;
    if (!a || a->count != b->count)
        return 0;
    for (i = 0; i < a->count; ++i)
        if (strcmp(mm_movie_package_selection_at(a, i)->id, mm_movie_package_selection_at(b, i)->id))
            return 0;
    return 1;
}

static MMMoviePackageSelection *publish(MMMoviePackageState *state, MMMoviePackageSelection *selection)
{
    const MMWide one = {1, 0};
    MMMoviePackageSelection *previous = state->active;
    state->active = selection;
    state->revision = mm_wide_add(state->revision, one);
    return previous;
}

static void discard_previous(MMMoviePackageDocument *document)
{
    mm_vfs_discard_portable(document->previous_mounts);
    document->previous_mounts = NULL;
    mm_movie_package_selection_close(document->previous);
    document->previous = NULL;
}

static void release_document(void *opaque)
{
    MMMoviePackageDocument *document = opaque;
    MMMoviePackageState *state = document->state;
    if (document->previous_mounts && !mm_wide_compare(state->revision, document->activated))
    {
        mm_vfs_restore_portable(state->vfs, document->previous_mounts);
        document->previous_mounts = NULL;
        mm_movie_package_selection_close(publish(state, document->previous));
        document->previous = NULL;
        state->host.invalidate();
    }
    discard_previous(document);
    mm_movie_package_selection_close(document->selection);
    mm_vmm_dependency_list_close(document->libraries);
    mm_movie_working_archive_close(&document->archive);
    free(document);
    mm_movie_package_state_close(state);
}

static int bundled(void *opaque)
{
    const MMMoviePackageDocument *document = opaque;
    return document->bundled || (document->explicit_selection && document->selection->count);
}

typedef struct PackageWriting
{
    const MMMoviePackageSaveFiles *files;
    MMVmmResult archive;
} PackageWriting;

static int retain_save_archive(void *context, const MMMoviePackageEntry *entry, MMVmmDependencyList *dependencies)
{
    PackageWriting *writing = context;
    const MMMoviePackageSaveFiles *files = writing->files;
    const char *path = files->archive_path(files->context, entry);
    writing->archive = path ? files->retain_archive(dependencies, entry->name, path) : MM_VMM_MOVIE_OPEN;
    return writing->archive == MM_VMM_OK;
}

static int write_package(void *context, const MMMoviePackageSaveFiles *files, MMMoviePackageSaveResult *result)
{
    const MMMoviePackageDocument *document = context;
    MMVmmDependencyList *dependencies = mm_vmm_dependency_list_create(files->release_archive);
    PackageWriting writing;
    memset(result, 0, sizeof(*result));
    if (!dependencies)
    {
        result->plan = MM_VMM_DEPENDENCIES_MEMORY;
        return 0;
    }
    writing.files = files;
    writing.archive = MM_VMM_OK;
    result->plan = mm_movie_package_save_dependencies(document->selection, document->libraries, retain_save_archive,
                                                       &writing, dependencies);
    result->archive = writing.archive;
    if (result->plan == MM_VMM_DEPENDENCIES_OK)
        result->publish = files->publish(files->movie, files->destination, dependencies, NULL, files->hooks,
                                         &result->write);
    mm_vmm_dependency_list_close(dependencies);
    return result->plan == MM_VMM_DEPENDENCIES_OK && result->publish == MM_MOVIE_PUBLISH_OK && result->write == MM_VMM_OK;
}

static int package(void *opaque, void *working, void *destination)
{
    MMMoviePackageDocument *document = opaque;
    if (!document->state->host.with_save_files(working, destination, write_package, document))
        return 0;
    document->bundled = 1;
    return 1;
}

static int commit(void *opaque)
{
    MMMoviePackageDocument *document = opaque;
    discard_previous(document);
    return document->changed;
}

static const MMMovieContainerServices services = {release_document, bundled, package, commit};

static MMMoviePackageDocument *package_document(const MMMovieSaveState *save)
{
    return save && save->container.services == &services ? save->container.document : NULL;
}

MMMoviePackageState *mm_movie_package_state_create(MMVfs *vfs, const MMMoviePackageHost *host)
{
    MMMoviePackageState *state = calloc(1, sizeof(*state));
    if (state)
    {
        state->vfs = vfs;
        state->host = *host;
        state->references = 1;
    }
    return state;
}

void mm_movie_package_state_close(MMMoviePackageState *state)
{
    if (state && !--state->references)
    {
        mm_movie_package_selection_close(state->active);
        free(state);
    }
}

MMMoviePackageResult mm_movie_package_defaults(MMMoviePackageState *state, MMMoviePackageSelection *selection,
                                               void *context, int *mount_error)
{
    if (!activate(state->vfs, selection, &state->host.files, context, NULL, mount_error))
        return MM_MOVIE_PACKAGE_MOUNT_FAILED;
    mm_movie_package_selection_close(publish(state, selection));
    state->host.invalidate();
    return MM_MOVIE_PACKAGE_CHANGED;
}

size_t mm_movie_package_active_count(const MMMoviePackageState *state)
{
    return state ? mm_movie_package_selection_count(state->active) : 0;
}

MMMoviePackageResult mm_movie_package_open(MMMoviePackageState *state, MMMovieWorkingArchive *archive, int is_bundled,
    MMMoviePackageSelection **selection, MMVmmDependencyList **libraries, void *context, MMMovieContainer *out,
    int *mount_error)
{
    MMMoviePackageDocument *document;
    if (!selection || !*selection)
        return MM_MOVIE_PACKAGE_NO_DOCUMENT;
    document = calloc(1, sizeof(*document));
    if (!document)
        return MM_MOVIE_PACKAGE_MEMORY;
    document->selection = *selection;
    document->libraries = libraries ? *libraries : NULL;
    document->state = state;
    document->bundled = is_bundled;
    if (!same_selection(state->active, document->selection))
    {
        if (!activate(state->vfs, document->selection, &state->host.files, context, &document->previous_mounts,
                      mount_error))
        {
            free(document);
            return MM_MOVIE_PACKAGE_MOUNT_FAILED;
        }
        ++document->selection->references;
        document->previous = publish(state, document->selection);
        document->activated = state->revision;
        document->changed = 1;
        state->host.invalidate();
    }
    mm_movie_working_archive_take(&document->archive, archive);
    *selection = NULL;
    if (libraries)
        *libraries = NULL;
    ++state->references;
    out->document = document;
    out->services = &services;
    return document->changed ? MM_MOVIE_PACKAGE_CHANGED : MM_MOVIE_PACKAGE_UNCHANGED;
}

static MMMoviePackageResult resolve_selection(const MMMoviePackageCatalog *catalog, MMMoviePackageSelection *selection,
                                             const char *const *ids, size_t count)
{
    size_t i, j;
    for (i = 0; i < count; ++i)
    {
        MMMoviePackageEntry row = {0};
        int found;
        for (j = 0; j < i; ++j)
            if (!strcmp(ids[j], ids[i]))
                return MM_MOVIE_PACKAGE_INVALID_ID;
        found = catalog->resolve(catalog->context, ids[i], &row);
        if (found <= 0)
            return found ? MM_MOVIE_PACKAGE_RESOLVE_FAILED : MM_MOVIE_PACKAGE_INVALID_ID;
        if (!mm_movie_package_selection_append(selection, &row))
        {
            catalog->release_installation(row.installation);
            return MM_MOVIE_PACKAGE_MEMORY;
        }
    }
    return MM_MOVIE_PACKAGE_CHANGED;
}

static MMMoviePackageResult apply_selection(MMMoviePackageDocument *document, MMMoviePackageSelection *selection,
                                           void *context, int *mount_error)
{
    MMMoviePackageState *state = document->state;
    if (same_selection(document->selection, selection))
        return MM_MOVIE_PACKAGE_UNCHANGED;
    if (!activate(state->vfs, selection, &state->host.files, context, NULL, mount_error))
        return MM_MOVIE_PACKAGE_MOUNT_FAILED;
    ++selection->references;
    mm_movie_package_selection_close(publish(state, selection));
    discard_previous(document);
    mm_movie_package_selection_close(document->selection);
    document->selection = selection;
    document->changed = document->explicit_selection = 1;
    state->host.invalidate();
    return MM_MOVIE_PACKAGE_CHANGED;
}

MMMoviePackageResult mm_movie_package_apply(MMMovieSaveState *save, const MMMoviePackageCatalog *catalog,
    const char *const *ids, size_t count, void *mount_context, int *mount_error)
{
    MMMoviePackageDocument *document = package_document(save);
    const MMMoviePackageHost *host;
    MMMoviePackageSelection *selection;
    MMMoviePackageResult result;
    if (!document)
        return MM_MOVIE_PACKAGE_NO_DOCUMENT;
    host = &document->state->host;
    selection = mm_movie_package_selection_create(catalog->release_installation);
    if (!selection)
        return MM_MOVIE_PACKAGE_MEMORY;
    result = resolve_selection(catalog, selection, ids, count);
    if (result == MM_MOVIE_PACKAGE_CHANGED)
        result = apply_selection(document, selection, mount_context, mount_error);
    if (result == MM_MOVIE_PACKAGE_CHANGED)
    {
        mm_movie_save_mark_edit(save, 1);
        if (host->refresh_browser)
            host->refresh_browser();
    }
    else
        mm_movie_package_selection_close(selection);
    return result;
}

const MMMoviePackageSelection *mm_movie_package_selection(const MMMovieSaveState *save)
{
    const MMMoviePackageDocument *document = package_document(save);
    return document ? document->selection : NULL;
}

MMVmmDependencyResult mm_movie_package_mount_defaults(MMVfs *vfs, const MMMoviePackageSelection *selection,
    MMVmmDependencyList *dependencies, const MMMoviePackageFiles *files, MMMoviePackageRetainArchive *retain,
    void *context, int *mount_error)
{
    const size_t before = mm_vmm_dependency_list_count(dependencies);
    size_t slot;
    for (slot = 0; slot < selection->count; ++slot)
        if (!retain(context, mm_movie_package_selection_at(selection, slot), dependencies))
            break;
    if (slot == selection->count && activate(vfs, selection, files, context, NULL, mount_error))
        return MM_VMM_DEPENDENCIES_OK;
    mm_vmm_dependency_list_truncate(dependencies, before);
    return MM_VMM_DEPENDENCY_IO;
}

MMVmmDependencyResult mm_movie_package_save_dependencies(const MMMoviePackageSelection *selection,
    const MMVmmDependencyList *libraries, MMMoviePackageRetainArchive *retain, void *context,
    MMVmmDependencyList *dependencies)
{
    MMVmmEntry *entries;
    size_t *slots, count, i, selected;
    const size_t before = mm_vmm_dependency_list_count(dependencies);
    const size_t library_count = libraries ? mm_vmm_dependency_list_count(libraries) : 0;
    MMVmmDependencyResult result;
    if (libraries == dependencies)
        return MM_VMM_DEPENDENCY_IO;
    if (library_count > (size_t)-1 - selection->count)
        return MM_VMM_DEPENDENCIES_MEMORY;
    count = library_count + selection->count;
    if (count > (size_t)-1 / sizeof(*entries) || count >= (size_t)-1 / sizeof(*slots))
        return MM_VMM_DEPENDENCIES_MEMORY;
    entries = calloc(count ? count : 1, sizeof(*entries));
    slots = malloc((count + 1) * sizeof(*slots));
    if (!entries || !slots)
    {
        result = MM_VMM_DEPENDENCIES_MEMORY;
        goto done;
    }
    for (i = 0; i < library_count; ++i)
    {
        const MMVmmRetainedDependency *library = mm_vmm_dependency_list_at(libraries, i);
        if (library->archive || library->archive_length.low || library->archive_length.high)
        {
            result = MM_VMM_DEPENDENCY_IO;
            goto done;
        }
        entries[i].name = library->name;
        entries[i].name_length = library->name_length;
    }
    for (; i < count; ++i)
    {
        entries[i].name = mm_movie_package_selection_at(selection, i - library_count)->name;
        entries[i].name_length = strlen(entries[i].name);
    }
    result = mm_vmm_save_active_dependencies(entries, count, slots, &selected);
    for (i = 0; result == MM_VMM_DEPENDENCIES_OK && i < selected; ++i)
    {
        const size_t slot = slots[i];
        if (slot == MM_VMM_SAVE_BASE)
        {
            if (!mm_vmm_dependency_list_add_library(dependencies, mm_vmm_library_name(MM_VMM_BASE_LIBRARY)))
                result = MM_VMM_DEPENDENCIES_MEMORY;
        }
        else if (slot < library_count)
        {
            if (!mm_vmm_dependency_list_add_library_counted(dependencies, entries[slot].name, entries[slot].name_length))
                result = MM_VMM_DEPENDENCIES_MEMORY;
        }
        else if (!retain(context, mm_movie_package_selection_at(selection, slot - library_count), dependencies))
            result = MM_VMM_DEPENDENCY_IO;
    }
    if (result != MM_VMM_DEPENDENCIES_OK)
        mm_vmm_dependency_list_truncate(dependencies, before);
done:
    free(slots);
    free(entries);
    return result;
}
