#ifndef MM_ARCHIVE_TYPES_H
#define MM_ARCHIVE_TYPES_H

#include <cstdint>
#include <string>

namespace MM
{
struct Id
{
    std::uint32_t type = 0, number = 0;
    bool operator==(const Id &other) const
    {
        return type == other.type && number == other.number;
    }
};
enum class ErrorCode
{
    none,
    invalid_argument,
    invalid_path,
    open_failed,
    corrupt_archive,
    decode_failed,
    unsupported_format,
    resource_limit,
    out_of_memory,
    io_error
};
struct Error
{
    ErrorCode code = ErrorCode::none;
    std::string message;
    bool hasChunk = false;
    Id chunk;
    explicit operator bool() const
    {
        return code != ErrorCode::none;
    }
};
} // namespace MM
#endif
