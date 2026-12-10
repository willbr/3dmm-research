/* Archive read policy converted from libraries/archive/src/archive.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_ARCHIVE_READER_H
#define MM_ENGINE_ARCHIVE_READER_H
#include "chunk_storage.h"
#include "chunk_loading.h"
#include "movie_session.h"
#include "movie_title.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMArchiveReader MMArchiveReader;
typedef struct MMArchiveReaderOptions
{
    MMU32 max_packed_bytes, max_string_bytes;
    int encoding;
    MMStringConvert convert;
    void *context;
    int (*accept)(void *);
    MMMovieGraphBytes name; /* Optional. Receives the borrowed archive as context. */
    MMChunkLegacyName legacy_name; /* Optional native conversion for stream archives before CHN2 v3. */
} MMArchiveReaderOptions;

enum MMArchiveReadResult
{
    MM_ARCHIVE_READ_OK,
    MM_ARCHIVE_INVALID_POSITION,
    MM_ARCHIVE_MISSING_PAYLOAD,
    MM_ARCHIVE_INVALID_PAYLOAD,
    MM_ARCHIVE_BAD_PACKED_HEADER,
    MM_ARCHIVE_PACKED_LIMIT,
    MM_ARCHIVE_DECODE_FAILED,
    MM_ARCHIVE_INVALID_RECORD,
    MM_ARCHIVE_WRONG_TYPE,
    MM_ARCHIVE_STRING_LIMIT,
    MM_ARCHIVE_INVALID_STRINGS,
    MM_ARCHIVE_MEMORY,
    MM_ARCHIVE_INVALID_PATH,
    MM_ARCHIVE_INVALID_PATH_ENCODING,
    MM_ARCHIVE_INVALID_LIVE_INDEX,
    MM_ARCHIVE_PATH_ARGUMENT,
    MM_ARCHIVE_INVALID_LIVE_CHILD,
    MM_ARCHIVE_READER_REJECTED
};

enum MMArchiveRecordKind
{
    MM_ARCHIVE_OPAQUE, MM_ARCHIVE_MOVIE, MM_ARCHIVE_SCENE, MM_ARCHIVE_ACTOR, MM_ARCHIVE_CAPTION
};

typedef struct MMArchiveRecord
{
    int kind;
    union
    {
        struct { int version, backward_version; } movie;
        struct { MMI32 first, last, transition; } scene;
        struct { MMI32 id, first, last; } actor;
        struct
        {
            MMI32 first, end, left, top, right, bottom;
            int story;
            MMChunkChild text;
        } caption;
    } value;
} MMArchiveRecord;

/* One reader per open archive. The archive, index, services and options'
 * callback context are borrowed. Index keys must be unique and ordered. Rows
 * must retain their position and identity. Reads are synchronous and
 * callbacks must not re-enter the reader.
 * A returned stream or table borrows the current cached chunk until a read
 * of another chunk or close. Outputs are published only on success. */
int mm_archive_reader_open(const MMChunkAccess *, void *archive, const MMChunkPayloadServices *,
                           const MMArchiveReaderOptions *, MMArchiveReader **);
/* Bind the index, payload services and names of a live owner. An optional
 * backing retains the object that owns the live reader. */
int mm_archive_reader_open_owner(struct MMChunkOwnerRead *, const MMArchiveReaderOptions *,
                                 const MMArchiveBacking *, MMArchiveReader **);
/* Open an owned, sorted index with retail graph validation. */
int mm_archive_read_index(const MMReadStream *, const MMChunkPolicy *, MMChunkIndex **);
/* Own an immutable index and decoded cache over borrowed physical bytes. The
 * caller keeps the stream context and file contents valid until close. */
int mm_archive_reader_open_stream(const MMReadStream *, const MMChunkPolicy *,
                                  const MMArchiveReaderOptions *, MMArchiveReader **);
/* Retain a previously validated index and an optional backing for the stream.
 * Use the same stream that validated the index and keep its bytes available
 * until close. When no backing is supplied the caller keeps the stream alive. */
int mm_archive_reader_open_wire(const MMChunkIndex *, const MMReadStream *,
                                const MMArchiveReaderOptions *, const MMArchiveBacking *, MMArchiveReader **);
/* Borrow the validated wire index until close. Live readers have no wire index. */
const MMChunkIndex *mm_archive_reader_wire_index(const MMArchiveReader *);
/* Share a reader without changing its backing or options. Each owner must
 * keep any borrowed storage valid and use the reader on the same thread. */
MMArchiveReader *mm_archive_reader_retain(MMArchiveReader *);
void mm_archive_reader_close(MMArchiveReader *);
MMChunkAccess mm_archive_reader_access(const MMArchiveReader *);
int mm_archive_reader_read_stored(const MMArchiveReader *, const MMChunkEntry *, void *bytes, MMU32 count);
int mm_archive_reader_name(MMArchiveReader *, MMU32 position, MMReadReceiver, void *out);
/* Decode the legacy name at an index position into an initialized native title. Missing
 * or malformed names return 0. */
int mm_archive_reader_title(MMArchiveReader *, MMU32 position, MMMovieTitle *, const MMChunkTitleIO *);

typedef struct MMArchiveNameProfile
{
    const MMChunkTitleIO *titles;
    const MMTextHost *text;
    unsigned unit;
    int display_encoding; /* Zero uses the native counted-string convention. */
} MMArchiveNameProfile;

typedef struct MMArchiveName
{
    MMMovieTitle native;
    char utf8[MM_STRING_UTF8_MAX];
    size_t utf8_bytes;
} MMArchiveName;

/* Read the native title and its counted display text. Unreadable wire names
 * produce empty titles. Unavailable display conversion keeps the native units
 * with zero UTF-8 bytes. Return zero for invalid display text or profile. */
int mm_archive_reader_display_name(MMArchiveReader *, MMU32 position, const MMArchiveNameProfile *, MMArchiveName *);

typedef struct MMArchiveCatalogLink
{
    MMChunkChild child;
    int target_present;
} MMArchiveCatalogLink;

typedef struct MMArchiveCatalogRow
{
    MMChunkEntry entry;
    MMArchiveName name;
    const MMArchiveCatalogLink *links;
} MMArchiveCatalogRow;

enum MMArchiveCatalogResult
{
    MM_ARCHIVE_CATALOG_OK,
    MM_ARCHIVE_CATALOG_ENTRY,
    MM_ARCHIVE_CATALOG_CHILD,
    MM_ARCHIVE_CATALOG_MEMORY,
    MM_ARCHIVE_CATALOG_STOPPED,
    MM_ARCHIVE_CATALOG_TEXT,
    MM_ARCHIVE_CATALOG_REJECTED
};

typedef int (*MMArchiveCatalogVisit)(void *, const MMArchiveCatalogRow *);
/* Visit chunks in index order, with child links sorted by slot, type and
 * number. Absent targets remain visible. The row and its child array are
 * borrowed until the callback returns. Supply a name profile when visiting rows.
 * Callbacks must not re-enter the reader. Return zero to stop.
 * A null visitor checks entries and child references without building rows
 * or decoding names. Missing targets remain allowed on this path.
 * On a child read failure, failed_parent receives its entry if supplied.
 * A visited catalogue uses the reader's accept callback before publication.
 * Stage output to discard a failed prefix. */
int mm_archive_reader_catalog(MMArchiveReader *, const MMArchiveNameProfile *, MMArchiveCatalogVisit, void *context,
                               MMChunkEntry *failed_parent);

/* The graph borrows the reader. Pass NULL for a direct graph read's request. */
MMMovieSessionGraph mm_archive_reader_graph(MMArchiveReader *);
int mm_archive_reader_payload(MMArchiveReader *, MMU32 position, MMReadStream *);
int mm_archive_reader_record(MMArchiveReader *, MMU32 position, MMArchiveRecord *);
int mm_archive_reader_strings(MMArchiveReader *, MMU32 position, const MMMovieStringTable **);

/* Also usable with an immutable wire index and a decoded extent. Caption
 * headers require an exact RTXT link at the slot stored in the TBOX, but do
 * not read the linked text payload. */
int mm_archive_decode_record(const MMChunkAccess *, MMU32 position, const MMReadStream *, MMArchiveRecord *);

typedef struct MMArchiveNameView
{
    const char *text;
    size_t bytes;
} MMArchiveNameView;

typedef struct MMArchiveDirectorySink
{
    void *context;
    int (*root)(void *, MMU32 number);
    int (*scene)(void *, MMU32 slot, const MMMovieSessionScene *, const MMArchiveNameView *);
    int (*source)(void *, const MMMovieSourceName *, const MMArchiveNameView *);
    /* Optional display text. Scene titles use the supplied title codec or
     * borrow the name from a catalogue at the current chunk position. */
    const MMArchiveNameProfile *names;
    int (*scene_name_at)(void *, MMU32 position, MMArchiveNameView *);
} MMArchiveDirectorySink;

enum MMArchiveDirectoryResult
{
    MM_ARCHIVE_DIRECTORY_OK,
    MM_ARCHIVE_DIRECTORY_ROOT,
    MM_ARCHIVE_DIRECTORY_SCENE,
    MM_ARCHIVE_DIRECTORY_SOURCE_LINK,
    MM_ARCHIVE_DIRECTORY_SOURCE_LIMIT,
    MM_ARCHIVE_DIRECTORY_SOURCE_TABLE,
    MM_ARCHIVE_DIRECTORY_SOURCE_ROW,
    MM_ARCHIVE_DIRECTORY_PAYLOAD,
    MM_ARCHIVE_DIRECTORY_MEMORY,
    MM_ARCHIVE_DIRECTORY_CANCELLED,
    MM_ARCHIVE_DIRECTORY_INDEX,
    MM_ARCHIVE_DIRECTORY_NO_SCENES,
    MM_ARCHIVE_DIRECTORY_ROLLCALL,
    MM_ARCHIVE_DIRECTORY_ROLLCALL_LIMIT,
    MM_ARCHIVE_DIRECTORY_SCENE_NAME,
    MM_ARCHIVE_DIRECTORY_TEXT
};

typedef struct MMArchiveDirectoryError
{
    MMU32 root, position;
    int payload_status;
} MMArchiveDirectoryError;

/* Visit the movie root, authored scene links and source rows in that order.
 * Rootless archives succeed without calling the sink. Callbacks borrow each
 * row and counted display name, return positive to continue and must not
 * re-enter. Raw source and actor names remain available with display text.
 * A failing call can
 * have visited a prefix, so callers stage their output. The reader retains its
 * movie session only after the whole visit succeeds. error is required. */
int mm_archive_reader_directory(MMArchiveReader *, const MMArchiveDirectorySink *, MMArchiveDirectoryError *error);

typedef struct MMArchiveMovieOpenSink
{
    MMArchiveDirectorySink directory;
    int (*actor_name)(void *, MMI32 actor, const void *text, MMU32 units, const MMArchiveNameView *);
} MMArchiveMovieOpenSink;

typedef struct MMArchiveMovieIds
{
    MMU32 next_scene, next_actor_chunk, next_actor_id;
    int scene_exhausted, actor_chunk_exhausted;
} MMArchiveMovieIds;

/* Keep the greater edit cursor for each ID space. Exhaustion is sticky even
 * when the other cursor came from a file with lower authored IDs. */
void mm_archive_movie_ids_merge(MMArchiveMovieIds *, const MMArchiveMovieIds *);
/* Advance past a scene identity already authored or reserved. */
void mm_archive_movie_ids_note_scene(MMArchiveMovieIds *, MMU32 number);
/* Borrow the next scene chunk ID. Leave number unchanged if exhausted. */
int mm_archive_movie_ids_peek_scene(const MMArchiveMovieIds *, MMU32 *number);
/* Borrow the next actor chunk and signed actor ID until the edit commits.
 * Unavailable IDs leave both outputs unchanged. */
int mm_archive_movie_ids_peek_actor(const MMArchiveMovieIds *, MMU32 *number, MMI32 *actor);
/* Advance both floors after committing this actor identity. */
void mm_archive_movie_ids_note_actor(MMArchiveMovieIds *, MMU32 number, MMI32 actor);

/* Validate the movie directory, roll-call entries and every ACTR header
 * before publishing the next available edit IDs and retaining the movie.
 * Rootless scene fixtures use SCEN index order and retail source 1. Actor
 * names are counted in the reader's current text encoding and borrow its
 * string table. The directory callback contract applies to all callbacks.
 * Failure leaves IDs and the previously retained movie unchanged. */
int mm_archive_reader_movie_open(MMArchiveReader *, const MMArchiveMovieOpenSink *, MMArchiveMovieIds *,
                                 MMArchiveDirectoryError *);
struct MMMovieSceneOrder;
/* Publish the archive's native scene order after validation. With open set,
 * also validate edit IDs and visit source and actor names, including rootless
 * scenes. The callbacks in open may be omitted. Without open, require a
 * movie root and validate its sources. On failure preserve order and IDs. */
int mm_archive_reader_scene_order(MMArchiveReader *, const MMArchiveMovieOpenSink *open,
                                  struct MMMovieSceneOrder *, MMArchiveMovieIds *, MMArchiveDirectoryError *);
/* Collect edit identities from the index and roll call, including a rooted movie with no scenes. */
int mm_archive_reader_movie_edit_ids(MMArchiveReader *, MMArchiveMovieIds *, MMArchiveDirectoryError *);
/* Borrow the retained movie until the reader closes. */
MMMovieSession *mm_archive_reader_movie(const MMArchiveReader *);

#ifdef __cplusplus
}
#endif
#endif
