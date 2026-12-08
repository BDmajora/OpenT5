#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace media
{
struct XwmaFormat
{
    uint32_t sampleRate = 0, averageBytesPerSecond = 0;
    uint16_t channels = 0, blockAlign = 0;
    std::vector<uint8_t> extra;
    bool operator==(const XwmaFormat &) const = default;
};

struct XwmaResult
{
    // The worker publishes immutable, interleaved 16-bit little-endian samples before setting ready.
    std::atomic<bool> ready{false};
    std::shared_ptr<const std::vector<uint8_t>> samples;
};

// A pending decode may be abandoned by releasing its result.
std::shared_ptr<const XwmaResult> QueueXwma(const XwmaFormat &format, std::span<const uint8_t> packets,
                                             std::span<const uint32_t> decodedPacketEnds);

// Decodes now, on the calling thread (safe to call from several threads at once): interleaved 16-bit samples, or
// null when the clip is malformed or the decoder fails. The load-time conversion of imported xWMA clips uses it.
std::shared_ptr<const std::vector<uint8_t>> DecodeXwmaNow(const XwmaFormat &format, std::span<const uint8_t> packets,
                                                          std::span<const uint32_t> decodedPacketEnds);
}
