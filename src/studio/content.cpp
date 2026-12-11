/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_content.h"
#include "mm/native_content.h"
#ifdef _WIN32
#include <winerror.h>
#else
#include <cerrno>
#endif
#include <utility>
namespace StudioContent
{
Root ConfiguredRoot()
{
    constexpr std::size_t capacity = MM_STOCK_CONTENT_ROOT_LIMIT + 1;
    Char path[capacity];
    std::size_t length;
    int error;
    const auto status = mm_native_configured_content_root(path, capacity, sizeof(Char), &length, &error);
    if (status == MM_STOCK_MISSING)
        return {};
    if (status == MM_STOCK_INVALID)
        return {Status::Invalid, {}, 0};
    if (status != MM_STOCK_READY)
        return {Status::Error, {}, static_cast<std::uint32_t>(error)};
    try
    {
        return {Status::Ready, Text(path, length), 0};
    }
    catch (...)
    {
#ifdef _WIN32
        return {Status::Error, {}, ERROR_NOT_ENOUGH_MEMORY};
#else
        return {Status::Error, {}, ENOMEM};
#endif
    }
}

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
