/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_settings.h"
#include "studio_settings_reader.h"
#include "platform_files.h"
#include "platform_text.h"
#include "text_utf8.h"
#ifdef _WIN32
#include "settings_store_win.h"
#endif
#include <SDL3/SDL.h>
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace
{
using namespace KauaiSettings;
namespace fs = std::filesystem;
std::string Trim(std::string value)
{
    const auto first = value.find_first_not_of(" \t\r");
    if (first == std::string::npos)
        return {};
    return value.substr(first, value.find_last_not_of(" \t\r") - first + 1);
}
std::string Lower(std::string value)
{
    for (auto &ch : value)
        if (ch >= 'A' && ch <= 'Z')
            ch += 'a' - 'A';
    return value;
}
std::string Text(const NameChar *value)
{
#ifdef UNICODE
    std::vector<std::uint16_t> units(value, value + std::char_traits<NameChar>::length(value));
#elif defined(_WIN32)
    const auto length = KauaiText::ToUtf16(value, std::strlen(value), KauaiText::Encoding::WindowsAnsi, nullptr, 0);
    std::vector<std::uint16_t> units(length);
    if (length &&
        !KauaiText::ToUtf16(value, std::strlen(value), KauaiText::Encoding::WindowsAnsi, units.data(), length))
        throw std::runtime_error("Invalid settings text");
#else
    return value;
#endif
#if defined(UNICODE) || defined(_WIN32)
    std::string utf8;
    if (!KauaiText::EncodeUtf8(units, utf8))
        throw std::runtime_error("Invalid settings text");
    return utf8;
#endif
}
struct Document
{
    std::vector<std::string> lines;
    std::string indexedText;
    std::unique_ptr<MMIniDocument, decltype(&mm_ini_destroy)> index{nullptr, mm_ini_destroy};
    bool Parse(const char *input, std::size_t bytes)
    {
        indexedText.assign(input, bytes);
        index.reset(mm_ini_parse(indexedText.data(), indexedText.size()));
        if (!index)
            return false;
        std::size_t position = 0;
        MMIniText line;
        while (mm_ini_next_line(indexedText.data(), indexedText.size(), &position, &line))
            lines.emplace_back(line.data, line.length);
        return true;
    }
    const MMIniDocument *Index()
    {
        if (!index)
        {
            indexedText = Output();
            index.reset(mm_ini_parse(indexedText.data(), indexedText.size()));
        }
        return index.get();
    }
    void Set(const std::string &section, const std::string &key, const std::string &value)
    {
        index.reset();
        std::string current;
        std::size_t insert = lines.size();
        bool found = false;
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            const auto line = Trim(lines[i]);
            if (!line.empty() && line.front() == '[' && line.back() == ']')
                current = Lower(Trim(line.substr(1, line.size() - 2)));
            if (current != Lower(section))
                continue;
            found = true;
            insert = i + 1;
            const auto equals = line.find('=');
            if (equals != std::string::npos && Lower(Trim(line.substr(0, equals))) == Lower(key))
            {
                lines[i] = key + '=' + value;
                return;
            }
        }
        if (!found)
        {
            lines.push_back("");
            lines.push_back('[' + section + ']');
            insert = lines.size();
        }
        lines.insert(lines.begin() + insert, key + '=' + value);
    }
    std::string Output() const
    {
        std::string output;
        for (const auto &line : lines)
            output += line + '\n';
        return output;
    }
    bool Save() const
    {
        const auto output = Output();
        const auto temporary = StudioSettings::IniPath() + ".tmp";
        return SDL_SaveFile(temporary.c_str(), output.data(), output.size()) &&
               SDL_RenamePath(temporary.c_str(), StudioSettings::IniPath().c_str());
    }
};
struct Store
{
    Document document;
    std::string section;
    KauaiFiles::FileHandle lock = nullptr;
    ~Store()
    {
        KauaiFiles::Close(lock);
    }
};
std::string Hex(const void *data, std::uint32_t bytes)
{
    const auto raw = static_cast<const unsigned char *>(data);
    std::string value;
    for (std::uint32_t i = 0; i < bytes; ++i)
    {
        value += "0123456789abcdef"[raw[i] >> 4];
        value += "0123456789abcdef"[raw[i] & 15];
    }
    return value;
}
bool Put(Document &document, const std::string &section, const NameChar *name, const void *data, std::uint32_t bytes,
         Type type)
{
    if ((!data && bytes) || bytes > 16 * 1024 * 1024)
        return false;
    const auto key = Text(name);
    if (key.empty() || key.find_first_of("=\r\n[];#") != std::string::npos)
        return false;
    std::string value, encoding;
    if ((type == Type::Number && bytes == 4) || (type == Type::Binary && (bytes == 1 || bytes == 4)))
    {
        std::uint32_t number = 0;
        std::memcpy(&number, data, bytes);
        value = std::to_string(number);
        encoding = type == Type::Number ? "number" : bytes == 1 ? "byte" : "int";
    }
    else if (type == Type::String && bytes >= sizeof(NameChar) && bytes % sizeof(NameChar) == 0)
    {
        const auto text = static_cast<const NameChar *>(data);
        if (text[bytes / sizeof(NameChar) - 1] != 0)
            return false;
        value = "\"";
        for (auto ch : Text(text))
        {
            if (ch == '\\' || ch == '"')
                value += '\\';
            if (ch == '\n' || ch == '\r')
                value += ch == '\n' ? "\\n" : "\\r";
            else
                value += ch;
        }
        value += '"';
        encoding = "string";
    }
    else if (type == Type::Binary)
    {
        value = Hex(data, bytes);
        encoding = "hex";
    }
    else
        return false;
    document.Set(section, key, value);
    document.Set(section + ".Types", key, encoding);
    return true;
}
Handle Open(const NameChar *key, bool machine, bool *created)
{
    try
    {
        const auto &path = StudioSettings::IniPath();
        if (path.empty())
            return nullptr;
        fs::create_directories(fs::u8path(path).parent_path());
        auto store = std::make_unique<Store>();
        const auto lockPath = fs::u8path(path + ".lock");
#ifdef UNICODE
        const auto units = lockPath.u16string();
        const std::basic_string<KauaiFiles::PathChar> native(units.begin(), units.end());
#else
        const auto native = lockPath.string();
#endif
        KauaiFiles::OpenOptions options;
        options.write = options.denyRead = true;
        options.creation = KauaiFiles::Creation::CreateAlways;
        for (int retry = 0; retry < 100 && !store->lock; ++retry)
        {
            store->lock = KauaiFiles::Open(native.c_str(), options);
            if (!store->lock)
                SDL_Delay(5);
        }
        if (!store->lock)
            return nullptr;
        store->section = machine ? "Machine" : "User";
        *created = !fs::exists(fs::u8path(path));
        if (*created)
        {
            store->document.lines.push_back(
                "; 3DMMForever settings. Numeric options are editable; .Types preserves legacy value sizes.");
#ifdef _WIN32
            for (const bool legacyMachine : {false, true})
            {
                std::vector<WindowsValue> values;
                if (!ReadWindowsValues(key, legacyMachine, values))
                    return nullptr;
                for (const auto &value : values)
                    if (!Put(store->document, legacyMachine ? "Machine" : "User", value.name.c_str(),
                             value.bytes.data(), static_cast<std::uint32_t>(value.bytes.size()), value.type))
                        return nullptr;
            }
#endif
            if (!store->document.Save())
                return nullptr;
            // Imported values must be read even for set-default operations.
            *created = false;
        }
        else
        {
            if (fs::file_size(fs::u8path(path)) > 40 * 1024 * 1024)
                return nullptr;
            std::size_t bytes = 0;
            std::unique_ptr<void, decltype(&SDL_free)> data(SDL_LoadFile(path.c_str(), &bytes), SDL_free);
            if (!data || !store->document.Parse(static_cast<const char *>(data.get()), bytes))
                return nullptr;
        }
        return store.release();
    }
    catch (...)
    {
        return nullptr;
    }
}
ReadResult Read(Handle handle, const NameChar *name, void *data, std::uint32_t *bytes, Type *type)
{
    try
    {
        auto &store = *static_cast<Store *>(handle);
        const auto *index = store.document.Index();
        if (!index)
            return ReadResult::Error;
        MMIniText encoded, storedType;
        const auto key = Text(name);
        const auto found = mm_ini_get_typed(index, store.section.c_str(), key.c_str(), &encoded, &storedType);
        if (found == MM_INI_MISSING)
            return ReadResult::Missing;
        if (found != MM_INI_FOUND)
            return ReadResult::Error;
        const std::string_view value(encoded.data, encoded.length), encoding(storedType.data, storedType.length);
        std::vector<unsigned char> payload;
        if (encoding == "number" || encoding == "byte" || encoding == "int")
        {
            std::uint32_t number = 0;
            const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
            if (result.ec != std::errc() || result.ptr != value.data() + value.size() ||
                (encoding == "byte" && number > 255))
                return ReadResult::Error;
            payload.resize(encoding == "byte" ? 1 : 4);
            std::memcpy(payload.data(), &number, payload.size());
            *type = encoding == "number" ? Type::Number : Type::Binary;
        }
        else if (encoding == "hex")
        {
            if (value.size() % 2)
                return ReadResult::Error;
            for (std::size_t i = 0; i < value.size(); i += 2)
            {
                unsigned number = 0;
                const auto result = std::from_chars(value.data() + i, value.data() + i + 2, number, 16);
                if (result.ec != std::errc() || result.ptr != value.data() + i + 2)
                    return ReadResult::Error;
                payload.push_back(static_cast<unsigned char>(number));
            }
            *type = Type::Binary;
        }
        else if (encoding == "string")
        {
            char *decoded;
            std::size_t length;
            if (!mm_ini_decode_string(encoded, &decoded, &length))
                return ReadResult::Error;
            const std::unique_ptr<char, decltype(&std::free)> text(decoded, std::free);
#if defined(UNICODE) || defined(_WIN32)
            std::vector<std::uint16_t> units;
            if (!KauaiText::DecodeUtf8(std::string(text.get(), length), units))
                return ReadResult::Error;
            units.push_back(0);
#endif
#ifdef UNICODE
            payload.resize(units.size() * 2);
            std::memcpy(payload.data(), units.data(), payload.size());
#elif defined(_WIN32)
            const auto count =
                KauaiText::ToAnsi(units.data(), units.size() * 2, KauaiText::Encoding::Utf16LE, nullptr, 0);
            payload.resize(count);
            if (!count || !KauaiText::ToAnsi(units.data(), units.size() * 2, KauaiText::Encoding::Utf16LE,
                                             reinterpret_cast<char *>(payload.data()), count))
                return ReadResult::Error;
#else
            payload.assign(text.get(), text.get() + length + 1);
#endif
            *type = Type::String;
        }
        else
            return ReadResult::Error;
        const auto capacity = *bytes;
        *bytes = static_cast<std::uint32_t>(payload.size());
        if (data && capacity < payload.size())
            return ReadResult::Error;
        if (data && !payload.empty())
            std::memcpy(data, payload.data(), payload.size());
        return ReadResult::Found;
    }
    catch (...)
    {
        return ReadResult::Error;
    }
}
bool Write(Handle handle, const NameChar *name, const void *data, std::uint32_t bytes, Type type)
{
    try
    {
        auto &store = *static_cast<Store *>(handle);
        return Put(store.document, store.section, name, data, bytes, type) && store.document.Save();
    }
    catch (...)
    {
        return false;
    }
}
void Close(Handle handle)
{
    delete static_cast<Store *>(handle);
}
} // namespace
const KauaiSettings::Backend &StudioSettings::IniBackend()
{
    static const KauaiSettings::Backend backend{Open, Read, Write, Close};
    return backend;
}
const std::string &StudioSettings::IniPath()
{
    static const std::string path = studio_settings_ini_path();
    return path;
}
