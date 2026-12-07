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
    PWorld _pbwld;       // BRender world to draw actor in
    PTemplate _ptmpl;       // Template (or ThreeDText) of the actor being previewed
    PBody _pbody;       // Body of the actor being previewed
    MMStudioActorPreview _preview{};
    struct PreviewHost;
    long _celn;         // Current cel of action
    Clock _clok;         // To time cel cycling
    BLIT _blit;         // BRender light data
    BACT _bact;         // BRender light actor
    long _anid;         // Current action ID
    bool _fCycleCels;   // If cycling cels
    PResourceCache _prca;         // resource source (for cursors)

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
        return _anid;
    }
    long Celn(void)
    {
        return _celn;
    }
    void SetCycleCels(bool fOn);
    bool FIsCycleCels(void)
    {
        return _fCycleCels;
    }
    bool FDisplayCel(long celn);
    MMActorCostumeBatch Costumes() { return mm_studio_actor_preview_costumes(&_preview); }
};

#endif APE_H
