#ifndef MARCUS_SOUND_EDIT_H
#define MARCUS_SOUND_EDIT_H
#include "movie_input.h"
#include "sound_catalog.h"
#include "sound_edit_core.h"
std::shared_ptr<MarcusMovieFile> MarcusPrepareSound(const char *path, int style);
void MarcusLoadSoundCatalog(MarcusSoundCatalog &, const char *directory);
std::shared_ptr<MarcusMovieFile> MarcusEditSceneSound(const char *base, const MMMovieSceneArchiveEdit *prior,
    MMMovieSceneArchiveEdit &draft, const MarcusSoundEditPlan &, const char *importPath, const char *libraryPath, MMU32 libraryChunk);
#endif
