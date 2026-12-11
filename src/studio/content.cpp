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
    Products result;
    const auto status = mm_stock_parse_products_tsv(bytes.data(), bytes.size(),
        [](void *context, const MMStockProduct *row) noexcept -> int {
            const auto field = [](const void *span, std::size_t length) {
                const auto *data = static_cast<const unsigned char *>(span);
                Text value;
                value.reserve(length);
                for (std::size_t i = 0; i < length; ++i)
                    value += Char(data[i]);
                return value;
            };
            try
            {
                auto &products = *static_cast<Products *>(context);
                products.entries.push_back({field(row->id, row->id_length), field(row->title, row->title_length)});
                return 1;
            }
            catch (...)
            {
                return 0;
            }
        }, &result);
    if (status == MM_STOCK_TSV_OK)
        return result;
    return {status == MM_STOCK_TSV_INVALID ? Status::Invalid : Status::Error, {}, 0};
}
} // namespace StudioContent
