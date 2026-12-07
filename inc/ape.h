/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    ape.h: Actor preview entity

    Primary Author: ******
    Review Status: REVIEWED - any changes to this file must be reviewed!

    BASE ---> CommandHandler ---> GraphicsObject ---> ActorPreviewEntity

***************************************************************************/
#ifndef APE_H
#define APE_H

#include "mm/studio_text_easel.h"
#include "mm/studio_actor_easel.h"

/****************************************
    Actor preview entity class
****************************************/
typedef class ActorPreviewEntity *PActorPreviewEntity;
#define ActorPreviewEntity_PAR GraphicsObject
#define kclsActorPreviewEntity 'APE'
class ActorPreviewEntity : public ActorPreviewEntity_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(ActorPreviewEntity)

  protected:
    PWorld _pbwld = nullptr;
    PTemplate _ptmpl = nullptr;
    PBody _pbody = nullptr;
    MMStudioActorPreview _preview{};
    struct PreviewHost;
    Clock _clok;
    BLIT _blit{};
    BACT _bact{};
    PResourceCache _prca = nullptr;

  protected:
    ActorPreviewEntity(PGraphicsObjectBlock pgcb);
    bool _FInit(PTemplate ptmpl, PBodyCostume pcost, long anid, bool fCycleCels, PResourceCache prca);
    void _SetView(MMStudioPreviewView, const unsigned short *angles = nullptr);
    void _SetScale(void);
    void _UpdateView(void);
    MMI32 _HitSet(long x, long y);

  public:
    static PActorPreviewEntity PapeNew(PGraphicsObjectBlock pgcb, PTemplate ptmpl, PBodyCostume pcost, long anid, bool fCycleCels, PResourceCache prca = pvNil);
    ~ActorPreviewEntity();

    void SetTool(MMStudioPreviewTool tool) { _preview.tool = tool; }

    bool FSetAction(long anid);
    bool FCmdNextCel(PCommand pcmd);

    void SetCustomView(BRA xa, BRA ya, BRA za);
    void ChangeView(void);
    virtual void Draw(PGraphicsEnvironment pgnv, RC *prcClip);
    virtual bool FCmdMouseMove(PCMD_MOUSE pcmd);
    virtual bool FCmdTrackMouse(PCMD_MOUSE pcmd);

    bool FChangeTdt(PString pstn, long tdts, PTAG ptagTdf);
    bool FSetTdtMtrl(PTAG ptagMtrl);
    bool FGetTdtMtrlCno(ChunkNumber *pcno);

    MMStudioTextStyle TextStyle();
    long Anid(void)
    {
        return _preview.action;
    }
    long Celn(void)
    {
        return _preview.cel;
    }
    void SetCycleCels(bool fOn);
    bool FIsCycleCels(void)
    {
        return _preview.cycling != 0;
    }
    bool FDisplayCel(long celn);
    MMActorCostumeBatch Costumes() { return mm_studio_actor_preview_costumes(&_preview); }
};

#endif APE_H
