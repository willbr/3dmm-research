/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
#ifndef STUDIO_PORTF_H
#define STUDIO_PORTF_H
#include "kauai_core.h"

/***************************************************************************

    Portfolio related includes.

    Primary Author: ******
    Review Status: Not yet reviewed

***************************************************************************/

// Top level portoflio routines.
bool FPortOpenCommand(LegacyLong kind, LegacyLong soundTarget, LegacyLong directory);
bool FPortGetFniMovieOpen(Filename *pfni);
bool FPortGetFniMovieSave(Filename *pfni, LegacyLong filterLabel, LegacyLong filterPattern, LegacyLong title,
                          achar *defaultExtension, PString defaultName);
bool FPortGetFniOpen(Filename *pfni, achar *lpstrFilter, achar *lpstrTitle, Filename *pfniInitialDir,
                     LegacyUlong grfPrevType, ChunkNumber cnoWave);

enum
{
    fpfNil = 0x0000,
    fpfPortPrevMovie = 0x0001,
    fpfPortPrevSound = 0x0002,
    fpfPortPrevTexture = 0x0004
};

#endif
