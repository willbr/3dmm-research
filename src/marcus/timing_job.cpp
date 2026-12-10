#include "timing_job.h"
#include "timing_worker.h"
#include "content.h"
#include "live_edits.h"
#include "preview_mounts.h"
#include <stdexcept>
#include <utility>

struct MarcusTimingJob::Impl
{
    MarcusPreviewMounts mounts;
    std::string resources, input, fonts;
    const std::string temporary = std::filesystem::temp_directory_path().u8string();
    // Join before destroying the paths and mount rows borrowed by the worker.
    std::unique_ptr<MarcusTimingWorker, decltype(&marcus_timing_worker_close)> worker{nullptr, marcus_timing_worker_close};

    Impl(const MarcusFileLease *file, const std::shared_ptr<const MarcusContent> &content, std::string resources,
         const MMPreviewSession &session, const MMMovieSourceIds &ids, const MMMovieSceneOrder &baseOrder,
         const MarcusTimingJournals &journals, int rate, int modifier)
        : resources(std::move(resources))
    {
        if (file)
        {
            input = content->movie.u8string();
            fonts = MarcusEditFile::File(file)->fontDirectory.u8string();
        }
        mounts.Capture(session, ids);
        const auto contentFiles = MarcusEditFile::Hold(content);
        const MarcusTimingInput job{input.c_str(), this->resources.c_str(), fonts.c_str(), temporary.c_str(), rate, modifier,
            file, contentFiles.get()};
        const char *failure;
        worker.reset(marcus_timing_worker_start(&job, &baseOrder, &journals, &mounts.View(), &failure));
        if (!worker)
        {
            if (failure) throw std::runtime_error(failure);
            throw std::bad_alloc();
        }
    }
};

MarcusTimingJob::MarcusTimingJob(const MarcusFileLease *movie, const std::shared_ptr<const MarcusContent> &content,
                                 std::string resources, const MMPreviewSession &session, const MMMovieSourceIds &ids,
                                 const MMMovieSceneOrder &baseOrder, const MarcusTimingJournals &journals,
                                 int rate, int modifier)
    : impl(std::make_unique<Impl>(movie, content, std::move(resources), session, ids, baseOrder,
                                  journals, rate, modifier))
{
}

MarcusTimingJob::~MarcusTimingJob() = default;

bool MarcusTimingJob::Take(MMMovieSoundSchedule *&result, std::string &error)
{
    MMMovieSoundSchedule *schedule;
    const char *failure;
    if (!marcus_timing_worker_take(impl->worker.get(), &schedule, &failure))
        return false;
    std::unique_ptr<MMMovieSoundSchedule, decltype(&mm_movie_sound_schedule_destroy)>
        initial(schedule, mm_movie_sound_schedule_destroy);
    error = failure ? failure : "";
    result = initial.release();
    return true;
}
