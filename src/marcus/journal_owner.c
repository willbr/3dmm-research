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
