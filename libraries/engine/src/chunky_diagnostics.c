/* Compiler diagnostics converted from Kauai chcm.cpp and scrcom.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "chunky_diagnostics.h"
#include "mm/string_format.h"
#include "mm/string_wire.h"
#include <string.h>

static const char *const chunky_errors[] = {
    "no error",
    "Internal allocation error",
    "Can't open the given file",
    "Can't read the given metafile",
    "Number not in range for BYTE",
    "Number not in range for SHORT",
    "Invalid data before atomic chunk",
    "Open parenthesis '(' expected",
    "Unexpected end of file",
    "String expected",
    "Numeric value expected",
    "Unexpected Token",
    "Close parenthesis ')' expected",
    "Invalid CHUNK declaration",
    "Duplicate CHUNK declaration",
    "Invalid CHILD declaration",
    "Child chunk doesn't exist",
    "A cycle would be created by this adoption",
    "Invalid PARENT declaration",
    "Parent chunk doesn't exist",
    "Alignment parameter out of range",
    "File name expected",
    "ENDCHUNK expected",
    "Invalid DynamicArray or AllocatedArray declaration",
    "Invalid size for list entries",
    "Variable undefined",
    "Too much data for item",
    "Can't have a free item in a general collection",
    "Syntax error",
    "Invalid GeneralGroup or AllocatedGroup declaration",
    "Invalid size for fixed group data",
    "Invalid StringTable_GST or AllocatedStringTable declaration",
    "Invalid size for extra string table data",
    "Script compilation failed",
    "Invalid ADOPT declaration",
    "CHUNK declaration expected",
    "Invalid BITMAP declaration",
    "Can't read the given bitmap file",
    "Disassembling the script failed",
    "Can't read the given cursor file",
    "Can't read given file as a packed file",
    "Can't read the given midi file",
    "Bad pack format",
    "Illegal LONER primitive in SUBFILE",
    "Unterminated SUBFILE",
    "Can't read the source file",
};

static const char *const script_errors[] = {
    "Out of memory", "Syntax error", "Unknown name", "Variable expected",
    "duplicate label", "Undefined label", "Script label out of range",
    "divide by zero", "division overflow", "unknown function",
    "Wrong number of parameters", "Using void return value",
    "Using keyword as variable", "unexpected Elif", "unexpected Else",
    "unexpected End", "unexpected Continue", "unexpected Break",
    "unexpected end of source"
};

typedef char ChunkyErrorCount[(sizeof(chunky_errors) / sizeof(*chunky_errors) == ertLim) ? 1 : -1];
typedef char ScriptErrorCount[(sizeof(script_errors) / sizeof(*script_errors) == MM_SCRIPT_COMPILE_UNEXPECTED_EOF + 1)
                              ? 1 : -1];

typedef unsigned short DiagnosticText[MM_STRING_MAX + 2];

static MMStringValue diagnostic_value(DiagnosticText text, unsigned unit)
{
    MMStringValue value = {0};
    value.buffer = text;
    value.unit = unit;
    return value;
}

static const void *native_ascii(unsigned unit, const char *text, size_t count, unsigned short *wide)
{
    size_t index;
    if (unit == 1)
        return text;
    for (index = 0; index < count; ++index)
        wide[index] = (unsigned char)text[index];
    return wide;
}

static const void *characters(const MMStringValue *string)
{
    return (const unsigned char *)string->buffer + string->unit;
}

static MMI32 terminated_length(const MMStringValue *string)
{
    const void *text = characters(string);
    MMI32 length = mm_string_value_count(string), index;
    for (index = 0; index < length; ++index)
    {
        if (string->unit == 1 ? !((const unsigned char *)text)[index] : !((const unsigned short *)text)[index])
            break;
    }
    return index;
}

static int format_argument(void *context, unsigned control, MMStringFormatArgument *argument)
{
    const MMStringFormatArgument **next = context;
    (void)control;
    *argument = *(*next)++;
    return 1;
}

static void format(const MMStringValue *output, const char *pattern, const MMStringFormatArgument *fields)
{
    const size_t count = strlen(pattern);
    DiagnosticText wide;
    MMStringFormatArguments arguments;
    arguments.context = &fields;
    arguments.next = format_argument;
    arguments.bad_format = NULL;
    mm_string_format(output, native_ascii(output->unit, pattern, count, wide), (MMI32)count, &arguments);
}

static void format_location(const MMStringValue *output, const void *file, MMI32 file_length,
                            MMU32 line, MMU32 column, const char *error, const void *detail, MMI32 detail_length)
{
    const MMI32 message_length = error ? (MMI32)strlen(error) : 0;
    DiagnosticText message;
    MMStringFormatArgument fields[5] = {{0}};
    const char *pattern;
    fields[0].text = file;
    fields[0].count = file_length;
    fields[1].number = line;
    fields[2].number = column;
    fields[4].text = detail;
    fields[4].count = detail_length;
    if (error)
    {
        fields[3].text = native_ascii(output->unit, error, (size_t)message_length, message);
        fields[3].count = message_length;
        pattern = detail ? "%s(%d:%d) : error : %z : %z" : "%s(%d:%d) : error : %z";
    }
    else
    {
        fields[3] = fields[4];
        pattern = detail ? "%s(%d:%d) : warning : %z" : "%s(%d:%d) : warning";
    }
    format(output, pattern, fields);
}

void mm_script_compile_diagnostic(const MMStringValue *output, const void *file, MMI32 file_length,
                                  MMU32 line, MMU32 column, int reason)
{
    format_location(output, file, file_length, line, column + 1, script_errors[reason], NULL, 0);
}

static const void *source_name(const MMChunkyDiagnosticSource *source, MMI32 *length)
{
    if (source->lexer->has_filename)
    {
        *length = (MMI32)source->lexer->filename.length;
        return &source->lexer->filename.units;
    }
    *length = mm_string_value_count(&source->sink->source_name);
    return characters(&source->sink->source_name);
}

void mm_chunky_diagnostic_report(const MMChunkyDiagnosticSource *source, int error,
                                 const char *ascii_detail, const MMStringValue *path)
{
    const unsigned unit = source->lexer->unit_bytes;
    const MMChunkyCompileDiagnostics *sink = source->sink;
    DiagnosticText line, detail_buffer;
    const MMStringValue output = diagnostic_value(line, unit);
    const void *detail = NULL;
    MMI32 detail_length = 0, filename_length;
    const void *filename = source_name(source, &filename_length);

    if (error == ertBodyAlignRange && !ascii_detail && !path)
    {
        static const MMStringFormatArgument limits[] = {
            {MM_CHUNKY_ALIGN_MIN, NULL, 0}, {MM_CHUNKY_ALIGN_MAX, NULL, 0}
        };
        const MMStringValue alignment = diagnostic_value(detail_buffer, unit);
        format(&alignment, "legal range for alignment is (%d, %d)", limits);
        detail = characters(&alignment);
        detail_length = mm_string_value_count(&alignment);
    }
    else if (ascii_detail)
    {
        detail_length = (MMI32)strlen(ascii_detail);
        detail = native_ascii(unit, ascii_detail, (size_t)detail_length, detail_buffer);
    }
    else if (path)
    {
        detail = characters(path);
        detail_length = terminated_length(path);
    }
    if (error != ertNil)
        ++*sink->error_count;
    format_location(&output, filename, filename_length, source->lexer->line, source->lexer->column,
                    error == ertNil ? NULL : chunky_errors[error], detail, detail_length);
    sink->write_line(sink->context, characters(&output));
}

void mm_chunky_diagnostic_script(void *context, int reason)
{
    const MMChunkyDiagnosticSource *source = context;
    DiagnosticText line;
    const MMStringValue output = diagnostic_value(line, source->lexer->unit_bytes);
    MMI32 filename_length;
    const void *filename = source_name(source, &filename_length);
    mm_script_compile_diagnostic(&output, filename, filename_length, source->lexer->line, source->lexer->column, reason);
    source->sink->write_line(source->sink->context, characters(&output));
}

static void write_ascii(const MMChunkyCompileDiagnostics *sink, unsigned unit, const char *text)
{
    DiagnosticText wide;
    sink->write_line(sink->context, native_ascii(unit, text, strlen(text) + 1, wide));
}

void mm_chunky_diagnostic_limit(const MMChunkyDiagnosticSource *source)
{
    write_ascii(source->sink, source->lexer->unit_bytes, "Too many errors - compilation aborted");
}

void mm_chunky_diagnostic_setup(const MMChunkyCompileHost *host, int issue)
{
    static const char *const messages[] = {
        "Memory failure", "Couldn't create destination file", "opening source file failed"
    };
    if (host->diagnostics && issue != MM_CHUNKY_COMPILE_SOURCE_TRANSLATION_SIZE)
        write_ascii(host->diagnostics, host->unit_bytes, messages[issue]);
    else if (host->setup_error)
        host->setup_error(host->assembly.context, issue);
}
