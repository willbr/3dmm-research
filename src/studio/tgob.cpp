/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

  tgob.cpp

  Author: Sean Selitrennikoff

  Date: June, 1995

  This file contains all functionality for a whole lite text-gob.

***************************************************************************/

#include "studio.h"
#include <exception>
#include "document_storage_host.h"
#include "mm/studio_text_control.h"

ASSERTNAME
RTCLASS(TextGraphicsObject)

/****************************************************
 *
 * Constructor for text gobs.
 *
 ****************************************************/
TextGraphicsObject::TextGraphicsObject(GraphicsObjectBlock *pgcb) : GraphicsObject(pgcb)
{
    _acrFore = kacrBlack;
    _acrBack = kacrClear;
    _tav = tavTop;
    _tah = tahCenter;
    _onn = vapp.OnnDefVariable();
    _dypFont = vapp.DypTextDef();
}

/****************************************************
 *
 * Constructor for text gobs.
 *
 ****************************************************/
TextGraphicsObject::TextGraphicsObject(long hid) : GraphicsObject(hid)
{
    _acrFore = kacrBlack;
    _acrBack = kacrClear;
}

namespace
{
struct TextControlDrawHost : DocumentStorageHost
{
    PGraphicsEnvironment graphics;
    AbstractColor foreground, background;
    const MMStudioTextControlServices services{this, Measure, Draw};

    TextControlDrawHost(PGraphicsEnvironment graphics, AbstractColor foreground, AbstractColor background)
        : DocumentStorageHost(nullptr), graphics(graphics), foreground(foreground), background(background) {}

    static int Measure(void *context, const MMStringValue *text, MMI32 *width)
    {
        auto &host = *static_cast<TextControlDrawHost *>(context);
        return host.Guard([&] {
            auto counted = static_cast<PPascalString>(text->buffer);
            RC bounds;
            host.graphics->GetRcFromRgch(&bounds, PrgchSt(counted), CchSt(counted), 0, 0);
            *width = bounds.Dxp();
            return 1;
        });
    }

    static int Draw(void *context, const MMStringValue *text, const MMStudioTextControlPlacement *placement)
    {
        auto &host = *static_cast<TextControlDrawHost *>(context);
        return host.Guard([&] {
            auto counted = static_cast<PPascalString>(text->buffer);
            host.graphics->SetFontAlign(placement->horizontal, placement->vertical);
            host.graphics->DrawRgch(PrgchSt(counted), CchSt(counted), placement->x, placement->y,
                                    host.foreground, host.background);
            return 1;
        });
    }
};
} // namespace

/***************************************************************************
 *
 * Draw this text.
 *
 * Parameters:
 *	pgnv - The environment to write to.
 *  prcClip - The clipping rectangle.
 *
 * Returns:
 *  None.
 *
 ***************************************************************************/
void TextGraphicsObject::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    static_assert(int(tahLeft) == int(MM_FONT_ALIGN_LEFT) && int(tahCenter) == int(MM_FONT_ALIGN_CENTER) &&
                      int(tahRight) == int(MM_FONT_ALIGN_RIGHT) && int(tavTop) == int(MM_FONT_ALIGN_TOP) &&
                      int(tavCenter) == int(MM_FONT_ALIGN_MIDDLE) && int(tavBaseline) == int(MM_FONT_ALIGN_BASELINE) &&
                      int(tavBottom) == int(MM_FONT_ALIGN_BOTTOM),
                  "Studio label alignment");
    RC bounds;
    GetRc(&bounds, cooLocal);
    pgnv->SetOnn(_onn);
    pgnv->SetFontSize(_dypFont);
    String scratch;
    const MMStringValue text{_stn.Pst(), sizeof(achar), nullptr, nullptr};
    const MMStringValue display{scratch.Pst(), sizeof(achar), nullptr, nullptr};
    TextControlDrawHost host(pgnv, _acrFore, _acrBack);
    mm_studio_text_control_draw(&text, &display, bounds.Dxp(), bounds.Dyp(), _tah, _tav, &host.services);
    host.Rethrow();
}

/****************************************************
 *
 * Create Tgob's for any of the text based browsers
 * 		using the font specified by idsFont
 * Static routine
 * Parameters
 *		kidFrm = kid of text frame
 *		idsFont = string registry id
 *		tav = text align vertical
 *
 ****************************************************/
PTextGraphicsObject TextGraphicsObject::PtgobCreate(long kidFrm, long idsFont, long tav, long hid)
{
    RC rcRel;
    RC rcAbs;
    PGraphicsObject pgob;
    String stn;
    GraphicsObjectBlock gcb;
    long onn;
    PTextGraphicsObject ptgob;

    rcRel.xpLeft = rcRel.ypTop = krelZero;
    rcRel.xpRight = rcRel.ypBottom = krelOne;
    rcAbs.Set(0, 0, 0, 0);

    pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidFrm);

    if (pgob == pvNil)
        return pvNil;

    if (hidNil == hid)
        hid = GraphicsObject::HidUnique();
    gcb.Set(hid, pgob, fgobNil, kginDefault, &rcAbs, &rcRel);

    if (pvNil == (ptgob = NewObj TextGraphicsObject(&gcb)))
        return pvNil;

    if (idsFont != idsNil)
    {
        PStudio pstdio;

        pstdio = (PStudio)vapp.Pkwa()->PgobFromCls(kclsStudio);
        Assert(pstdio != pvNil, "Creating a TextGraphicsObject with no Studio present");
        pstdio->GetStnMisc(idsFont, &stn);
        vapp.FGetOnn(&stn, &onn); //  Ignore failure
        if (onn != onnNil)
            ptgob->SetFont(onn);
    }
    else
        Assert(ptgob->_onn == vapp.OnnDefVariable(), "Someone else set the _onn?");

    ptgob->_tav = tav;
    return ptgob;
}

/******************************************************************************
    SetAlign
        set the text alignment for this TextGraphicsObject

    Arguments:
        long tah  --  the horizontal alignment
        long tav  --  the vertical alignment
************************************************************ PETED ***********/
void TextGraphicsObject::SetAlign(long tah, long tav)
{
    if (tah != tahLim)
        _tah = tah;
    if (tav != tavLim)
        _tav = tav;
}

/******************************************************************************
    GetAlign
        Gets the text alignment for this TextGraphicsObject

    Arguments:
        long *ptah  --  pointer to take the horizontal alignment
        long *ptav  --  pointer to take the vertical alignment
************************************************************ PETED ***********/
void TextGraphicsObject::GetAlign(long *ptah, long *ptav)
{
    if (ptah != pvNil)
        *ptah = _tah;
    if (ptav != pvNil)
        *ptav = _tav;
}

#ifdef DEBUG

/*****************************************************************************
 *
 *	Mark memory used by the TextGraphicsObject
 *
 *	Parameters:
 *		None.
 *
 *	Returns:
 *		Nothing.
 *
 *****************************************************************************/
void TextGraphicsObject::MarkMem(void)
{
    AssertThis(0);

    TextGraphicsObject_PAR::MarkMem();
}

/*****************************************************************************\
 *
 *	Assert the validity of the TextGraphicsObject
 *
 *	Parameters:
 *		grf - bit array of options.
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void TextGraphicsObject::AssertValid(LegacyUlong grf)
{
    TextGraphicsObject_PAR::AssertValid(fobjAllocated);
}

#endif // DEBUG
