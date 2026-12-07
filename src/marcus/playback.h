#ifndef MARCUS_PLAYBACK_H
#define MARCUS_PLAYBACK_H
#include "mm/preview.h"
#include "player.h"
#include <memory>
struct MarcusBundledFonts;
struct MarcusPlaybackPollHost;
struct MarcusPlaybackSceneView;
struct MMCaptionFontHost;
struct MMSdlMovieAudio;
class MarcusPlayback
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit MarcusPlayback(MM::Preview &);
    ~MarcusPlayback();
    bool Audition(const MMPreviewCue &, MM::Error &);
    static bool CheckTiming(int status, int layoutStatus, MM::Error &);
    static bool CheckCaptions(int status, MM::Error &);
    void SetFonts(std::shared_ptr<MarcusBundledFonts> fonts);
    MMCaptionFontHost *CaptionFonts() const noexcept;
    MMSdlMovieAudio *AudioOutput() const noexcept;
    int PollMovie(const MarcusPlaybackSceneView &, int playing, int loop, double elapsed, int click,
                  MarcusPlaybackPollHost, MarcusPlaybackState *);
    void CheckPollDiagnostics(int status, int captionStatus, MM::Error &);
    // Elapsed presentation time within this frame, or a negative incoming
    // transition remainder. User click-wait time is excluded.
    void InvalidateMovieFrame();
    bool CaptionFontSample(const char *family, MarcusImage &image);
};
#endif
