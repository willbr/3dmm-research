/* Chunky source parsing converted from Kauai chcm.cpp by ShonK.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_CHUNKY_SOURCE_H
#define MM_ENGINE_CHUNKY_SOURCE_H

#include "chunky_lexer.h"
#include "piece_table.h"

#ifdef __cplusplus
namespace Chunky {
#endif

enum MMChunkyError
{
    ertNil = 0,
    ertOom,
    ertOpenFile,
    ertReadMeta,
    ertRangeByte,
    ertRangeShort,
    ertBufData,
    ertParenOpen,
    ertEof,
    ertNeedString,
    ertNeedNumber,
    ertBadToken,
    ertParenClose,
    ertChunkHead,
    ertDupChunk,
    ertBodyChildHead,
    ertChildMissing,
    ertCycle,
    ertBodyParentHead,
    ertParentMissing,
    ertBodyAlignRange,
    ertBodyFile,
    ertNeedEndChunk,
    ertListHead,
    ertListEntrySize,
    ertVarUndefined,
    ertItemOverflow,
    ertBadFree,
    ertSyntax,
    ertGroupHead,
    ertGroupEntrySize,
    ertGstHead,
    ertGstEntrySize,
    ertScript,
    ertAdoptHead,
    ertNeedChunk,
    ertBodyBitmapHead,
    ertReadBitmap,
    ertBadScript,
    ertReadCursor,
    ertPackedFile,
    ertReadMidi,
    ertBadPackFmt,
    ertLonerInSub,
    ertNoEndSubFile,
    ertReadSource,
    ertLim
};

#ifdef __cplusplus
}
extern "C" {
#endif

enum { MM_CHUNKY_ALIGN_MIN = 2, MM_CHUNKY_ALIGN_MAX = 1024 };

enum MMChunkySourceRead
{
    MM_CHUNKY_READ_RAW,
    MM_CHUNKY_READ_CLEAN,
    MM_CHUNKY_READ_CLEAN_EOF
};

typedef struct MMChunkySourceToken
{
    int kind;
    MMI32 number;
    const void *text;
    MMU32 length;
} MMChunkySourceToken;

typedef struct MMChunkyFileInput
{
    MMBlockFileView view;
    MMMemoryStream snapshot;
    unsigned char bytes[MM_FILE_PIECE_COPY_LIMIT];
} MMChunkyFileInput;

/* Supply the translated source extent with one owned file reference. Short
 * inputs are snapshotted and released before destination creation. Longer
 * inputs stream directly from the retained extent. Dispose on all paths.
 * Keep the input in place until all reads through the returned stream end. */
int mm_chunky_file_stream(MMChunkyFileInput *, MMReadStream *);
void mm_chunky_file_dispose(MMChunkyFileInput *);

typedef struct MMChunkyInput
{
    MMLexer *base;
    MMChunkyLexer lexer;
    MMLexToken token;
    MMChunkyFormat format;
    MMChunkyFormats codes;
    void *context;
    void (*report)(void *, int error);
    int reported_read_error;
} MMChunkyInput;

/* Owns the source's SET table and borrows the base lexer. Keep the input in
 * place after initialization and supply format codes before a cleaned read. */
int mm_chunky_input_init(MMChunkyInput *, MMLexer *, const MMStorageAllocator *);
void mm_chunky_input_dispose(MMChunkyInput *);
/* Read a raw quoted path at the shared cursor. A nonzero separator replaces
 * authored backslashes. A read failure stays latched for the source reporter. */
int mm_chunky_input_path(MMChunkyInput *, unsigned separator, MMLexText *);
/* Both adapters borrow text from this input until its next read. Scripts
 * use raw tokens so the grammar receives separators, signs and names. */
int mm_chunky_input_next(void *, MMChunkySourceToken *, int mode);
struct MMScriptToken;
int mm_chunky_input_script(void *, struct MMScriptToken *);

typedef struct MMChunkyHeaderField
{
    MMI32 number;
    MMLexText *text; /* Optional destination for a counted string. */
} MMChunkyHeaderField;

enum MMChunkyFileResult
{
    MM_CHUNKY_FILE_OPENED,
    MM_CHUNKY_FILE_BAD_PATH,
    MM_CHUNKY_FILE_OPEN_FAILED
};

typedef struct MMChunkySource
{
    void *context;
    /* Read zero at EOF. CLEAN reports mandatory EOF, while CLEAN_EOF accepts it.
     * Counted text is borrowed until the next read. Modes update format in place. */
    int (*next)(void *, MMChunkySourceToken *, int read_mode);
    void (*report)(void *, int error);

    /* Sticky compiler error state. Byte appends stop after a diagnostic. */
    int (*has_error)(void *);
    /* Resolve the next path and return one owned extent from the payload's file
     * provider. The caller releases the reference after reading or staging it. */
    int (*open_file)(void *, MMBlockFile *);

    const MMChunkyFormat *format;
    unsigned unit_bytes;
    int native_encoding, native_order;
} MMChunkySource;

/* Copies a counted string token whose borrowed text is still valid. */
int mm_chunky_copy_text(MMLexText *, const MMChunkySourceToken *, unsigned unit_bytes);
/* Returns the populated field count, or -1 for a structural failure. Field
 * type errors report diagnostics and leave header parsing at its usual boundary. */
MMI32 mm_chunky_parse_header(const MMChunkySource *, MMChunkyHeaderField *, MMU32 capacity);
/* Append the registered extent named after FILE or PACKEDFILE. */
void mm_chunky_import_file(const MMChunkySource *, MMPieceTable *payload);
void mm_chunky_clear_payload(const MMChunkySource *, MMPieceTable *payload);
/* Consumes payload tokens starting with token, then leaves the first following
 * token there. Returns zero when the first token cannot begin payload data. */
int mm_chunky_parse_data(const MMChunkySource *, MMPieceTable *payload, MMChunkySourceToken *);

#ifdef __cplusplus
}
#endif
#endif
