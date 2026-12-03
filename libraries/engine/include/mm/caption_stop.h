#ifndef MM_CAPTION_STOP_H
#define MM_CAPTION_STOP_H

typedef struct MMCaptionCaretStop
{
    int offset; /* UTF-8 byte offset in the editor. */
    float x, y, height;
} MMCaptionCaretStop;

#endif
