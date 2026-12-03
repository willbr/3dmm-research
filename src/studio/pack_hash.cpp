/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "pack_hash.h"
#include "mm/sha256.h"
#include <array>
#include <fstream>
#include <stdexcept>

namespace StudioPacks
{
namespace
{
std::string Digest(const MMSha256 &hash)
{
    char text[MM_SHA256_TEXT_BYTES];
    mm_sha256_digest(&hash, text);
    return text;
}
} // namespace

std::string Hash(const void *bytes, std::size_t size)
{
    MMSha256 hash;
    mm_sha256_init(&hash);
    mm_sha256_update(&hash, bytes, size);
    return Digest(hash);
}

std::string HashFile(const std::filesystem::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        throw std::runtime_error("Cannot hash file: " + path.u8string());
    MMSha256 hash;
    mm_sha256_init(&hash);
    std::array<char, 65536> buffer;
    while (stream)
    {
        stream.read(buffer.data(), buffer.size());
        mm_sha256_update(&hash, buffer.data(), std::size_t(stream.gcount()));
    }
    if (!stream.eof())
        throw std::runtime_error("Cannot finish hashing file");
    return Digest(hash);
}
} // namespace StudioPacks
