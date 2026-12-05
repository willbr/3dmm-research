/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_RICH_TEXT_LAYOUT_H
#define KAUAI_RICH_TEXT_LAYOUT_H
/* Typed document/font bindings for the shared C89 formatter. */
#include "mm/rich_text_layout.h"
#include <cassert>
#include <exception>
#include <stdexcept>
namespace KauaiTextLayout
{
enum { fchWhiteOverhang = MM_RICH_WHITE, fchBreak = MM_RICH_BREAK,
       fchMayBreak = MM_RICH_MAY_BREAK, fchIgnore = MM_RICH_IGNORE,
       fchTab = MM_RICH_TAB, kchObject = 1 };
enum { ndFirst = 1, ndRest = 2, ndAll = 3 };
const long kcchMaxChr = MM_RICH_BUFFER;
inline unsigned long Flags(unsigned long ch) { return mm_rich_text_flags(static_cast<MMU32>(ch)); }
struct Line
{
    long cpMin, dypTot;
    short ccp, xpLeft, dyp, dypAscent;
};
template<class Host> struct LineBinding
{
    using Character = typename Host::Character;
    using CHP = typename Host::CharacterProperties;
    using PAP = typename Host::ParagraphProperties;
    using RC = typename Host::Rectangle;
    Host *host = nullptr;
    CHP fetched, style;
    Character characters[MM_RICH_BUFFER];
    Line *line = nullptr;
    std::exception_ptr error;
    static MMRichTextParagraph Paragraph(const PAP &pap)
    {
        MMRichTextParagraph value = {static_cast<MMI32>(pap.jc), static_cast<MMI32>(pap.nd),
            static_cast<MMI32>(pap.dxpTab), static_cast<MMI32>(pap.numLine),
            static_cast<MMI32>(pap.numAfter), static_cast<MMI32>(pap.dypExtraLine),
            static_cast<MMI32>(pap.dypExtraAfter)};
        return value;
    }
    MMRichTextProvider Provider()
    {
        static_assert(sizeof(Character) == 1 || sizeof(Character) == 2, "formatter requires 1/2-byte characters");
        MMRichTextProvider value = {this, Call, characters, sizeof(Character)};
        return value;
    }
    void Check(int status)
    {
        if (error) std::rethrow_exception(error);
        if (status < 0) throw std::runtime_error("invalid rich-text formatter provider");
    }
    static int Call(void *context, MMRichTextOperation op, MMRichTextRequest *q)
    {
        LineBinding &b = *static_cast<LineBinding *>(context);
        try
        {
            RC rc;
            switch (op)
            {
            case MM_RICH_COPY_STYLE: b.style = b.fetched; break;
            case MM_RICH_SET_FONT: b.host->SetFont(b.style); break;
            case MM_RICH_WARM_FONT: b.host->WarmFont(); break;
            case MM_RICH_MEASURE:
                b.host->GetRcFromRgch(&rc, static_cast<Character *>(q->characters), q->count);
                q->left = static_cast<MMI32>(rc.xpLeft); q->right = static_cast<MMI32>(rc.xpRight);
                q->top = static_cast<MMI32>(rc.ypTop); q->bottom = static_cast<MMI32>(rc.ypBottom);
                break;
            case MM_RICH_OFFSET: q->value = static_cast<MMI32>(b.host->Offset(b.style)); break;
            case MM_RICH_FLAGS: q->flags = static_cast<MMU32>(b.host->Flags(static_cast<Character>(q->character))); break;
            case MM_RICH_LENGTH: q->value = static_cast<MMI32>(b.host->CpMac()); break;
            case MM_RICH_PARAGRAPH_START: q->value = b.host->FMinPara(q->cp); break;
            case MM_RICH_FETCH:
                b.host->FetchRgch(q->cp, q->count, static_cast<Character *>(q->characters)); break;
            case MM_RICH_OBJECT:
                q->value = b.host->FGetObjectRc(q->cp, &b.style, &rc);
                if (q->value)
                {
                    q->left = static_cast<MMI32>(rc.xpLeft); q->right = static_cast<MMI32>(rc.xpRight);
                    q->top = static_cast<MMI32>(rc.ypTop); q->bottom = static_cast<MMI32>(rc.ypBottom);
                }
                break;
            case MM_RICH_FETCH_STYLE:
            {
                long limit;
                b.host->FetchChp(q->cp, &b.fetched, &limit);
                q->value = static_cast<MMI32>(limit);
                break;
            }
            case MM_RICH_FETCH_PARAGRAPH:
            {
                PAP pap;
                long limit;
                b.host->FetchPap(q->cp, &pap, &limit);
                q->paragraph = Paragraph(pap);
                q->value = static_cast<MMI32>(limit);
                break;
            }
            case MM_RICH_PUBLISH:
                if (q->published & 1)
                {
                    b.line->xpLeft = static_cast<short>(q->line.xpLeft);
                    b.line->ccp = static_cast<short>(q->line.ccp);
                    b.line->dyp = static_cast<short>(q->line.dyp);
                }
                if (q->published & 2)
                {
                    b.line->dypAscent = static_cast<short>(q->line.dypAscent);
                    b.line->cpMin = q->line.cpMin; b.line->dypTot = q->line.dypTot;
                }
                break;
            case MM_RICH_INVALID_STYLE: assert(false); break;
            default: return -1;
            }
            return 0;
        }
        catch (...) { b.error = std::current_exception(); return -2; }
    }
};
template<class Host> void CalculateLine(Host &host, long width, long cpMin, long y, Line *line)
{
    LineBinding<Host> binding;
    binding.host = &host; binding.line = line;
    MMRichTextProvider provider = binding.Provider();
    binding.Check(mm_rich_text_line(&provider, static_cast<MMI32>(width),
                                   static_cast<MMI32>(cpMin), static_cast<MMI32>(y)));
}
} // namespace KauaiTextLayout
#endif
