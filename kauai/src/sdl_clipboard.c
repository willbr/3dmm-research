#include "sdl_clipboard.h"
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_events.h>
#include <string.h>

char *mm_sdl_clipboard_get_text(int window_available)
{
    return window_available ? SDL_GetClipboardText() : NULL;
}

void mm_sdl_clipboard_free_text(char *text)
{
    SDL_free(text);
}

static int publish(MMSdlClipboard *clipboard, const char *utf8)
{
    if (!SDL_SetClipboardText(utf8))
        return 0;
    clipboard->owned = 1;
    return 1;
}

int mm_sdl_clipboard_set_text(MMSdlClipboard *clipboard, int window_available, const char *utf8, size_t length)
{
    return window_available && !memchr(utf8, '\0', length) && publish(clipboard, utf8);
}

int mm_sdl_clipboard_update(MMSdlClipboard *clipboard, int owned)
{
    clipboard->owned = owned != 0;
    return clipboard->owned;
}

int mm_sdl_clipboard_read_external(const MMSdlClipboard *clipboard, int window_available,
                                  const MMTextHost *text_host, unsigned unit, MMClipboardTextBuffer *out)
{
    char *utf8;
    int decoded;
    if (clipboard->owned)
        return 0;
    utf8 = mm_sdl_clipboard_get_text(window_available);
    if (!utf8)
        return 0;
    decoded = mm_clipboard_decode_utf8(text_host, utf8, strlen(utf8), unit, out);
    mm_sdl_clipboard_free_text(utf8);
    return decoded;
}

int mm_sdl_clipboard_publish_native(MMSdlClipboard *clipboard, int window_available, const MMTextHost *text_host,
                                   const void *text, size_t bytes, unsigned unit)
{
    char *utf8;
    int published;
    if (!window_available)
        return 0;
    utf8 = mm_clipboard_encode_utf8(text_host, text, bytes, unit);
    if (!utf8)
        return 0;
    published = publish(clipboard, utf8);
    mm_clipboard_text_free(utf8);
    return published;
}

void mm_sdl_clipboard_defer_event(int *changed, const SDL_Event *event)
{
    if (event->type == SDL_EVENT_CLIPBOARD_UPDATE)
        *changed = 1;
}

void mm_sdl_clipboard_replay(int *changed)
{
    SDL_Event event = {0};
    if (!*changed)
        return;
    *changed = 0;
    /* ImGui's plain-text clipboard is external to Kauai's rich data. */
    event.type = SDL_EVENT_CLIPBOARD_UPDATE;
    event.clipboard.owner = 0;
    SDL_PushEvent(&event);
}
