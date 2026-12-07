#ifndef MARCUS_CAPTION_EDIT_H
#define MARCUS_CAPTION_EDIT_H
#include "caption_catalog.h"

struct MarcusBundledFonts;

void MarcusReadCaptionFonts(MarcusCaptionList &, const MarcusBundledFonts *bundled);
void MarcusConfigureCaptionArchive(MarcusCaptionArchiveHost &, MMPrivateArchiveProfile &);
bool MarcusCheckCaptionCatalog(int status, int detail);
void MarcusCheckTextArchive(int status);
#endif
