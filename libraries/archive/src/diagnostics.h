/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef ARCHIVE_DIAGNOSTICS_H
#define ARCHIVE_DIAGNOSTICS_H
namespace MM
{
struct Error;
enum class ErrorCode;
namespace Internal
{
bool PreviewFailure(Error &, ErrorCode, const char *message);
} // namespace Internal
} // namespace MM
#endif
