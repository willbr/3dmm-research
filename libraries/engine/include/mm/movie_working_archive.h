/* Licensed under the MIT License. */
#ifndef MM_MOVIE_WORKING_ARCHIVE_H
#define MM_MOVIE_WORKING_ARCHIVE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Owns one working archive. Its path is borrowed from the owner or from
 * a retained input that the caller keeps alive. Zero-initialize before use. */
typedef struct MMMovieWorkingArchive
{
    const char *path;
    void *owner;
    void (*release)(void *);
} MMMovieWorkingArchive;

/* Transfer the archive to an initialized destination and clear the source.
 * The previous destination is released after publication. */
void mm_movie_working_archive_take(MMMovieWorkingArchive *destination, MMMovieWorkingArchive *source);
void mm_movie_working_archive_close(MMMovieWorkingArchive *);

#ifdef __cplusplus
}
#endif
#endif
