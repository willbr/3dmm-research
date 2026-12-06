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

//
//	The studio scrollbar class.
//

const long kctsFps = 20;

#define StudioScrollbars_PAR BASE
typedef class StudioScrollbars *PStudioScrollbars;
#define kclsStudioScrollbars 'SSCB'
class StudioScrollbars : public StudioScrollbars_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM

  private:
    long _nfrmFirstOld;
    bool _fNoAutoadjust;

    int _btnAddsFrames = 0;
    struct ScrollCommandHost;

    //
    //	Private methods
    //
    long _CxScrollbar(long kidScrollbar, long kidThumb);

  protected:
    PTextGraphicsObject _ptgobFrame;
    PTextGraphicsObject _ptgobScene;

#ifdef SHOW_FPS
    // Frame descriptor
    struct FrameDescriptor
    {
        ulong ts;
        long cfrm;
    };

    PTextGraphicsObject _ptgobFps;
    FrameDescriptor _rgfdsc[kctsFps];
    long _itsNext;
#endif // SHOW_FPS

    PMovie _pmvie;
    StudioScrollbars(PMovie pmvie);

  public:
    //
    //	Constructors and destructors
    //
    static PStudioScrollbars PsscbNew(PMovie pmvie);
    ~StudioScrollbars(void);

    //
    //	Notification
    //
    virtual void Update(void);
    void SetMvie(PMovie pmvie);
    void StartNoAutoadjust(void);
    void EndNoAutoadjust(void)
    {
        AssertThis(0);
        _fNoAutoadjust = fFalse;
    }
    void SetSndFrame(bool fSoundInFrame);

    //
    //	Event handling
    //
    bool FCmdScroll(PCommand pcmd);
};

#endif // STDIOSCB_H
