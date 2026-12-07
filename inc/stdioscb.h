/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/*****************************************************************************\
 *
 *	stdioscb.h
 *
 *	Author: ******
 *	Date: March, 1995
 *
 *	This file contains the studio scrollbar class StudioScrollbars.
 *
\*****************************************************************************/

#ifndef STDIOSCB_H
#define STDIOSCB_H

#include "mm/movie_edit.h"

//
//	The studio scrollbar class.
//

#define StudioScrollbars_PAR BASE
typedef class StudioScrollbars *PStudioScrollbars;
#define kclsStudioScrollbars 'SSCB'
class StudioScrollbars : public StudioScrollbars_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM

  private:
    MMStudioScrollState _scrollState{};
    struct ScrollHost;
    struct SetupHost;

    // Once setup succeeds, the graphics tree owns these labels.
    PTextGraphicsObject _labels[MM_STUDIO_SCROLL_LABEL_COUNT]{};

  protected:
#ifdef SHOW_FPS
    MMStudioScrollFps _fps{};
#endif // SHOW_FPS

    PMovie _pmvie;
    StudioScrollbars(PMovie pmvie);

  public:
    //
    //	Constructors and destructors
    //
    static PStudioScrollbars PsscbNew(PMovie pmvie);
    ~StudioScrollbars(void) = default;

    //
    //	Notification
    //
    virtual void Update(void);
    void SetMvie(PMovie pmvie);
    void StartNoAutoadjust(void);
    void EndNoAutoadjust(void);
    void SetSndFrame(bool fSoundInFrame);

    //
    //	Event handling
    //
    bool FCmdScroll(PCommand pcmd);
};

#endif // STDIOSCB_H
