#ifndef MARCUS_MOVIE_INPUT_H
#define MARCUS_MOVIE_INPUT_H
#include "player.h"
#include "journal_owner.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int MarcusInputCancelled(void *);

/* The input is serialized by its caller. On open failure it keeps its
 * previous catalogue and prepared selection. Leases can be sent to workers. */
int marcus_input_open_cancelled(MarcusMovieInput *, const char *, void *, MarcusInputCancelled *);
int marcus_input_select(MarcusMovieInput *, int requested, const char *member, void *, MarcusInputCancelled *, int *);
int marcus_input_single(MarcusMovieInput *);
/* A selection returns a lease to the same live extraction for that slot.
 * Keep it in the input when handing a verified selection to another thread. */
MarcusFileLease *marcus_input_materialize(MarcusMovieInput *, int, void *, MarcusInputCancelled *);
void marcus_input_keep_prepared(MarcusMovieInput *, const MarcusFileLease *);
/* Bind an optional content origin or caller-supplied font directory without
 * mutating the selected file. The input keeps the diagnostic on failure. */
MarcusFileLease *marcus_input_bind_context(MarcusMovieInput *, const MarcusFileLease *, const char *origin, const char *fonts);

int marcus_open_movie_file(MarcusPlayer *, const MarcusFileLease *, const char *resources, const char *directory);

/* Platform path services. Free their returned UTF-8 paths with SDL_free. */
char *marcus_movie_absolute_path(const char *);
char *marcus_movie_temporary_directory(void);

#ifdef __cplusplus
}
#include "movie_stage.h"
#include "mm/v3dmm.h"
#include <filesystem>

MarcusFileRef MarcusFileFromPath(const std::filesystem::path &);
MarcusFileRef MarcusCreateWorkingFile(int kind, const std::filesystem::path &source = {}, const char *leaf = nullptr);

#endif
#endif
