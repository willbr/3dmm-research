/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_iso_cache_test_support.h"
#include "mm/iso_diagnostics.hpp"
#include "mm/native_iso_diagnostics.h"
#include <cstdlib>
#include <exception>
#include <memory>

namespace StudioISO
{
namespace fs = std::filesystem;

std::map<std::string, std::vector<unsigned char>> ReadFiles(const fs::path &image, const std::string &directory,
                                                            const std::vector<std::string> &names)
{
    std::map<std::string, std::vector<unsigned char>> result;
    struct MemberBuffers
    {
        const std::vector<std::string> &names;
        decltype(result) &files;
        std::exception_ptr error;
    } host{names, result, {}};
    const MMIsoMemberRequests requests{directory.data(), directory.size(), names.size(), &host,
        [](void *context, std::size_t index, std::size_t *length) noexcept {
            const auto &name = static_cast<MemberBuffers *>(context)->names[index];
            *length = name.size();
            return name.data();
        },
        [](void *context, std::size_t index, std::size_t bytes) noexcept -> void * {
            auto &host = *static_cast<MemberBuffers *>(context);
            try
            {
                auto &data = host.files[host.names[index]];
                data.resize(bytes);
                return data.data();
            }
            catch (...) { host.error = std::current_exception(); return nullptr; }
        }};
    std::size_t failed;
    int sizeError;
    const auto status = mm_native_iso_read_members_utf8(image.u8string().c_str(), &requests, &failed, &sizeError);
    if (host.error)
        std::rethrow_exception(host.error);
    if (status != MM_ISO_OK)
        MM::ThrowIsoReadError(status, image, sizeError, status == MM_ISO_REQUEST_FILE ? names[failed].c_str() : nullptr);
    return result;
}

Cache Prepare(const char *image, const char *cacheDirectory, const std::vector<Supplement> &supplements,
              ProductNames names)
{
    std::vector<MMIsoCacheSupplement> inputs;
    inputs.reserve(supplements.size());
    for (const auto &supplement : supplements)
        inputs.push_back({supplement.name.data(), supplement.name.size(), supplement.data, supplement.bytes});
    const auto clock = mm_native_iso_cache_clock();
    const MMNativeIsoCacheRequest request{image, cacheDirectory, inputs.data(), inputs.size(), clock,
                                          names == ProductNames::Lowercase, clock == MM_FILE_CLOCK_GNU_NANOSECONDS};
    MMNativeIsoCachePrepareFailure failure;
    MMNativeIsoCachePrepared prepared{};
    const auto result = mm_native_iso_cache_prepare(&request, &prepared, &failure);
    const std::unique_ptr<char, decltype(&std::free)> product(prepared.product, std::free),
        source(prepared.source, std::free), failedSource(failure.source, std::free), failedPath(failure.output.path, std::free);
    if (result != MM_NATIVE_ISO_CACHE_PREPARED)
    {
        const std::unique_ptr<char, decltype(&std::free)> message(mm_native_iso_cache_error(&request, result, &failure),
                                                               std::free);
        if (!message)
            throw std::bad_alloc();
        throw std::runtime_error(message.get());
    }
    return {product.get(), source.get(), prepared.reused != 0};
}
} // namespace StudioISO
