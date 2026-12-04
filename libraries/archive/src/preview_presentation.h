#ifndef MM_PREVIEW_PRESENTATION_H
#define MM_PREVIEW_PRESENTATION_H
#include "mm/preview.h"
#include "mm/movie_session.h"
#include "soc_core.h"
struct MMPreviewSession;
struct MMPreviewSessionPresentationHost;
namespace MM
{
namespace Internal
{
PreviewPresentationOutput PresentationCollector(PreviewPresentation &);
const MMPreviewSessionPresentationHost &SessionPresentationHost();
bool ReadSessionPresentation(const MMPreviewSession &, Id, int mode, const MMPreviewOwnedPresentationOutput &);
bool ReadSessionPresentation(const MMPreviewSession &, Id, int mode, const PreviewPresentationOutput &);
int LoadSessionPlaybackPresentation(MMPreviewSession &);
bool ReadPresentation(const MMMovieSessionGraph &, ChunkNumber scene,
                      PreviewPresentation &output, bool soundSheet = false, bool includeCaptions = false);
bool ReadPresentation(PChunkyFile file, ChunkNumber scene, PreviewPresentation &output, bool soundSheet = false,
                      bool includeCaptions = false);
bool ReadAudio(PChunkyFile file, ChunkTagOrType type, ChunkNumber sound, PreviewAudio &output);
} // namespace Internal
} // namespace MM
#endif
