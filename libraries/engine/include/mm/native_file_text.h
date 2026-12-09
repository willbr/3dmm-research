#ifndef MM_ENGINE_NATIVE_FILE_TEXT_H
#define MM_ENGINE_NATIVE_FILE_TEXT_H

#include "file_text.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bind file-text detection and conversion to the selected legacy native
 * encoding. Windows uses its native code pages. Portable hosts use the
 * shared C tables. The returned converter owns no resources. */
MMFileTextConverter mm_native_file_text_converter(int current_encoding);

#ifdef __cplusplus
}
#endif
#endif
