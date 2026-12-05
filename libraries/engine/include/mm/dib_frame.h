#ifndef MM_ENGINE_DIB_FRAME_H
#define MM_ENGINE_DIB_FRAME_H
#include "pixel_storage.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { MM_DIB_RGB_HEADER_BYTES = 40 };

typedef struct MMDibInfo
{
    MMI32 width, height, depth, pitch;
    int bottom_up;
    size_t bytes;
} MMDibInfo;

/* Reads the 40-byte BI_RGB header and returns the full encoded extent. */
int mm_dib_info(const void *data, size_t available, MMDibInfo *);
/* Decode a complete 24/32-bit DIB to a disjoint top-down BGRX32 surface of
 * the same dimensions. Zeroes X for 24-bit input and preserves X for 32-bit. */
int mm_dib_decode(const void *data, size_t bytes, const MMPixelSurface *target);

typedef struct MMDibFrame
{
    MMPixelBuffer buffer;
    MMI32 source_depth;
} MMDibFrame;

/* An owning frame starts zeroed and must not be copied. Its top-down BGRX
 * pixels remain valid through failed reads and until replacement or reset.
 * Read also accepts a complete encoded DIB in the prior frame's storage. */
int mm_dib_frame_read(MMDibFrame *, const void *data, size_t bytes);
void mm_dib_frame_reset(MMDibFrame *);

/* Stretch a decoded BGRX32 frame. Input depth selects the legacy 24- or
 * 32-bit sampling rule. With no overlap service the caller supplies disjoint
 * buffers. With a service, overlapping buffers are rejected. */
int mm_dib_draw(const MMPixelSurface *target, const MMPixelSurface *frame, size_t frame_bytes, int input_depth,
                const MMPixelRect *target_rect, const MMPixelRect *clip, const struct MMRegion *, MMPixelOverlap);

typedef struct MMDibDrawTarget
{
    MMPixelSurface surface;
    MMPixelRect rectangle;
    const MMPixelRect *clip;
    const struct MMRegion *region;
    void (*flush)(void);
    MMPixelOverlap overlaps;
} MMDibDrawTarget;

/* Draw a decoded video frame through the port's synchronization boundary. */
int mm_dib_port_draw_frame(const MMDibDrawTarget *, const MMPixelSurface *frame, size_t frame_bytes, int input_depth);

/* Borrow a complete, contiguous DIB from AVIStreamGetFrame. The decoder
 * guarantees the pixel extent, so header_bytes bounds only the header.
 * CPU drawing accepts bottom-up BI_RGB 24/32-bit frames. Other formats
 * return zero for native fallback. Overlapping pixel storage is copied
 * before flushing or writing. A missing overlap service assumes disjoint
 * storage. Callbacks must not throw. */
int mm_dib_port_draw_avi(const MMDibDrawTarget *, const void *dib, size_t header_bytes);

#ifdef __cplusplus
}
#endif
#endif
