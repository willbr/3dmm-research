#ifndef MARCUS_PLAYBACK_H
#define MARCUS_PLAYBACK_H
#include "mm/archive_types.h"
#include "journal_owner.h"
#include "player.h"
#include <memory>
struct MarcusBundledFonts;
struct MarcusPlaybackPollHost;
struct MarcusPlaybackSceneView;
struct MarcusPlaybackServices;
struct MMCaptionFontHost;
struct MMPreviewCue;
struct MMPreviewSession;
struct MMSdlMovieAudio;
class MarcusPlayback
{
    MMPreviewSession *&session;
    MarcusFileRef font_file{nullptr, marcus_file_lease_release};
    MarcusPlaybackServices *services;

  public:
    explicit MarcusPlayback(MMPreviewSession *&);
    ~MarcusPlayback();
    MarcusPlayback(const MarcusPlayback &) = delete;
    MarcusPlayback &operator=(const MarcusPlayback &) = delete;
    bool Audition(const MMPreviewCue &, MM::Error &);
    static bool CheckTiming(int status, int layoutStatus, MM::Error &);
    static bool CheckCaptions(int status, MM::Error &);
    void SetFonts(const MarcusFileLease *);
    MMCaptionFontHost *CaptionFonts() const noexcept;
    MMSdlMovieAudio *AudioOutput() const noexcept;
    int PollMovie(const MarcusPlaybackSceneView &, int playing, int loop, double elapsed, int click,
                  const MarcusPlaybackPollHost &, MarcusPlaybackState *);
    void CheckPollDiagnostics(int status, int captionStatus, MM::Error &);
    bool CaptionFontSample(const char *family, MarcusImage &image);
};
#endif
