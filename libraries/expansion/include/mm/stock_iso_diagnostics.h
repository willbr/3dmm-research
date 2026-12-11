/* Licensed under the MIT License. */
#ifndef MM_STOCK_ISO_DIAGNOSTICS_H
#define MM_STOCK_ISO_DIAGNOSTICS_H
#include "stock_iso.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The caller frees a returned message with free(). Null indicates a memory failure. */
char *mm_stock_iso_error_message(const MMStockIsoSource *, const char *output, MMStockIsoResult,
                                 const MMStockIsoImportError *);
char *mm_nick_native_error_message(const MMNickNativeError *);

#ifdef __cplusplus
}
#endif
#endif
