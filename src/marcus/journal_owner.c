#include "journal_owner.h"
#include <SDL3/SDL_atomic.h>
#include <stdlib.h>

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
