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

#ifdef __cplusplus
}
#endif
#endif
