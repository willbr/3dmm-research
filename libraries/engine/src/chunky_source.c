/* Chunky source parsing converted from Kauai chcm.cpp by ShonK.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/chunky_source.h"
#include "mm/script_compile.h"
#include "mm/string_ops.h"
#include "mm/string_wire.h"
#include "mm/wide.h"
#include <string.h>

int mm_chunky_file_stream(MMChunkyFileInput *file, MMReadStream *out)
{
    MMReadStream stream;
    int status = mm_block_file_reader(&file->view, &stream);
    if (status != MM_DATA_OK)
        return status;
    if (stream.length < sizeof(file->bytes))
    {
        if (!mm_read_exact(&stream, 0, file->bytes, stream.length))
            return MM_DATA_IO;
        mm_memory_stream_init(&file->snapshot, file->bytes, stream.length);
        stream = file->snapshot.stream;
        mm_chunky_file_dispose(file);
    }
    *out = stream;
    return MM_DATA_OK;
}

void mm_chunky_file_dispose(MMChunkyFileInput *file)
{
    if (file->view.extent.file)
    {
        file->view.files->release(file->view.files->context, file->view.extent.file);
        file->view.extent.file = NULL;
    }
}

int mm_chunky_input_init(MMChunkyInput *input, MMLexer *base, const MMStorageAllocator *allocator)
{
    memset(input, 0, sizeof(*input));
    if (!base || !mm_chunky_lexer_init(&input->lexer, base->unit_bytes, allocator))
        return 0;
    input->base = base;
    return 1;
}

void mm_chunky_input_dispose(MMChunkyInput *input)
{
    if (!input->base)
        return;
    mm_chunky_lexer_dispose(&input->lexer);
    input->base = NULL;
}

int mm_chunky_input_path(MMChunkyInput *input, unsigned separator, MMLexText *text)
{
    MMLexer *lexer = input->base;
    unsigned i;
    if (!mm_lexer_path(lexer, text) || lexer->read_failed)
        return 0;
    if (!separator || separator == '\\')
        return 1;
    if (lexer->unit_bytes == 1)
    {
        for (i = 0; i < text->length; ++i)
            if (text->units.narrow[i] == '\\')
                text->units.narrow[i] = (unsigned char)separator;
    }
    else
    {
        for (i = 0; i < text->length; ++i)
            if (text->units.wide[i] == '\\')
                text->units.wide[i] = (unsigned short)separator;
    }
    return 1;
}

static int input_raw(MMChunkyInput *input)
{
    int found;
    if (!input->base->read_failed)
    {
        found = mm_chunky_lexer_next(&input->lexer, input->base, &input->token, NULL, NULL);
        if (!input->base->read_failed)
            return found;
    }
    if (input->report && !input->reported_read_error)
    {
        input->reported_read_error = 1;
        input->report(input->context, ertReadSource);
    }
    return 0;
}

static int input_clean(MMChunkyInput *input, int accept_eof)
{
    MMLexToken *token = &input->token;
    int sign = 0;
    while (input_raw(input))
    {
        if (token->kind == ttComma || token->kind == ttSemi ||
            !mm_chunky_clean_token(&input->format, &input->codes, token->kind, &token->number, &sign))
            continue;
        if (sign && input->report)
            input->report(input->context, ertSyntax);
        return 1;
    }
    if (input->report && !input->base->read_failed)
    {
        if (sign)
            input->report(input->context, ertSyntax);
        if (!accept_eof)
            input->report(input->context, ertEof);
    }
    return 0;
}

int mm_chunky_input_next(void *context, MMChunkySourceToken *out, int mode)
{
    MMChunkyInput *input = context;
    const MMLexToken *token = &input->token;
    if (!(mode == MM_CHUNKY_READ_RAW ? input_raw(input) : input_clean(input, mode == MM_CHUNKY_READ_CLEAN_EOF)))
        return 0;
    out->kind = token->kind;
    out->number = token->kind == ttLong ? token->number : 0;
    out->text = token->kind == ttString ? &token->text.units : NULL;
    out->length = token->kind == ttString ? token->text.length : 0;
    return 1;
}

int mm_chunky_input_script(void *context, MMScriptToken *out)
{
    MMChunkyInput *input = context;
    const MMLexToken *token = &input->token;
    if (!input_raw(input))
        return 0;
    out->kind = token->kind;
    out->value = token->kind == ttLong ? token->number : 0;
    out->text = &token->text.units;
    out->length = token->text.length;
    return 1;
}

int mm_chunky_copy_text(MMLexText *text, const MMChunkySourceToken *token, unsigned unit)
{
    if (token->kind != ttString || (unit != 1 && unit != 2) || token->length > MM_LEX_TEXT_CAPACITY ||
        (token->length && !token->text))
        return 0;
    text->length = token->length;
    if (token->length)
        memcpy(&text->units, token->text, token->length * unit);
    return 1;
}

static void report(const MMChunkySource *source, int error)
{
    source->report(source->context, error);
}

static void skip_header(const MMChunkySource *source, int error, MMChunkySourceToken *token)
{
    report(source, error);
    while (source->next(source->context, token, MM_CHUNKY_READ_CLEAN) && token->kind != ttCloseParen)
        ;
}

MMI32 mm_chunky_parse_header(const MMChunkySource *source, MMChunkyHeaderField *fields, MMU32 capacity)
{
    MMChunkySourceToken token;
    MMU32 i, tail;
    if (!source->next(source->context, &token, MM_CHUNKY_READ_RAW))
        return -1;
    if (token.kind != ttOpenParen)
    {
        skip_header(source, ertParenOpen, &token);
        return -1;
    }

    for (i = 0; i < capacity; ++i)
    {
        MMChunkyHeaderField *field = &fields[i];
        if (!source->next(source->context, &token, MM_CHUNKY_READ_CLEAN))
            return -1;
        switch (token.kind)
        {
        case ttCloseParen:
            for (tail = i; tail < capacity; ++tail)
                if (fields[tail].text)
                    fields[tail].text->length = 0;
            return (MMI32)i;
        case ttLong:
            if (field->text)
            {
                report(source, ertNeedString);
                field->text->length = 0;
            }
            else
                field->number = token.number;
            break;
        case ttString:
            if (field->text)
            {
                if (!mm_chunky_copy_text(field->text, &token, source->unit_bytes))
                    report(source, ertBadToken);
            }
            else
            {
                report(source, ertNeedNumber);
                field->number = 0;
            }
            break;
        default:
            report(source, ertBadToken);
            break;
        }
    }

    if (!source->next(source->context, &token, MM_CHUNKY_READ_RAW))
        return -1;
    if (token.kind != ttCloseParen)
    {
        skip_header(source, ertParenClose, &token);
        return -1;
    }
    return (MMI32)capacity;
}

void mm_chunky_import_file(const MMChunkySource *source, MMPieceTable *payload)
{
    MMBlockFile extent = {0};
    MMFilePiece piece;
    MMChunkySourceToken token;
    int result = source->open_file(source->context, &extent);
    if (result == MM_CHUNKY_FILE_BAD_PATH)
    {
        report(source, ertBodyFile);
        while (source->next(source->context, &token, MM_CHUNKY_READ_CLEAN) && token.kind != ttEndChunk)
            ;
        return;
    }
    if (result != MM_CHUNKY_FILE_OPENED || !extent.file)
    {
        report(source, ertOpenFile);
        return;
    }
    piece.file = extent.file;
    piece.offset = extent.offset;
    piece.length = extent.length;
    result = mm_piece_table_replace_file(payload, payload->length, 0, &piece, 0);
    payload->files.release(payload->files.context, extent.file);
    if (result != MM_DATA_OK)
        report(source, ertOom);
}

void mm_chunky_clear_payload(const MMChunkySource *source, MMPieceTable *payload)
{
    if (mm_piece_table_replace(payload, 0, payload->length, NULL, 0) != MM_DATA_OK)
        report(source, ertOom);
}

static void append(const MMChunkySource *source, MMPieceTable *payload, const void *bytes, MMU32 size)
{
    if (!source->has_error(source->context) &&
        mm_piece_table_replace(payload, payload->length, 0, bytes, size) != MM_DATA_OK)
        report(source, ertOom);
}

static void append_number(const MMChunkySource *source, MMPieceTable *payload, MMI32 value, unsigned width)
{
    unsigned char bytes[4];
    int status = mm_chunky_write_number(width, source->format->byte_order != source->native_order, value, bytes);
    if (status == MM_CHUNKY_NUMBER_BYTE_RANGE)
        report(source, ertRangeByte);
    else if (status == MM_CHUNKY_NUMBER_SHORT_RANGE)
        report(source, ertRangeShort);
    else
        append(source, payload, bytes, width);
}

static void append_string(const MMChunkySource *source, MMPieceTable *payload, const MMChunkySourceToken *token)
{
    union
    {
        unsigned char narrow[MM_STRING_MAX + 2];
        unsigned short wide[MM_STRING_MAX + 2];
    } counted;
    const unsigned short one = 1;
    unsigned char serialized[2 + (MM_STRING_MAX + 2) * 2];
    unsigned unit = source->unit_bytes;
    unsigned char *bytes = (unsigned char *)&counted;
    MMU32 size;
    MMStringValue value;
    MMStringWire wire;

    if ((unit != 1 && unit != 2) || token->length > MM_STRING_MAX || (token->length && !token->text))
    {
        report(source, ertBadToken);
        return;
    }
    value.buffer = &counted;
    value.unit = unit;
    value.context = NULL;
    value.check_copy = NULL;
    mm_string_value_set(&value, token->text, (MMI32)token->length);

    switch (source->format->string_mode)
    {
    case smSt:
        append(source, payload, bytes, (token->length + 1) * unit);
        break;
    case smStz:
        append(source, payload, bytes, (token->length + 2) * unit);
        break;
    case smSz:
        bytes += unit;
        append(source, payload, bytes, (MMU32)(mm_string_zero_length(bytes, unit) + 1) * unit);
        break;
    default: /* Serialized String uses native encoding, independent of OSK mode. */
        wire.buffer = &counted;
        wire.unit = unit;
        wire.current_encoding = source->native_encoding;
        wire.swapped_unicode_encoding = 0;
        wire.native_big_endian = *(const unsigned char *)&one == 0;
        wire.context = NULL;
        wire.convert = NULL;
        size = mm_string_wire_size(&wire);
        if (mm_string_wire_get(&wire, serialized, sizeof(serialized)))
            append(source, payload, serialized, size);
        else
            report(source, ertBadToken);
        break;
    }
}

static void align_data(const MMChunkySource *source, MMPieceTable *payload)
{
    static const unsigned char zeros[MM_CHUNKY_ALIGN_MAX - 1] = {0};
    MMChunkySourceToken token;
    MMU32 remainder;
    if (!source->next(source->context, &token, MM_CHUNKY_READ_CLEAN))
        return;
    if (token.kind != ttLong)
        report(source, ertNeedNumber);
    else if (token.number < MM_CHUNKY_ALIGN_MIN || token.number > MM_CHUNKY_ALIGN_MAX)
        report(source, ertBodyAlignRange);
    else
    {
        remainder = payload->length % (MMU32)token.number;
        if (remainder)
            append(source, payload, zeros, (MMU32)token.number - remainder);
    }
}

int mm_chunky_parse_data(const MMChunkySource *source, MMPieceTable *payload, MMChunkySourceToken *token)
{
    enum { EMPTY, NUMBER, AFTER_OR } pending = EMPTY;
    MMI32 value = 0;
    unsigned width = 0;
    int consumed = 0;
    for (;;)
    {
        if (token->kind == ttBOr)
        {
            if (pending == EMPTY)
                return consumed;
            if (pending != NUMBER)
                break;
            pending = AFTER_OR;
        }
        else if (token->kind == ttLong)
        {
            if (pending == AFTER_OR)
            {
                if (width != (unsigned)source->format->number_bytes)
                    break;
                value = mm_signed_word((MMU32)value | (MMU32)token->number);
            }
            else
            {
                /* Width is captured with the number. Order follows lookahead. */
                if (pending == NUMBER)
                    append_number(source, payload, value, width);
                value = token->number;
                width = (unsigned)source->format->number_bytes;
            }
            pending = NUMBER;
        }
        else
        {
            if (pending == AFTER_OR)
                break;
            if (pending == NUMBER)
                append_number(source, payload, value, width);
            pending = EMPTY;

            switch (token->kind)
            {
            case ttString: append_string(source, payload, token); break;
            case ttAlign: align_data(source, payload); break;
            case ttFile: mm_chunky_import_file(source, payload); break;
            case ttBo: append_number(source, payload, source->native_order, 2); break;
            case ttOsk: append_number(source, payload, source->format->os_kind, 2); break;
            default: return consumed;
            }
        }
        consumed = 1;
        if (!source->next(source->context, token, MM_CHUNKY_READ_CLEAN_EOF))
            break;
    }
    token->kind = ttError;
    return consumed;
}
