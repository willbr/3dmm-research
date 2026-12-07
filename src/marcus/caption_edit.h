#ifndef MARCUS_CAPTION_EDIT_H
#define MARCUS_CAPTION_EDIT_H
#include "movie_input.h"
#include "caption_catalog.h"

struct MMPreviewOwnedCaption;

void MarcusReadCaptionFonts(MarcusCaptionList &, const MarcusBundledFonts *bundled);
MarcusCaptionList *MarcusReadLiveCaptions(const MarcusCaptionLive &, const MMMovieSceneDefinitions &,
    const MMPreviewSession &, const std::filesystem::path *authored, const std::function<bool()> &cancel);
void MarcusDraftCaption(const std::filesystem::path &path, const MarcusCaptionList &list, int index,
                        const MarcusCaptionOptions &options, const char *text, MMPreviewOwnedCaption &);
struct MMMovieSceneArchiveEdit;
std::shared_ptr<MarcusMovieFile> MarcusWriteCaption(const std::filesystem::path &base, const MMMovieSceneArchiveEdit *prior,
    MMU32 &draftScene, const MarcusCaptionList &list, int index, const MarcusCaptionOptions *options, const char *text);
void MarcusCheckTextArchive(int status);
#endif
