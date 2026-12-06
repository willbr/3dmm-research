/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/******************************************************************************
    Author: ******
    Project: Socrates
    Review Status: Reviewed

    Include file for the scene sorter class

************************************************************ PETED ***********/

#ifndef SCNSORT_H
#define SCNSORT_H
#include "mm/studio_scene_sorter.h"

#define SceneSorter_PAR KidspaceGraphicObject
#define kclsSceneSorter 'SCRT'
typedef class SceneSorter *PSceneSorter;
class SceneSorter : public SceneSorter_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(SceneSorter)

  protected:
    MMStudioSceneSorter _sort{};
    PMovie _pmvie = nullptr;     // pointer to movie we're editing
    CompositeMovie _cmvi{};     // Composite movie
    PStudio _pstdio = nullptr;   // The Studio that instantiated me

  protected:
    struct SortHost;
    bool _FCommand(MMStudioSceneSortCommand, PCommand);

  public:
    SceneSorter(PGraphicsObjectBlock pgcb);
    ~SceneSorter(void);

    static PSceneSorter PscrtNew(long hid, PMovie pmvie, PStudio pstdio, PResourceCache prca);
    static bool FSceneSortMovie(long hid, PMovie pmvie);

    /* Command API */
    bool FCmdInit(PCommand pcmd);
    bool FCmdSelect(PCommand pcmd);
    bool FCmdInsert(PCommand pcmd);
    bool FCmdScroll(PCommand pcmd);
    bool FCmdNuke(PCommand pcmd);
    bool FCmdDismiss(PCommand pcmd);
    bool FCmdPortfolio(PCommand pcmd);
    bool FCmdTransition(PCommand pcmd);
};

/******************************************************************************

    MaskedBitmapGraphicsObject class -- wraps an MaskedBitmapMBMP in a GraphicsObject for display in the Scene Sorter

************************************************************ PETED ***********/

#define MaskedBitmapGraphicsObject_PAR GraphicsObject
#define kclsMaskedBitmapGraphicsObject 'GOMP'
typedef class MaskedBitmapGraphicsObject *PMaskedBitmapGraphicsObject;
class MaskedBitmapGraphicsObject : public MaskedBitmapGraphicsObject_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    /* REVIEW peted: do I need to declare a command map? */

  protected:
    PMaskedBitmapMBMP _pmbmp;

  public:
    MaskedBitmapGraphicsObject(PGraphicsObjectBlock pgcb);
    ~MaskedBitmapGraphicsObject(void)
    {
        AssertThis(0);
        ReleaseMaskedBitmap(&_pmbmp);
    }

    static PMaskedBitmapGraphicsObject PgompNew(PGraphicsObject pgobPar, long hid);
    static PMaskedBitmapGraphicsObject PgompFromHidScr(long hid);
    bool FSetMbmp(PMaskedBitmapMBMP pmbmp);

    /* Makes the MaskedBitmapGraphicsObject invisible to mouse actions */
    virtual bool FPtIn(long xp, long yp)
    {
        return fFalse;
    }
    virtual bool FPtInBounds(long xp, long yp)
    {
        return fFalse;
    }

    virtual void Draw(PGraphicsEnvironment pgnv, RC *prcClip);
};

#endif /* SCNSORT_H */
