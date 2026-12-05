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
    MMU32 background;
    int background_set;
    MMGdiDib dib;
    MMGdiClip clip;
    MMGdiBrushSelection brush;
    MMGdiFontSelection font;
} MMGdiContext;

int mm_gdi_context_borrow(MMGdiContext *, void *dc);
int mm_gdi_context_open_window(MMGdiContext *, void *window);
/* Open the lazy mirror context, realize its palette and restore any
 * staged monochrome background colour. */
int mm_gdi_context_open_memory(MMGdiContext *, void *reference_dc, void *palette, MMI32 depth);
int mm_gdi_context_open_metafile(MMGdiContext *, const MMPixelRect *bounds);
/* Consume a staged DC and bitmap once both are present. If bitmap
 * selection fails, close the staged resources before returning. */
int mm_gdi_context_take_offscreen(MMGdiContext *, MMGdiOffscreen *);

/* Finish recording and return an owned metafile. The port still owns its
 * cached drawing objects until context close. */
void *mm_gdi_context_finish_metafile(MMGdiContext *);
void mm_gdi_context_close(MMGdiContext *);

/* An attached DC supplies the live colour, including changes by native
 * drawing. Without a DC, the staged colour defaults to untagged white. */
MMU32 mm_gdi_context_background(const MMGdiContext *);
void mm_gdi_context_set_background(MMGdiContext *, MMU32 colour);

#ifdef __cplusplus
}
#endif
#endif
