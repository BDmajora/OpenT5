#pragma once

#include <zlib/zlib.h>

#include <climits>
#include <cstdint>
#include <span>

struct ScrCompressedSource
{
    uint32_t textBytes = 0;
    std::span<const unsigned char> compressed;

    static ScrCompressedSource Read(std::span<const unsigned char> asset)
    {
        constexpr size_t headerBytes = 8;
        if (asset.size() < headerBytes)
            return {};
        const auto littleEndian = [](const unsigned char *bytes) {
            return uint32_t{bytes[0]} | (uint32_t{bytes[1]} << 8) |
                   (uint32_t{bytes[2]} << 16) | (uint32_t{bytes[3]} << 24);
        };
        const uint32_t textBytes = littleEndian(asset.data());
        const uint32_t compressedBytes = littleEndian(asset.data() + 4);
        if (textBytes >= INT_MAX || !compressedBytes || compressedBytes > asset.size() - headerBytes)
            return {};
        return {textBytes, asset.subspan(headerBytes, compressedBytes)};
    }

    bool Inflate(std::span<char> output) const
    {
        if (compressed.empty() || output.size() <= textBytes)
            return false;
        uLongf actual = static_cast<uLongf>(textBytes) + 1;
        if (uncompress(reinterpret_cast<unsigned char *>(output.data()), &actual,
                       compressed.data(), static_cast<uLong>(compressed.size())) != Z_OK || actual != textBytes)
            return false;
        output[textBytes] = '\0';
        return true;
    }
};
