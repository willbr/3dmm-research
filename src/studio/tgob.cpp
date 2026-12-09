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
TextGraphicsObject::TextGraphicsObject(GraphicsObjectBlock *pgcb)
    : GraphicsObject(pgcb), _onn(onnNil), _dypFont(0), _tah(tahCenter), _tav(tavTop),
      _acrFore(kacrBlack), _acrBack(kacrClear) {}

void TextGraphicsObject::SetText(const MMStringValue &text)
{
    AssertThis(0);
    Assert(text.unit == sizeof(achar), "Unexpected label character width");
    const MMStringValue storage{_stn.Pstz(), sizeof(achar), nullptr, nullptr};
    mm_string_value_copy(&storage, text.buffer);
    InvalRc(pvNil, kginMark);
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

struct TextGraphicsObject::CreateHost : DocumentStorageHost
{
    PGraphicsObject parent = nullptr;
    PTextGraphicsObject control = nullptr;
    const MMStudioTextControlCreateServices services{this, Effect};

    CreateHost() : DocumentStorageHost(nullptr) {}

    static int Effect(void *context, MMStudioTextControlCreateEffect effect, MMStudioTextControlCreateRequest *request)
    {
        auto &host = *static_cast<CreateHost *>(context);
        const auto pending = host.exception;
        const int status = host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_TEXT_CONTROL_FIND_PARENT:
                host.parent = vapp.Pkwa()->PgobFromHid(request->parent);
                return host.parent != nullptr;
            case MM_STUDIO_TEXT_CONTROL_ASSIGN_ID:
                request->control = GraphicsObject::HidUnique();
                break;
            case MM_STUDIO_TEXT_CONTROL_ALLOCATE:
            {
                const auto &a = request->absolute;
                const auto &r = request->relative;
                RC absolute(a.left, a.top, a.right, a.bottom), relative(r.left, r.top, r.right, r.bottom);
                GraphicsObjectBlock block;
                block.Set(request->control, host.parent, fgobNil, kginDefault, &absolute, &relative);
                host.control = NewObj TextGraphicsObject(&block);
                return host.control != nullptr;
            }
            case MM_STUDIO_TEXT_CONTROL_DEFAULT_FONT:
                request->font = vapp.OnnDefVariable();
                request->font_size = vapp.DypTextDef();
                break;
            case MM_STUDIO_TEXT_CONTROL_NAMED_FONT:
            {
                const auto studio = static_cast<PStudio>(vapp.Pkwa()->PgobFromCls(kclsStudio));
                String name;
                if (!studio || !studio->FGetStnMisc(request->font_resource, &name))
                    return 0;
                long index;
                vapp.FGetOnn(&name, &index);
                request->font = index;
                break;
            }
            case MM_STUDIO_TEXT_CONTROL_APPLY_STYLE:
                host.control->_onn = request->font;
                host.control->_dypFont = request->font_size;
                host.control->_tah = request->horizontal;
                host.control->_tav = request->vertical;
                break;
            case MM_STUDIO_TEXT_CONTROL_DISCARD:
                ReleasePpo(&host.control);
                break;
            }
            return 1;
        });
        if (pending)
            host.exception = pending;
        return status;
    }
};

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
    static_assert(hidNil == MM_STUDIO_TEXT_AUTO_CONTROL_ID && idsNil == MM_STUDIO_TEXT_NO_FONT_RESOURCE &&
                      onnNil == MM_STUDIO_TEXT_NO_FONT,
                  "Studio label IDs");
    CreateHost host;
    const int status = mm_studio_text_control_create(kidFrm, hid, idsFont, tav, &host.services);
    host.Rethrow();
    return status > 0 ? host.control : nullptr;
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
