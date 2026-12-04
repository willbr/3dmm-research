#ifndef MARCUS_PLAYBACK_H
#define MARCUS_PLAYBACK_H
#include "mm/preview.h"
#include "player.h"
#include <memory>
namespace KauaiFonts { class FontCatalog; }
struct MMPolledMovie;
struct MMPolledMovieServices;
struct MMPolledMovieResult;
struct MMMovieSoundSchedule;
struct MMMovieTimingHolds;
class MarcusSoundTimeline;
class MarcusWaveformCache;
struct MMPreviewOwnedCaption;
struct MMPreviewImage;
struct MMPreviewOwnedFrame;
class MarcusPlayback
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    MarcusPlayback();
    ~MarcusPlayback();
    bool Select(MM::Preview &preview, MM::Error &error, bool preserveAudio = false);
    void Seek(MM::Preview *preview = nullptr);
    void Stop();
    bool Audition(MM::Preview &, const MMPreviewCue &, MM::Error &);
    bool Auditioning() const;
    static bool ReadTiming(const MM::PreviewPresentation &presentation, MMMovieTimingHolds &timing,
                           MM::Error &error, const std::shared_ptr<KauaiFonts::FontCatalog> &fonts = {});
    static bool ExtendTiming(MarcusSoundTimeline &, MM::Preview &, const MarcusScene *, std::size_t count,
                             MarcusWaveformCache &, KauaiFonts::FontCatalog *, MM::Error &);
    void SetFonts(std::shared_ptr<KauaiFonts::FontCatalog> fonts);
    bool RestoreAudio(MM::Preview &, const MMMovieSoundSchedule *, std::size_t scene, MM::Error &);
    void Statistics(MarcusAudioStats &stats);
    void Mute(bool muted);
    void SetTrackMix(bool actorSound, long actor, long style, bool muted, bool solo);
    void TrackMix(bool actorSound, long actor, long style, int &muted, int &solo, int &audible) const;
    void ResetMix();
    bool MixActive() const;
    void SetRate(double fps);
    // Advance one displayed frame only after its sounds, scrolling and waits
    // have been serviced. The host supplies elapsed milliseconds, so backend
    // timing can be exercised without an application window or UI events.
    bool PollFrame(MM::Preview &, int playing, double elapsed, int click, int &advance, MM::Error &);
    int PollMovie(const MM::Preview &, int scene, int playing, int loop, double elapsed, int click,
                  const MMPolledMovieServices &, MMPolledMovieResult *);
    MMPolledMovie &Cursor();
    bool Transitioning() const;
    bool PaletteAnimating() const;
    // Elapsed presentation time within this frame, or a negative incoming
    // transition remainder. User click-wait time is excluded.
    double FrameSeconds() const;
    int Transition() const;
    void PresentMovieFrame(int scene, MMPreviewOwnedFrame &);
    void InvalidateMovieFrame();
    void ForgetMovieFrame();
    bool Composite(MM::Preview &preview, bool authored, MMPreviewImage &image, MM::Error &error,
                   const std::uint32_t *hiddenCaption = nullptr, bool editDraft = false);
    int CaptionAt(const MarcusCaptionList *, int x, int y, const std::uint32_t *hiddenCaption) const;
    bool CaptionDraft(MMPreviewOwnedCaption &, MM::Error &);
    void ClearCaptionDraft();
    const MarcusCaptionStop *CaptionPositions(int &count, int &scroll) const;
    bool CaptionCaret(int offset);
    bool CaptionFontSample(const char *family, MarcusImage &image);
};
#endif
