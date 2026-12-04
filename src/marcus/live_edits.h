#ifndef MARCUS_LIVE_EDITS_H
#define MARCUS_LIVE_EDITS_H
#include "live_document.h"
#include "mm/movie_scene_journal.h"
#include "mm/preview.h"
#include "mm/reference.h"
#include "storyboard.h"
#include "timing_request.h"
#include <map>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>
struct MarcusEditFile
{
    static void Release(MarcusEditFile *lease)
    {
        mm_reference_release(&lease->references, lease, [](void *p) { delete static_cast<MarcusEditFile *>(p); });
    }
    static const MMMovieEditFileServices *Services()
    {
        static const MMMovieEditFileServices services{
            [](void *p) { mm_reference_add(&static_cast<MarcusEditFile *>(p)->references); },
            [](void *p) { Release(static_cast<MarcusEditFile *>(p)); }};
        return &services;
    }
    static auto Hold(const std::shared_ptr<MarcusMovieFile> &file)
    {
        return std::unique_ptr<MarcusEditFile, decltype(&Release)>(file ? new MarcusEditFile(file) : nullptr, Release);
    }
    static const std::shared_ptr<MarcusMovieFile> &File(const void *p)
    {
        return static_cast<const MarcusEditFile *>(p)->file;
    }

  private:
    MMReference references;
    std::shared_ptr<MarcusMovieFile> file;
    explicit MarcusEditFile(const std::shared_ptr<MarcusMovieFile> &owner) : file(owner)
    {
        mm_reference_init(&references);
    }
};
struct MarcusEditedScenes : MMMovieSceneDefinitions
{
    MMMovieSceneOrder order;
    MarcusEditedScenes()
    {
        mm_movie_scene_definitions_init(this, nullptr);
        mm_movie_scene_order_init(&order, nullptr);
    }
    MarcusEditedScenes(const MarcusEditedScenes &other) : MarcusEditedScenes()
    {
        if (!mm_movie_scene_definitions_copy(this, &other) || !mm_movie_scene_order_copy(&order, &other.order))
            throw std::bad_alloc();
    }
    MarcusEditedScenes &operator=(const MarcusEditedScenes &) = delete;
    ~MarcusEditedScenes()
    {
        mm_movie_scene_order_dispose(&order);
        mm_movie_scene_definitions_dispose(this);
    }
    const MMPreviewLiveScene *begin() const { return mm_movie_scene_definitions_data(this); }
    const MMPreviewLiveScene *end() const { return count ? begin() + count : begin(); }
    void Append(const MMMovieSceneOrder &base, const MMPreviewLiveScene &scene)
    {
        const int result = marcus_scene_order_append(&order, this, &base, &scene);
        if (result < 0) throw std::bad_alloc();
        if (!result) throw std::runtime_error("Cannot add the scene to the movie order.");
    }
};
struct MarcusEditedRanges : MMMovieRangeJournal
{
    MarcusEditedRanges() { mm_movie_range_journal_init(this, nullptr); }
    MarcusEditedRanges(const MarcusEditedRanges &other) : MarcusEditedRanges()
    {
        if (!mm_movie_range_journal_copy(this, &other)) throw std::bad_alloc();
    }
    MarcusEditedRanges &operator=(const MarcusEditedRanges &) = delete;
    ~MarcusEditedRanges() { mm_movie_range_journal_dispose(this); }
};
struct MarcusEditedCameras : MMMovieCameraJournal
{
    MarcusEditedCameras() { mm_movie_camera_journal_init(this, nullptr); }
    MarcusEditedCameras(const MarcusEditedCameras &other) : MarcusEditedCameras()
    {
        if (!mm_movie_camera_journal_copy(this, &other)) throw std::bad_alloc();
    }
    MarcusEditedCameras &operator=(const MarcusEditedCameras &) = delete;
    ~MarcusEditedCameras() { mm_movie_camera_journal_dispose(this); }
    const MMMovieCameraEdit *begin() const { return mm_movie_camera_journal_data(this); }
    const MMMovieCameraEdit *end() const { return count ? begin() + count : begin(); }
    void Set(const MMMovieCameraEdit &edit)
    {
        if (!mm_movie_camera_journal_set(this, &edit)) throw std::bad_alloc();
    }
};
struct MarcusEditedTracks : MMMovieActorTrackJournal
{
    MarcusEditedTracks() { mm_movie_track_journal_init(this, nullptr, MarcusEditFile::Services()); }
    MarcusEditedTracks(const MarcusEditedTracks &other) : MarcusEditedTracks()
    {
        if (!mm_movie_track_journal_copy(this, &other)) throw std::bad_alloc();
    }
    MarcusEditedTracks &operator=(const MarcusEditedTracks &) = delete;
    ~MarcusEditedTracks() { mm_movie_track_journal_dispose(this); }
    const MMMovieActorTrackEdit *begin() const { return mm_movie_track_journal_data(this); }
    const MMMovieActorTrackEdit *end() const { return count ? begin() + count : begin(); }
    void Set(MMU32 scene, MMU32 actor, MMI32 source, const std::shared_ptr<MarcusMovieFile> &file,
             bool withRoute, MMI32 last)
    {
        const auto lease = MarcusEditFile::Hold(file);
        const MMMovieActorTrackEdit edit{scene, actor, source, lease.get(), withRoute, last};
        if (!mm_movie_track_journal_set(this, &edit)) throw std::bad_alloc();
    }
};
struct MarcusEditedActors : MMMovieActorMembershipJournal
{
    MarcusEditedActors() { mm_movie_membership_journal_init(this, nullptr, MarcusEditFile::Services()); }
    MarcusEditedActors(const MarcusEditedActors &other) : MarcusEditedActors()
    {
        if (!mm_movie_membership_journal_copy(this, &other)) throw std::bad_alloc();
    }
    MarcusEditedActors &operator=(const MarcusEditedActors &) = delete;
    ~MarcusEditedActors() { mm_movie_membership_journal_dispose(this); }
    const MMMovieActorMembership *begin() const { return mm_movie_membership_journal_data(this); }
    const MMMovieActorMembership *end() const { return count ? begin() + count : begin(); }
    void Append(const MMPreviewLiveProp &definition, const char *name,
                const std::shared_ptr<MarcusMovieFile> &file = {})
    {
        const auto lease = MarcusEditFile::Hold(file);
        if (!mm_movie_membership_journal_add_source(this, &definition, name, lease.get())) throw std::bad_alloc();
    }
    void AppendPaste(const MMMovieActorMembership &member, const std::shared_ptr<MarcusMovieFile> &file)
    {
        const auto lease = MarcusEditFile::Hold(file);
        if (!mm_movie_membership_journal_add_paste(this, &member.actor, member.draft.source.name,
                                                  member.draft.source.browser_flags, lease.get()))
            throw std::bad_alloc();
    }
};
struct MarcusEditedPoses : MMMoviePoseJournal
{
    MarcusEditedPoses() { mm_movie_pose_journal_init(this, nullptr); }
    MarcusEditedPoses(const MarcusEditedPoses &other) : MarcusEditedPoses()
    {
        if (!mm_movie_pose_journal_copy(this, &other)) throw std::bad_alloc();
    }
    MarcusEditedPoses &operator=(const MarcusEditedPoses &) = delete;
    ~MarcusEditedPoses() { mm_movie_pose_journal_dispose(this); }
};
struct MarcusEditedTexts : MMMovieTextJournal
{
    MarcusEditedTexts() { mm_movie_text_journal_init(this, nullptr, MarcusEditFile::Services()); }
    MarcusEditedTexts(const MarcusEditedTexts &other) : MarcusEditedTexts()
    {
        if (!mm_movie_text_journal_copy(this, &other)) throw std::bad_alloc();
    }
    MarcusEditedTexts &operator=(const MarcusEditedTexts &) = delete;
    ~MarcusEditedTexts() { mm_movie_text_journal_dispose(this); }
    const MMMovieActorTextEdit *begin() const { return mm_movie_text_journal_data(this); }
    const MMMovieActorTextEdit *end() const { return count ? begin() + count : begin(); }
    void Set(MMMovieActorTextEdit edit, const std::shared_ptr<MarcusMovieFile> &file)
    {
        const auto lease = MarcusEditFile::Hold(file);
        edit.file = lease.get();
        if (!mm_movie_text_journal_set(this, &edit)) throw std::bad_alloc();
    }
};
struct MarcusEditedSceneArchives : MMMovieSceneArchiveJournal
{
    MarcusEditedSceneArchives() { mm_movie_scene_archive_journal_init(this, nullptr, MarcusEditFile::Services()); }
    MarcusEditedSceneArchives(const MarcusEditedSceneArchives &other) : MarcusEditedSceneArchives()
    {
        if (!mm_movie_scene_archive_journal_copy(this, &other)) throw std::bad_alloc();
    }
    MarcusEditedSceneArchives &operator=(const MarcusEditedSceneArchives &) = delete;
    ~MarcusEditedSceneArchives() { mm_movie_scene_archive_journal_dispose(this); }
    void Set(MMMovieSceneArchiveEdit edit, const std::shared_ptr<MarcusMovieFile> &file)
    {
        const auto lease = MarcusEditFile::Hold(file);
        edit.file = lease.get();
        if (!mm_movie_scene_archive_journal_set(this, &edit)) throw std::bad_alloc();
    }
};
struct MarcusStoryboards : MarcusBoardStore
{
    MarcusStoryboards() { marcus_board_store_init(this, nullptr, MarcusEditFile::Services()); }
    MarcusStoryboards(const MarcusStoryboards &other) : MarcusStoryboards()
    {
        if (!marcus_board_store_copy(this, &other)) throw std::bad_alloc();
    }
    MarcusStoryboards &operator=(const MarcusStoryboards &) = delete;
    ~MarcusStoryboards() { marcus_board_store_dispose(this); }
    const MarcusStoredBoard *begin() const { return marcus_board_store_data(this); }
    const MarcusStoredBoard *end() const { return count ? begin() + count : begin(); }
    void Set(MMU32 scene, MMI32 source, const MarcusBoardArchive &archive, const MarcusBoardWire &wire)
    {
        const auto file = MarcusEditFile::Hold(archive.file);
        if (!marcus_board_store_set(this, scene, source, archive.background, file.get(), &wire))
            throw std::bad_alloc();
    }
};
struct MarcusLiveEdits
{
    using Scenes = MarcusEditedScenes;
    using Actors = MarcusEditedActors;
    using Cameras = MarcusEditedCameras;
    using Texts = MarcusEditedTexts;
    std::shared_ptr<const Scenes> scenes = std::make_shared<Scenes>();
    std::shared_ptr<const Actors> members = std::make_shared<Actors>();
    std::shared_ptr<const Cameras> cameras = std::make_shared<Cameras>();
    std::shared_ptr<const Texts> texts = std::make_shared<Texts>();
    std::shared_ptr<const MarcusEditedTracks> tracks = std::make_shared<MarcusEditedTracks>();
    std::shared_ptr<const MarcusEditedSceneArchives> sounds = std::make_shared<MarcusEditedSceneArchives>();
    std::shared_ptr<const MarcusEditedSceneArchives> captions = std::make_shared<MarcusEditedSceneArchives>();
    std::shared_ptr<const MarcusStoryboards> storyboards = std::make_shared<MarcusStoryboards>();

    MarcusWorkerScene WorkerScene(const MMMovieSceneOrder &base, const MMMovieRangeJournal *ranges,
                                  const MMMoviePoseJournal *poses = nullptr) const
    {
        return {&base, &scenes->order, ranges, scenes.get(), members.get(), tracks.get(), sounds.get(), captions.get(),
                {cameras.get(), poses, texts.get(), storyboards.get()}};
    }
};
#endif
