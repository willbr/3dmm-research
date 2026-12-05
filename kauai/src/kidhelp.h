/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Code for implementing help balloons in kidspace.

***************************************************************************/
#ifndef KIDHELP_H
#define KIDHELP_H
#include "mm/help_text.h"
#include "mm/help_display.h"
#include "mm/help_interaction.h"
#include "mm/help_balloon.h"
#include "mm/help_topic.h"

namespace Help {

using ScriptCompiler::PStringRegistry;

/***************************************************************************
    Help topic construction information.
***************************************************************************/
struct Topic
{
    ChunkNumber cnoBalloon;
    LegacyLong hidThis;
    LegacyLong hidTarget;
    ChunkNumber cnoScript;
    LegacyLong dxp;
    LegacyLong dyp;
    ChunkIdentification ckiSnd;
};
typedef Topic *PTopic;
const ByteOrderMask kbomHtop = 0xFFF00000;

inline MMHelpTopic BalloonTopicData(const Topic &p)
{
    return {p.cnoBalloon, p.hidThis, p.hidTarget, p.cnoScript, p.dxp, p.dyp, p.ckiSnd.ctg, p.ckiSnd.cno};
}

inline Topic BalloonTopicNative(const MMHelpTopic &p)
{
    return {p.balloon, p.hid, p.target, p.script, p.width, p.height, {p.sound_type, p.sound_number}};
}

// help topic on file
struct TopicFile
{
    short bo;
    short osk;
    Topic htop;
};

// edit control object
struct EditControl
{
    ChunkTagOrType ctg;  // kctgEditControl
    LegacyLong dxp; // width
};
static_assert(sizeof(Topic) == 32, "help topics must retain their stored size");
static_assert(sizeof(TopicFile) == 36, "help topic headers must retain their stored size");
static_assert(sizeof(EditControl) == 8, "help edit controls must retain their stored size");

/***************************************************************************
    Help text document
***************************************************************************/
enum
{
    ftxhdNil = 0,
    ftxhdCopyText = 1,
    ftxhdExpandStrings = 2,
};

typedef class TextDocument *PTextDocument;
#define TextDocument_PAR RichTextDocument
#define kclsTextDocument 'TXHD'
class TextDocument : public TextDocument_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM

  protected:
    enum
    {
        sprmGroup = 64, // grouped (hot) text - uses the AllocatedGroup
    };

    PResourceCache _prca;         // source of pictures and buttons
    MMHelpTopic _topic;
    struct HelpHost;
    struct DisplayHost;
    MMHelpDisplay _display;

    TextDocument(PResourceCache prca, PDocumentBase pdocb = pvNil, ulong grfdoc = fdocNil);
    ~TextDocument(void);

    bool _FReadResource(MMResourceCache *, ChunkTagOrType, ChunkNumber, PStringRegistry, ulong);
    virtual bool _FOpenArg(long icact, byte sprm, short bo, short osk);
    virtual bool _FGetObjectRc(long icact, byte sprm, PGraphicsEnvironment pgnv, PCHP pchp, RC *prc);
    virtual bool _FDrawObject(long icact, byte sprm, PGraphicsEnvironment pgnv, long *pxp, long yp, PCHP pchp, RC *prcClip);

  public:
    static PTextDocument PtxhdReadChunk(PResourceCache prca, MMResourceCache *source, ChunkTagOrType ctg,
                                       ChunkNumber cno, PStringRegistry pstrg = pvNil, ulong grftxhd = ftxhdExpandStrings);

    virtual bool FSaveToChunk(PChunkyFile pcfl, ChunkIdentification *pcki, bool fRedirectText = fFalse);
    bool FSaveHelpArchive(const MMMovieArchiveEditor &, const MMArchiveWriter &, ChunkIdentification *,
                          bool redirectText = false);

    bool FInsertPicture(ChunkNumber cno, void *pvExtra, long cbExtra, long cp, long ccpDel, PCHP pchp = pvNil,
                        ulong grfdoc = fdocUpdate);
    bool FInsertButton(ChunkNumber cno, ChunkNumber cnoTopic, void *pvExtra, long cbExtra, long cp, long ccpDel, PCHP pchp = pvNil,
                       ulong grfdoc = fdocUpdate);
    PResourceCache Prca(void)
    {
        return _prca;
    }
    bool FGroupText(long cp1, long cp2, byte bGroup, ChunkNumber cnoTopic = cnoNil, PString pstnTopic = pvNil);
    bool FGrouped(long cp, long *pcpMin = pvNil, long *pcpLim = pvNil, byte *pbGroup = pvNil, ChunkNumber *pcnoTopic = pvNil,
                  PString pstnTopic = pvNil);

    void GetHtop(PTopic phtop);
    void SetHtop(PTopic phtop);
    void HideButtons(bool fHide = fTrue)
    {
        mm_help_display_hide(&_display, fHide);
    }
};

/***************************************************************************
    A runtime DocumentDisplayGraphicsObject for a help topic.
***************************************************************************/
typedef class TopicGraphicsObject *PTopicGraphicsObject;
#define TopicGraphicsObject_PAR RichTextDocumentGraphicsObject
#define kclsTopicGraphicsObject 'TXHG'
class TopicGraphicsObject : public TopicGraphicsObject_PAR
{
    RTCLASS_DEC
    CMD_MAP_DEC(TopicGraphicsObject)

  protected:
    MMHelpInteraction _interaction;
    struct InteractionHost;
    struct BuildHost;
    PWorldOfKidspace _pwoks;

    TopicGraphicsObject(PWorldOfKidspace pwoks, PTextDocument ptxhd, PGraphicsObjectBlock pgcb);
    virtual bool _FInit(void);
    virtual bool _FRunScript(byte bGroup, ulong grfcust, long hidHit, achar ch, ChunkNumber cnoTopic = cnoNil,
                             LegacyLong *plwRet = pvNil);

  public:
    static PTopicGraphicsObject PtxhgNew(PWorldOfKidspace pwoks, PTextDocument ptxhd, PGraphicsObjectBlock pgcb);

    PTextDocument Ptxhd(void)
    {
        return (PTextDocument)_ptxtb;
    }
    virtual bool FPtIn(long xp, long yp);
    virtual bool FCmdTrackMouse(PCMD_MOUSE pcmd);
    virtual bool FCmdMouseMove(PCMD_MOUSE pcmd);
    virtual bool FCmdBadKey(PCMD_BADKEY pcmd);
    virtual bool FGroupFromPt(long xp, long yp, byte *pbGroup = pvNil, ChunkNumber *pcnoTopic = pvNil);
    virtual void DoHit(byte bGroup, ChunkNumber cnoTopic, ulong grfcust, long hidHit);
    virtual void SetCursor(ulong grfcust);
};

/***************************************************************************
    Help balloon.
***************************************************************************/
typedef class Balloon *PBalloon;
#define Balloon_PAR KidspaceGraphicObject
#define kclsBalloon 'HBAL'
class Balloon : public Balloon_PAR
{
    RTCLASS_DEC

  protected:
    MMHelpBalloon _balloon;
    struct BalloonHost;

    Balloon(GraphicsObjectBlock *pgcb);
    virtual void _SetGorp(PGraphicalObjectRepresentation pgorp, long dxp, long dyp);
    virtual bool _FInit(PWorldOfKidspace pwoks, PTextDocument ptxhd, Topic *phtop, PResourceCache prca);
    virtual bool _FSetTopic(PTextDocument ptxhd, PTopic phtop, PResourceCache prca);

  public:
    static PBalloon PhbalCreate(PWorldOfKidspace pwoks, PGraphicsObject pgobPar, PResourceCache prca, ChunkNumber cnoTopic, PTopic phtop = pvNil);
    static PBalloon PhbalNew(PWorldOfKidspace pwoks, PGraphicsObject pgobPar, PResourceCache prca, PTextDocument ptxhd, PTopic phtop = pvNil);

    virtual bool FSetTopic(PTextDocument ptxhd, PTopic phtop, PResourceCache prca);
};

/***************************************************************************
    Help balloon button.
***************************************************************************/
typedef class BalloonButton *PBalloonButton;
#define BalloonButton_PAR KidspaceGraphicObject
#define kclsBalloonButton 'HBTN'
class BalloonButton : public BalloonButton_PAR
{
    RTCLASS_DEC

  protected:
    BalloonButton(GraphicsObjectBlock *pgcb);

    MMHelpButton _button;
    struct ButtonHost;

  public:
    static PBalloonButton PhbtnNew(PWorldOfKidspace pwoks, PGraphicsObject pgobPar, long hid, ChunkNumber cno, PResourceCache prca, byte bGroup, ChunkNumber cnoTopic,
                          long xpLeft, long ypBottom);

    virtual bool FPtIn(long xp, long yp);
    virtual bool FCmdClicked(PCMD_MOUSE pcmd);
};

} // end of namespace Help

#endif //! KIDHELP_H
