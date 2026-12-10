#include "text_preview_host.h"
#include "storyboard.h"
#include "colour_picker.h"
#include <SDL3/SDL.h>
#include <exception>

extern "C" int marcus_text_preview_prepare(MarcusPlayer *player, int object, const MarcusText *text,
                                            MarcusTextPreviewDraft *draft, char *error, size_t capacity)
try
{
    auto file = MarcusPrepareTextPreview(player, object, *text);
    if (!file)
    {
        SDL_strlcpy(error, marcus_error(player), capacity);
        return 0;
    }
    const auto path = marcus_file_lease_path(file.get());
    *draft = {path, file.release(), marcus_file_lease_release};
    return 1;
}
catch (const std::exception &e) { SDL_strlcpy(error, e.what(), capacity); return -1; }
catch (...) { SDL_strlcpy(error, "Cannot start the text preview.", capacity); return -1; }

extern "C" int text_preview_palette(MarcusPlayer *player, unsigned rgb[256], float hue[256])
{
    if (!rgb || !hue) return 0;
    try
    {
        MarcusBoardPalette palette = {};
        if (!MarcusGetStoryboardPalette(player, palette)) return 0;
        for (unsigned i = 0; i < palette.size(); ++i)
        { rgb[i] = palette[i]; hue[i] = MarcusToOkHSL(palette[i])[0]; }
        return 1;
    }
    catch (...) { return 0; }
}
