/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/stock_iso_diagnostics.hpp"
#include "mm/stock_iso_diagnostics.h"
#include <cstdlib>
#include <memory>
#include <stdexcept>

namespace MM
{
[[noreturn]] void ThrowStockIsoError(const MMStockIsoSource &source, const char *output, MMStockIsoResult result,
                                    const MMStockIsoImportError &error)
{
    const std::unique_ptr<char, decltype(&std::free)> message(mm_stock_iso_error_message(&source, output, result, &error),
                                                           std::free);
    if (!message)
        throw std::bad_alloc();
    throw std::runtime_error(message.get());
}
} // namespace MM
