/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    tatr.h: Theater class

    Primary Author: ******
    Review Status: REVIEWED - any changes to this file must be reviewed!

    BASE ---> BaseCacheableObject ---> CommandHandler ---> Theater

***************************************************************************/
#ifndef TATR_H
#define TATR_H
#include "mm/studio_theater.h"

/****************************************
    The theater class
****************************************/
typedef class Theater *PTheater;
#define Theater_PAR CommandHandler
#define kclsTheater 'TATR'
class Theater : public Theater_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(Theater)

  protected:
    long _kidParent; // ID of gob parent of MovieView
    PMovie _pmvie = nullptr;    // Currently loaded movie

  protected:
    Theater(long hid) : CommandHandler(hid)
    {
    }
    bool _FInit(long kidParent);
    struct TheaterHost;
    bool _FControl(MMStudioTheaterCommand command, PCommand pcmd);

  public:
    static PTheater PtatrNew(long kidParent);
    static void Open(PTheater *owner, long kidParent);
    ~Theater(void);

    bool FCmdLoad(PCommand pcmd);
    bool FCmdPlay(PCommand pcmd);
    bool FCmdStop(PCommand pcmd);
    bool FCmdRewind(PCommand pcmd);

    PMovie Pmvie(void)
    {
        return _pmvie;
    }
};

#endif TATR_H
