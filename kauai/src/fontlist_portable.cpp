/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_font_host.h"
#include "frame.h"
#undef size
ASSERTNAME

bool FontList::_FInitPortable(void)
{
    PStringTable_GST table = pvNil;
    auto fail = [&]() {
        ReleasePpo(&table);
        PushErc(ercGfxNoFontList);
        return false;
    };
    try
    {
        table = StringTable_GST::PgstNew(sizeof(LegacyLong));
        if (!table)
            return fail();
        auto storage = table->CoreStrings();
        MMU32 system;
        const bool built = mm_studio_font_build_list(&storage,
            [](void *, const void *left, MMU32 leftCount, const void *right, MMU32 rightCount) -> int {
                const auto order = FcmpCompareUserRgch(const_cast<achar *>(static_cast<const achar *>(left)), leftCount,
                                                     const_cast<achar *>(static_cast<const achar *>(right)), rightCount);
                return order == fcmpLt ? -1 : order == fcmpGt ? 1 : 0;
            }, &system) != 0;
        table->ApplyCoreStrings(storage);
        if (!built)
            return fail();
        ReleasePpo(&_pgst);
        _pgst = table;
        _onnSystem = system;
        _fPortableFonts = true;
        mm_studio_font_note_enumeration(1);
        AssertThis(0);
        return true;
    }
    catch (const std::bad_alloc &)
    {
        return fail();
    }
}
