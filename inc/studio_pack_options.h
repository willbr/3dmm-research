/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef STUDIO_PACK_OPTIONS_H
#define STUDIO_PACK_OPTIONS_H
#include <memory>
#include <string>
namespace StudioPacks
{
std::string UTF8(const void *text, std::size_t count);
std::string UTF8(PString text);
bool SetText(PString text, const std::string &utf8);
bool SetFilename(const MMFilenameValue *path, const std::string &utf8, FileType type = ftgNil);
TagSourceAccess ResolveSource(const void *longText, MMU32 longCount, const void *shortText, MMU32 shortCount,
                              const MMFilenameValue *path);
class Options
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    Options();
    ~Options();
    void Initialize(PDialog dialog);
    bool Handle(PDialog dialog, LegacyLong item, bool &handled);
};
} // namespace StudioPacks
#endif
