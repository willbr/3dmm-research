/* Licensed under the MIT License. */
#ifndef KAUAI_GRAPHICS_GDI_CONTEXT_H
#define KAUAI_GRAPHICS_GDI_CONTEXT_H
#include "font_gdi_selection.h"
#include "graphics_gdi_brush.h"
#include "graphics_gdi_clip.h"
#include "pixel_gdi_dib.h"

#ifdef __cplusplus
extern "C" {
#endif

struct HDC__;
struct HWND__;

typedef enum MMGdiContextKind
{
    MM_GDI_CONTEXT_NONE,
    MM_GDI_CONTEXT_BORROWED,
    MM_GDI_CONTEXT_WINDOW,
    MM_GDI_CONTEXT_MEMORY,
    MM_GDI_CONTEXT_METAFILE
} MMGdiContextKind;

/* Zero-initialize before acquiring a context. The DC and any selected
 * DIB live until close, when the acquisition kind determines cleanup. */
typedef struct MMGdiContext
{
    struct HDC__ *dc;
    struct HWND__ *window;
    MMGdiContextKind kind;
    void *previous_pen;
    MMGdiDib dib;
    MMGdiClip clip;
    MMGdiBrushSelection brush;
    MMGdiFontSelection font;
} MMGdiContext;

int mm_gdi_context_borrow(MMGdiContext *, void *dc);
int mm_gdi_context_open_window(MMGdiContext *, void *window);
int mm_gdi_context_open_memory(MMGdiContext *, void *reference_dc);
int mm_gdi_context_open_metafile(MMGdiContext *, const MMPixelRect *bounds);
/* Consume a staged DC and bitmap once both are present. If bitmap
 * selection fails, close the staged resources before returning. */
int mm_gdi_context_take_offscreen(MMGdiContext *, MMGdiOffscreen *);

/* Finish recording and return an owned metafile. The port still owns its
 * cached drawing objects until context close. */
void *mm_gdi_context_finish_metafile(MMGdiContext *);
void mm_gdi_context_close(MMGdiContext *);

#ifdef __cplusplus
}
#endif
#endif
