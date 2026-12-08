#ifndef MM_ENGINE_CHUNK_OWNER_FILE_H
#define MM_ENGINE_CHUNK_OWNER_FILE_H

#include "mm/chunk_owner.h"

MMReadStream mm_chunk_owner_file_stream(const MMChunkOwnerFileIO *, void *file);
MMStorageWriter mm_chunk_owner_file_writer(const MMChunkOwnerFileIO *, void *file);
int mm_chunk_owner_file_resize(const MMChunkOwnerFileIO *, void *file, MMU32 bytes);
int mm_chunk_owner_file_copy(const MMChunkOwnerFileIO *, void *source, MMU32 source_offset,
                             void *destination, MMU32 destination_offset, MMU32 bytes);

#endif
