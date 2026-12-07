/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef ARCHIVE_DIAGNOSTICS_H
#define ARCHIVE_DIAGNOSTICS_H
namespace MM
{
struct Error;
enum class ErrorCode;
namespace Internal
{
// Private bridge for the legacy core's process-wide diagnostic symbols.
void ClearDiagnostic();
bool AssertionFailed();
void RecordAssertion(const char *message);
const char *DiagnosticMessage();
bool PreviewFailure(Error &, ErrorCode, const char *message);
void BadCaptionString(void *);
} // namespace Internal
} // namespace MM
#endif
