#ifndef MARCUS_LIVE_EDITS_H
#define MARCUS_LIVE_EDITS_H
#include "journal_ref.h"
#include "live_document.h"
#include "mm/movie_scene_journal.h"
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
    using Payload = std::shared_ptr<MarcusMovieFile>;
    using Lease = std::unique_ptr<MarcusFileLease, decltype(&marcus_file_lease_release)>;

    static const MMMovieEditFileServices *Services()
    {
        return marcus_file_lease_services();
    }
    static Lease Hold(const Payload &file)
    {
        if (!file)
            return {nullptr, marcus_file_lease_release};
        auto *lease = marcus_file_lease_create(new Payload(file), [](void *p) noexcept { delete static_cast<Payload *>(p); });
        if (!lease)
            throw std::bad_alloc();
        return {lease, marcus_file_lease_release};
    }
    static const Payload &File(const void *p)
    {
        return *static_cast<const Payload *>(marcus_file_lease_payload(p));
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
    using Texts = MarcusEditedTexts;
    std::shared_ptr<const Texts> texts = std::make_shared<Texts>();
    std::shared_ptr<const MarcusEditedTracks> tracks = std::make_shared<MarcusEditedTracks>();
    std::shared_ptr<const MarcusEditedSceneArchives> sounds = std::make_shared<MarcusEditedSceneArchives>();
    std::shared_ptr<const MarcusEditedSceneArchives> captions = std::make_shared<MarcusEditedSceneArchives>();
    std::shared_ptr<const MarcusStoryboards> storyboards = std::make_shared<MarcusStoryboards>();

    MarcusWorkerScene WorkerScene(const MMMovieSceneOrder &base, const MarcusSceneJournal &scenes,
                                  const MMMovieActorMembershipJournal *members,
                                  const MMMovieRangeJournal *ranges,
                                  const MMMoviePoseJournal *poses = nullptr,
                                  const MMMovieCameraJournal *cameras = nullptr) const
    {
        return {&base, &scenes.order, ranges, &scenes.definitions, members, tracks.get(), sounds.get(), captions.get(),
                {cameras, poses, texts.get(), storyboards.get()}};
    }
};
#endif
