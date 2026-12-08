/* Licensed under the MIT License. */
#include "mm/movie_package.h"
#include <stdlib.h>

typedef struct PackageSelection
{
    void *native;
    size_t count, references;
} PackageSelection;

struct MMMoviePackageState
{
    MMVfs *vfs;
    MMMoviePackageHost host;
    PackageSelection *active;
    MMWide revision;
    size_t references;
};

struct MMMoviePackageDocument
{
    MMMoviePackageState *state;
    void *native;
    PackageSelection *selection, *previous;
    MMVfsPortableMounts *previous_mounts;
    MMWide activated;
    int bundled, changed, explicit_selection;
};

static PackageSelection *selection_create(void *native, size_t count)
{
    PackageSelection *selection = malloc(sizeof(*selection));
    if (selection)
    {
        selection->native = native;
        selection->count = count;
        selection->references = 1;
    }
    return selection;
}

static void selection_release(MMMoviePackageState *state, PackageSelection *selection)
{
    if (selection && !--selection->references)
    {
        state->host.release_selection(selection->native);
        free(selection);
    }
}

static PackageSelection *publish(MMMoviePackageState *state, PackageSelection *selection)
{
    const MMWide one = {1, 0};
    PackageSelection *previous = state->active;
    state->active = selection;
    state->revision = mm_wide_add(state->revision, one);
    return previous;
}

static void discard_previous(MMMoviePackageDocument *document)
{
    mm_vfs_discard_portable(document->previous_mounts);
    document->previous_mounts = NULL;
    selection_release(document->state, document->previous);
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
        selection_release(state, publish(state, document->previous));
        document->previous = NULL;
        state->host.invalidate();
    }
    discard_previous(document);
    selection_release(state, document->selection);
    state->host.release_document(document->native);
    free(document);
    mm_movie_package_state_close(state);
}

static int bundled(void *opaque)
{
    const MMMoviePackageDocument *document = opaque;
    return document->bundled || (document->explicit_selection && document->selection->count);
}

static int package(void *opaque, void *working, void *destination)
{
    MMMoviePackageDocument *document = opaque;
    if (!document->state->host.save(document->native, document->selection->native, working, destination))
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

const MMMovieContainerServices *mm_movie_package_container_services(void)
{
    return &services;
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
        selection_release(state, state->active);
        free(state);
    }
}

MMMoviePackageResult mm_movie_package_defaults(MMMoviePackageState *state, void *selection, size_t count, void *context)
{
    PackageSelection *next = selection_create(selection, count);
    if (!next)
        return MM_MOVIE_PACKAGE_MEMORY;
    if (!state->host.mount(context, selection, NULL))
    {
        free(next);
        return MM_MOVIE_PACKAGE_MOUNT_FAILED;
    }
    selection_release(state, publish(state, next));
    state->host.invalidate();
    return MM_MOVIE_PACKAGE_CHANGED;
}

size_t mm_movie_package_active_count(const MMMoviePackageState *state)
{
    return state && state->active ? state->active->count : 0;
}

MMMoviePackageResult mm_movie_package_open(MMMoviePackageState *state, void *native, int is_bundled,
                                           void *selection, size_t count, void *context, MMMovieContainer *out)
{
    MMMoviePackageDocument *document = calloc(1, sizeof(*document));
    if (!document)
        return MM_MOVIE_PACKAGE_MEMORY;
    document->selection = selection_create(selection, count);
    if (!document->selection)
    {
        free(document);
        return MM_MOVIE_PACKAGE_MEMORY;
    }
    document->state = state;
    document->native = native;
    document->bundled = is_bundled;
    if (!state->active || !state->host.same_selection(state->active->native, selection))
    {
        if (!state->host.mount(context, selection, &document->previous_mounts))
        {
            free(document->selection);
            free(document);
            return MM_MOVIE_PACKAGE_MOUNT_FAILED;
        }
        ++document->selection->references;
        document->previous = publish(state, document->selection);
        document->activated = state->revision;
        document->changed = 1;
        state->host.invalidate();
    }
    ++state->references;
    out->document = document;
    out->services = &services;
    return document->changed ? MM_MOVIE_PACKAGE_CHANGED : MM_MOVIE_PACKAGE_UNCHANGED;
}

MMMoviePackageResult mm_movie_package_apply(MMMoviePackageDocument *document, void *selection, size_t count, void *context)
{
    MMMoviePackageState *state = document->state;
    PackageSelection *next;
    if (state->host.same_selection(document->selection->native, selection))
        return MM_MOVIE_PACKAGE_UNCHANGED;
    next = selection_create(selection, count);
    if (!next)
        return MM_MOVIE_PACKAGE_MEMORY;
    if (!state->host.mount(context, selection, NULL))
    {
        free(next);
        return MM_MOVIE_PACKAGE_MOUNT_FAILED;
    }
    ++next->references;
    selection_release(state, publish(state, next));
    discard_previous(document);
    selection_release(state, document->selection);
    document->selection = next;
    document->changed = document->explicit_selection = 1;
    state->host.invalidate();
    return MM_MOVIE_PACKAGE_CHANGED;
}

const void *mm_movie_package_selection(const MMMoviePackageDocument *document)
{
    return document->selection->native;
}
