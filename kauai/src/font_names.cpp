/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_names.h"
#include "platform_text.h"
#include <cstring>

namespace KauaiFonts
{
namespace
{
unsigned Unit(Encoding encoding)
{
    if (encoding == Encoding::legacyBytes)
        return 1;
    if (encoding == Encoding::utf16)
        return 2;
    return 0;
}

bool ToUtf8(Text text, std::string &utf8, bool name)
{
    utf8.clear();
    if (mm_text_host_to_utf8(KauaiText::Services(), text.data, text.units, Unit(text.encoding), name, &utf8,
                            [](void *context, const char *bytes, std::size_t count) -> int {
        try
        {
            static_cast<std::string *>(context)->append(bytes, count);
            return 1;
        }
        catch (...)
        {
            return 0;
        }
    }))
        return true;
    utf8.clear();
    return false;
}
}

bool TextToUtf8(Text text, std::string &utf8)
{
    return ToUtf8(text, utf8, false);
}

bool NameToUtf8(Text name, std::string &utf8)
{
    return ToUtf8(name, utf8, true);
}

bool NameFromUtf8(const std::string &utf8, Encoding encoding, std::vector<std::uint8_t> &name)
{
    name.clear();
    return mm_text_name_from_utf8(KauaiText::Services(), utf8.data(), utf8.size(), Unit(encoding), &name,
                                  [](void *context, const void *bytes, std::size_t count) -> int {
        auto &output = *static_cast<std::vector<std::uint8_t> *>(context);
        try
        {
            output.resize(count);
            std::memcpy(output.data(), bytes, count);
            return 1;
        }
        catch (...)
        {
            return 0;
        }
    }) != 0;
}
} // namespace KauaiFonts
