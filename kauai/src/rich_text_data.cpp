/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
#include <exception>
#include <new>
#include "rich_text_data.h"
#include "rich_text_store_host.h"
ASSERTNAME
static_assert(kctgRichText == MM_TEXT_ROOT && kctgText == MM_TEXT_BYTES && kctgTxtProps == MM_TEXT_PROPERTIES &&
                  kctgTxtPropArgs == MM_TEXT_ARGUMENTS && kcbMax == MM_TEXT_LIMIT,
              "rich text wire contract");
RichTextData::~RichTextData()
{
    MMRichTextState state = {};
    state.text = text;
    state.properties = properties;
    state.arguments = arguments;
    const auto archive = text.file ? RichTextStoreHost::FileArchive() : MMRichTextArchive{};
    mm_rich_text_archive_dispose(&state, &archive);
}
bool RichTextData::FSetTextBytes(const void *bytes, MMU32 count)
{
    if (count >= MM_STORAGE_LIMIT || (!bytes && count))
        return false;
    const auto files = KauaiWorkingFileServices();
    void *file = files->create_temp(files->context);
    if (!file)
        return false;
    if (count && !files->write(files->context, file, 0, bytes, count))
    {
        files->release(files->context, file);
        return false;
    }
    if (text.file)
        files->release(files->context, text.file);
    text = {file, 0, static_cast<MMI32>(count)};
    return true;
}
bool RichTextData::FReadText(void *out, MMU32 count) const
{
    const auto archive = RichTextStoreHost::FileArchive();
    return mm_rich_text_file_read(&archive, &text, 0, out, count) != 0;
}
bool RichTextData::FRead(PChunkyFile file, ChunkTagOrType type, ChunkNumber number)
{
    MovieArchiveHost movie{file};
    const auto editor = movie.Editor();
    RichTextStoreHost::Host host{editor, file->ReadOwner()};
    auto state = RichTextStoreHost::State(*this);
    const MMTextChunk chunk = {type, number};
    const int result = mm_rich_text_archive_read(&state, &chunk, &host.archive);
    if (result > 0)
        RichTextStoreHost::Publish(*this, state);
    host.Rethrow();
    return result > 0;
}
bool RichTextData::FCreateRoot(PChunkyFile file, ChunkIdentification *written, RichTextProperties *defaults,
                               PString fontName)
{
    MovieArchiveHost movie{file};
    const auto editor = movie.Editor();
    RichTextStoreHost::Host host{editor};
    auto services = host.Write();
    auto data = RichTextStoreHost::Defaults(*defaults);
    auto font = RichTextStoreHost::Font(*fontName);
    MMTextChunk out = {0, 0};
    int result = mm_rich_text_create(&data, &font, &out, RichTextStoreHost::NativeBig(), &services);
    if (out.type == MM_TEXT_ROOT)
    {
        written->ctg = out.type;
        written->cno = out.number;
    }
    host.Rethrow();
    return result > 0;
}
bool RichTextData::FWrite(PChunkyFile file, ChunkIdentification *written)
{
    MovieArchiveHost movie{file};
    return FWrite(movie.Editor(), written);
}
bool RichTextData::FWrite(const MMMovieArchiveEditor &editor, ChunkIdentification *written)
{
    RichTextStoreHost::Host host{editor};
    auto state = RichTextStoreHost::State(*this);
    MMTextChunk out = {0, 0};
    int result = mm_rich_text_archive_write(&state, nullptr, &out, &host.archive);
    if (out.type == MM_TEXT_ROOT)
    {
        written->ctg = out.type;
        written->cno = out.number;
    }
    host.Rethrow();
    return result > 0;
}
