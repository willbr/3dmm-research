/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    esl.h: Easel classes

    Primary Author: ******
    Review Status: REVIEWED - any changes to this file must be reviewed!

    BASE ---> CommandHandler ---> GraphicsObject ---> KidspaceGraphicObject ---> Easel (generic easel)
                                          |
                                          +---> EaselText (text easel)
                                          |
                                          +---> EaselC (costume easel)
                                          |
                                          +---> EaselListen (listener easel)
                                          |
                                          +---> EaselRecord (sound recording easel)

***************************************************************************/
#ifndef Easel_H
#define Easel_H

#include "mm/studio_easel.h"
#include "mm/studio_listener.h"
#include "mm/studio_recorder.h"

// Function to build a GraphicsObjectBlock to construct a child under a parent
bool FBuildGcb(PGraphicsObjectBlock pgcb, long kidParent, long kidChild);

// Function to set a KidspaceGraphicObject to a different state
void SetGokState(long kid, long st);

/*****************************
    The generic easel class
*****************************/
typedef class Easel *PEasel;
#define Easel_PAR KidspaceGraphicObject
#define kclsEasel 'ESL'
class Easel : public Easel_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(Easel)

    MMStudioEaselActivation _activation{};
    struct Host;

  protected:
    Easel(PGraphicsObjectBlock pgcb) : KidspaceGraphicObject(pgcb)
    {
    }
    bool _FInit(PResourceCache prca, long kidEasel);
    template <class T, class Allocate, class Initialize>
    static T *_Open(long kidParent, long kidEasel, Allocate allocate, Initialize initialize);
    virtual bool _FAcceptChanges(bool *pfDismissEasel)
    {
        return fTrue;
    }

  public:
    static PEasel PeslNew(PResourceCache prca, long kidParent, long hidEasel);
    ~Easel(void);

    bool FCmdDismiss(PCommand pcmd); // Handles both OK and Cancel
};

typedef class EaselText *PEaselText; // SpletterNameEditor needs this
/****************************************
    Spletter Name Editor class.  It's
    derived from EditControlSingleLine, which is a Kauai
    single-line edit control
****************************************/
typedef class SpletterNameEditor *PSpletterNameEditor;
#define SpletterNameEditor_PAR EditControlSingleLine
#define kclsSpletterNameEditor 'SNE'
class SpletterNameEditor : public SpletterNameEditor_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM

  protected:
    PEaselText _peslt; // easel to notify when text changes

  protected:
    SpletterNameEditor(PEditParameter pedpar) : EditControlSingleLine(pedpar)
    {
    }

  public:
    static PSpletterNameEditor PsneNew(PEditParameter pedpar, PEaselText peslt, PString pstnInit);
    virtual bool FReplace(achar *prgch, long cchIns, long ich1, long ich2, long gin);
};

/****************************************
    The text easel class
****************************************/
typedef class EaselText *PEaselText;
#define EaselText_PAR Easel
#define kclsEaselText 'ESLT'
class EaselText : public EaselText_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(EaselText)

  protected:
    PMovie _pmvie; // Movie that this ThreeDText is in
    PActor _pactr; // Actor of this ThreeDText, or pvNil for new ThreeDText
    PActorPreviewEntity _pape;   // Actor Preview Entity
    PSpletterNameEditor _psne;   // Spletter Name Editor
    PResourceCache _prca;   // Resource source for cursors
    PShuffler _psflMtrl;
    PBrowserContentList _pbclMtrl;
    PShuffler _psflTdf;
    PBrowserContentList _pbclTdf;
    PShuffler _psflTdts;
    struct TextHost;

  protected:
    EaselText(PGraphicsObjectBlock pgcb) : Easel(pgcb)
    {
    }
    bool _FInit(PResourceCache prca, long kidEasel, PMovie pmvie, PActor pactr, PString pstnNew, long tdtsNew, PTAG ptagTdfNew);
    virtual bool _FAcceptChanges(bool *pfDismissEasel);

  public:
    static PEaselText PesltNew(PResourceCache prca, PMovie pmvie, PActor pactr, PString pstnNew = pvNil, long tdtsNew = tdtsNil,
                          PTAG ptagTdfNew = pvNil);
    ~EaselText(void);

    bool FCmdRotate(PCommand pcmd);
    bool FCmdTransmogrify(PCommand pcmd);
    bool FCmdStartPopup(PCommand pcmd);
    bool FCmdSetStyle(PCommand pcmd);

    bool FTextChanged(PString pstn);
};

/********************************************
    The actor easel (costume changer) class
********************************************/
typedef class EaselActor *PEaselActor;
#define EaselActor_PAR Easel
#define kclsEaselActor 'ESLA'
class EaselActor : public EaselActor_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(EaselActor)

  protected:
    PActor _pactr = nullptr;
    PActorPreviewEntity _pape = nullptr;
    PEditControlSingleLine _pedsl = nullptr;
    struct ActorEaselHost;

  protected:
    EaselActor(PGraphicsObjectBlock pgcb) : Easel(pgcb)
    {
    }
    bool _FInit(PResourceCache prca, long kidEasel, PMovie pmvie, PActor pactr);
    virtual bool _FAcceptChanges(bool *pfDismissEasel);

  public:
    static PEaselActor PeslaNew(PResourceCache prca, PMovie pmvie, PActor pactr);
    ~EaselActor(void);

    bool FCmdRotate(PCommand pcmd);
    bool FCmdTool(PCommand pcmd);
};

/****************************************
    The listener easel class
****************************************/
typedef class EaselListen *PEaselListen;
#define EaselListen_PAR Easel
#define kclsEaselListen 'ESLL'
class EaselListen : public EaselListen_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(EaselListen)

  protected:
    PMovie _pmvie = nullptr;
    PScene _pscen = nullptr;
    PActor _pactr = nullptr;
    MMStudioListener _listener{};
    struct ListenerHost;

  protected:
    EaselListen(PGraphicsObjectBlock pgcb) : Easel(pgcb)
    {
    }

    bool _FInit(PResourceCache prca, long kidEasel, PMovie pmvie, PActor pactr);
    virtual bool _FAcceptChanges(bool *pfDismissEasel);

  public:
    static PEaselListen PesllNew(PResourceCache prca, PMovie pmvie, PActor pactr);
    ~EaselListen(void);

    bool FCmdVlm(PCommand pcmd);
    bool FCmdPlay(PCommand pcmd);
};

/****************************************
    The sound recording easel class
****************************************/
typedef class EaselRecord *PEaselRecord;
#define EaselRecord_PAR Easel
#define kclsEaselRecord 'ESLR'
class EaselRecord : public EaselRecord_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(EaselRecord)

  protected:
    PMovie _pmvie = nullptr;
    PEditControlSingleLine _pedsl = nullptr;
    PSoundRecorder _psrec = nullptr;
    Clock _clok;
    MMStudioRecorder _recorder{};
    struct RecorderHost;
    struct RecordingFileHost;

  protected:
    EaselRecord(PGraphicsObjectBlock pgcb) : Easel(pgcb), _clok(HidUnique())
    {
    }
    bool _FInit(PResourceCache prca, long kidEasel, PMovie pmvie, bool fSpeech, PString pstnNew);
    virtual bool _FAcceptChanges(bool *pfDismissEasel);

  public:
    static PEaselRecord PeslrNew(PResourceCache prca, PMovie pmvie, bool fSpeech, PString pstnNew);
    ~EaselRecord(void);

    bool FCmdRecord(PCommand pcmd);
    bool FCmdPlay(PCommand pcmd);
    bool FCmdUpdateMeter(PCommand pcmd);
};

#endif Easel_H
