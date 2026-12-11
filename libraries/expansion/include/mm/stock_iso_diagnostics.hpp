/* Licensed under the MIT License. */
#ifndef MM_STOCK_ISO_DIAGNOSTICS_HPP
#define MM_STOCK_ISO_DIAGNOSTICS_HPP
#include "stock_iso.h"

namespace MM
{
[[noreturn]] void ThrowStockIsoError(const MMStockIsoSource &, const char *output, MMStockIsoResult,
                                    const MMStockIsoImportError &);
}
#endif
