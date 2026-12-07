#ifndef MARCUS_SOUND_EDIT_H
#define MARCUS_SOUND_EDIT_H
#include "movie_input.h"
#include "sound_catalog.h"
#include "sound_edit_core.h"
std::shared_ptr<MarcusMovieFile> MarcusPrepareSound(const char *path, int style);
void MarcusLoadSoundCatalog(MarcusSoundCatalog &, const char *directory);
const char *MarcusImportSceneSound(MMPrivateArchive *, const char *path, int style, MMU32 *sound);
#endif
