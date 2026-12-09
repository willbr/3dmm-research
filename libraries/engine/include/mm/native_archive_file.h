#ifndef MM_NATIVE_ARCHIVE_FILE_H
#define MM_NATIVE_ARCHIVE_FILE_H
#include "native_files.h"
#include "archive_reader.h"
#include "chunky_decompile.h"
#include "private_archive.h"
#include "resource_cache.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeArchiveFile MMNativeArchiveFile;

enum
{
    MM_ARCHIVE_PATH_OK, MM_ARCHIVE_PATH_EMPTY, MM_ARCHIVE_PATH_TOO_LONG,
    MM_ARCHIVE_PATH_BAD_UTF8, MM_ARCHIVE_PATH_ENCODE, MM_ARCHIVE_PATH_LOSSY
};

/* Produce the terminated short path used by the legacy file API. ANSI paths
 * require an exact code-page round trip. Other paths retain their input bytes.
 * Output storage has room for MM_STRING_MAX + 1 bytes. */
int mm_native_archive_legacy_path(const char *, size_t, int ansi, const MMTextHost *, char *);
struct MMStringValue;
/* Resolve a legacy byte filename with the native counted filename rules.
 * Either output may be omitted. The full path has room for MM_STRING_MAX + 1
 * native units. The leaf uses a counted string of the same native unit. */
int mm_native_archive_filename(const char *, MMNativePathChar *full, const struct MMStringValue *leaf);

/* Open with one owned reference. Streams borrow that reference, while blocks
 * retain their own. Access to the shared native file position is serialized. */
MMNativeArchiveFile *mm_native_archive_file_open(const MMNativePathChar *);
void mm_native_archive_file_release(MMNativeArchiveFile *);
int mm_native_archive_file_stream(MMNativeArchiveFile *, MMReadStream *);
const MMBlockFileServices *mm_native_archive_file_blocks(void);

/* Own a validated wire index and its matching physical file. Initialize to
 * zero before the first open. Open publishes atomically and a failed open
 * leaves the existing source intact. Close readers before reopening or
 * clearing the source. Each cache retains its own index and file references. */
typedef struct MMNativeArchiveSource
{
    MMNativeArchiveFile *file;
    MMChunkIndex *index;
    MMReadStream stream;
} MMNativeArchiveSource;

int mm_native_archive_source_open(MMNativeArchiveSource *, const MMNativePathChar *,
                                  int expanded, MMU32 max_name_bytes);
void mm_native_archive_source_clear(MMNativeArchiveSource *);
int mm_native_archive_source_reader(const MMNativeArchiveSource *, const MMArchiveReaderOptions *, MMArchiveReader **);
/* A profile without handle services uses the C archive handle provider.
 * The cache retains a graph reader with the archive's native name codec. */
MMResourceCache *mm_native_archive_source_cache(const MMNativeArchiveSource *, MMI32 budget,
                                                 const MMResourceServices *,
                                                 const MMStorageAllocator *owner, const MMStorageAllocator *storage);

enum { MM_NATIVE_ARCHIVE_STORED, MM_NATIVE_ARCHIVE_PREVIEW, MM_NATIVE_ARCHIVE_LIVE };

typedef struct MMNativeArchiveInput
{
    MMNativeArchiveSource stored;
    MMResourceCache *live;
    struct MMChunkOwnerRead *live_reader;
    MMArchiveReader *reader;
    int mode;
} MMNativeArchiveInput;

struct MMSharedArchiveCacheServices;
struct MMFilenameValue;

typedef struct MMNativeArchiveCacheProfile
{
    const struct MMSharedArchiveCacheServices *live;
    const MMResourceServices *stored;
    int expanded;
    MMU32 max_name_bytes;
} MMNativeArchiveCacheProfile;

/* Open the cache used for source tags from a borrowed native filename.
 * Once selected, a live archive's result is authoritative, including an
 * open failure. Media sources and removable paths prefer working archives.
 * The immutable cache uses the stored profile and its typed allocators.
 * Either profile may be omitted. Any services retained by a cache must
 * outlive it. */
MMResourceCache *mm_native_archive_open_cache(const MMNativeArchiveCacheProfile *, struct MMFilenameValue *,
                                              int media, MMI32 budget);

typedef struct MMNativeArchiveLookup
{
    const struct MMSharedArchiveCacheServices *services;
    struct MMFilenameValue *name;
    MMResourceCache *cache;
    struct MMChunkOwnerRead *reader;
    int selected;
} MMNativeArchiveLookup;

typedef struct MMNativeArchivePathHost
{
    void *context;
    const MMTextHost *text;
    int ansi;
    const struct MMSharedArchiveCacheServices *live;
    /* Optional synchronous host scope for the C lookup. It may supply the
     * live services lazily or provide a cache and its borrowed reader.
     * Return an MMArchiveReadResult. A selected failure is authoritative. */
    int (*invoke)(void *, void (*lookup)(MMNativeArchiveLookup *), MMNativeArchiveLookup *);
} MMNativeArchivePathHost;

typedef struct MMNativeArchiveOpenOptions
{
    const MMArchiveReaderOptions *reader;
    MMU32 max_name_bytes;
    int mode, expanded, check_live_links;
} MMNativeArchiveOpenOptions;

/* Validate a counted UTF-8 path, try a counted native filename for live lookup, then
 * open the stored file if no live archive was selected. The optional link
 * check supplies the parent on MM_ARCHIVE_INVALID_LIVE_CHILD. The reader's
 * accept callback runs before publication. Initialize the input to zero.
 * A declined live lookup clears its assertion before the stored open.
 * Callbacks run synchronously and may not unwind. */
int mm_native_archive_input_open_path(MMNativeArchiveInput *, const char *path, size_t path_bytes,
                                       const MMNativeArchiveOpenOptions *, const MMNativeArchivePathHost *,
                                       MMChunkEntry *failed_parent);
/* Open a stored archive by terminated UTF-8 path. Returns MMArchiveReadResult,
 * including native path errors. Failure leaves the existing input intact. */
int mm_native_archive_input_open_utf8(MMNativeArchiveInput *, const char *, int expanded, MMU32 max_name_bytes,
                                      const MMArchiveReaderOptions *);
/* Counted stored-file path with cache creation enabled for a Preview session.
 * A zero reader encoding selects native UTF-16 for counted movie strings. */
int mm_native_archive_preview_open_path(MMNativeArchiveInput *, const char *, size_t path_bytes,
                                        int expanded, MMU32 max_name_bytes,
                                        const MMArchiveReaderOptions *);
void mm_native_archive_input_close(MMNativeArchiveInput *);
MMMovieSessionGraph mm_native_archive_input_graph(const MMNativeArchiveInput *);
/* Stored Preview caches retain the input's graph reader and its read options.
 * Resource names default to the Windows counted-name codec. */
MMResourceCache *mm_native_archive_input_cache(const MMNativeArchiveInput *, MMI32 budget,
                                               const MMResourceServices *);

/* Select the native code page and the legacy name writer for the wire encoding.
 * The caller supplies its archive dialect and diagnostic mode. */
MMPrivateArchiveProfile mm_native_archive_profile(int encoding, int swapped_unicode, int expanded, int trash_unused);
/* Historical Mac and Windows profiles, including the opposite-endian
 * Unicode marker. Portable hosts use the Windows profile. */
MMPrivateArchiveProfile mm_native_archive_platform_profile(int mac, int wide, int expanded, int trash_unused);
/* Named tools use C heap storage with the legacy archive limits and name
 * encoding. The caller binds registered files and compatible payload handles. */
MMChunkArchiveProfile mm_native_chunk_archive_profile(const MMChunkPayloadServices *, int encoding,
                                                     int expanded, int debug);
/* Build a wire-title decoder that borrows the profile. For reading chunk
 * names through an archive reader or directly from counted wire bytes. */
MMChunkTitleIO mm_native_archive_title_codec(const MMPrivateArchiveProfile *);
/* Scripts own their compiler, bytecode and literal storage on the C heap. */
MMScriptHost mm_native_archive_script_host(const MMPrivateArchiveProfile *);

typedef struct MMNativeChunkyListing
{
    void *context;
    /* Borrow a terminated native string until the callback returns. */
    void (*write)(void *, const void *text, int end_line);
    void (*diagnostic)(void *, const void *text);
    void (*issue)(void *, MMChunkyDecompileIssue);
} MMNativeChunkyListing;

/* List chunk data and Kidspace scripts with the selected wire text profile. */
int mm_native_archive_list_chunky(MMChunkOwnerRead *, const MMPrivateArchiveProfile *,
                                  const MMNativeChunkyListing *);
/* Open a read-only, editable or fresh private archive using the same file provider. */
MMPrivateArchive *mm_native_private_archive_open(const MMNativePathChar *, int mode,
                                                 const MMPrivateArchiveProfile *);
MMPrivateArchive *mm_native_private_archive_open_utf8(const char *, int mode, const MMPrivateArchiveProfile *);
/* Own an empty writable archive backed by a private, non-publishable file. */
MMPrivateArchive *mm_native_private_archive_temporary(const MMPrivateArchiveProfile *);

enum
{
    MM_NATIVE_ARCHIVE_SAVE_OK, MM_NATIVE_ARCHIVE_SAVE_ARGUMENT, MM_NATIVE_ARCHIVE_SAVE_MEMORY,
    MM_NATIVE_ARCHIVE_SAVE_STAGE, MM_NATIVE_ARCHIVE_SAVE_COPY, MM_NATIVE_ARCHIVE_SAVE_OPEN,
    MM_NATIVE_ARCHIVE_SAVE_EDIT, MM_NATIVE_ARCHIVE_SAVE_WRITE, MM_NATIVE_ARCHIVE_SAVE_PUBLISH
};
/* Write a new, caller-owned candidate. An empty source creates a fresh
 * archive for the edit callback. A stored source without an edit callback
 * is copied byte for byte. The candidate is closed on success and removed
 * after a failed write. An existing candidate is left untouched. */
int mm_native_archive_write_copy_utf8(const char *source, const char *candidate,
    const MMPrivateArchiveProfile *, MMU32 creator, void *, int (*edit)(void *, MMPrivateArchive *));
/* Copy a stored archive and optionally edit the private copy. Publish to a
 * new UTF-8 path only after the copy is complete. The synchronous edit
 * callback borrows the private editor and returns 1 on success. */
int mm_native_archive_save_copy_utf8(const MMNativeArchiveInput *, const char *, void *,
                                      int (*edit)(void *, MMPrivateArchive *));

#ifdef __cplusplus
}
#endif
#endif
