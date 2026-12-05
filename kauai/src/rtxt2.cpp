/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Rich text document and associated DocumentDisplayGraphicsObject, continued

***************************************************************************/
#include "rich_text_layout.h"
#include "frame.h"
#include "clipboard_view_host.h"
#include "document_storage_host.h"
#include "text_selection_host.h"
#include "mm/text_copy.h"
ASSERTNAME

RTCLASS(TextRuler)

const long kdxpMax = 0x01000000;

/***************************************************************************
    Character run data.
***************************************************************************/
// The native UI and Marcus share the same formatter through different hosts.
struct NativeTextLayoutHost
{
    using Character = achar;
    using CharacterProperties = CHP;
    using ParagraphProperties = PAP;
    using Rectangle = RC;
    PTextDocumentBase document;
    PGraphicsEnvironment graphics;
    long CpMac()
    {
        return document->CpMac();
    }
    bool FMinPara(long cp)
    {
        return document->FMinPara(cp);
    }
    void FetchRgch(long cp, long count, achar *text)
    {
        document->FetchRgch(cp, count, text);
    }
    unsigned long Flags(achar ch)
    {
        return GrfchFromCh(ch);
    }
    long Offset(const CHP &chp)
    {
        return chp.dypOffset;
    }
    void SetFont(const CHP &chp)
    {
        graphics->SetFont(chp.onn, chp.grfont, chp.dypFont, tahLeft, tavBaseline);
    }
    void WarmFont()
    {
#ifndef SOC_BUG_1500
        achar ch = kchSpace;
        graphics->DrawRgch(&ch, 1, 0, 0);
#endif
    }
    void GetRcFromRgch(RC *rc, achar *text, long count)
    {
        graphics->GetRcFromRgch(rc, text, count);
    }
    bool FGetObjectRc(long cp, CHP *chp, RC *rc)
    {
        return document->FGetObjectRc(cp, graphics, chp, rc);
    }
};
using CHRD = KauaiTextLayout::RunData;
class CHR : public KauaiTextLayout::CharacterRun<NativeTextLayoutHost>
{
    NativeTextLayoutHost host;

  public:
    void Init(CHP *chp, PAP *pap, PTextDocumentBase document, PGraphicsEnvironment graphics, long first, long limit,
              long x, long width, long stop)
    {
        host.document = document;
        host.graphics = graphics;
        CharacterRun::Init(chp, pap, &host, first, limit, x, width, stop);
    }
};

/***************************************************************************
    Constructor for the text document display GraphicsObject.
***************************************************************************/
TextDocumentGraphicsObject::TextDocumentGraphicsObject(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb)
    : TextDocumentGraphicsObject_PAR(ptxtb, pgcb)
{
    AssertBaseThis(0);
    _ptxtb = ptxtb;
    _fMark = (kginMark == pgcb->_gin || kginDefault == pgcb->_gin && kginMark == GraphicsObject::GinDefault());
    _pgnv = pvNil;
}

/***************************************************************************
    Destructor for TextDocumentGraphicsObject.
***************************************************************************/
TextDocumentGraphicsObject::~TextDocumentGraphicsObject(void)
{
    AssertBaseThis(0);
    ReleasePpo(&_pgllin);
    ReleasePpo(&_pgnv);
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a TextDocumentGraphicsObject.
***************************************************************************/
void TextDocumentGraphicsObject::AssertValid(LegacyUlong grf)
{
    TextDocumentGraphicsObject_PAR::AssertValid(0);
    AssertPo(_pgllin, 0);
    AssertIn(_ilinInval, 0, _pgllin->IvMac() + 1);
    AssertPo(_pgnv, 0);
    AssertNilOrPo(_ptrul, 0);
    // REVIEW shonk: TextDocumentGraphicsObject::AssertValid: fill out.
}

/***************************************************************************
    Mark memory for the TextDocumentGraphicsObject.
***************************************************************************/
void TextDocumentGraphicsObject::MarkMem(void)
{
    AssertValid(0);
    TextDocumentGraphicsObject_PAR::MarkMem();
    MarkMemObj(_pgllin);
    MarkMemObj(_pgnv);
}
#endif // DEBUG

/***************************************************************************
    Initialize the text document display gob.
***************************************************************************/
bool TextDocumentGraphicsObject::_FInit(void)
{
    AssertBaseThis(0);
    PGraphicsPort pgpt;

    if (!TextDocumentGraphicsObject_PAR::_FInit())
        return fFalse;
    if (pvNil == (_pgllin = DynamicArray::PglNew(size(LIN))))
        return fFalse;

    // Allocate the GraphicsEnvironment for formatting. Use an offscreen one iff _fMark
    // is set.
    if (_fMark)
    {
        RC rc(0, 0, 1, 1);

        if (pvNil == (pgpt = GraphicsPort::PgptNewOffscreen(&rc, 8)))
            return fFalse;
    }
    else
    {
        pgpt = Pgpt();
        pgpt->AddRef();
    }

    _pgnv = NewObj GraphicsEnvironment(this, pgpt);
    ReleasePpo(&pgpt);

    if (pvNil == _pgnv)
        return fFalse;

    _pgllin->SetMinGrow(20);
    _ilinDisp = 0;
    _cpDisp = 0;
    _dypDisp = 0;
    _ilinInval = 0;
    if (_DxpDoc() > 0)
    {
        long cpMac = _ptxtb->CpMac();
        _Reformat(0, cpMac, cpMac);
    }

    AssertThis(0);
    return fTrue;
}

/***************************************************************************
    Deactivate the TextDocumentGraphicsObject - turn off the selection.
***************************************************************************/
void TextDocumentGraphicsObject::_Activate(bool fActive)
{
    AssertThis(0);

    TextDocumentGraphicsObject_PAR::_Activate(fActive);
    if (!fActive)
        _SwitchSel(fFalse, kginSysInval);
}

/***************************************************************************
    Get the LIN for the given ilin.  If ilin is past the end of _pgllin,
    _CalcLine is called repeatedly and new lines are added to _pgllin.
    The actual index of the returned line is put in *pilinActual (if not nil).
***************************************************************************/
void TextDocumentGraphicsObject::_FetchLin(long ilin, LIN *plin, long *pilinActual)
{
    AssertThis(0);
    AssertIn(ilin, 0, kcbMax);
    AssertVarMem(plin);
    AssertNilOrVarMem(pilinActual);

    long cpLim, cpMac;
    long dypTot;
    LIN *qlin;
    bool fAdd;
    long ilinLim = LwMin(_pgllin->IvMac(), ilin + 1);

    if (pvNil != pilinActual)
        *pilinActual = ilin;

    if (_ilinInval < ilinLim)
    {
        qlin = (LIN *)_pgllin->QvGet(_ilinInval);
        if (_ilinInval == 0)
        {
            cpLim = 0;
            dypTot = 0;
        }
        else
        {
            qlin--;
            cpLim = qlin->cpMin + qlin->ccp;
            dypTot = qlin->dypTot + qlin->dyp;
            qlin++;
        }

        // adjust LINs up to ilinLim
        for (; _ilinInval < ilinLim; _ilinInval++, qlin++)
        {
            qlin->cpMin = cpLim;
            qlin->dypTot = dypTot;
            cpLim += qlin->ccp;
            dypTot += qlin->dyp;
        }
    }
    Assert(_ilinInval >= ilinLim, 0);

    if (ilin < _ilinInval)
    {
        *plin = *(LIN *)_pgllin->QvGet(ilin);
        return;
    }

    Assert(ilinLim == _pgllin->IvMac(), 0);
    if (ilinLim == 0)
    {
        cpLim = 0;
        dypTot = 0;
        ClearPb(plin, size(LIN));
    }
    else
    {
        // get the LIN in case we don't actuall calc any lines below
        *plin = *(LIN *)_pgllin->QvGet(ilinLim - 1);
        cpLim = plin->cpMin + plin->ccp;
        dypTot = plin->dypTot + plin->dyp;
    }

    cpMac = _ptxtb->CpMac();
    fAdd = fTrue;
    for (; ilinLim <= ilin && cpLim < cpMac; ilinLim++)
    {
        _CalcLine(cpLim, dypTot, plin);
        fAdd = fAdd && _pgllin->FAdd(plin);
        cpLim += plin->ccp;
        dypTot += plin->dyp;
    }
    _ilinInval = _pgllin->IvMac();
    if (pvNil != pilinActual)
        *pilinActual = ilinLim - 1;
}

/***************************************************************************
    Find the LIN that contains the given cpFind. pilin and/or plin can be nil.
    If fCalcLines is false, we won't calculate any new lines and the
    returned LIN may be before cpFind.
***************************************************************************/
void TextDocumentGraphicsObject::_FindCp(long cpFind, LIN *plin, long *pilin, bool fCalcLines)
{
    AssertThis(0);
    AssertIn(cpFind, 0, _ptxtb->CpMac());
    AssertNilOrVarMem(pilin);
    AssertNilOrVarMem(plin);

    LIN *qlin;
    LIN lin;
    long dypTot;
    long cpLim;
    long ilinMac;
    bool fAdd;

    // get the starting cp and dypTot values for _ilinInval
    qlin = (LIN *)_pgllin->QvGet(_ilinInval);
    if (_ilinInval == 0)
    {
        cpLim = 0;
        dypTot = 0;
    }
    else
    {
        qlin--;
        cpLim = qlin->cpMin + qlin->ccp;
        dypTot = qlin->dypTot + qlin->dyp;
        qlin++;
    }

    if (cpFind < cpLim)
    {
        // do a binary search to find the LIN containing cpFind
        long ivMin, ivLim, iv;

        for (ivMin = 0, ivLim = _ilinInval; ivMin < ivLim;)
        {
            iv = (ivMin + ivLim) / 2;
            qlin = (LIN *)_pgllin->QvGet(iv);
            if (cpFind < qlin->cpMin)
                ivLim = iv;
            else if (cpFind >= qlin->cpMin + qlin->ccp)
                ivMin = iv + 1;
            else
            {
                if (pvNil != pilin)
                    *pilin = iv;
                if (pvNil != plin)
                    *plin = *qlin;
                return;
            }
        }

        Bug("Invalid LINs");
        cpLim = 0;
        dypTot = 0;
        _ilinInval = 0;
    }

    Assert(cpFind >= cpLim, "why isn't cpFind >= cpLim?");
    if (_ilinInval < (ilinMac = _pgllin->IvMac()))
    {
        // adjust LINs up to cpFind
        qlin = (LIN *)_pgllin->QvGet(_ilinInval);
        for (; _ilinInval < ilinMac && cpFind >= cpLim; _ilinInval++, qlin++)
        {
            qlin->cpMin = cpLim;
            qlin->dypTot = dypTot;
            cpLim += qlin->ccp;
            dypTot += qlin->dyp;
        }

        if (cpFind < cpLim)
        {
            AssertIn(cpFind, qlin[-1].cpMin, cpLim);
            if (pvNil != pilin)
                *pilin = _ilinInval - 1;
            if (pvNil != plin)
                *plin = qlin[-1];
            return;
        }
    }
    Assert(_ilinInval == ilinMac, "why isn't _ilinInval == ilinMac?");
    Assert(cpFind >= cpLim, "why isn't cpFind >= cpLim?");

    if (!fCalcLines)
    {
        if (pvNil != pilin)
            *pilin = ilinMac - (ilinMac > 0);
        if (pvNil != plin)
        {
            if (ilinMac > 0)
                *plin = *(LIN *)_pgllin->QvGet(ilinMac - 1);
            else
                ClearPb(plin, size(LIN));
        }
        return;
    }

    // have to calculate some lines
    for (fAdd = fTrue; cpFind >= cpLim; ilinMac++)
    {
        _CalcLine(cpLim, dypTot, &lin);
        fAdd = fAdd && _pgllin->FAdd(&lin);
        cpLim += lin.ccp;
        dypTot += lin.dyp;
    }
    _ilinInval = _pgllin->IvMac();

    if (pvNil != pilin)
        *pilin = ilinMac - 1;
    if (pvNil != plin)
        *plin = lin;
}

/***************************************************************************
    Find the LIN that contains the given dypFind value (measured from the top
    of the document). pilin and/or plin can be nil.
    If fCalcLines is false, we won't calculate any new lines and the
    returned LIN may be before dypFind.
***************************************************************************/
void TextDocumentGraphicsObject::_FindDyp(long dypFind, LIN *plin, long *pilin, bool fCalcLines)
{
    AssertThis(0);
    AssertIn(dypFind, 0, kcbMax);
    AssertNilOrVarMem(pilin);
    AssertNilOrVarMem(plin);

    LIN *qlin;
    LIN lin;
    long dypTot;
    long cpLim, cpMac;
    long ilinMac;
    bool fAdd;

    // get the starting cp and dypTot values for _ilinInval
    qlin = (LIN *)_pgllin->QvGet(_ilinInval);
    if (_ilinInval == 0)
    {
        cpLim = 0;
        dypTot = 0;
    }
    else
    {
        qlin--;
        cpLim = qlin->cpMin + qlin->ccp;
        dypTot = qlin->dypTot + qlin->dyp;
        qlin++;
    }

    if (dypFind < dypTot)
    {
        // do a binary search to find the LIN containing dypFind
        long ivMin, ivLim, iv;

        for (ivMin = 0, ivLim = _ilinInval; ivMin < ivLim;)
        {
            iv = (ivMin + ivLim) / 2;
            qlin = (LIN *)_pgllin->QvGet(iv);
            if (dypFind < qlin->dypTot)
                ivLim = iv;
            else if (dypFind >= qlin->dypTot + qlin->dyp)
                ivMin = iv + 1;
            else
            {
                if (pvNil != pilin)
                    *pilin = iv;
                if (pvNil != plin)
                    *plin = *qlin;
                return;
            }
        }

        Bug("Invalid LINs");
        cpLim = 0;
        dypTot = 0;
        _ilinInval = 0;
    }

    Assert(dypFind >= dypTot, "why isn't dypFind >= dypTot?");
    if (_ilinInval < (ilinMac = _pgllin->IvMac()))
    {
        // adjust LINs up to cp
        qlin = (LIN *)_pgllin->QvGet(_ilinInval);
        for (; _ilinInval < ilinMac && dypFind >= dypTot; _ilinInval++, qlin++)
        {
            qlin->cpMin = cpLim;
            qlin->dypTot = dypTot;
            cpLim += qlin->ccp;
            dypTot += qlin->dyp;
        }

        if (dypFind < dypTot)
        {
            AssertIn(dypFind, qlin[-1].dypTot, dypTot);
            if (pvNil != pilin)
                *pilin = _ilinInval - 1;
            if (pvNil != plin)
                *plin = qlin[-1];
            return;
        }
    }
    Assert(_ilinInval == ilinMac, "why isn't _ilinInval == ilinMac?");
    Assert(dypFind >= dypTot, "why isn't dypFind >= dypTot?");

    if (!fCalcLines)
    {
        if (pvNil != pilin)
            *pilin = ilinMac - (ilinMac > 0);
        if (pvNil != plin)
        {
            if (ilinMac > 0)
                *plin = *(LIN *)_pgllin->QvGet(ilinMac - 1);
            else
                ClearPb(plin, size(LIN));
        }
        return;
    }

    cpMac = _ptxtb->CpMac();
    if (cpLim >= cpMac)
    {
        if (pvNil != plin)
        {
            // Get a valid lin.
            if (ilinMac > 0)
                _pgllin->Get(ilinMac - 1, &lin);
            else
                ClearPb(&lin, size(LIN));
        }
        _ilinInval = ilinMac;
    }
    else
    {
        Assert(dypFind >= dypTot && cpLim < cpMac, 0);
        for (fAdd = fTrue; dypFind >= dypTot && cpLim < cpMac; ilinMac++)
        {
            _CalcLine(cpLim, dypTot, &lin);
            fAdd = fAdd && _pgllin->FAdd(&lin);
            cpLim += lin.ccp;
            dypTot += lin.dyp;
        }
        _ilinInval = _pgllin->IvMac();
    }

    if (pvNil != pilin)
        *pilin = ilinMac - 1;
    if (pvNil != plin)
        *plin = lin;
}

/***************************************************************************
    Recalculate the _pgllin after an edit.  Sets *pyp, *pdypIns, *pdypDel
    to indicate the vertical display space that was affected.
***************************************************************************/
void TextDocumentGraphicsObject::_Reformat(long cp, long ccpIns, long ccpDel, long *pyp, long *pdypIns, long *pdypDel)
{
    AssertThis(0);
    AssertIn(cp, 0, _ptxtb->CpMac());
    AssertIn(ccpIns, 0, _ptxtb->CpMac() - cp + 1);
    AssertIn(ccpDel, 0, kcbMax);
    AssertNilOrVarMem(pyp);
    AssertNilOrVarMem(pdypIns);
    AssertNilOrVarMem(pdypDel);

    long ypDel, dypDel, dypIns, dypCur;
    long ccp, cpCur, cpNext, cpMac;
    long ilin, ilinOld;
    LIN linOld, lin, linT;

    _fClear = _ptxtb->AcrBack() == kacrClear;
    _fXpValid = fFalse;
    cpMac = _ptxtb->CpMac();

    // Find the LIN that contains cp (if there is one) - don't calc any lines
    // to get the LIN.
    _FindCp(cp, &linOld, &ilinOld, fFalse);

    if (cp >= linOld.cpMin + linOld.ccp)
    {
        // the LIN for this cp was not cached - recalc from the beginning of
        // the last lin.
        ccpIns += cp - linOld.cpMin;
        ccpDel += cp - linOld.cpMin;
        cp = linOld.cpMin;
    }
    AssertIn(cp, linOld.cpMin, linOld.cpMin + linOld.ccp + (linOld.ccp == 0));

    // make sure the previous line is formatted correctly
    if (ilinOld > 0 && !_ptxtb->FMinPara(linOld.cpMin))
    {
        _FetchLin(ilinOld - 1, &lin);
        _CalcLine(lin.cpMin, lin.dypTot, &linT);
        if (linT.ccp != lin.ccp)
        {
            // edit affected previous line - so start
            // formatting from there
            ilinOld--;
            linOld = lin;
        }
    }
    AssertIn(cp, linOld.cpMin, cpMac);

    // remove deleted lines
    Assert(ilinOld <= _ilinInval, 0);
    _ilinInval = ilinOld;
    for (ccp = dypDel = 0; linOld.cpMin + ccp <= cp + ccpDel && ilinOld < _pgllin->IvMac();)
    {
        _pgllin->Get(ilinOld, &lin);
        dypDel += lin.dyp;
        ccp += lin.ccp;
        _pgllin->Delete(ilinOld);
    }

    // insert the new lines
    cpCur = linOld.cpMin;
    dypCur = linOld.dypTot;

    // cpNext is the cp of the next (possibly stale) LIN in _pgllin
    if (ilinOld < _pgllin->IvMac())
    {
        cpNext = linOld.cpMin + ccp - ccpDel + ccpIns;
        AssertIn(cpNext, linOld.cpMin, cpMac + 1);
    }
    else
        cpNext = cpMac;

    AssertIn(ilinOld, 0, _pgllin->IvMac() + 1);
    dypIns = 0;
    for (ilin = ilinOld;;)
    {
        AssertIn(cpCur, linOld.cpMin, cpMac + 1);
        AssertIn(dypCur, linOld.dypTot, kcbMax);
        while (cpNext < cpCur && ilin < _pgllin->IvMac())
        {
            _pgllin->Get(ilin, &lin);
            _pgllin->Delete(ilin);
            cpNext += lin.ccp;
            dypDel += lin.dyp;
        }
        AssertIn(cpNext, cpCur, cpMac + 1);

        if (ilin >= _pgllin->IvMac())
        {
            // no more LINs that might be preservable, so we may as well
            // stop trying.
            ilin = _pgllin->IvMac();
            if (cpNext < cpMac)
                dypDel = kswMax;
            if (cpCur < cpMac)
                dypIns = kswMax;
            break;
        }

        AssertIn(ilin, 0, _pgllin->IvMac());
        if (cpCur == cpNext)
        {
            // everything from here on should be correct - we still need to
            // set _ilinDisp
            break;
        }

        _CalcLine(cpCur, dypCur, &lin);
        if (!_pgllin->FInsert(ilin, &lin))
        {
            AssertIn(ilin, 0, _pgllin->IvMac());
            _pgllin->Get(ilin, &linT);
            cpNext += linT.ccp;
            dypDel += linT.dyp;
            _pgllin->Put(ilin, &lin);
        }

        dypIns += lin.dyp;
        cpCur += lin.ccp;
        dypCur += lin.dyp;
        ilin++;
    }
    _ilinInval = ilin;

    if (_cpDisp <= linOld.cpMin)
        ypDel = linOld.dypTot - _dypDisp;
    else
    {
        if (_cpDisp > cp)
        {
            if (_cpDisp >= cp + ccpDel)
                _cpDisp += ccpIns - ccpDel;
            else if (_cpDisp >= cp + ccpIns)
                _cpDisp = cp + ccpIns;
        }
        ypDel = 0;
        _FindCp(_cpDisp, &lin, &_ilinDisp);
        _cpDisp = lin.cpMin;
        dypDel = LwMax(0, linOld.dypTot + dypDel - _dypDisp);
        _dypDisp = lin.dypTot;
        dypIns = LwMax(0, linOld.dypTot + dypIns - _dypDisp);
    }

    if (pvNil != pyp)
        *pyp = ypDel;
    if (pvNil != pdypIns)
        *pdypIns = dypIns;
    if (pvNil != pdypDel)
        *pdypDel = dypDel;
}

/***************************************************************************
    Calculate the end of the line, the left position of the line, the height
    of the line and the ascent of the line.
***************************************************************************/
struct TextDocumentGraphicsObject::LayoutHost : NativeTextLayoutHost
{
    TextDocumentGraphicsObject *view;
    explicit LayoutHost(TextDocumentGraphicsObject *view) : view(view)
    {
        document = view->_ptxtb;
        graphics = view->_pgnv;
    }
    static MMRichTextLine Line(const LIN &line)
    {
        return {static_cast<MMI32>(line.cpMin), static_cast<MMI32>(line.dypTot), line.ccp,
                line.xpLeft, line.dyp, line.dypAscent};
    }
    void FetchChp(long cp, CHP *chp, long *limit)
    {
        view->_FetchChp(cp, chp, pvNil, limit);
    }
    void FetchPap(long cp, PAP *pap, long *limit)
    {
        view->_FetchPap(cp, pap, pvNil, limit);
    }
};
void TextDocumentGraphicsObject::_CalcLine(long cpMin, long dypBase, LIN *plin)
{
    LayoutHost host(this);
    KauaiTextLayout::Line line;
    KauaiTextLayout::CalculateLine(host, _DxpDoc(), cpMin, dypBase, &line);
    plin->cpMin = line.cpMin;
    plin->dypTot = line.dypTot;
    plin->ccp = line.ccp;
    plin->xpLeft = line.xpLeft;
    plin->dyp = line.dyp;
    plin->dypAscent = line.dypAscent;
}

struct TextDocumentGraphicsObject::HitHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;
    LayoutHost native;
    KauaiTextLayout::LineBinding<LayoutHost> binding;

    explicit HitHost(TextDocumentGraphicsObject *view) : DocumentStorageHost(nullptr), view(view), native(view)
    {
        binding.host = &native;
    }

    MMRichTextHitServices Services()
    {
        return {this,
                [](void *context, MMI32 y, MMRichTextLine *result) {
                    auto &host = *static_cast<HitHost *>(context);
                    return host.Guard([&] {
                        LIN line;
                        host.view->_FindDyp(y, &line);
                        *result = LayoutHost::Line(line);
                        return 0;
                    });
                },
                [](void *context, MMI32 *width) {
                    auto &host = *static_cast<HitHost *>(context);
                    return host.Guard([&] { *width = host.view->_DxpDoc(); return 0; });
                },
                [](void *context, MMI32 cp, MMI32 *previous) {
                    auto &host = *static_cast<HitHost *>(context);
                    return host.Guard([&] { *previous = host.view->_ptxtb->CpPrev(cp); return 0; });
                }};
    }

    bool Result(int status, MMI32 character, long *out)
    {
        Rethrow();
        binding.Check(status);
        if (character >= 0)
            *out = character;
        return status > 0;
    }
};

/***************************************************************************
    Get the cp that the point is in.  If fClosest is true, this finds the
    cp boundary that the point is closest to (for traditional selection).
    If fClosest is false, it finds the character that the point is over.
***************************************************************************/
bool TextDocumentGraphicsObject::_FGetCpFromPt(long xp, long yp, long *pcp, bool fClosest)
{
    AssertThis(0);
    AssertVarMem(pcp);

    RC bounds;
    GetRc(&bounds, cooLocal);
    HitHost host(this);
    const auto services = host.Services();
    const auto provider = host.binding.Provider();
    MMI32 character = -1;
    const auto status = mm_rich_text_hit_point(&provider, &services, xp, yp, bounds.ypBottom, _dypDisp,
                                               kdxpIndentTxtg, _scrollPosition.horizontal, fClosest, &character);
    return host.Result(status, character, pcp);
}

/***************************************************************************
    Get the cp on the line given by *plin that the xp is in.  If fClosest
    is true, this finds the cp boundary that the point is closest to (for
    traditional selection).  If fClosest is false, it finds the character
    that the xp is over. This only returns false if fClosest is false and
    the xp is at or before the beginning of the line.
***************************************************************************/
bool TextDocumentGraphicsObject::_FGetCpFromXp(long xp, LIN *plin, long *pcp, bool fClosest)
{
    AssertThis(0);
    AssertVarMem(plin);
    AssertIn(plin->cpMin, 0, _ptxtb->CpMac());
    AssertIn(plin->ccp, 1, _ptxtb->CpMac() + 1 - plin->cpMin);
    AssertVarMem(pcp);

    HitHost host(this);
    const auto line = LayoutHost::Line(*plin);
    const auto services = host.Services();
    const auto provider = host.binding.Provider();
    MMI32 character = -1;
    const auto status = mm_rich_text_hit_line(&provider, &services, &line, xp, kdxpIndentTxtg,
                                              _scrollPosition.horizontal, fClosest, &character);
    return host.Result(status, character, pcp);
}

/***************************************************************************
    Get the vertical bounds of the line containing cp and the horizontal
    position of the cp on the line.  If fView is true, the values are in
    view coordinates. If fView is false, the values are in logical values
    (independent of the current scrolling of the view).
***************************************************************************/
void TextDocumentGraphicsObject::_GetXpYpFromCp(long cp, LegacyLong *pypMin, LegacyLong *pypLim, LegacyLong *pxp, LegacyLong *pypBaseLine, bool fView)
{
    AssertThis(0);
    AssertIn(cp, 0, _ptxtb->CpMac());
    AssertNilOrVarMem(pypMin);
    AssertNilOrVarMem(pypLim);
    AssertNilOrVarMem(pxp);
    AssertNilOrVarMem(pypBaseLine);

    LIN lin;
    long xp;

    _FindCp(cp, &lin);
    xp = lin.xpLeft;
    if (fView)
    {
        lin.dypTot -= _dypDisp;
        xp -= _scrollPosition.horizontal;
    }

    if (pvNil != pypMin)
        *pypMin = lin.dypTot;
    if (pvNil != pypLim)
        *pypLim = lin.dypTot + lin.dyp;
    if (pvNil != pxp)
        *pxp = xp + _DxpFromCp(lin.cpMin, cp);
    if (pvNil != pypBaseLine)
        *pypBaseLine = lin.dypTot + lin.dypAscent;
}

/***************************************************************************
    Find the xp location of the given cp. Assumes that cpLine is the start
    of the line containing cp. This includes a buffer on the left of
    kdxpIndentTxtg, but doesn't include centering or right justification
    correction.
***************************************************************************/
long TextDocumentGraphicsObject::_DxpFromCp(long cpLine, long cp)
{
    AssertThis(0);
    AssertIn(cpLine, 0, _ptxtb->CpMac());
    AssertIn(cp, cpLine, _ptxtb->CpMac());

    CHP chp;
    PAP pap;
    CHR chr;
    long cpCur, cpLimChp, cpLim;
    long xpCur;
    CHRD chrd;

    cpLimChp = cpCur = cpLine;
    cpLim = cp + (cp == cpLine);
    xpCur = 0;
    _FetchPap(cpCur, &pap);

    for (;;)
    {
        // make sure the chp is valid
        if (cpCur >= cpLimChp)
        {
            _FetchChp(cpCur, &chp, pvNil, &cpLimChp);
            cpLimChp = LwMin(cpLimChp, cpLim);
            Assert(cpLimChp > cpCur, "why is cpCur >= cpLimChp?");
            chr.Init(&chp, &pap, _ptxtb, _pgnv, cpCur, cpLimChp, xpCur, kdxpMax, kdxpMax);
        }

        chr.GetNextRun();
        chr.GetChrd(&chrd);

        if (chrd.cpLim >= cp || chr.FBreak())
        {
            if (cp == cpLine)
                return chr.XpMin() + kdxpIndentTxtg;
            else
                return chrd.xpLim + kdxpIndentTxtg;
        }
        cpCur = chrd.cpLim;
        xpCur = chrd.xpLim;
    }
}

/***************************************************************************
    Replaces the characters between cp1 and cp2 with the given ones.
***************************************************************************/
bool TextDocumentGraphicsObject::FReplace(achar *prgch, long cch, long cp1, long cp2)
{
    AssertThis(0);
    AssertIn(cch, 0, kcbMax);
    AssertPvCb(prgch, cch);
    AssertIn(cp1, 0, _ptxtb->CpMac());
    AssertIn(cp2, 0, _ptxtb->CpMac());

    HideSel();
    SortLw(&cp1, &cp2);
    if (!_ptxtb->FReplaceRgch(prgch, cch, cp1, cp2 - cp1))
        return fFalse;

    cp1 += cch;
    SetSel(cp1, cp1);
    ShowSel();
    return fTrue;
}

/***************************************************************************
    Invalidate the display from cp.  If we're the active TextDocumentGraphicsObject, also redraw.
***************************************************************************/
void TextDocumentGraphicsObject::InvalCp(long cp, long ccpIns, long ccpDel)
{
    AssertThis(0);
    AssertIn(cp, 0, _ptxtb->CpMac() + 1);
    AssertIn(ccpIns, 0, _ptxtb->CpMac() + 1 - cp);
    AssertIn(ccpDel, 0, kcbMax);
    Assert(!_selection.visible, "selection is on in InvalCp!");
    LegacyLong cpAnchor, cpOther;

    // adjust the sel
    cpAnchor = _selection.anchor;
    cpOther = _selection.focus;
    FAdjustIv(&cpAnchor, cp, ccpIns, ccpDel);
    FAdjustIv(&cpOther, cp, ccpIns, ccpDel);
    if (cpAnchor != _selection.anchor || cpOther != _selection.focus)
        SetSel(cpAnchor, cpOther, ginNil);

    _ReformatAndDraw(cp, ccpIns, ccpDel);

    if (pvNil != _ptrul)
    {
        PAP pap;

        _FetchPap(LwMin(_selection.anchor, _selection.focus), &pap);
        _ptrul->SetDxpTab(pap.dxpTab);
        _ptrul->SetDxpDoc(_DxpDoc());
    }
}

/***************************************************************************
    Reformat the TextDocumentGraphicsObject and update the display.  If this TextDocumentGraphicsObject is not the
    active one, the display is invalidated instead of updated.
***************************************************************************/
void TextDocumentGraphicsObject::_ReformatAndDraw(long cp, long ccpIns, long ccpDel)
{
    RC rcLoc, rc;
    long yp, dypIns, dypDel;
    RC rcUpdate(0, 0, 0, 0);

    // reformat
    _Reformat(cp, ccpIns, ccpDel, &yp, &dypIns, &dypDel);

    // determine the dirty rectangles and if we're active, update them
    GetRc(&rcLoc, cooLocal);
    if (!_fActive)
    {
        rc = rcLoc;
        rc.ypTop = yp;
        if (dypIns == dypDel)
            rc.ypBottom = yp + dypIns;
        InvalRc(&rc);
        return;
    }

    rc = rcLoc;
    rc.ypTop = yp;
    rc.ypBottom = yp + dypIns;
    if (dypIns != dypDel)
    {
        // Have some bits to blt vertically. If the background isn't clear,
        // but _fMark is set, still do the scroll, since _fMark is intended
        // to avoid flashing (allowing offscreen drawing) and scrolling doesn't
        // flash anyway.
        if (_fClear)
            rc.ypBottom = rcLoc.ypBottom;
        else
        {
            rc = rcLoc;
            rc.ypTop = LwMax(rc.ypTop, yp + LwMin(dypIns, dypDel));
            Scroll(&rc, 0, dypIns - dypDel, _fMark ? kginMark : kginDraw);
            rc.ypBottom = rc.ypTop;
            rc.ypTop = yp;
        }
    }

    if (!rc.FEmpty())
        InvalRc(&rc, _fClear || _fMark ? kginMark : kginDraw);

    _fXpValid = fFalse;
}

struct TextDocumentGraphicsObject::ScrollHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;

    explicit ScrollHost(TextDocumentGraphicsObject *view) : DocumentStorageHost(nullptr), view(view) {}

    static int Bounds(void *context, MMPixelRect *result)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            RC bounds;
            host.view->GetRc(&bounds, cooLocal);
            *result = {bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
            return 1;
        });
    }

    static int Height(void *context, MMI32 *height)
    {
        MMPixelRect bounds;
        const auto status = Bounds(context, &bounds);
        if (status > 0)
            *height = bounds.bottom - bounds.top;
        return status;
    }

    static int Find(void *context, int lookup, MMI32 key, MMRichTextScrollLine *result)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            LIN line;
            long index;
            if (lookup == MM_RICH_SCROLL_BY_CHARACTER)
                host.view->_FindCp(key, &line, &index);
            else if (lookup == MM_RICH_SCROLL_BY_HEIGHT)
                host.view->_FindDyp(key, &line, &index);
            else
                host.view->_FetchLin(key, &line, &index);
            *result = {static_cast<MMI32>(index), static_cast<MMI32>(line.cpMin), static_cast<MMI32>(line.dypTot),
                       line.dyp, line.xpLeft, line.ccp};
            return 1;
        });
    }

    static int CaretOffset(void *context, MMI32 lineStart, MMI32 character, MMI32 *offset)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            *offset = host.view->_DxpFromCp(lineStart, character);
            return 1;
        });
    }

    MMRichTextScrollLine First() const
    {
        return {static_cast<MMI32>(view->_ilinDisp), static_cast<MMI32>(view->_cpDisp),
                static_cast<MMI32>(view->_dypDisp), 0, 0, 0};
    }
};

/***************************************************************************
    Perform a scroll according to scaHorz and scaVert.
***************************************************************************/
void TextDocumentGraphicsObject::_Scroll(long scaHorz, long scaVert, long scvHorz, long scvVert)
{
    RC rc;
    long dxp, dyp;

    GetRc(&rc, cooLocal);
    if (_FScrollHorizontal(scaHorz, rc.Dxp(), scvHorz, &dxp) && _ptrul)
        _ptrul->SetXpLeft(kdxpIndentTxtg - _scrollPosition.horizontal);

    dyp = 0;
    if (scaVert != scaNil)
    {
        static const MMRichTextScrollServices services{ScrollHost::Height, ScrollHost::Find};
        ScrollHost host(this);
        auto first = host.First();
        MMI32 moved = 0;
        const auto result = mm_document_scroll_rich_text(&first, scaVert, scvVert, _ptxtb->CpMac(),
                                                        &services, &host, &moved);
        host.Rethrow();
        if (result > 0)
        {
            _ilinDisp = first.index;
            _cpDisp = first.character;
            _dypDisp = first.top;
            dyp = moved;
        }

        AssertIn(_cpDisp, 0, _ptxtb->CpMac());
        _scrollPosition.vertical = _cpDisp;
    }

    _SetScrollValues();
    if (dxp != 0 || dyp != 0)
        _ScrollDxpDyp(dxp, dyp);
}

/***************************************************************************
    Move the bits in the window.
***************************************************************************/
void TextDocumentGraphicsObject::_ScrollDxpDyp(long dxp, long dyp)
{
    AssertThis(0);
    RC rcLoc, rcBad1, rcBad2;

    // determine the dirty rectangles and update them
    GetRc(&rcLoc, cooLocal);
    if (_fClear)
    {
        InvalRc(&rcLoc, kginMark);
        vpappb->UpdateMarked();
        return;
    }

    Scroll(&rcLoc, -dxp, -dyp, _fMark ? kginMark : kginDraw);
    if (_fMark)
        vpappb->UpdateMarked();
}

/***************************************************************************
    Update the display of the document.
***************************************************************************/
void TextDocumentGraphicsObject::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    DrawLines(pgnv, prcClip, kdxpIndentTxtg - _scrollPosition.horizontal, 0, _ilinDisp);
    if (_selection.visible)
        _InvertSel(pgnv);
    _SetScrollValues();
}

struct TextDocumentGraphicsObject::DrawHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;
    PGraphicsEnvironment graphics;
    RC *clip;
    long x;
    ulong flags;
    LayoutHost native;
    KauaiTextLayout::LineBinding<LayoutHost> binding;
    LIN line;

    DrawHost(TextDocumentGraphicsObject *view, PGraphicsEnvironment graphics, RC *clip, long x, ulong flags)
        : DocumentStorageHost(nullptr), view(view), graphics(graphics), clip(clip), x(x), flags(flags), native(view)
    {
        binding.host = &native;
    }

    MMRichTextDrawServices Services()
    {
        return {this,
                [](void *context, MMI32 index, MMRichTextLine *result) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        host.view->_FetchLin(index, &host.line);
                        *result = LayoutHost::Line(host.line);
                        return 0;
                    });
                },
                [](void *context) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        host.graphics->FillRc(host.clip, host.view->_ptxtb->AcrBack());
                        return 0;
                    });
                },
                [](void *context, void *characters, MMI32 count, MMI32 x, MMI32 baseline) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        const auto &chp = host.binding.fetched;
                        host.graphics->SetFont(chp.onn, chp.grfont, chp.dypFont, tahLeft, tavBaseline);
                        host.graphics->DrawRgch(static_cast<achar *>(characters), count, x, baseline + chp.dypOffset,
                                                chp.acrFore, chp.acrBack);
                        return 0;
                    });
                },
                [](void *context, MMI32 character, MMI32 x, MMI32 baseline) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        long left = x;
                        auto &chp = host.binding.fetched;
                        host.view->_ptxtb->FDrawObject(character, host.graphics, &left, baseline + chp.dypOffset,
                                                       &chp, host.clip);
                        return 0;
                    });
                },
                [](void *context, MMRichTextLine *result, MMI32 y) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        host.view->_DrawLinExtra(host.graphics, host.clip, &host.line, host.x, y, host.flags);
                        *result = LayoutHost::Line(host.line);
                        return 0;
                    });
                }};
    }
};

/***************************************************************************
    Draws some lines of the document.
***************************************************************************/
void TextDocumentGraphicsObject::DrawLines(PGraphicsEnvironment pgnv, RC *prcClip, long dxp, long dyp, long ilinMin, long ilinLim, ulong grftxtg)
{
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    const MMRichTextDrawRange range = {static_cast<MMI32>(ilinMin), static_cast<MMI32>(ilinLim),
                                      static_cast<MMI32>(_ptxtb->CpMac()), static_cast<MMI32>(_DxpDoc()),
                                      static_cast<MMI32>(dxp), static_cast<MMI32>(dyp),
                                      static_cast<MMI32>(prcClip->ypTop), static_cast<MMI32>(prcClip->ypBottom)};
    DrawHost host(this, pgnv, prcClip, dxp, grftxtg);
    const auto services = host.Services();
    const auto provider = host.binding.Provider();
    const auto status = mm_rich_text_draw_lines(&provider, &range, &services);
    host.Rethrow();
    host.binding.Check(status);
}

/***************************************************************************
    Gives a subclass an opportunity to draw extra stuff associated with
    the line. Default does nothing.
***************************************************************************/
void TextDocumentGraphicsObject::_DrawLinExtra(PGraphicsEnvironment pgnv, PRC prcClip, LIN *plin, long dxp, long yp, ulong grftxtg)
{
}

/***************************************************************************
    Handle a mousedown in the TextDocumentGraphicsObject.
***************************************************************************/
bool TextDocumentGraphicsObject::FCmdTrackMouse(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    RC rc;
    long cp;
    long scaHorz, scaVert;
    long xp = pcmd->xp;
    long yp = pcmd->yp;

    if (pcmd->cid == cidMouseDown)
    {
        Assert(vpcex->PgobTracking() == pvNil, "mouse already being tracked!");
        _fSelByWord = (pcmd->cact > 1) && !(pcmd->grfcust & fcustShift);
        vpcex->TrackMouse(this);
    }
    else
    {
        Assert(vpcex->PgobTracking() == this, "not tracking mouse!");
        Assert(pcmd->cid == cidTrackMouse, 0);
    }

    // do autoscrolling
    GetRc(&rc, cooLocal);
    if (!FIn(xp, rc.xpLeft, rc.xpRight))
    {
        scaHorz = (xp < rc.xpLeft) ? scaLineUp : scaLineDown;
        xp = LwBound(xp, rc.xpLeft, rc.xpRight);
    }
    else
        scaHorz = scaNil;
    if (!FIn(yp, rc.ypTop, rc.ypBottom))
    {
        scaVert = (yp < rc.ypTop) ? scaLineUp : scaLineDown;
        yp = LwBound(yp, rc.ypTop, rc.ypBottom);
    }
    else
        scaVert = scaNil;
    if (scaHorz != scaNil || scaVert != scaNil)
        _Scroll(scaHorz, scaVert);

    // set the selection
    if (_FGetCpFromPt(xp, yp, &cp, !_fSelByWord))
    {
        if (pcmd->cid != cidMouseDown || (pcmd->grfcust & fcustShift))
        {
            if (_fSelByWord)
            {
                cp = (cp < _selection.anchor) ? _ptxtb->CpPrev(cp + 1, fTrue) : _ptxtb->CpNext(cp, fTrue);
            }
            SetSel(_selection.anchor, cp);
        }
        else
        {
            if (_fSelByWord)
                cp = _ptxtb->CpPrev(cp + 1, fTrue);
            SetSel(cp, _fSelByWord ? _ptxtb->CpNext(cp, fTrue) : cp);
        }
        _fXpValid = fFalse;
    }
    _SwitchSel(fTrue); // make sure the selection is on

    if (!(pcmd->grfcust & fcustMouse))
        vpcex->EndMouseTracking();

    return fTrue;
}

struct TextDocumentGraphicsObject::SelectionHost
{
    static int Invert(void *context, MMI32 mode)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            static_cast<TextDocumentGraphicsObject *>(host.view)->_InvertSel(host.graphics, mode);
            return 1;
        });
    }

    static int InvertRange(void *context, MMI32 from, MMI32 to, MMI32 mode)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            static_cast<TextDocumentGraphicsObject *>(host.view)->_InvertCpRange(host.graphics, from, to, mode);
            return 1;
        });
    }

    static const MMTextSelectionServices services;
};

const MMTextSelectionServices TextDocumentGraphicsObject::SelectionHost::services{
    TextSelectionGraphicsHost::Prepare, Invert, InvertRange, TextSelectionGraphicsHost::Now,
    TextSelectionGraphicsHost::BlinkInterval};

/***************************************************************************
    Do idle processing.  If this handler has the active selection, make sure
    the selection is on or off according to rglw[0] (non-zero means on)
    and set rglw[0] to false.  Always return false.
***************************************************************************/
bool TextDocumentGraphicsObject::FCmdSelIdle(PCommand pcmd)
{
    AssertThis(0);

    // if rglw[1] is this one's hid, don't change the sel state.
    if (pcmd->rglw[1] != Hid())
    {
        TextSelectionGraphicsHost host(this, _pgnv);
        mm_text_selection_idle(&_selection, pcmd->rglw[0], kginDefault, _fMark || _fClear,
                              &SelectionHost::services, &host);
        host.Rethrow();
    }
    pcmd->rglw[0] = fFalse;
    return fFalse;
}

/***************************************************************************
    Get the current selection.
***************************************************************************/
void TextDocumentGraphicsObject::GetSel(long *pcpAnchor, long *pcpOther)
{
    AssertThis(0);
    AssertVarMem(pcpAnchor);
    AssertVarMem(pcpOther);

    *pcpAnchor = _selection.anchor;
    *pcpOther = _selection.focus;
}

/***************************************************************************
    Set the selection.
***************************************************************************/
void TextDocumentGraphicsObject::SetSel(long cpAnchor, long cpOther, long gin)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this, _pgnv);
    mm_text_selection_update(&_selection, cpAnchor, cpOther, _ptxtb->CpMac() - 1, gin, _fMark || _fClear,
                             &SelectionHost::services, &host);
    host.Rethrow();
}

/***************************************************************************
    Make sure the selection is visible (at least the _selection.focus end of it).
***************************************************************************/
void TextDocumentGraphicsObject::ShowSel(void)
{
    AssertThis(0);
    static const MMRichTextSelectionScrollServices services{ScrollHost::Find, ScrollHost::Bounds,
                                                           ScrollHost::CaretOffset};
    ScrollHost host(this);
    const auto first = host.First();
    MMDocumentScroll target;
    const auto result = mm_document_scroll_rich_selection(&first, _scrollPosition.horizontal, _selection.anchor, _selection.focus,
                                                          &services, &host, &target);
    host.Rethrow();
    if (result > 0)
        _Scroll(scaToVal, scaToVal, target.horizontal, target.vertical);
}

/***************************************************************************
    Turn the selection off.
***************************************************************************/
void TextDocumentGraphicsObject::HideSel(void)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this, _pgnv);
    mm_text_selection_visibility(&_selection, fFalse, kginDraw, _fMark || _fClear, fTrue,
                                 &SelectionHost::services, &host);
    host.Rethrow();
}

/***************************************************************************
    Turn the sel on or off according to fOn.
***************************************************************************/
void TextDocumentGraphicsObject::_SwitchSel(bool fOn, long gin)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this, _pgnv);
    mm_text_selection_visibility(&_selection, fOn, gin, _fMark || _fClear, fFalse,
                                 &SelectionHost::services, &host);
    host.Rethrow();
}

/***************************************************************************
    Invert the current selection.
***************************************************************************/
void TextDocumentGraphicsObject::_InvertSel(PGraphicsEnvironment pgnv, long gin)
{
    _PaintSelection(pgnv, _selection.anchor, _selection.focus, true, gin);
}

/***************************************************************************
    Invert a range.
***************************************************************************/
void TextDocumentGraphicsObject::_InvertCpRange(PGraphicsEnvironment pgnv, long cp1, long cp2, long gin)
{
    _PaintSelection(pgnv, cp1, cp2, false, gin);
}

void TextDocumentGraphicsObject::_PaintSelection(PGraphicsEnvironment pgnv, long cp1, long cp2, bool drawCaret, long gin)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertIn(cp1, 0, _ptxtb->CpMac());
    AssertIn(cp2, 0, _ptxtb->CpMac());

    static const MMRichTextSelectionLayout services{
        TextSelectionGraphicsHost::Bounds,
        [](void *context, MMI32 character, MMTextSelectionEdge *edge) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                auto view = static_cast<TextDocumentGraphicsObject *>(host.view);
                LegacyLong top, bottom, x;
                view->_GetXpYpFromCp(character, &top, &bottom, &x);
                *edge = {static_cast<MMI32>(x), static_cast<MMI32>(top), static_cast<MMI32>(bottom)};
                return 1;
            });
        },
        [](void *context, MMI32 *width) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                *width = static_cast<TextDocumentGraphicsObject *>(host.view)->_DxpDoc();
                return 1;
            });
        }};
    TextSelectionGraphicsHost host(this, pgnv);
    MMTextSelectionRects rects;
    const auto result = mm_text_selection_rich_rects(cp1, cp2, drawCaret, kdxpIndentTxtg - _scrollPosition.horizontal,
                                                     &services, &host, &rects);
    host.Rethrow();
    if (result > 0)
        host.Paint(rects, gin, gin);
}

/***************************************************************************
    Handle a key down.
***************************************************************************/
bool TextDocumentGraphicsObject::FCmdKey(PCMD_KEY pcmd)
{
    const long kcchInsBuf = 64;
    AssertThis(0);
    AssertVarMem(pcmd);
    ulong grfcust;
    long vkDone;
    long ichLim;
    long cact;
    long dcp, cpT;
    Command cmd;
    LIN lin, linT;
    long ilin, ilinT;
    RC rc;
    achar rgch[kcchInsBuf + 1];

    // keep fetching characters until we get a cursor key, delete key or
    // until the buffer is full.
    vkDone = vkNil;
    ichLim = 0;
    do
    {
        grfcust = pcmd->grfcust;
        switch (pcmd->vk)
        {
        // these keys all terminate the key fetching loop
        case kvkHome:
        case kvkEnd:
        case kvkLeft:
        case kvkRight:
        case kvkUp:
        case kvkDown:
        case kvkPageUp:
        case kvkPageDown:
        case kvkDelete:
        case kvkBack:
            vkDone = pcmd->vk;
            goto LInsert;

        default:
            if (chNil == pcmd->ch)
                break;
            for (cact = 0; cact < pcmd->cact && ichLim < kcchInsBuf; cact++)
            {
                rgch[ichLim++] = (achar)pcmd->ch;
#ifdef WIN
                if ((achar)pcmd->ch == kchReturn)
                    rgch[ichLim++] = kchLineFeed;
#endif // WIN
            }
            break;
        }

        pcmd = (PCMD_KEY)&cmd;
    } while (ichLim < kcchInsBuf && vpcex->FGetNextKey(&cmd));

LInsert:
    if (ichLim > 0)
    {
        // have some characters to insert
        FReplace(rgch, ichLim, _selection.anchor, _selection.focus);
    }

    dcp = 0;
    switch (vkDone)
    {
    case kvkHome:
        if (grfcust & fcustCmd)
            dcp = -_selection.focus;
        else
        {
            _FindCp(_selection.focus, &lin);
            dcp = lin.cpMin - _selection.focus;
        }
        _fXpValid = fFalse;
        goto LSetSel;

    case kvkEnd:
        if (grfcust & fcustCmd)
            dcp = _ptxtb->CpMac() - _selection.focus;
        else
        {
            _FindCp(_selection.focus, &lin);
            cpT = _ptxtb->CpPrev(lin.cpMin + lin.ccp);
            AssertIn(cpT, _selection.focus, _ptxtb->CpMac());
            dcp = cpT - _selection.focus;
        }
        _fXpValid = fFalse;
        goto LSetSel;

    case kvkLeft:
        dcp = _ptxtb->CpPrev(_selection.focus, FPure(grfcust & fcustCmd)) - _selection.focus;
        _fXpValid = fFalse;
        goto LSetSel;

    case kvkRight:
        dcp = _ptxtb->CpNext(_selection.focus, FPure(grfcust & fcustCmd)) - _selection.focus;
        _fXpValid = fFalse;
        goto LSetSel;

    case kvkUp:
    case kvkPageUp:
    case kvkDown:
    case kvkPageDown:
        // get the LIN for _selection.focus and make sure _xpSel is up to date
        _FindCp(_selection.focus, &lin, &ilin);
        if (!_fXpValid)
        {
            // get the xp of _selection.focus
            _xpSel = lin.xpLeft + _DxpFromCp(lin.cpMin, _selection.focus);
            _fXpValid = fTrue;
        }

        switch (vkDone)
        {
        case kvkUp:
            if (ilin == 0)
            {
                dcp = -_selection.focus;
                goto LSetSel;
            }
            _FetchLin(ilin - 1, &lin);
            break;

        case kvkPageUp:
            if (ilin == 0)
            {
                dcp = -_selection.focus;
                goto LSetSel;
            }
            GetRc(&rc, cooLocal);
            _FindDyp(LwMax(0, lin.dypTot - rc.Dyp() + lin.dyp), &linT, &ilinT);

            if (linT.cpMin >= lin.cpMin)
            {
                // we didn't go anywhere so force going up a line
                _FetchLin(ilin - 1, &lin);
            }
            else if (lin.dypTot + lin.dyp > linT.dypTot + rc.Dyp() && ilinT < ilin - 1)
            {
                // the previous line crosses the bottom of the ddg, so move
                // down one line
                _FetchLin(ilinT + 1, &lin);
            }
            else
                lin = linT;
            break;

        case kvkDown:
            if (lin.cpMin + lin.ccp >= _ptxtb->CpMac())
            {
                dcp = _ptxtb->CpMac() - _selection.focus;
                goto LSetSel;
            }
            _FetchLin(ilin + 1, &lin);
            break;

        case kvkPageDown:
            if (lin.cpMin + lin.ccp >= _ptxtb->CpMac())
            {
                dcp = _ptxtb->CpMac() - _selection.focus;
                goto LSetSel;
            }

            GetRc(&rc, cooLocal);
            _FindDyp(lin.dypTot + rc.Dyp(), &linT, &ilinT);

            if (linT.cpMin <= lin.cpMin)
            {
                // we didn't go anywhere so force going down a line
                _FetchLin(ilin + 1, &lin);
            }
            else if (linT.dypTot + linT.dyp > lin.dypTot + rc.Dyp() && ilinT > ilin + 1)
            {
                // the line crosses the bottom of the ddg so back up one line
                Assert(ilinT > 0, 0);
                _FetchLin(ilinT - 1, &lin);
            }
            else
                lin = linT;
            break;
        }

        // we have the line, now find the position on the line
        _FGetCpFromXp(_xpSel - _scrollPosition.horizontal, &lin, &dcp);
        dcp -= _selection.focus;

    LSetSel:
        // move the selection
        if (grfcust & fcustShift)
        {
            // extend selection
            SetSel(_selection.anchor, _selection.focus + dcp);
            ShowSel();
        }
        else
        {
            cpT = _selection.focus;
            if (cpT == _selection.anchor || (grfcust & fcustCmd))
                cpT += dcp;
            else if ((dcp > 0) != (cpT > _selection.anchor))
                cpT = _selection.anchor;
            SetSel(cpT, cpT);
            ShowSel();
        }
        break;

    case kvkDelete:
    case kvkBack:
        if (_selection.anchor != _selection.focus)
            dcp = _selection.focus - _selection.anchor;
        else if (vkDone == kvkDelete)
        {
            dcp = _ptxtb->CpNext(_selection.anchor) - _selection.anchor;
            if (_selection.anchor + dcp >= _ptxtb->CpMac())
                dcp = 0;
        }
        else
            dcp = _ptxtb->CpPrev(_selection.anchor) - _selection.anchor;
        if (dcp != 0)
            FReplace(pvNil, 0, _selection.anchor, _selection.anchor + dcp);
        break;
    }

    return fTrue;
}

/***************************************************************************
    Return the maximum scroll value for this view of the doc.
***************************************************************************/
long TextDocumentGraphicsObject::_ScvMax(bool fVert)
{
    RC rc;
    long dxp;

    if (fVert)
        return _ptxtb->CpMac() - 1;

    dxp = _DxpDoc() + 2 * kdxpIndentTxtg;
    GetRc(&rc, cooLocal);
    return LwMax(0, dxp - rc.Dxp());
}

/***************************************************************************
    Return the logical width of the text "page".
***************************************************************************/
long TextDocumentGraphicsObject::_DxpDoc(void)
{
    return _ptxtb->DxpDef();
}

/***************************************************************************
    Set the tab width.  Default does nothing.
***************************************************************************/
void TextDocumentGraphicsObject::SetDxpTab(long dxp)
{
    AssertThis(0);
}

/***************************************************************************
    Set the document width.  Default calls SetDxpDef on the TextDocumentBase.
***************************************************************************/
void TextDocumentGraphicsObject::SetDxpDoc(long dxp)
{
    AssertThis(0);
    dxp = LwBound(dxp, 1, kcbMax);
    _ptxtb->SetDxpDef(dxp);
}

/***************************************************************************
    Show or hide the ruler.
***************************************************************************/
void TextDocumentGraphicsObject::ShowRuler(bool fShow)
{
    AssertThis(0);
    RC rcAbs, rcRel;
    long dyp;

    if (FPure(fShow) == (_ptrul != pvNil))
        return;

    dyp = _DypTrul();
    if (fShow)
    {
        PGraphicsObject pgob;
        GraphicsObjectBlock gcb;

        pgob = PgobPar();
        if (pvNil == pgob || !pgob->FIs(kclsDocumentScrollGraphicsObject))
            return;

        GetPos(&rcAbs, &rcRel);
        rcAbs.ypTop += dyp;
        SetPos(&rcAbs, &rcRel);

        rcRel.ypBottom = rcRel.ypTop;
        rcAbs.ypBottom = rcAbs.ypTop;
        rcAbs.ypTop -= dyp;
        gcb.Set(HidUnique(), pgob, fgobNil, kginDefault, &rcAbs, &rcRel);

        if (pvNil == (_ptrul = _PtrulNew(&gcb)))
            goto LFail;
    }
    else
    {
        ReleasePpo(&_ptrul);
    LFail:
        GetPos(&rcAbs, &rcRel);
        rcAbs.ypTop -= dyp;
        SetPos(&rcAbs, &rcRel);
    }
}

/***************************************************************************
    Return the height of the ruler.
***************************************************************************/
long TextDocumentGraphicsObject::_DypTrul(void)
{
    AssertThis(0);
    return 0;
}

/***************************************************************************
    Create the ruler.
***************************************************************************/
PTextRuler TextDocumentGraphicsObject::_PtrulNew(PGraphicsObjectBlock pgcb)
{
    AssertThis(0);
    return pvNil;
}

/***************************************************************************
    Get the natural width and height of the view on the document.
***************************************************************************/
void TextDocumentGraphicsObject::GetNaturalSize(long *pdxp, long *pdyp)
{
    AssertThis(0);
    AssertNilOrVarMem(pdxp);
    AssertNilOrVarMem(pdyp);
    LIN lin;

    if (pvNil != pdxp)
        *pdxp = _DxpDoc() + 2 * kdxpIndentTxtg;
    if (pvNil == pdyp)
        return;

    _FetchLin(kcbMax - 1, &lin);
    *pdyp = lin.dypTot + lin.dyp;
}

/***************************************************************************
    Constructor for the plain line text document display gob.
***************************************************************************/
LineTextGraphicsDocument::LineTextGraphicsDocument(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb, long onn, ulong grfont, long dypFont, long cchTab) : LineTextGraphicsDocument_PAR(ptxtb, pgcb)
{
    RC rc;
    achar ch = kchSpace;
    GraphicsEnvironment gnv(this);

    gnv.SetFont(onn, fontNil, dypFont);
    gnv.GetRcFromRgch(&rc, &ch, 1);
    _dxpChar = rc.Dxp();
    _onn = onn;
    _grfont = grfont;
    _dypFont = dypFont;
    _cchTab = LwBound(cchTab, 1, kcbMax);
}

/***************************************************************************
    Static method to create a new plain line text doc display gob.
***************************************************************************/
PLineTextGraphicsDocument LineTextGraphicsDocument::PtxlgNew(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb, long onn, ulong grfont, long dypFont, long cchTab)
{
    PLineTextGraphicsDocument ptxlg;

    if (pvNil == (ptxlg = NewObj LineTextGraphicsDocument(ptxtb, pgcb, onn, grfont, dypFont, cchTab)))
        return pvNil;
    if (!ptxlg->_FInit())
    {
        ReleasePpo(&ptxlg);
        return pvNil;
    }
    ptxlg->Activate(fTrue);
    return ptxlg;
}

/***************************************************************************
    Get the width of the logical "page".  For a LineTextGraphicsDocument, this is some big
    value, so we do no word wrap.
***************************************************************************/
long LineTextGraphicsDocument::_DxpDoc(void)
{
    return kswMax;
}

/***************************************************************************
    Set the tab width.
***************************************************************************/
void LineTextGraphicsDocument::SetDxpTab(long dxp)
{
    AssertThis(0);
    long cch;

    cch = LwBound(dxp / _dxpChar, 1, kswMax / _dxpChar);
    if (cch != _cchTab)
    {
        _cchTab = cch;
        InvalCp(0, _ptxtb->CpMac(), _ptxtb->CpMac());
    }
}

/***************************************************************************
    Set the document width.  Does nothing.
***************************************************************************/
void LineTextGraphicsDocument::SetDxpDoc(long dxp)
{
    AssertThis(0);
}

/***************************************************************************
    Get the character properties for display.  These are the same for all
    characters in the LineTextGraphicsDocument.
***************************************************************************/
void LineTextGraphicsDocument::_FetchChp(long cp, PCHP pchp, long *pcpMin, long *pcpLim)
{
    AssertIn(cp, 0, _ptxtb->CpMac());
    AssertVarMem(pchp);
    AssertNilOrVarMem(pcpMin);
    AssertNilOrVarMem(pcpLim);

    pchp->Clear();
    pchp->grfont = _grfont;
    pchp->onn = _onn;
    pchp->dypFont = _dypFont;
    pchp->acrFore = kacrBlack;
    pchp->acrBack = kacrWhite;
    if (pvNil != pcpMin)
        *pcpMin = 0;
    if (pvNil != pcpLim)
        *pcpLim = _ptxtb->CpMac();
}

/***************************************************************************
    Get the paragraph properties for disply.  These are constant for all
    characters in the LineTextGraphicsDocument.
***************************************************************************/
void LineTextGraphicsDocument::_FetchPap(long cp, PPAP ppap, long *pcpMin, long *pcpLim)
{
    AssertIn(cp, 0, _ptxtb->CpMac());
    AssertVarMem(ppap);
    AssertNilOrVarMem(pcpMin);
    AssertNilOrVarMem(pcpLim);

    ClearPb(ppap, size(PAP));
    ppap->dxpTab = (short)LwMul(_cchTab, _dxpChar);
    ppap->numLine = kdenLine;
    ppap->numAfter = kdenAfter;
    if (pvNil != pcpMin)
        *pcpMin = 0;
    if (pvNil != pcpLim)
        *pcpLim = _ptxtb->CpMac();
}

struct TextDocumentGraphicsObject::ClipboardHost : ClipboardViewHost
{
    PTextDocumentGraphicsObject view;
    PRichTextDocumentGraphicsObject rich;
    PClipboardObject clipboard = nullptr;
    PDocumentBase *output = nullptr;

    explicit ClipboardHost(PTextDocumentGraphicsObject view)
        : view(view), rich(view->FIs(kclsRichTextDocumentGraphicsObject)
                               ? static_cast<PRichTextDocumentGraphicsObject>(view) : nullptr)
    {
    }

    MMTextClipboardServices Services()
    {
        return {this, rich ? MM_TEXT_CLIPBOARD_RICH : MM_TEXT_CLIPBOARD_PLAIN, Call, nullptr};
    }

    static int Call(void *context, MMTextClipboardOperation operation, MMTextClipboardRequest *q)
    {
        auto &host = *static_cast<ClipboardHost *>(context);
        auto view = host.view;
        auto document = static_cast<PDocumentBase>(q->document);
        return host.Guard([&]() -> int {
            switch (operation)
            {
            case MM_TEXT_CLIPBOARD_SELECTION:
                q->anchor = view->_selection.anchor;
                q->focus = view->_selection.focus;
                break;
            case MM_TEXT_CLIPBOARD_ALLOCATE:
                q->document = static_cast<PDocumentBase>(
                    NewObj TextClipboard(host.rich ? TextClipboard::Kind::Rich : TextClipboard::Kind::Plain));
                return q->document != nullptr;
            case MM_TEXT_CLIPBOARD_COPY:
                return static_cast<TextClipboard *>(document)->FCapture(view->_ptxtb, q->first, q->inserted);
            case MM_TEXT_CLIPBOARD_PUBLISH: *host.output = document; break;
            case MM_TEXT_CLIPBOARD_RELEASE: document->Release(); break;
            case MM_TEXT_CLIPBOARD_CLEAR: view->FReplace(pvNil, 0, q->anchor, q->focus); break;
            case MM_TEXT_CLIPBOARD_HAS_FORMAT: return Format(host.clipboard, kclsTextDocumentBase, nullptr);
            case MM_TEXT_CLIPBOARD_ACQUIRE:
                if (q->format == MM_TEXT_CLIPBOARD_SPAN)
                {
                    if (!Format(host.clipboard, kclsTextClipboard, &q->document))
                        return 0;
                    auto span = static_cast<TextClipboard *>(static_cast<PDocumentBase>(q->document));
                    q->snapshot = &span->Snapshot();
                    q->snapshot_rich = span->FRichPaste();
                    return 1;
                }
                return Format(host.clipboard, q->format == MM_TEXT_CLIPBOARD_RICH ? kclsRichTextDocument
                                                                                 : kclsTextDocumentBase,
                              &q->document);
            case MM_TEXT_CLIPBOARD_SIZE: q->inserted = static_cast<PTextDocumentBase>(document)->CpMac(); break;
            case MM_TEXT_CLIPBOARD_HIDE: view->HideSel(); break;
            case MM_TEXT_CLIPBOARD_SHOW: view->ShowSel(); break;
            case MM_TEXT_CLIPBOARD_BUMP_UNDO: view->_ptxtb->BumpCombineUndo(); break;
            case MM_TEXT_CLIPBOARD_IS_RICH: return document->FIs(kclsRichTextDocument);
            case MM_TEXT_CLIPBOARD_PLAIN_STYLE: host.rich->_EnsureChpIns(); break;
            case MM_TEXT_CLIPBOARD_PASTE_PLAIN:
                if (q->snapshot)
                {
                    auto bytes = q->snapshot->bytes.buffers[0].data;
                    if (host.rich)
                        return static_cast<PRichTextDocument>(view->_ptxtb)->FReplaceRgch(
                            bytes, q->inserted, q->first, q->deleted, &host.rich->_chpIns);
                    return view->_ptxtb->FReplaceRgch(bytes, q->inserted, q->first, q->deleted);
                }
                if (host.rich)
                    return static_cast<PRichTextDocument>(view->_ptxtb)->FReplaceTxtb(
                        static_cast<PTextDocumentBase>(document), 0, q->inserted, q->first, q->deleted, &host.rich->_chpIns);
                return view->_ptxtb->FReplaceTxtb(static_cast<PTextDocumentBase>(document),
                                                 0, q->inserted, q->first, q->deleted);
            case MM_TEXT_CLIPBOARD_PASTE_RICH:
                if (q->snapshot)
                    return static_cast<PRichTextDocument>(view->_ptxtb)->FReplaceSpan(*q->snapshot, q->first, q->deleted);
                return static_cast<PRichTextDocument>(view->_ptxtb)->FReplaceTxrd(
                    static_cast<PRichTextDocument>(document), 0, q->inserted, q->first, q->deleted);
            case MM_TEXT_CLIPBOARD_CARET: view->SetSel(q->first, q->first); break;
            default: Bug("Unknown text clipboard operation"); return 0;
            }
            return 1;
        });
    }
};

bool TextDocumentGraphicsObject::_FCopySel(PDocumentBase *ppdocb)
{
    AssertThis(0);
    AssertNilOrVarMem(ppdocb);
    ClipboardHost host(this);
    host.output = ppdocb;
    const auto services = host.Services();
    return host.Check(mm_text_clipboard_copy(ppdocb != nullptr, &services)) > 0;
}

void TextDocumentGraphicsObject::_ClearSel()
{
    AssertThis(0);
    ClipboardHost host(this);
    const auto services = host.Services();
    host.Check(mm_text_clipboard_clear(&services));
}

bool TextDocumentGraphicsObject::_FPaste(PClipboardObject pclip, bool fDoIt, long cid)
{
    AssertThis(0);
    AssertPo(pclip, 0);
    ClipboardHost host(this);
    host.clipboard = pclip;
    const auto services = host.Services();
    return host.Check(mm_text_clipboard_paste(cid == cidPaste, fDoIt, &services)) > 0;
}

/***************************************************************************
    Constructor for a rich text document display gob.
***************************************************************************/
RichTextDocumentGraphicsObject::RichTextDocumentGraphicsObject(PRichTextDocument ptxrd, PGraphicsObjectBlock pgcb) : RichTextDocumentGraphicsObject_PAR(ptxrd, pgcb)
{
}

/***************************************************************************
    Create a new rich text document display GraphicsObject.
***************************************************************************/
PRichTextDocumentGraphicsObject RichTextDocumentGraphicsObject::PtxrgNew(PRichTextDocument ptxrd, PGraphicsObjectBlock pgcb)
{
    PRichTextDocumentGraphicsObject ptxrg;

    if (pvNil == (ptxrg = NewObj RichTextDocumentGraphicsObject(ptxrd, pgcb)))
        return pvNil;
    if (!ptxrg->_FInit())
    {
        ReleasePpo(&ptxrg);
        return pvNil;
    }
    ptxrg->Activate(fTrue);
    return ptxrg;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a RichTextDocumentGraphicsObject.
***************************************************************************/
void RichTextDocumentGraphicsObject::AssertValid(LegacyUlong grf)
{
    RichTextDocumentGraphicsObject_PAR::AssertValid(0);
    AssertNilOrPo(_ptrul, 0);
}
#endif // DEBUG

/***************************************************************************
    Get the character properties for displaying the given cp.
***************************************************************************/
void RichTextDocumentGraphicsObject::_FetchChp(long cp, PCHP pchp, long *pcpMin, long *pcpLim)
{
    ((PRichTextDocument)_ptxtb)->FetchChp(cp, pchp, pcpMin, pcpLim);
}

/***************************************************************************
    Get the paragraph properties for displaying the given cp.
***************************************************************************/
void RichTextDocumentGraphicsObject::_FetchPap(long cp, PPAP ppap, long *pcpMin, long *pcpLim)
{
    ((PRichTextDocument)_ptxtb)->FetchPap(cp, ppap, pcpMin, pcpLim);
}

/***************************************************************************
    Set the tab width for the currently selected paragraph(s).
***************************************************************************/
void RichTextDocumentGraphicsObject::SetDxpTab(long dxp)
{
    AssertThis(0);
    long cpMin, cpLim, cpAnchor, cpOther;
    PAP papOld, papNew;

    dxp = LwRoundClosest(dxp, kdzpInch / 8);
    dxp = LwBound(dxp, kdzpInch / 8, 100 * kdzpInch);
    ClearPb(&papOld, size(PAP));
    papNew = papOld;

    cpMin = LwMin(cpAnchor = _selection.anchor, cpOther = _selection.focus);
    cpLim = LwMax(_selection.anchor, _selection.focus);

    papNew.dxpTab = (short)dxp;
    _SwitchSel(fFalse, ginNil);
    if (!((PRichTextDocument)_ptxtb)->FApplyPap(cpMin, cpLim - cpMin, &papNew, &papOld, &cpMin, &cpLim))
    {
        _SwitchSel(fTrue, kginMark);
    }

    SetSel(cpAnchor, cpOther);
    ShowSel();
}

/***************************************************************************
    Set the selection for the RichTextDocumentGraphicsObject.  Invalidates _chpIns if the selection
    changes.
***************************************************************************/
void RichTextDocumentGraphicsObject::SetSel(long cpAnchor, long cpOther, long gin)
{
    AssertThis(0);
    if (!mm_text_selection_will_change(&_selection, cpAnchor, cpOther, _ptxtb->CpMac() - 1))
        return;

    _fValidChp = fFalse;
    RichTextDocumentGraphicsObject_PAR::SetSel(cpAnchor, cpOther, gin);
    if (pvNil != _ptrul)
    {
        PAP pap;

        _FetchPap(LwMin(_selection.anchor, _selection.focus), &pap);
        _ptrul->SetDxpTab(pap.dxpTab);
    }
}

/***************************************************************************
    Get the chp to use to replace the given range of characters. If the
    range is empty and not at the beginning of a paragraph, gets the chp
    of the previous character. Otherwise gets the chp of the character at
    LwMin(cp1, cp2).
***************************************************************************/
void RichTextDocumentGraphicsObject::_FetchChpSel(long cp1, long cp2, PCHP pchp)
{
    AssertThis(0);
    AssertVarMem(pchp);

    long cp = LwMin(cp1, cp2);

    if (cp1 == cp2 && cp1 > 0)
    {
        if (!_ptxtb->FMinPara(cp) || _ptxtb->FMinPara(cp2 = _ptxtb->CpNext(cp)) || cp2 >= _ptxtb->CpMac())
        {
            cp = _ptxtb->CpPrev(cp);
        }
    }

    // NOTE: don't just call _FetchChp here.  _FetchChp allows derived
    // classes to modify the chp used for display without affecting the
    // chp used for editing.  This chp is an editing chp.  Same note
    // applies several other places in this file.
    ((PRichTextDocument)_ptxtb)->FetchChp(cp, pchp);
}

/***************************************************************************
    Make sure the _chpIns is valid.
***************************************************************************/
void RichTextDocumentGraphicsObject::_EnsureChpIns(void)
{
    AssertThis(0);

    if (!_fValidChp)
    {
        _FetchChpSel(_selection.anchor, _selection.focus, &_chpIns);
        _fValidChp = fTrue;
    }
}

/***************************************************************************
    Replaces the characters between cp1 and cp2 with the given ones.
***************************************************************************/
bool RichTextDocumentGraphicsObject::FReplace(achar *prgch, long cch, long cp1, long cp2)
{
    AssertIn(cch, 0, kcbMax);
    AssertPvCb(prgch, cch);
    AssertIn(cp1, 0, _ptxtb->CpMac());
    AssertIn(cp2, 0, _ptxtb->CpMac());
    CHP chp;
    bool fSetChpIns = fFalse;

    HideSel();
    SortLw(&cp1, &cp2);
    if (cp1 == LwMin(_selection.anchor, _selection.focus) && cp2 == LwMax(_selection.anchor, _selection.focus))
    {
        _EnsureChpIns();
        chp = _chpIns;
        fSetChpIns = fTrue;
    }
    else
        _FetchChpSel(cp1, cp2, &chp);

    if (!((PRichTextDocument)_ptxtb)->FReplaceRgch(prgch, cch, cp1, cp2 - cp1, &chp))
        return fFalse;

    cp1 += cch;
    SetSel(cp1, cp1);
    ShowSel();

    if (fSetChpIns)
    {
        // preserve the _chpIns
        _chpIns = chp;
        _fValidChp = fTrue;
    }

    return fTrue;
}

/***************************************************************************
    Apply the given character properties to the current selection.
***************************************************************************/
bool RichTextDocumentGraphicsObject::FApplyChp(PCHP pchp, PCHP pchpDiff)
{
    AssertThis(0);
    AssertVarMem(pchp);
    AssertNilOrVarMem(pchpDiff);

    long cpMin, cpLim, cpAnchor, cpOther;
    ulong grfont;

    cpMin = LwMin(cpAnchor = _selection.anchor, cpOther = _selection.focus);
    cpLim = LwMax(_selection.anchor, _selection.focus);

    if (cpMin == cpLim)
    {
        if (pvNil == pchpDiff)
        {
            _chpIns = *pchp;
            _fValidChp = fTrue;
            return fTrue;
        }

        _EnsureChpIns();
        if (fontNil != (grfont = pchp->grfont ^ pchpDiff->grfont))
            _chpIns.grfont = (_chpIns.grfont & ~grfont) | (pchp->grfont & grfont);
        if (pchp->onn != pchpDiff->onn)
            _chpIns.onn = pchp->onn;
        if (pchp->dypFont != pchpDiff->dypFont)
            _chpIns.dypFont = pchp->dypFont;
        if (pchp->dypOffset != pchpDiff->dypOffset)
            _chpIns.dypOffset = pchp->dypOffset;
        if (pchp->acrFore != pchpDiff->acrFore)
            _chpIns.acrFore = pchp->acrFore;
        if (pchp->acrBack != pchpDiff->acrBack)
            _chpIns.acrBack = pchp->acrBack;
        AssertThis(0);
        return fTrue;
    }

    _SwitchSel(fFalse, ginNil);
    if (!((PRichTextDocument)_ptxtb)->FApplyChp(cpMin, cpLim - cpMin, pchp, pchpDiff))
    {
        _SwitchSel(fTrue, kginMark);
        return fFalse;
    }
    _fValidChp = fFalse;
    SetSel(cpAnchor, cpOther);
    ShowSel();

    return fTrue;
}

/***************************************************************************
    Apply the given paragraph properties to the current selection.
***************************************************************************/
bool RichTextDocumentGraphicsObject::FApplyPap(PPAP ppap, PPAP ppapDiff, bool fExpand)
{
    AssertThis(0);
    AssertVarMem(ppap);
    AssertNilOrVarMem(ppapDiff);
    long cpMin, cpLim, cpAnchor, cpOther;

    cpMin = LwMin(cpAnchor = _selection.anchor, cpOther = _selection.focus);
    cpLim = LwMax(_selection.anchor, _selection.focus);

    _SwitchSel(fFalse, ginNil);
    if (!((PRichTextDocument)_ptxtb)->FApplyPap(cpMin, cpLim - cpMin, ppap, ppapDiff, pvNil, pvNil, fExpand))
    {
        _SwitchSel(fTrue, kginMark);
        return fFalse;
    }

    SetSel(cpAnchor, cpOther);
    ShowSel();

    return fTrue;
}

/***************************************************************************
    Apply a character or paragraph property
***************************************************************************/
bool RichTextDocumentGraphicsObject::FCmdApplyProperty(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    CHP chpOld, chpNew;
    PAP papOld, papNew;
    long onn;
    String stn;

    ClearPb(&papOld, size(PAP));
    papNew = papOld;

    _EnsureChpIns();
    chpOld = chpNew = _chpIns;

    switch (pcmd->cid)
    {
    case cidPlain:
        chpNew.grfont = fontNil;
        chpOld.grfont = (ulong)~fontNil;
        goto LApplyChp;
    case cidBold:
        chpNew.grfont ^= fontBold;
        goto LApplyChp;
    case cidItalic:
        chpNew.grfont ^= fontItalic;
        goto LApplyChp;
    case cidUnderline:
        chpNew.grfont ^= fontUnderline;
        goto LApplyChp;
    case cidChooseFont:
        if (pvNil == pcmd->pgg || pcmd->pgg->IvMac() != 1 || !stn.FSetData(pcmd->pgg->QvGet(0), pcmd->pgg->Cb(0)))
        {
            break;
        }
        if (!vntl.FGetOnn(&stn, &onn))
            break;
        chpNew.onn = onn;
        chpOld.onn = ~onn;
        goto LApplyChp;
    case cidChooseSubSuper:
        // the amount to offset by is pcmd->rglw[0] ^ (1L << 31), so 0 can be
        // used to indicate that we're to ask the user.
        if (pcmd->rglw[0] == 0)
        {
            long dyp = _chpIns.dypOffset;

            // ask the user for the amount to sub/superscript by
            if (!_FGetOtherSubSuper(&dyp))
                return fTrue;
            pcmd->rglw[0] = dyp ^ (1L << 31);
        }
        chpNew.dypOffset = pcmd->rglw[0] ^ (1L << 31);
        chpOld.dypOffset = ~chpNew.dypOffset;
        goto LApplyChp;
    case cidChooseFontSize:
        if (pcmd->rglw[0] == 0)
        {
            long dyp = _chpIns.dypFont;

            // ask the user for the font size
            if (!_FGetOtherSize(&dyp))
                return fTrue;
            pcmd->rglw[0] = dyp;
        }
        if (!FIn(pcmd->rglw[0], 6, 256))
            return fTrue;
        chpNew.dypFont = pcmd->rglw[0];
        chpOld.dypFont = ~pcmd->rglw[0];
    LApplyChp:
        FApplyChp(&chpNew, &chpOld);
        break;

    case cidJustifyLeft:
        papNew.jc = jcLeft;
        papOld.jc = jcLim;
        goto LApplyPap;
    case cidJustifyCenter:
        papNew.jc = jcCenter;
        papOld.jc = jcLim;
        goto LApplyPap;
    case cidJustifyRight:
        papNew.jc = jcRight;
        papOld.jc = jcLim;
        goto LApplyPap;
    case cidIndentNone:
        papNew.nd = ndNone;
        papOld.nd = ndLim;
        goto LApplyPap;
    case cidIndentFirst:
        papNew.nd = ndFirst;
        papOld.nd = ndLim;
        goto LApplyPap;
    case cidIndentRest:
        papNew.nd = ndRest;
        papOld.nd = ndLim;
        goto LApplyPap;
    case cidIndentAll:
        papNew.nd = ndAll;
        papOld.nd = ndLim;
    LApplyPap:
        FApplyPap(&papNew, &papOld);
        break;
    }

    return fTrue;
}

/***************************************************************************
    Get a font size from the user.
***************************************************************************/
bool RichTextDocumentGraphicsObject::_FGetOtherSize(long *pdypFont)
{
    AssertThis(0);
    AssertVarMem(pdypFont);

    TrashVar(pdypFont);
    return fFalse;
}

/***************************************************************************
    Get the amount to sub/superscript from the user.
***************************************************************************/
bool RichTextDocumentGraphicsObject::_FGetOtherSubSuper(long *pdypOffset)
{
    AssertThis(0);
    AssertVarMem(pdypOffset);

    TrashVar(pdypOffset);
    return fFalse;
}

/***************************************************************************
    Apply a character or paragraph property
***************************************************************************/
bool RichTextDocumentGraphicsObject::FSetColor(AbstractColor *pacrFore, AbstractColor *pacrBack)
{
    AssertThis(0);
    AssertNilOrPo(pacrFore, 0);
    AssertNilOrPo(pacrBack, 0);
    CHP chp, chpDiff;

    chp.Clear();
    chpDiff.Clear();

    if (pvNil != pacrFore)
    {
        chp.acrFore = *pacrFore;
        chpDiff.acrFore.SetToInvert();
        if (chpDiff.acrFore == chp.acrFore)
            chpDiff.acrFore.SetToClear();
    }
    if (pvNil != pacrBack)
    {
        chp.acrBack = *pacrBack;
        chpDiff.acrBack.SetToInvert();
        if (chpDiff.acrBack == chp.acrBack)
            chpDiff.acrBack.SetToClear();
    }

    return FApplyChp(&chp, &chpDiff);
}

/***************************************************************************
    Enable, check/uncheck property commands.
***************************************************************************/
bool RichTextDocumentGraphicsObject::FEnablePropCmd(PCommand pcmd, ulong *pgrfeds)
{
    PAP pap;
    bool fCheck;
    String stn, stnT;

    _EnsureChpIns();
    ((PRichTextDocument)_ptxtb)->FetchPap(LwMin(_selection.anchor, _selection.focus), &pap);

    switch (pcmd->cid)
    {
    case cidPlain:
        fCheck = (_chpIns.grfont == fontNil);
        break;
    case cidBold:
        fCheck = FPure(_chpIns.grfont & fontBold);
        break;
    case cidItalic:
        fCheck = FPure(_chpIns.grfont & fontItalic);
        break;
    case cidUnderline:
        fCheck = FPure(_chpIns.grfont & fontUnderline);
        break;

    case cidChooseFont:
        if (pvNil == pcmd->pgg || pcmd->pgg->IvMac() != 1)
            break;
        if (!stnT.FSetData(pcmd->pgg->PvLock(0), pcmd->pgg->Cb(0)))
        {
            pcmd->pgg->Unlock();
            break;
        }
        pcmd->pgg->Unlock();
        vntl.GetStn(_chpIns.onn, &stn);
        fCheck = stn.FEqual(&stnT);
        break;

    case cidChooseFontSize:
        fCheck = (_chpIns.dypFont == pcmd->rglw[0]);
        break;
    case cidChooseSubSuper:
        fCheck = (_chpIns.dypOffset == (pcmd->rglw[0] ^ (1L << 31)));
        break;

    case cidJustifyLeft:
        fCheck = (pap.jc == jcLeft);
        break;
    case cidJustifyCenter:
        fCheck = (pap.jc == jcCenter);
        break;
    case cidJustifyRight:
        fCheck = (pap.jc == jcRight);
        break;
    case cidIndentNone:
        fCheck = (pap.nd == ndNone);
        break;
    case cidIndentFirst:
        fCheck = (pap.nd == ndFirst);
        break;
    case cidIndentRest:
        fCheck = (pap.nd == ndRest);
        break;
    case cidIndentAll:
        fCheck = (pap.nd == ndAll);
        break;
    }
    *pgrfeds = fCheck ? fedsEnable | fedsCheck : fedsEnable | fedsUncheck;

    return fTrue;
}
