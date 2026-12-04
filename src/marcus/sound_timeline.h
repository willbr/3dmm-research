#ifndef MARCUS_SOUND_TIMELINE_H
#define MARCUS_SOUND_TIMELINE_H
#include "player.h"
#include "mm/movie_sound_schedule.h"
#include "mm/preview.h"
#include "sound_sheet.h"
#include <functional>
#include <memory>
#include <optional>
#include <vector>
#include <iosfwd>

class MarcusSoundTimeline;
struct MarcusSoundScene
{
    double start;
    MMMovieTimingRange range;
    double TimeAt(double frame) const;
    double FrameAt(double seconds) const;
    int BuildSheet(MarcusSoundSheet &, const MarcusSoundSheetNames &) const;
    void ChapterTime(MarcusSceneTime &) const;
    void MovieTime(MMI32 frame, double elapsed, bool finished, MarcusMovieTime &) const;

  private:
    friend class MarcusSoundTimeline;
    MarcusSoundScene(const MarcusSoundTimeline &owner, std::size_t index);
    const MarcusSoundTimeline &owner;
    std::size_t index;
};
struct MarcusSoundTiming : MMMovieTimingHolds
{
    MarcusSoundTiming() : MMMovieTimingHolds{} {}
    ~MarcusSoundTiming() { mm_movie_timing_holds_dispose(this); }
    MarcusSoundTiming(const MarcusSoundTiming &) = delete;
    MarcusSoundTiming &operator=(const MarcusSoundTiming &) = delete;
};
// Read-only scheduling on the presentation clock. Scene boundaries use the
// same lifetime policy as playback: sampled loops stop, other voices continue.
class MarcusSoundTimeline
{
    using Schedule = std::unique_ptr<MMMovieSoundSchedule, decltype(&mm_movie_sound_schedule_destroy)>;
    static Schedule Create(double frameSeconds);
    explicit MarcusSoundTimeline(Schedule);
    friend struct MarcusSoundScene;
    friend class MarcusTimingJob;
    Schedule schedule;

  public:
    using AudioReader = std::function<MMMovieAudioTiming(const MMPreviewCue &)>;
    MarcusSoundTimeline();
    void Clear();
    void SetRate(double fps);
    // Reschedule cached cues/lengths after edge edits, without decoding media.
    bool Reframe(const MarcusScene *ranges, std::size_t count);
    bool Reframe(const std::vector<MarcusScene> &ranges) { return Reframe(ranges.data(), ranges.size()); }
    bool Reframe(const MMMovieSceneOrder &, const MMMovieRangeJournal &);
    std::optional<MarcusSoundTimeline> Reframed(const MarcusScene *ranges, std::size_t count) const;
    // Ephemeral IPC between matching Marcus/helper builds, never movie data.
    bool Write(std::ostream &output) const;
    static bool Write(std::ostream &output, const MMMovieSoundSchedule *);
    bool Read(std::istream &input, const std::vector<MarcusScene> &expected);
    std::size_t Size() const { return mm_movie_sound_schedule_size(schedule.get()); }
    const MMMovieSoundSchedule *NativeSchedule() const { return schedule.get(); }
    MMMovieSoundSchedule *Release() { return schedule.release(); }
    MarcusSoundScene Scene(std::size_t index) const { return MarcusSoundScene(*this, index); }
    bool Locate(double seconds, MMMovieSoundPosition &) const;
    void Append(const MarcusScene &scene, const std::vector<MM::PreviewSoundCue> &cues,
                const AudioReader &read, const MMMovieTimingHolds &timing = {});
};
#endif
