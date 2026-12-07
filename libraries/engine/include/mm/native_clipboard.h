#ifndef MM_ENGINE_NATIVE_CLIPBOARD_H
#define MM_ENGINE_NATIVE_CLIPBOARD_H
#include "clipboard.h"

#ifdef __cplusplus
extern "C" {
#endif

enum
{
    MM_NATIVE_CLIPBOARD_BYTE_FORMAT = 1,
    MM_NATIVE_CLIPBOARD_WIDE_FORMAT = 13,
    MM_NATIVE_CLIPBOARD_UNHANDLED = -3
};

/* The Windows transport accepts a borrowed HWND and implements the native
 * operations in MMClipboardServices. Document operations stay with the caller. */
int mm_native_clipboard_call(void *window, MMClipboardOperation, MMClipboardRequest *);

typedef struct MMNativeClipboardViewer
{
    void *next;
} MMNativeClipboardViewer;

/* Registration and removal take the application's HWND. A null window on
 * disconnect only clears the stored successor. The draw handler forwards
 * synchronously, then reads the live application window and reports whether
 * the caller should invalidate its clipboard document. */
void mm_native_clipboard_viewer_register(MMNativeClipboardViewer *, void *window);
void mm_native_clipboard_viewer_disconnect(MMNativeClipboardViewer *, void *window);
void mm_native_clipboard_viewer_chain(MMNativeClipboardViewer *, size_t removed, ptrdiff_t replacement);
int mm_native_clipboard_viewer_draw(const MMNativeClipboardViewer *, size_t, ptrdiff_t,
                                   void *(*app_window)(void));

#ifdef __cplusplus
}
#endif
#endif
