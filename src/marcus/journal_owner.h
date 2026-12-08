#ifndef MARCUS_JOURNAL_OWNER_H
#define MARCUS_JOURNAL_OWNER_H

#include "mm/movie_scene_journal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusRangeJournalOwner MarcusRangeJournalOwner;
typedef struct MarcusPoseJournalOwner MarcusPoseJournalOwner;

/* Create an empty journal or copy the supplied source. Retain and release are
 * thread-safe. Edit drafts before sharing them, then lend a read-only view while
 * keeping a reference. Draft access requires sole ownership. */
MarcusRangeJournalOwner *marcus_range_owner_create(const MMMovieRangeJournal *);
void marcus_range_owner_retain(MarcusRangeJournalOwner *);
void marcus_range_owner_release(MarcusRangeJournalOwner *);
const MMMovieRangeJournal *marcus_range_owner_read(const MarcusRangeJournalOwner *);
MMMovieRangeJournal *marcus_range_owner_draft(MarcusRangeJournalOwner *);

MarcusPoseJournalOwner *marcus_pose_owner_create(const MMMoviePoseJournal *);
void marcus_pose_owner_retain(MarcusPoseJournalOwner *);
void marcus_pose_owner_release(MarcusPoseJournalOwner *);
const MMMoviePoseJournal *marcus_pose_owner_read(const MarcusPoseJournalOwner *);
MMMoviePoseJournal *marcus_pose_owner_draft(MarcusPoseJournalOwner *);

#ifdef __cplusplus
}
#endif
#endif
