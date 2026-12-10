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

#ifdef __cplusplus
}
#include "movie_stage.h"
#include "mm/v3dmm.h"
#include <filesystem>
#include <stdexcept>

inline MarcusFileRef MarcusFileFromPath(const std::filesystem::path &path)
{
    const auto name = path.u8string();
    MarcusFileRef file(marcus_file_lease_create_path(nullptr, nullptr, name.c_str()), marcus_file_lease_release);
    if (!file) throw std::bad_alloc();
    return file;
}

inline MarcusFileRef MarcusCreateWorkingFile(int kind, const std::filesystem::path &source = {}, const char *leaf = nullptr)
{
    const auto input = source.u8string();
    MarcusFileLease *lease;
    const auto status = marcus_stage_lease(kind, nullptr, leaf, input.empty() ? nullptr : input.c_str(), &lease);
    if (status == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    if (status == MM_VMM_OPEN_FAILED) throw std::runtime_error("Cannot open the source movie for a working copy.");
    if (status != MM_VMM_OK) throw std::runtime_error("Cannot prepare a new movie working file.");
    return {lease, marcus_file_lease_release};
}

#endif
#endif
