/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/nick_expansion.h"
#include "nick_reconstruct.h"
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include "mm/native_archive_file.h"

namespace MM
{
namespace
{
namespace fs = std::filesystem;
using File = std::unique_ptr<MMPrivateArchive, decltype(&mm_private_archive_close)>;
[[noreturn]] void Fail(const std::string &message)
{
    throw std::runtime_error(message);
}
MMPrivateArchiveProfile ArchiveProfile()
{
#ifdef MAC
    constexpr int mac = 1;
#else
    constexpr int mac = 0;
#endif
#ifdef CHUNK_BIG_INDEX
    constexpr int expanded = 1;
#else
    constexpr int expanded = 0;
#endif
#ifdef DEBUG
    constexpr int trashUnused = 1;
#else
    constexpr int trashUnused = 0;
#endif
    // Reconstruction's canonical labels are narrow, including on wide-path builds.
    return mm_native_archive_platform_profile(mac, 0, expanded, trashUnused);
}
File OpenArchive(const fs::path &path, int mode, const MMPrivateArchiveProfile &profile)
{
    const auto absolute = fs::absolute(path);
    const auto value = absolute.string();
    if (value.size() > MM_STRING_MAX)
        Fail("Archive path exceeds the core's 255-byte limit");
#ifdef UNICODE
    return File(mm_native_private_archive_open_utf8(absolute.u8string().c_str(), mode, &profile),
                mm_private_archive_close);
#else
    return File(mm_native_private_archive_open(value.c_str(), mode, &profile), mm_private_archive_close);
#endif
}
struct ArchivePaths
{
    fs::path source, secondary, output;
    std::exception_ptr failure;

    fs::path Path(MMNickPathKind kind, const char *name) const
    {
        switch (kind)
        {
        case MM_NICK_DISC_PATH:
        case MM_NICK_PACK_PATH: return source / name;
        case MM_NICK_BASE_PATH: return secondary;
        case MM_NICK_REFERENCE_PATH: return secondary / name;
        case MM_NICK_OUTPUT_PATH: return output / name;
        default: return name;
        }
    }

    static int HasDiscFile(void *context, const char *name) noexcept
    {
        auto &paths = *static_cast<ArchivePaths *>(context);
        try
        {
            return fs::is_regular_file(paths.source / name);
        }
        catch (...)
        {
            paths.failure = std::current_exception();
            return 0;
        }
    }

    static MMPrivateArchive *Open(void *context, MMNickPathKind kind, const char *name,
                                  const MMPrivateArchiveProfile *profile) noexcept
    {
        auto &paths = *static_cast<ArchivePaths *>(context);
        try
        {
            const auto path = paths.Path(kind, name);
            const bool writing = kind == MM_NICK_OUTPUT_PATH;
            if (writing && fs::exists(path))
                Fail("Output already exists: " + path.string());
            return OpenArchive(path, writing ? MM_PRIVATE_ARCHIVE_CREATE : MM_PRIVATE_ARCHIVE_READ, *profile).release();
        }
        catch (...)
        {
            paths.failure = std::current_exception();
            return nullptr;
        }
    }

    static int WriteImage(void *context, const char *name, const void *bytes, MMU32 length) noexcept
    {
        auto &paths = *static_cast<ArchivePaths *>(context);
        try
        {
            std::ofstream stream(paths.output / name, std::ios::binary);
            if (length)
                stream.write(static_cast<const char *>(bytes), length);
            return bool(stream);
        }
        catch (...)
        {
            paths.failure = std::current_exception();
            return 0;
        }
    }

    MMNickReconstructionHost Host()
    {
        return {this, HasDiscFile, Open};
    }

    void Check(bool ok, const MMNickReconstructionError &issue) const
    {
        if (failure)
            std::rethrow_exception(failure);
        if (!ok)
        {
            std::string message = issue.message;
            if (issue.path != MM_NICK_NO_PATH)
                message += Path(issue.path, issue.name).string();
            Fail(message);
        }
    }
};

struct FixupFiles
{
    ArchivePaths &paths;
    fs::path directory;
    std::set<std::string> pending;

    static int Size(void *context, const char *name, MMU32 *length) noexcept
    {
        auto &files = *static_cast<FixupFiles *>(context);
        try
        {
            if (!files.pending.erase(name))
                return 0;
            const auto bytes = fs::file_size(files.directory / name);
            const auto limit = (std::numeric_limits<MMU32>::max)();
            *length = bytes > limit ? limit : static_cast<MMU32>(bytes);
            return 1;
        }
        catch (...)
        {
            files.paths.failure = std::current_exception();
            return -1;
        }
    }

    static int Read(void *context, const char *name, void *bytes, MMU32 length) noexcept
    {
        auto &files = *static_cast<FixupFiles *>(context);
        try
        {
            std::ifstream stream(files.directory / name, std::ios::binary);
            return bool(stream.read(static_cast<char *>(bytes), length));
        }
        catch (...)
        {
            files.paths.failure = std::current_exception();
            return 0;
        }
    }

    static int HasPending(void *context) noexcept
    {
        return !static_cast<FixupFiles *>(context)->pending.empty();
    }
};

void EmptyDirectory(const fs::path &path)
{
    if (!fs::is_directory(path) || !fs::is_empty(path))
        Fail("Output must be an existing empty directory");
}
} // namespace

bool ConvertNickExpansion(const std::string &source, const std::string &baseResources, const std::string &output,
                          NickConversionStats &stats, std::string &error)
{
    stats = {};
    error.clear();
    try
    {
        if (!fs::is_directory(output) || !fs::is_empty(output))
            Fail("Conversion output must be an existing empty directory");
        ArchivePaths paths{source, baseResources, output, {}};
        const auto host = paths.Host();
        const auto profile = ArchiveProfile();
        MMNickReconstructionStats converted;
        MMNickReconstructionError issue;
        const bool ok = mm_nick_reconstruct(&host, &profile, &converted, &issue);
        stats = {converted.archives, converted.chunks, converted.images, converted.palettes};
        paths.Check(ok, issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool CompareNickExpansion(const std::string &actual, const std::string &reference, NickComparison &comparison,
                          std::string &error)
{
    comparison = {};
    error.clear();
    try
    {
        ArchivePaths paths{actual, reference, {}, {}};
        const auto host = paths.Host();
        const auto profile = ArchiveProfile();
        MMNickComparison compared;
        MMNickReconstructionError issue;
        const bool ok = mm_nick_compare(&host, &profile, &compared, &issue);
        comparison = {compared.archives, compared.chunks, compared.images, compared.other, {}};
        if (compared.first_archive)
            comparison.firstDifference = std::string(compared.first_archive) + ":" + std::to_string(compared.first_type) +
                                         ":" + std::to_string(compared.first_number);
        paths.Check(ok, issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool ExportNickImages(const std::string &source, const std::string &output, std::string &error)
{
    error.clear();
    try
    {
        EmptyDirectory(output);
        ArchivePaths paths{source, {}, output, {}};
        const auto host = paths.Host();
        const auto profile = ArchiveProfile();
        MMNickReconstructionError issue;
        paths.Check(mm_nick_export_images(&host, &profile, ArchivePaths::WriteImage, &paths, &issue), issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool ReplaceNickImages(const std::string &source, const std::string &images, const std::string &output,
                       std::string &error)
{
    error.clear();
    try
    {
        EmptyDirectory(output);
        ArchivePaths paths{source, {}, output, {}};
        FixupFiles files{paths, images, {}};
        for (const auto &entry : fs::directory_iterator(files.directory))
        {
            if (!entry.is_regular_file() || entry.is_symlink())
                Fail("Unexpected image fixup input");
            files.pending.insert(entry.path().filename().string());
        }
        const auto host = paths.Host();
        const auto profile = ArchiveProfile();
        const MMNickFixupHost fixups{&files, FixupFiles::Size, FixupFiles::Read, FixupFiles::HasPending};
        MMNickReconstructionError issue;
        paths.Check(mm_nick_replace_images(&host, &profile, &fixups, &issue), issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool StreamNickNonImageState(const std::string &source, int (*write)(void *, const void *, std::size_t),
                             void *context, std::string &error)
{
    error.clear();
    try
    {
        ArchivePaths paths{source, {}, {}, {}};
        const auto host = paths.Host();
        const auto profile = ArchiveProfile();
        MMNickReconstructionError issue;
        paths.Check(mm_nick_write_state(&host, &profile, write, context, &issue), issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool WriteNickNonImageState(const std::string &source, const std::string &output, std::string &error)
{
    error.clear();
    try
    {
        if (fs::exists(output))
            Fail("State output already exists");
        std::ofstream stream(output, std::ios::binary);
        const auto write = [](void *context, const void *bytes, std::size_t length) noexcept -> int {
            auto &file = *static_cast<std::ofstream *>(context);
            return bool(file.write(static_cast<const char *>(bytes), length));
        };
        return StreamNickNonImageState(source, write, &stream, error);
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}
} // namespace MM
