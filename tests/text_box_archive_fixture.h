#pragma once

#include <cstring>
#include "movie_archive_host.h"
#include "mm/text_box_runtime.h"
#include "rich_text_data.h"

namespace TextBoxArchiveFixture
{
inline void SetBounds(MMTextBoxState &state, MMI32 left, MMI32 top, MMI32 right, MMI32 bottom)
{
    state.left = left;
    state.top = top;
    state.right = right;
    state.bottom = bottom;
}

inline bool Write(PChunkyFile file, ChunkNumber number, const MMTextBoxState &state)
{
    MovieArchiveHost host{file};
    const auto editor = host.Editor();
    return mm_text_box_write(&state, number, &editor) > 0;
}

inline bool Read(PChunkyFile file, ChunkNumber number, MMTextBoxState &state, MMTextChunk *child)
{
    MovieArchiveHost host{file};
    const auto editor = host.Editor();
    return mm_text_box_read(&state, number, child, &editor) > 0;
}

inline bool SetBigEndianDefaultFont(PChunkyFile file, ChunkIdentification rich)
{
    const byte name[] = {4, 4, 0, 5, 0, 'A', 0, 'r', 0, 'i', 0, 'a', 0, 'l', 0, 0};
    byte root[16 + sizeof(name)];
    DataBlock block;
    if (!file->FFind(rich.ctg, rich.cno, &block) || !block.FReadRgb(root, 16, 0))
        return false;
    std::memcpy(root + 16, name, sizeof(name));
    return file->FPutPv(root, sizeof(root), rich.ctg, rich.cno);
}

inline bool AddLittleEndianFont(RichTextData &text)
{
    const byte argument[] = {0, 0, 0, 0, 0, 0, 5, 5, 11, 0, 'C', 0, 'o', 0, 'u', 0, 'r', 0, 'i', 0,
                             'e', 0, 'r', 0, ' ', 0, 'N', 0, 'e', 0, 'w', 0, 0, 0};
    text.arguments = mm_text_collection_new(MM_TEXT_ARGUMENTS, nullptr);
    return text.arguments && mm_text_collection_add_argument(text.arguments, argument, sizeof(argument),
                                                             0x02000001, nullptr) &&
           text.FAddProperty({0x02000002, 1});
}
} // namespace TextBoxArchiveFixture
