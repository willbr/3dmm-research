/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    splot.h: Splot machine class

    Primary Author: ******
    Review Status: Reviewed

***************************************************************************/

#include "mm/studio_splot.h"

#define SplotMachine_PAR KidspaceGraphicObject
typedef class SplotMachine *PSplotMachine;
#define kclsSplotMachine 'splt'
class SplotMachine : public SplotMachine_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(SplotMachine)

  private:
    /* The movie */
    PMovie _pmvie = nullptr;

    PBrowserContentList _catalogs[MM_STUDIO_SPLOT_ASSET_COUNT]{};
    MMStudioSplot _splot{};
    PDynamicArray _pglclrSav = nullptr;

    struct SplotHost;
    explicit SplotMachine(PGraphicsObjectBlock pgcb);

  public:
    ~SplotMachine(void);
    static PSplotMachine PsplotNew(long hidPar, long hid, PResourceCache prca);

    bool FCmdInit(PCommand pcmd);
    bool FCmdSplot(PCommand pcmd);
    bool FCmdUpdate(PCommand pcmd);
    bool FCmdDismiss(PCommand pcmd);

    PMovie Pmvie(void)
    {
        return _pmvie;
    }
};
