#ifndef KAUAI_SDL_CLIPBOARD_H
#define KAUAI_SDL_CLIPBOARD_H

#include "mm/clipboard.h"

union SDL_Event;

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMSdlClipboard
{
    int owned;
} MMSdlClipboard;

/* Release the returned SDL allocation with mm_sdl_clipboard_free_text. */
char *mm_sdl_clipboard_get_text(int window_available);
void mm_sdl_clipboard_free_text(char *text);

/* utf8 is NUL-terminated, with length excluding the terminator. */
int mm_sdl_clipboard_set_text(MMSdlClipboard *clipboard, int window_available, const char *utf8, size_t length);
int mm_sdl_clipboard_update(MMSdlClipboard *clipboard, int owned);

/* Read external text into the caller's zero-initialized or owned native buffer. */
int mm_sdl_clipboard_read_external(const MMSdlClipboard *clipboard, int window_available,
                                  const MMTextHost *text_host, unsigned unit, MMClipboardTextBuffer *out);
int mm_sdl_clipboard_publish_native(MMSdlClipboard *clipboard, int window_available, const MMTextHost *text_host,
                                   const void *text, size_t bytes, unsigned unit);

/* A modal queue starts with a zero flag and replays its changes as one external update. */
void mm_sdl_clipboard_defer_event(int *changed, const union SDL_Event *event);
void mm_sdl_clipboard_replay(int *changed);

#ifdef __cplusplus
}
#endif

#endif
