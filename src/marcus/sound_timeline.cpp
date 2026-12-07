#include "sound_timeline.h"
#include "playback_scene.h"
#include "timing_analysis.h"
#include <exception>
#include <istream>
#include <new>
#include <ostream>
#include <stdexcept>

namespace
{
struct TimingCueSource
{
    const std::vector<MM::PreviewSoundCue> &cues;
    const MarcusSoundTimeline::AudioReader &audio;
    std::exception_ptr failure;

    static int Read(void *p, std::size_t index, MMMovieTimingCue *out)
    {
        auto &source = *static_cast<TimingCueSource *>(p);
        try
        {
            const auto cue = source.cues[index].Native();
            const auto audio = source.audio(cue);
            mm_preview_timing_cue(out, &cue, &audio);
            return 1;
        }
        catch (...) { source.failure = std::current_exception(); return 0; }
    }
};

bool CollectedTiming(int status, const std::exception_ptr &failure)
{
    if (failure) std::rethrow_exception(failure);
    if (status == MM_SOUND_COLLECT_SOURCE)
        throw std::out_of_range("Movie sound cue is outside the native range.");
    if (status == MM_SOUND_COLLECT_MEMORY)
        throw std::bad_alloc();
    return status == MM_SOUND_COLLECT_OK;
}

struct TimingSnapshotOutput
{
    std::ostream &output;
    std::exception_ptr failure;

    static int Write(void *p, const void *bytes, std::size_t size)
    {
        auto &stream = *static_cast<TimingSnapshotOutput *>(p);
        try { return bool(stream.output.write(static_cast<const char *>(bytes), size)); }
        catch (...) { stream.failure = std::current_exception(); return 0; }
    }

    bool Result(int written) const
    {
        if (failure) std::rethrow_exception(failure);
        return written != 0;
    }
};

} // namespace

bool MarcusSoundTimeline::Write(std::ostream &out) const
{
    return Write(out, schedule.get());
}

bool MarcusSoundTimeline::Write(std::ostream &out, const MMMovieSoundSchedule *schedule)
{
    TimingSnapshotOutput stream{out, {}};
    return stream.Result(mm_movie_sound_schedule_write_snapshot(schedule, &stream, TimingSnapshotOutput::Write));
}

bool MarcusSoundTimeline::Write(std::ostream &out, const MMPreviewSession &session, std::size_t scenes)
{
    TimingSnapshotOutput stream{out, {}};
    return stream.Result(marcus_timing_write_live(&session, scenes, &stream, TimingSnapshotOutput::Write));
}

bool MarcusSoundTimeline::Read(std::istream &in, const std::vector<MarcusScene> &expected)
{
    struct Context
    {
        std::istream &input;
        const std::vector<MarcusScene> &expected;
        std::exception_ptr failure;
    } context{in, expected, {}};
    const MMMovieSoundSnapshotInput reader{
        &context,
        [](void *p, void *bytes, std::size_t size) -> int {
            auto &ctx = *static_cast<Context *>(p);
            try { return bool(ctx.input.read(static_cast<char *>(bytes), size)); }
            catch (...) { ctx.failure = std::current_exception(); return false; }
        },
        [](void *p) -> int {
            auto &ctx = *static_cast<Context *>(p);
            try { return ctx.input.peek() == std::char_traits<char>::eof() && !ctx.input.bad(); }
            catch (...) { ctx.failure = std::current_exception(); return false; }
        },
        [](void *p, std::size_t index, MMMovieTimingRange *range) -> int {
            return marcus_playback_scene_timing_range(&static_cast<Context *>(p)->expected[index], range);
        }};
    MMMovieSoundSchedule *result = nullptr;
    const int read = mm_movie_sound_schedule_read_snapshot(&reader, expected.size(), &result);
    if (context.failure) std::rethrow_exception(context.failure);
    if (!read) return false;
    schedule.reset(result);
    return true;
}

MarcusSoundTimeline::Schedule MarcusSoundTimeline::Create(double frameSeconds)
{
    Schedule result(mm_movie_sound_schedule_create(frameSeconds), mm_movie_sound_schedule_destroy);
    if (!result) throw std::bad_alloc();
    return result;
}

MarcusSoundTimeline::MarcusSoundTimeline() : schedule(Create(1.0 / 6))
{
}

MarcusSoundTimeline::MarcusSoundTimeline(Schedule data) : schedule(std::move(data))
{
}

bool MarcusSoundTimeline::Reframe(const MarcusScene *ranges, std::size_t available)
{
    auto replacement = Reframed(ranges, available);
    if (!replacement) return false;
    *this = std::move(*replacement);
    return true;
}

std::optional<MarcusSoundTimeline> MarcusSoundTimeline::Reframed(const MarcusScene *ranges, std::size_t available) const
{
    MMMovieSoundSchedule *result = nullptr;
    const int status = mm_movie_sound_schedule_reframe_read(schedule.get(), available, &ranges,
        [](void *p, std::size_t index, MMMovieTimingRange *out) -> int {
            return marcus_playback_scene_timing_range(*static_cast<const MarcusScene **>(p) + index, out);
        }, &result);
    if (status == MM_SOUND_REFRAME_MISMATCH) return std::nullopt;
    if (status == MM_SOUND_REFRAME_MEMORY) throw std::bad_alloc();
    return MarcusSoundTimeline(Schedule(result, mm_movie_sound_schedule_destroy));
}

void MarcusSoundTimeline::Clear()
{
    mm_movie_sound_schedule_clear(schedule.get());
}

void MarcusSoundTimeline::SetRate(double fps)
{
    mm_movie_sound_schedule_rate(schedule.get(), fps);
}

MarcusSoundScene::MarcusSoundScene(const MarcusSoundTimeline &owner, std::size_t index)
    : start(0), range{}, owner(owner), index(index)
{
    if (!mm_movie_sound_schedule_range(owner.schedule.get(), index, &range))
        throw std::out_of_range("Movie sound scene is outside the schedule.");
    start = TimeAt(range.first);
}

double MarcusSoundScene::TimeAt(double frame) const
{
    return mm_movie_sound_schedule_time_at(owner.schedule.get(), index, frame);
}

double MarcusSoundScene::FrameAt(double seconds) const
{
    return mm_movie_sound_schedule_frame_at(owner.schedule.get(), index, seconds);
}

int MarcusSoundScene::BuildSheet(MarcusSoundSheet &sheet, const MarcusSoundSheetNames &names) const
{
    return marcus_sound_sheet_build(&sheet, owner.schedule.get(), index, &names);
}

void MarcusSoundScene::ChapterTime(MarcusSceneTime &time) const
{
    mm_movie_sound_schedule_scene_time(owner.schedule.get(), index, &time.start_seconds, &time.end_seconds);
}

void MarcusSoundScene::MovieTime(MMI32 frame, double elapsed, bool finished, MarcusMovieTime &time) const
{
    mm_movie_sound_schedule_movie_time(owner.schedule.get(), index, frame, elapsed, finished,
                                       &time.duration_seconds, &time.position_seconds);
}

bool MarcusSoundTimeline::Locate(double seconds, MMMovieSoundPosition &position) const
{
    return mm_movie_sound_schedule_locate(schedule.get(), seconds, &position) != 0;
}

void MarcusSoundTimeline::Append(const MarcusScene &info, const std::vector<MM::PreviewSoundCue> &cues,
                                const AudioReader &read, const MMMovieTimingHolds &timing)
{
    MMMovieTimingRange range;
    if (!marcus_playback_scene_timing_range(&info, &range))
        throw std::out_of_range("Movie sound scene is outside the native range.");
    TimingCueSource source{cues, read, {}};
    CollectedTiming(mm_movie_sound_schedule_append_cues(schedule.get(), &range, &timing, cues.size(), &source,
                                                        TimingCueSource::Read), source.failure);
}
