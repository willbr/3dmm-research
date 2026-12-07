#ifndef MARCUS_CAPTION_SAMPLE_H
#define MARCUS_CAPTION_SAMPLE_H

#include "player.h"
#include "mm/caption_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusCaptionSample
{
    unsigned char *rgba;
    size_t capacity;
} MarcusCaptionSample;

typedef struct MarcusCaptionSampleMask
{
    const unsigned char *coverage;
    size_t bytes;
    int width, height, pitch;
} MarcusCaptionSampleMask;

typedef int MarcusCaptionSampleRead(void *, const MMCaptionStyle *, const char *, size_t, MarcusCaptionSampleMask *);

/* Start with a zeroed sample. The reader lends separate mask storage through
 * the call. Success lends RGBA pixels until the next successful sample or
 * clear. Failure preserves the sample and output view. */
int marcus_caption_sample(MarcusCaptionSample *, const char *family, void *, MarcusCaptionSampleRead *, MarcusImage *);
struct MMCaptionFontHost;
int marcus_caption_sample_font(MarcusCaptionSample *, struct MMCaptionFontHost *, const char *family, MarcusImage *);
void marcus_caption_sample_clear(MarcusCaptionSample *);

#ifdef __cplusplus
}
#endif
#endif
