#ifndef MM_ENGINE_CHUNK_OWNER_FILE_H
#define MM_ENGINE_CHUNK_OWNER_FILE_H

#include "mm/chunk_owner.h"

MMReadStream mm_chunk_owner_file_stream(const MMChunkOwnerStorage *, void *file, MMBlockFileView *);
int mm_chunk_owner_file_resize(const MMChunkOwnerFileIO *, void *file, MMU32 bytes);
int mm_chunk_owner_file_copy(const MMChunkOwnerStorage *source, void *input, MMU32 source_offset,
                             const MMChunkOwnerStorage *destination, void *output, MMU32 destination_offset,
                             MMU32 bytes);

#endif
