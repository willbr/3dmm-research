#ifndef TEXT_FORMAT_VALUES_H
#define TEXT_FORMAT_VALUES_H

#include "mm/text_format.h"

namespace KauaiTextFormat
{
inline MMTextCharacter PackCharacter(const CHP &value)
{
    return {static_cast<MMU32>(value.grfont), value.onn, static_cast<MMI32>(value.dypFont),
            static_cast<MMI32>(value.dypOffset), static_cast<MMU32>(value.acrFore.LwGet()),
            static_cast<MMU32>(value.acrBack.LwGet())};
}

inline CHP UnpackCharacter(const MMTextCharacter &value)
{
    CHP native;
    native.grfont = value.style;
    native.onn = value.font;
    native.dypFont = value.height;
    native.dypOffset = value.offset;
    native.acrFore.SetFromLw(value.foreground);
    native.acrBack.SetFromLw(value.background);
    return native;
}

inline MMTextParagraph PackParagraph(const PAP &value)
{
    return {value.jc, value.nd, value.dxpTab, value.numLine, value.dypExtraLine, value.numAfter, value.dypExtraAfter};
}

inline PAP UnpackParagraph(const MMTextParagraph &value)
{
    return {static_cast<byte>(value.justification), static_cast<byte>(value.indent), static_cast<short>(value.tab),
            static_cast<short>(value.line), static_cast<short>(value.extra_line), static_cast<short>(value.after),
            static_cast<short>(value.extra_after)};
}
}

#endif
