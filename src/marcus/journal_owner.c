#include "journal_owner.h"
#include "movie_fonts.h"
#include "storyboard_store.h"
#include "mm/movie_content_resolver.h"
#include "mm/vmm_work.h"
#include <SDL3/SDL_atomic.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

struct MarcusRangeJournalOwner
{
    SDL_AtomicInt references;
    MMMovieRangeJournal journal;
};

struct MarcusPoseJournalOwner
{
    SDL_AtomicInt references;
    MMMoviePoseJournal journal;
};

struct MarcusCameraJournalOwner
{
    SDL_AtomicInt references;
    MMMovieCameraJournal journal;
};

struct MarcusSceneJournalOwner
{
    SDL_AtomicInt references;
    MarcusSceneJournal journal;
};

struct MarcusFileLease
{
    SDL_AtomicInt references;
    SDL_AtomicInt observations;
    void *payload;
    void (*release)(void *);
    MarcusMoviePaths paths;
    const struct MarcusBundledFonts *fonts;
    struct MarcusBundledFonts *owned_fonts;
    MMMovieWorkingArchive archive;
    MMMovieGeneratedSources generated;
};

struct MarcusMembershipJournalOwner
{
    SDL_AtomicInt references;
    MMMovieActorMembershipJournal journal;
};

struct MarcusTrackJournalOwner
{
    SDL_AtomicInt references;
    MMMovieActorTrackJournal journal;
};

struct MarcusTextJournalOwner
{
    SDL_AtomicInt references;
    MMMovieTextJournal journal;
};

struct MarcusSceneArchiveOwner
{
    SDL_AtomicInt references;
    MMMovieSceneArchiveJournal journal;
};

struct MarcusStoryboardOwner
{
    SDL_AtomicInt references;
    MarcusBoardStore journal;
};

MarcusRangeJournalOwner *marcus_range_owner_create(const MMMovieRangeJournal *source)
{
    MarcusRangeJournalOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    SDL_SetAtomicInt(&owner->references, 1);
    if (!mm_movie_range_journal_init(&owner->journal, NULL))
    {
        free(owner);
        return NULL;
    }
    if (source && !mm_movie_range_journal_copy(&owner->journal, source))
    {
        marcus_range_owner_release(owner);
        return NULL;
    }
    return owner;
}

void marcus_range_owner_retain(MarcusRangeJournalOwner *owner)
{
    if (owner)
        SDL_AtomicIncRef(&owner->references);
}

void marcus_range_owner_release(MarcusRangeJournalOwner *owner)
{
    if (owner && SDL_AtomicDecRef(&owner->references))
    {
        mm_movie_range_journal_dispose(&owner->journal);
        free(owner);
    }
}

const MMMovieRangeJournal *marcus_range_owner_read(const MarcusRangeJournalOwner *owner)
{
    return owner ? &owner->journal : NULL;
}

MMMovieRangeJournal *marcus_range_owner_draft(MarcusRangeJournalOwner *owner)
{
    return owner && SDL_GetAtomicInt(&owner->references) == 1 ? &owner->journal : NULL;
}

MarcusPoseJournalOwner *marcus_pose_owner_create(const MMMoviePoseJournal *source)
{
    MarcusPoseJournalOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    SDL_SetAtomicInt(&owner->references, 1);
    if (!mm_movie_pose_journal_init(&owner->journal, NULL))
    {
        free(owner);
        return NULL;
    }
    if (source && !mm_movie_pose_journal_copy(&owner->journal, source))
    {
        marcus_pose_owner_release(owner);
        return NULL;
    }
    return owner;
}

void marcus_pose_owner_retain(MarcusPoseJournalOwner *owner)
{
    if (owner)
        SDL_AtomicIncRef(&owner->references);
}

void marcus_pose_owner_release(MarcusPoseJournalOwner *owner)
{
    if (owner && SDL_AtomicDecRef(&owner->references))
    {
        mm_movie_pose_journal_dispose(&owner->journal);
        free(owner);
    }
}

const MMMoviePoseJournal *marcus_pose_owner_read(const MarcusPoseJournalOwner *owner)
{
    return owner ? &owner->journal : NULL;
}

MMMoviePoseJournal *marcus_pose_owner_draft(MarcusPoseJournalOwner *owner)
{
    return owner && SDL_GetAtomicInt(&owner->references) == 1 ? &owner->journal : NULL;
}

MarcusCameraJournalOwner *marcus_camera_owner_create(const MMMovieCameraJournal *source)
{
    MarcusCameraJournalOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    SDL_SetAtomicInt(&owner->references, 1);
    if (!mm_movie_camera_journal_init(&owner->journal, NULL))
    {
        free(owner);
        return NULL;
    }
    if (source && !mm_movie_camera_journal_copy(&owner->journal, source))
    {
        marcus_camera_owner_release(owner);
        return NULL;
    }
    return owner;
}

MarcusCameraJournalOwner *marcus_camera_owner_stage(const MMMovieCameraJournal *source, const MMMovieCameraEdit *edit)
{
    MarcusCameraJournalOwner *owner = marcus_camera_owner_create(source);
    if (owner && !mm_movie_camera_journal_set(&owner->journal, edit))
    {
        marcus_camera_owner_release(owner);
        return NULL;
    }
    return owner;
}

void marcus_camera_owner_retain(MarcusCameraJournalOwner *owner)
{
    if (owner)
        SDL_AtomicIncRef(&owner->references);
}

void marcus_camera_owner_release(MarcusCameraJournalOwner *owner)
{
    if (owner && SDL_AtomicDecRef(&owner->references))
    {
        mm_movie_camera_journal_dispose(&owner->journal);
        free(owner);
    }
}

const MMMovieCameraJournal *marcus_camera_owner_read(const MarcusCameraJournalOwner *owner)
{
    return owner ? &owner->journal : NULL;
}

MMMovieCameraJournal *marcus_camera_owner_draft(MarcusCameraJournalOwner *owner)
{
    return owner && SDL_GetAtomicInt(&owner->references) == 1 ? &owner->journal : NULL;
}

MarcusSceneJournalOwner *marcus_scene_owner_create(const MarcusSceneJournal *source)
{
    MarcusSceneJournalOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    SDL_SetAtomicInt(&owner->references, 1);
    if (!mm_movie_scene_definitions_init(&owner->journal.definitions, NULL))
    {
        free(owner);
        return NULL;
    }
    if (!mm_movie_scene_order_init(&owner->journal.order, NULL))
    {
        mm_movie_scene_definitions_dispose(&owner->journal.definitions);
        free(owner);
        return NULL;
    }
    if (source && (!mm_movie_scene_definitions_copy(&owner->journal.definitions, &source->definitions) ||
                   !mm_movie_scene_order_copy(&owner->journal.order, &source->order)))
    {
        marcus_scene_owner_release(owner);
        return NULL;
    }
    return owner;
}

void marcus_scene_owner_retain(MarcusSceneJournalOwner *owner)
{
    if (owner)
        SDL_AtomicIncRef(&owner->references);
}

void marcus_scene_owner_release(MarcusSceneJournalOwner *owner)
{
    if (owner && SDL_AtomicDecRef(&owner->references))
    {
        mm_movie_scene_order_dispose(&owner->journal.order);
        mm_movie_scene_definitions_dispose(&owner->journal.definitions);
        free(owner);
    }
}

const MarcusSceneJournal *marcus_scene_owner_read(const MarcusSceneJournalOwner *owner)
{
    return owner ? &owner->journal : NULL;
}

MarcusSceneJournal *marcus_scene_owner_draft(MarcusSceneJournalOwner *owner)
{
    return owner && SDL_GetAtomicInt(&owner->references) == 1 ? &owner->journal : NULL;
}

static const MarcusMoviePaths empty_movie_paths = {"", "", ""};

static MarcusFileLease *allocate_file_lease(size_t extra)
{
    MarcusFileLease *lease;
    if (extra > (size_t)-1 - sizeof(*lease))
        return NULL;
    lease = calloc(1, sizeof(*lease) + extra);
    if (!lease)
        return NULL;
    if (!mm_movie_generated_sources_init(&lease->generated, NULL))
    {
        free(lease);
        return NULL;
    }
    SDL_SetAtomicInt(&lease->references, 1);
    SDL_SetAtomicInt(&lease->observations, 1);
    lease->paths = empty_movie_paths;
    return lease;
}

static size_t path_bytes(const char *path)
{
    return path && *path ? strlen(path) + 1 : 0;
}

static const char *store_path(char **next, const char *path, size_t bytes)
{
    char *storage = *next;
    if (!bytes)
        return "";
    memcpy(storage, path, bytes);
    *next += bytes;
    return storage;
}

MarcusFileLease *marcus_file_lease_create_movie(void *payload, void (*release)(void *),
    const MarcusMoviePaths *paths, const struct MarcusBundledFonts *fonts)
{
    const size_t movie_bytes = path_bytes(paths->path);
    const size_t origin_bytes = path_bytes(paths->content_origin);
    const size_t font_bytes = path_bytes(paths->font_directory);
    MarcusFileLease *lease = NULL;
    char *storage;
    if (origin_bytes <= (size_t)-1 - movie_bytes && font_bytes <= (size_t)-1 - movie_bytes - origin_bytes)
        lease = allocate_file_lease(movie_bytes + origin_bytes + font_bytes);
    if (!lease)
    {
        if (release)
            release(payload);
        return NULL;
    }
    lease->payload = payload;
    lease->release = release;
    lease->fonts = fonts;
    storage = (char *)(lease + 1);
    lease->paths.path = store_path(&storage, paths->path, movie_bytes);
    lease->paths.content_origin = store_path(&storage, paths->content_origin, origin_bytes);
    lease->paths.font_directory = store_path(&storage, paths->font_directory, font_bytes);
    return lease;
}

MarcusFileLease *marcus_file_lease_create_path(void *payload, void (*release)(void *), const char *path)
{
    MarcusMoviePaths paths = {0};
    paths.path = path;
    return marcus_file_lease_create_movie(payload, release, &paths, NULL);
}

MarcusFileLease *marcus_file_lease_create(void *payload, void (*release)(void *))
{
    return marcus_file_lease_create_path(payload, release, NULL);
}

MarcusFileLease *marcus_file_lease_take_archive(MMMovieWorkingArchive *archive, const MarcusFileLease *selected)
{
    MarcusFileLease *lease = allocate_file_lease(0);
    if (!lease)
    {
        mm_movie_working_archive_close(archive);
        return NULL;
    }
    mm_movie_working_archive_take(&lease->archive, archive);
    if (lease->archive.path)
        lease->paths.path = lease->archive.path;
    lease->payload = marcus_file_lease_pin(selected);
    lease->release = marcus_file_lease_release;
    return lease;
}

MarcusFileLease *marcus_file_lease_take_work(MMVmmWork *work, const char *path)
{
    MMMovieWorkingArchive archive = mm_vmm_work_archive(work, path);
    return marcus_file_lease_take_archive(&archive, NULL);
}

MarcusFileLease *marcus_file_lease_take_input(MMVmmWork *work, const MarcusMoviePaths *paths,
                                            MarcusBundledFonts *fonts, const MarcusFileLease *parent)
{
    MMMovieWorkingArchive archive = mm_vmm_work_archive(work, NULL);
    MarcusFileLease *lease = marcus_file_lease_create_movie(marcus_file_lease_pin(parent), marcus_file_lease_release,
                                                          paths, fonts ? fonts : marcus_file_lease_fonts(parent));
    if (lease)
    {
        mm_movie_working_archive_take(&lease->archive, &archive);
        lease->owned_fonts = fonts;
    }
    else
    {
        marcus_bundled_fonts_close(fonts);
        mm_movie_working_archive_close(&archive);
    }
    return lease;
}

const char *marcus_file_lease_path(const void *value)
{
    const char *path = marcus_file_lease_movie_paths(value)->path;
    return *path ? path : NULL;
}

const MarcusMoviePaths *marcus_file_lease_movie_paths(const MarcusFileLease *lease)
{
    return lease ? &lease->paths : &empty_movie_paths;
}

const void *marcus_file_lease_payload(const void *value)
{
    const MarcusFileLease *lease = value;
    return lease ? lease->payload : NULL;
}

const struct MarcusBundledFonts *marcus_file_lease_fonts(const MarcusFileLease *lease)
{
    return lease ? lease->fonts : NULL;
}

MMMovieGeneratedSources *marcus_file_lease_generated(MarcusFileLease *lease)
{
    return &lease->generated;
}

static void retain_file_lease(void *value)
{
    MarcusFileLease *lease = value;
    if (lease)
        SDL_AtomicIncRef(&lease->references);
}

void *marcus_file_lease_pin(const void *value)
{
    void *lease = (void *)value;
    retain_file_lease(lease);
    return lease;
}

void marcus_file_lease_observe(MarcusFileLease *lease)
{
    SDL_AtomicIncRef(&lease->observations);
}

MarcusFileLease *marcus_file_lease_promote(MarcusFileLease *lease)
{
    int count;
    if (!lease)
        return NULL;
    do
    {
        count = SDL_GetAtomicInt(&lease->references);
        if (!count || count == INT_MAX)
            return NULL;
    } while (!SDL_CompareAndSwapAtomicInt(&lease->references, count, count + 1));
    return lease;
}

void marcus_file_lease_unobserve(MarcusFileLease *lease)
{
    if (lease && SDL_AtomicDecRef(&lease->observations))
        free(lease);
}

void marcus_file_lease_release(void *value)
{
    MarcusFileLease *lease = value;
    if (lease && SDL_AtomicDecRef(&lease->references))
    {
        mm_movie_generated_sources_clear(&lease->generated);
        marcus_bundled_fonts_close(lease->owned_fonts);
        if (lease->release)
            lease->release(lease->payload);
        mm_movie_working_archive_close(&lease->archive);
        marcus_file_lease_unobserve(lease);
    }
}

const MMMovieEditFileServices *marcus_file_lease_services(void)
{
    static const MMMovieEditFileServices services = {retain_file_lease, marcus_file_lease_release};
    return &services;
}

MarcusMembershipJournalOwner *marcus_membership_owner_create(const MMMovieActorMembershipJournal *source)
{
    const MMMovieEditFileServices *files = source ? source->files : marcus_file_lease_services();
    MarcusMembershipJournalOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    SDL_SetAtomicInt(&owner->references, 1);
    if (!mm_movie_membership_journal_init(&owner->journal, NULL, files))
    {
        free(owner);
        return NULL;
    }
    if (source && !mm_movie_membership_journal_copy(&owner->journal, source))
    {
        marcus_membership_owner_release(owner);
        return NULL;
    }
    return owner;
}

void marcus_membership_owner_retain(MarcusMembershipJournalOwner *owner)
{
    if (owner)
        SDL_AtomicIncRef(&owner->references);
}

void marcus_membership_owner_release(MarcusMembershipJournalOwner *owner)
{
    if (owner && SDL_AtomicDecRef(&owner->references))
    {
        mm_movie_membership_journal_dispose(&owner->journal);
        free(owner);
    }
}

const MMMovieActorMembershipJournal *marcus_membership_owner_read(const MarcusMembershipJournalOwner *owner)
{
    return owner ? &owner->journal : NULL;
}

MMMovieActorMembershipJournal *marcus_membership_owner_draft(MarcusMembershipJournalOwner *owner)
{
    return owner && SDL_GetAtomicInt(&owner->references) == 1 ? &owner->journal : NULL;
}

MarcusTrackJournalOwner *marcus_track_owner_create(const MMMovieActorTrackJournal *source)
{
    const MMMovieEditFileServices *files = source ? source->files : marcus_file_lease_services();
    MarcusTrackJournalOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    SDL_SetAtomicInt(&owner->references, 1);
    if (!mm_movie_track_journal_init(&owner->journal, NULL, files))
    {
        free(owner);
        return NULL;
    }
    if (source && !mm_movie_track_journal_copy(&owner->journal, source))
    {
        marcus_track_owner_release(owner);
        return NULL;
    }
    return owner;
}

void marcus_track_owner_retain(MarcusTrackJournalOwner *owner)
{
    if (owner)
        SDL_AtomicIncRef(&owner->references);
}

void marcus_track_owner_release(MarcusTrackJournalOwner *owner)
{
    if (owner && SDL_AtomicDecRef(&owner->references))
    {
        mm_movie_track_journal_dispose(&owner->journal);
        free(owner);
    }
}

const MMMovieActorTrackJournal *marcus_track_owner_read(const MarcusTrackJournalOwner *owner)
{
    return owner ? &owner->journal : NULL;
}

MMMovieActorTrackJournal *marcus_track_owner_draft(MarcusTrackJournalOwner *owner)
{
    return owner && SDL_GetAtomicInt(&owner->references) == 1 ? &owner->journal : NULL;
}

MarcusTextJournalOwner *marcus_text_owner_create(const MMMovieTextJournal *source)
{
    const MMMovieEditFileServices *files = source ? source->files : marcus_file_lease_services();
    MarcusTextJournalOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    SDL_SetAtomicInt(&owner->references, 1);
    if (!mm_movie_text_journal_init(&owner->journal, NULL, files))
    {
        free(owner);
        return NULL;
    }
    if (source && !mm_movie_text_journal_copy(&owner->journal, source))
    {
        marcus_text_owner_release(owner);
        return NULL;
    }
    return owner;
}

void marcus_text_owner_retain(MarcusTextJournalOwner *owner)
{
    if (owner)
        SDL_AtomicIncRef(&owner->references);
}

void marcus_text_owner_release(MarcusTextJournalOwner *owner)
{
    if (owner && SDL_AtomicDecRef(&owner->references))
    {
        mm_movie_text_journal_dispose(&owner->journal);
        free(owner);
    }
}

const MMMovieTextJournal *marcus_text_owner_read(const MarcusTextJournalOwner *owner)
{
    return owner ? &owner->journal : NULL;
}

MMMovieTextJournal *marcus_text_owner_draft(MarcusTextJournalOwner *owner)
{
    return owner && SDL_GetAtomicInt(&owner->references) == 1 ? &owner->journal : NULL;
}

MarcusSceneArchiveOwner *marcus_scene_archive_owner_create(const MMMovieSceneArchiveJournal *source)
{
    const MMMovieEditFileServices *files = source ? source->files : marcus_file_lease_services();
    MarcusSceneArchiveOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    SDL_SetAtomicInt(&owner->references, 1);
    if (!mm_movie_scene_archive_journal_init(&owner->journal, NULL, files))
    {
        free(owner);
        return NULL;
    }
    if (source && !mm_movie_scene_archive_journal_copy(&owner->journal, source))
    {
        marcus_scene_archive_owner_release(owner);
        return NULL;
    }
    return owner;
}

void marcus_scene_archive_owner_retain(MarcusSceneArchiveOwner *owner)
{
    if (owner)
        SDL_AtomicIncRef(&owner->references);
}

void marcus_scene_archive_owner_release(MarcusSceneArchiveOwner *owner)
{
    if (owner && SDL_AtomicDecRef(&owner->references))
    {
        mm_movie_scene_archive_journal_dispose(&owner->journal);
        free(owner);
    }
}

const MMMovieSceneArchiveJournal *marcus_scene_archive_owner_read(const MarcusSceneArchiveOwner *owner)
{
    return owner ? &owner->journal : NULL;
}

MMMovieSceneArchiveJournal *marcus_scene_archive_owner_draft(MarcusSceneArchiveOwner *owner)
{
    return owner && SDL_GetAtomicInt(&owner->references) == 1 ? &owner->journal : NULL;
}

MarcusStoryboardOwner *marcus_storyboard_owner_create(const MarcusBoardStore *source)
{
    const MMMovieEditFileServices *files = source ? source->files : marcus_file_lease_services();
    MarcusStoryboardOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    SDL_SetAtomicInt(&owner->references, 1);
    if (!marcus_board_store_init(&owner->journal, NULL, files))
    {
        free(owner);
        return NULL;
    }
    if (source && !marcus_board_store_copy(&owner->journal, source))
    {
        marcus_storyboard_owner_release(owner);
        return NULL;
    }
    return owner;
}

void marcus_storyboard_owner_retain(MarcusStoryboardOwner *owner)
{
    if (owner)
        SDL_AtomicIncRef(&owner->references);
}

void marcus_storyboard_owner_release(MarcusStoryboardOwner *owner)
{
    if (owner && SDL_AtomicDecRef(&owner->references))
    {
        marcus_board_store_dispose(&owner->journal);
        free(owner);
    }
}

const MarcusBoardStore *marcus_storyboard_owner_read(const MarcusStoryboardOwner *owner)
{
    return owner ? &owner->journal : NULL;
}

MarcusBoardStore *marcus_storyboard_owner_draft(MarcusStoryboardOwner *owner)
{
    return owner && SDL_GetAtomicInt(&owner->references) == 1 ? &owner->journal : NULL;
}
