#include "sdl_clipboard.h"
#include <SDL3/SDL_clipboard.h>
#include <string.h>

char *mm_sdl_clipboard_get_text(int window_available)
{
    return window_available ? SDL_GetClipboardText() : NULL;
}

void mm_sdl_clipboard_free_text(char *text)
{
    SDL_free(text);
}

int mm_sdl_clipboard_set_text(MMSdlClipboard *clipboard, int window_available, const char *utf8, size_t length)
{
    if (!window_available || memchr(utf8, '\0', length) || !SDL_SetClipboardText(utf8))
        return 0;
    clipboard->owned = 1;
    return 1;
}

int mm_sdl_clipboard_update(MMSdlClipboard *clipboard, int owned)
{
    clipboard->owned = owned != 0;
    return clipboard->owned;
}
