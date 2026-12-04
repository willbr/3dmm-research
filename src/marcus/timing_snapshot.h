#ifndef MARCUS_TIMING_SNAPSHOT_H
#define MARCUS_TIMING_SNAPSHOT_H

#ifdef __cplusplus
extern "C" {
#endif

#define MARCUS_TIMING_SNAPSHOT_LIMIT (64UL * 1024 * 1024)

/* Runs in the isolated Preview helper. The request embeds the edited scene
 * ranges and points to the worker's leased source files. */
int marcus_timing_snapshot_write(const char *movie, const char *resources, const char *request,
                                 const char *output, const char *rate, const char *modifier, const char *fonts);

#ifdef __cplusplus
}
#endif
#endif
