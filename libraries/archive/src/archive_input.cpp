#include "archive_input.h"
#include "mm/native_diagnostics.h"
#include <exception>
#include <stdexcept>
#include <utility>
#include "kauai_core.h"
#include "mm/native_text.h"
#include "mm/private_archive_cache.h"
#include "private_archive_host.h"
#include "resource_archive_host.h"
#undef size
ASSERTNAME

namespace MM {
namespace Internal {
namespace {
bool Fail(Error &error, ErrorCode code, const char *message)
{
    error.code = code;
    error.message = message;
    return false;
}

bool ReadArchiveTextUtf8(const void *value, std::size_t count, unsigned unit, std::string &out)
{
    char text[MM_STRING_UTF8_MAX];
    std::size_t written;
    const int status = mm_string_text_utf8(mm_native_text_host(), value, count, unit, text, sizeof(text), &written);
    if (status < 0)
        throw std::range_error("Archive text cannot be decoded.");
    if (!status)
        return false;
    out.assign(text, written);
    return true;
}

int LookupLiveArchive(void *context, const char *path, int *selected, MMResourceCache **cache,
                      MMChunkOwnerRead **reader)
try
{
    String pathString;
    Filename filename;
    pathString.SetSzs(const_cast<char *>(path));
    if (filename.FBuildFromPath(&pathString))
    {
        auto name = filename.CoreValue();
        *cache = mm_shared_archive_cache_open(KauaiSourceArchiveCacheProfile()->live, &name, 0, 0, selected, reader);
    }
    if (!*selected)
        mm_native_diagnostics_clear_assertion();
    return MM_ARCHIVE_READ_OK;
}
catch (...)
{
    *static_cast<std::exception_ptr *>(context) = std::current_exception();
    return MM_ARCHIVE_INVALID_PAYLOAD;
}
} // namespace

bool ArchiveCatalogError(int status, const MMChunkEntry &parent, Error &error)
{
    if (status == MM_ARCHIVE_CATALOG_CHILD)
    {
        error.hasChunk = true;
        error.chunk = {parent.type, parent.number};
        return Fail(error, ErrorCode::corrupt_archive, "Cannot read a child reference.");
    }
    if (status == MM_ARCHIVE_CATALOG_MEMORY)
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to open archive.");
    if (status == MM_ARCHIVE_CATALOG_TEXT)
        return Fail(error, ErrorCode::unsupported_format, "Archive text cannot be decoded.");
    if (status == MM_ARCHIVE_CATALOG_REJECTED)
        return Fail(error, ErrorCode::corrupt_archive, "The legacy reader rejected the archive index.");
    return Fail(error, ErrorCode::corrupt_archive, "Cannot read the chunk index.");
}

bool ArchiveInput::Open(const std::string &utf8Path, Error &error, int mode, const Options &options, bool checkLiveLinks)
try
{
    ArchiveInput next;
    if (!OpenNative(utf8Path.data(), utf8Path.size(), error, mode, options, checkLiveLinks, next.input))
        return false;
    next.path = utf8Path;
    std::swap(input, next.input);
    path.swap(next.path);
    return true;
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to open archive.");
}

bool ArchiveInput::OpenNative(const char *utf8Path, size_t pathBytes, Error &error, int mode,
                              const Options &options, bool checkLiveLinks, MMNativeArchiveInput &output)
try
{
    error = {};
    mm_native_diagnostics_clear_assertion();
    const auto profile = KauaiPrivateArchiveProfile();
    const MMArchiveReaderOptions readerOptions = {
        options.maxDecodedBytes,
        options.maxStringTableBytes,
        profile.encoding,
        profile.convert,
        nullptr,
        [](void *) -> int { return !mm_native_diagnostics_assertion(); },
        nullptr,
        profile.legacy_name,
    };
#ifdef _WIN32
    constexpr int ansi = 1;
#else
    constexpr int ansi = 0;
#endif
    std::exception_ptr exception;
    const MMNativeArchivePathHost host = {&exception, mm_native_text_host(), ansi, LookupLiveArchive};
    const MMNativeArchiveOpenOptions openOptions = {&readerOptions, kcbMaxDataStn, mode, profile.expanded,
                                                    checkLiveLinks};
    MMChunkEntry failed{};
    const int status = mm_native_archive_input_open_path(&output, utf8Path, pathBytes, &openOptions, &host, &failed);
    if (exception)
        std::rethrow_exception(exception);
    switch (status)
    {
    case MM_ARCHIVE_READ_OK:
        return true;
    case MM_ARCHIVE_PATH_ARGUMENT:
        return Fail(error, ErrorCode::invalid_path, "Enter a file path.");
    case MM_ARCHIVE_INVALID_PATH:
        return Fail(error, ErrorCode::invalid_path, "The file path is invalid for this platform.");
    case MM_ARCHIVE_INVALID_PATH_ENCODING:
        return Fail(error, ErrorCode::unsupported_format, "Archive text cannot be decoded.");
    case MM_ARCHIVE_MEMORY:
        return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to open archive.");
    case MM_ARCHIVE_INVALID_LIVE_INDEX:
        return Fail(error, ErrorCode::corrupt_archive, "Cannot read the chunk index.");
    case MM_ARCHIVE_INVALID_LIVE_CHILD:
        return ArchiveCatalogError(MM_ARCHIVE_CATALOG_CHILD, failed, error);
    case MM_ARCHIVE_READER_REJECTED:
        return Fail(error, ErrorCode::corrupt_archive, "The legacy reader rejected the archive index.");
    default:
        return Fail(error, ErrorCode::open_failed, "Cannot open this file as a chunky archive.");
    }
}
catch (const std::bad_alloc &)
{
    return Fail(error, ErrorCode::out_of_memory, "Insufficient memory to open archive.");
}
catch (const std::exception &)
{
    return Fail(error, ErrorCode::unsupported_format, "Archive text cannot be decoded.");
}

std::string ArchiveTextUtf8(const void *value, std::size_t unitsCount)
{
    std::string result;
    ReadArchiveTextUtf8(value, unitsCount, sizeof(achar), result);
    return result;
}

} // namespace Internal
} // namespace MM
