/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_content.h"
#include "mm/native_content.h"
StudioContent::Products StudioContent::ReadProducts(const Char *)
{
    MMStockProductSnapshot *rows = nullptr;
    int error;
    const auto status = mm_native_read_installed_products(sizeof(Char), &rows, &error);
    if (status == MM_STOCK_READY)
        return {Status::Ready, ProductRows(rows), 0};
    if (status == MM_STOCK_INVALID)
        return {Status::Invalid, {}, 0};
    return {Status::Error, {}, static_cast<std::uint32_t>(error)};
}
