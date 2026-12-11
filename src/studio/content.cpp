/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_content.h"
#include "mm/stock_content.h"
#include <utility>
namespace StudioContent
{
Root ValidateRoot(Text path, bool windows)
{
    if (!mm_stock_content_root_valid(path.data(), path.size(), sizeof(Char), windows))
        return {Status::Invalid, {}, 0};
    return {Status::Ready, std::move(path), 0};
}
Products ParseProducts(const std::string &bytes)
{
    MMStockProductSnapshot *rows = nullptr;
    const auto status = mm_stock_product_snapshot_parse_tsv(bytes.data(), bytes.size(), sizeof(Char), &rows);
    if (status == MM_STOCK_TSV_OK)
        return {Status::Ready, ProductRows(rows), 0};
    return {status == MM_STOCK_TSV_INVALID ? Status::Invalid : Status::Error, {}, 0};
}
} // namespace StudioContent
