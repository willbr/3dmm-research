#ifndef MARCUS_PREVIEW_INPUT_H
#define MARCUS_PREVIEW_INPUT_H

#include "preview_commands.h"

typedef struct MarcusPreviewToken
{
    char *text;
    size_t length, capacity;
} MarcusPreviewToken;

typedef struct MarcusPreviewInput
{
    FILE *stream;
    const char *text;
    MarcusPreviewToken token, path;
    int memory;
} MarcusPreviewInput;

void marcus_preview_input_dispose(MarcusPreviewInput *);
int marcus_preview_read_position(void *, int *scene, long *frame, int *fits);
int marcus_preview_read_model(MarcusPreviewInput *, MMU32 *chunk, int *fits);
int marcus_preview_read_text(MarcusPreviewInput *, MarcusPreviewTextRequest *);
int marcus_preview_read_view(MarcusPreviewInput *, MarcusThumbnailView *);

#endif
