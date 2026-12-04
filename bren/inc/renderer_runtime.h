#ifndef MM_BRENDER_RENDERER_RUNTIME_H
#define MM_BRENDER_RENDERER_RUNTIME_H

#ifdef __cplusplus
extern "C" {
#endif

struct br_diaghandler;

/* The SDK runtime is process-wide. An owner supplies a stable, non-null token
 * and may reopen it without reinitializing the SDK. A different owner receives
 * zero. A null diagnostic keeps the incoming diagnostic handler. */
int mm_brender_runtime_open(const void *owner, struct br_diaghandler *diagnostic);
/* Release the owner's renderer objects and caches before closing. The runtime
 * releases its shared highlight and shade before clearing the SDK registries. */
void mm_brender_runtime_close(const void *owner);

#ifdef __cplusplus
}
#endif
#endif
