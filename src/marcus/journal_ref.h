#ifndef MARCUS_JOURNAL_REF_H
#define MARCUS_JOURNAL_REF_H

#include "journal_owner.h"
#include <new>
#include <utility>

template <class Owner, class Journal, auto Create, auto Retain, auto Release, auto Read, auto Draft>
class MarcusJournalRef
{
    Owner *owner = nullptr;

    explicit MarcusJournalRef(Owner *owner) : owner(owner) {}

  public:
    MarcusJournalRef() = default;
    MarcusJournalRef(const MarcusJournalRef &other) noexcept : owner(other.owner) { Retain(owner); }
    MarcusJournalRef(MarcusJournalRef &&other) noexcept : owner(std::exchange(other.owner, nullptr)) {}
    ~MarcusJournalRef() { Release(owner); }

    MarcusJournalRef &operator=(MarcusJournalRef other) noexcept
    {
        swap(other);
        return *this;
    }

    static MarcusJournalRef Copy(const Journal *source = nullptr)
    {
        return Take(Create(source));
    }

    static MarcusJournalRef Take(Owner *owner)
    {
        if (!owner)
            throw std::bad_alloc();
        return MarcusJournalRef(owner);
    }

    static MarcusJournalRef FromBorrowed(Owner *owner) noexcept
    {
        Retain(owner);
        return MarcusJournalRef(owner);
    }

    void swap(MarcusJournalRef &other) noexcept { std::swap(owner, other.owner); }
    void reset() noexcept { *this = {}; }
    explicit operator bool() const noexcept { return owner != nullptr; }
    bool operator!=(const MarcusJournalRef &other) const noexcept { return owner != other.owner; }
    Owner *OwnerHandle() const noexcept { return owner; }
    const Journal *get() const noexcept { return Read(owner); }
    const Journal &operator*() const noexcept { return *get(); }
    Journal *Edit() noexcept { return Draft(owner); }
};

using MarcusRangeJournalRef = MarcusJournalRef<MarcusRangeJournalOwner, MMMovieRangeJournal,
    marcus_range_owner_create, marcus_range_owner_retain, marcus_range_owner_release,
    marcus_range_owner_read, marcus_range_owner_draft>;
using MarcusPoseJournalRef = MarcusJournalRef<MarcusPoseJournalOwner, MMMoviePoseJournal,
    marcus_pose_owner_create, marcus_pose_owner_retain, marcus_pose_owner_release,
    marcus_pose_owner_read, marcus_pose_owner_draft>;
using MarcusCameraJournalRef = MarcusJournalRef<MarcusCameraJournalOwner, MMMovieCameraJournal,
    marcus_camera_owner_create, marcus_camera_owner_retain, marcus_camera_owner_release,
    marcus_camera_owner_read, marcus_camera_owner_draft>;
using MarcusSceneJournalRef = MarcusJournalRef<MarcusSceneJournalOwner, MarcusSceneJournal,
    marcus_scene_owner_create, marcus_scene_owner_retain, marcus_scene_owner_release,
    marcus_scene_owner_read, marcus_scene_owner_draft>;
using MarcusMembershipJournalRef = MarcusJournalRef<MarcusMembershipJournalOwner, MMMovieActorMembershipJournal,
    marcus_membership_owner_create, marcus_membership_owner_retain, marcus_membership_owner_release,
    marcus_membership_owner_read, marcus_membership_owner_draft>;

using MarcusTrackJournalRef = MarcusJournalRef<MarcusTrackJournalOwner, MMMovieActorTrackJournal,
    marcus_track_owner_create, marcus_track_owner_retain, marcus_track_owner_release,
    marcus_track_owner_read, marcus_track_owner_draft>;

using MarcusTextJournalRef = MarcusJournalRef<MarcusTextJournalOwner, MMMovieTextJournal,
    marcus_text_owner_create, marcus_text_owner_retain, marcus_text_owner_release,
    marcus_text_owner_read, marcus_text_owner_draft>;

using MarcusSceneArchiveRef = MarcusJournalRef<MarcusSceneArchiveOwner, MMMovieSceneArchiveJournal,
    marcus_scene_archive_owner_create, marcus_scene_archive_owner_retain, marcus_scene_archive_owner_release,
    marcus_scene_archive_owner_read, marcus_scene_archive_owner_draft>;

using MarcusStoryboardRef = MarcusJournalRef<MarcusStoryboardOwner, MarcusBoardStore,
    marcus_storyboard_owner_create, marcus_storyboard_owner_retain, marcus_storyboard_owner_release,
    marcus_storyboard_owner_read, marcus_storyboard_owner_draft>;

#endif
