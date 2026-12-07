#include "mm/native_clipboard.h"

#define NOMINMAX
#include <windows.h>

typedef char MMClipboardByteFormat[(MM_NATIVE_CLIPBOARD_BYTE_FORMAT == CF_TEXT) ? 1 : -1];
typedef char MMClipboardWideFormat[(MM_NATIVE_CLIPBOARD_WIDE_FORMAT == CF_UNICODETEXT) ? 1 : -1];
typedef char MMClipboardMessageWord[(sizeof(WPARAM) == sizeof(size_t)) ? 1 : -1];
typedef char MMClipboardMessageLong[(sizeof(LPARAM) == sizeof(ptrdiff_t)) ? 1 : -1];

int mm_native_clipboard_call(void *window, MMClipboardOperation operation, MMClipboardRequest *request)
{
    HWND owner = (HWND)window;
    switch (operation)
    {
    case MM_CLIPBOARD_OPEN_READ:
        return GetClipboardOwner() != owner && OpenClipboard(owner);
    case MM_CLIPBOARD_NEXT_FORMAT:
        request->format = (MMI32)EnumClipboardFormats((UINT)request->format);
        return request->format != 0;
    case MM_CLIPBOARD_GET_DATA:
        request->handle = GetClipboardData((UINT)request->format);
        return request->handle != NULL;
    case MM_CLIPBOARD_LOCK_DATA:
        request->buffer = GlobalLock((HGLOBAL)request->handle);
        request->bytes = (MMI32)GlobalSize((HGLOBAL)request->handle);
        return 1;
    case MM_CLIPBOARD_UNLOCK_DATA:
        GlobalUnlock((HGLOBAL)request->handle);
        return 1;
    case MM_CLIPBOARD_CLOSE:
        CloseClipboard();
        return 1;
    case MM_CLIPBOARD_OPEN_WRITE:
        if (!OpenClipboard(owner))
            return 0;
        if (EmptyClipboard())
            return 1;
        CloseClipboard();
        return 0;
    case MM_CLIPBOARD_ALLOCATE_EXPORT:
        request->handle = GlobalAlloc(GMEM_DDESHARE | GMEM_MOVEABLE | GMEM_ZEROINIT, (SIZE_T)request->bytes);
        return request->handle != NULL;
    case MM_CLIPBOARD_PUBLISH_EXPORT:
        return SetClipboardData((UINT)request->format, (HANDLE)request->handle) != NULL;
    case MM_CLIPBOARD_FREE_EXPORT:
        return GlobalFree((HGLOBAL)request->handle) == NULL;
    default:
        return MM_NATIVE_CLIPBOARD_UNHANDLED;
    }
}

void mm_native_clipboard_viewer_register(MMNativeClipboardViewer *viewer, void *window)
{
    viewer->next = SetClipboardViewer((HWND)window);
}

void mm_native_clipboard_viewer_disconnect(MMNativeClipboardViewer *viewer, void *window)
{
    if (window)
        ChangeClipboardChain((HWND)window, (HWND)viewer->next);
    viewer->next = NULL;
}

void mm_native_clipboard_viewer_chain(MMNativeClipboardViewer *viewer, size_t removed, ptrdiff_t replacement)
{
    if ((HWND)removed == (HWND)viewer->next)
        viewer->next = (HWND)replacement;
    else if (viewer->next)
        SendMessage((HWND)viewer->next, WM_CHANGECBCHAIN, (WPARAM)removed, (LPARAM)replacement);
}

int mm_native_clipboard_viewer_draw(const MMNativeClipboardViewer *viewer, size_t word, ptrdiff_t value,
                                   void *(*app_window)(void))
{
    HWND window;
    if (viewer->next)
        SendMessage((HWND)viewer->next, WM_DRAWCLIPBOARD, (WPARAM)word, (LPARAM)value);
    window = (HWND)app_window();
    return window && GetClipboardOwner() != window;
}
