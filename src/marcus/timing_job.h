#ifndef MARCUS_TIMING_JOB_H
#define MARCUS_TIMING_JOB_H
#include "movie_input.h"
#include "mm/movie_sound_schedule.h"
#include <iosfwd>

class MarcusContent;
struct MarcusLiveEdits;
struct MarcusEditedRanges;
struct MMMovieSourceIds;
struct MMMovieSceneOrder;
namespace MM { class Preview; }

// Process management and host-only timing import run on this thread. All engine
// work belongs to the isolated helper, never a second in-process Preview.
class MarcusTimingJob
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    MarcusTimingJob(std::shared_ptr<const MarcusMovieFile>, std::shared_ptr<const MarcusContent>, std::string resources,
                    const MM::Preview &, const MMMovieSourceIds &, const MMMovieSceneOrder &,
                    std::shared_ptr<const MarcusLiveEdits>, std::shared_ptr<const MarcusEditedRanges>, int rate, int modifier);
    ~MarcusTimingJob();
    // Completion transfers the native schedule. Failure is terminal.
    bool Take(MMMovieSoundSchedule *&schedule, std::string &error);
};
bool MarcusWriteTiming(MarcusPlayer *player, std::ostream &output);
#endif
