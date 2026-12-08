#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace sound
{
struct MsAdpcmCoefficient
{
    int16_t first;
    int16_t second;
};

template <class WriteSample>
bool DecodeMsAdpcmBlock(std::span<const uint8_t> block, unsigned int channels, unsigned int frames,
                        std::span<const MsAdpcmCoefficient> coefficients, WriteSample write)
{
    if ((channels != 1 && channels != 2) || frames < 2 || block.size() < 7 * channels
        || (size_t(frames) - 2) * channels > (block.size() - 7 * channels) * 2)
        return false;

    constexpr int adaptation[] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
    struct ChannelState
    {
        MsAdpcmCoefficient coefficient;
        int64_t delta;
        int previous;
        int older;
    };
    ChannelState state[2]{};
    const auto read = [&block](size_t offset) {
        return int(block[offset]) | (int(block[offset + 1]) << 8);
    };
    for (unsigned int ch = 0; ch < channels; ++ch)
    {
        const unsigned int predictor = block[ch];
        if (predictor >= coefficients.size())
            return false;
        auto &s = state[ch];
        s.coefficient = coefficients[predictor];
        s.delta = std::max(16, read(channels + 2 * ch));
        s.previous = static_cast<int16_t>(read(3 * channels + 2 * ch));
        s.older = static_cast<int16_t>(read(5 * channels + 2 * ch));
        write(ch, static_cast<int16_t>(s.older));
        write(channels + ch, static_cast<int16_t>(s.previous));
    }
    const auto *encoded = block.data() + 7 * channels;
    const size_t count = size_t(frames) * channels;
    for (size_t index = 2 * channels; index < count; ++index)
    {
        const size_t nibbleIndex = index - 2 * channels;
        const int byte = encoded[nibbleIndex / 2];
        const int raw = nibbleIndex % 2 == 0 ? byte >> 4 : byte & 15;
        const int nibble = (raw ^ 8) - 8;
        auto &s = state[index % channels];
        const int64_t estimate = (int64_t(s.previous) * s.coefficient.first + int64_t(s.older) * s.coefficient.second) >> 8;
        const auto sample = static_cast<int16_t>(std::clamp<int64_t>(estimate + nibble * s.delta, -32768, 32767));
        write(index, sample);
        s.older = s.previous;
        s.previous = sample;
        s.delta = std::clamp<int64_t>((adaptation[raw] * s.delta) >> 8, 16, INT32_MAX);
    }
    return true;
}

// The engine's native MS ADPCM layout (snd_driver_xaudio2.cpp iSND_CreateVoice): 262 bytes per channel and block,
// 512 frames per block, the 7 standard coefficient pairs.
constexpr unsigned int kMsAdpcmBlockBytesPerChannel = 262;
constexpr unsigned int kMsAdpcmFramesPerBlock = 512;
inline constexpr MsAdpcmCoefficient kMsAdpcmStandardCoefficients[7] = {
    {256, 0}, {512, -256}, {0, 0}, {192, 64}, {240, 0}, {460, -208}, {392, -232}};

// Encodes one block of interleaved 16-bit frames (fewer than 512 frames are padded with the last sample) into
// `block` (262 * channels bytes). Each channel uses the coefficient pair and initial step that give the smallest
// squared error. Returns false for a bad channel count or a block of the wrong size.
inline bool EncodeMsAdpcmBlock(std::span<const int16_t> frames, unsigned int channels, std::span<uint8_t> block)
{
    if ((channels != 1 && channels != 2) || block.size() != size_t(kMsAdpcmBlockBytesPerChannel) * channels
        || frames.empty() || frames.size() % channels)
        return false;
    constexpr int adaptation[] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
    constexpr unsigned int count = kMsAdpcmFramesPerBlock;
    const size_t available = frames.size() / channels;
    const auto sampleAt = [&](unsigned int frame, unsigned int ch) {
        return frames[std::min<size_t>(frame, available - 1) * channels + ch];
    };
    struct Choice
    {
        unsigned int predictor = 0;
        int delta = 16;
        uint8_t nibbles[count] = {};
        double error = -1.0;
    };
    std::fill(block.begin(), block.end(), uint8_t(0));
    for (unsigned int ch = 0; ch < channels; ++ch)
    {
        Choice best;
        // Initial step guesses: from the first differences of the block, and a few fixed values.
        int firstDelta = 0;
        for (unsigned int i = 2; i < 6; ++i)
            firstDelta += std::abs(int(sampleAt(i, ch)) - int(sampleAt(i - 1, ch)));
        const int deltas[] = {std::max(16, firstDelta / 4), 16, 64, 256, 1024};
        for (unsigned int predictor = 0; predictor < 7; ++predictor)
            for (const int initialDelta : deltas)
            {
                Choice trial;
                trial.predictor = predictor;
                trial.delta = initialDelta;
                trial.error = 0.0;
                const auto coefficient = kMsAdpcmStandardCoefficients[predictor];
                int older = sampleAt(0, ch), previous = sampleAt(1, ch);
                int64_t delta = initialDelta;
                for (unsigned int i = 2; i < count; ++i)
                {
                    const int target = sampleAt(i, ch);
                    const int64_t estimate = (int64_t(previous) * coefficient.first + int64_t(older) * coefficient.second) >> 8;
                    const int64_t difference = target - estimate;
                    int64_t q = difference >= 0 ? (difference + delta / 2) / delta : -((-difference + delta / 2) / delta);
                    q = std::clamp<int64_t>(q, -8, 7);
                    const int raw = int(q) & 15;
                    const int sample = int(std::clamp<int64_t>(estimate + q * delta, -32768, 32767));
                    trial.error += double(sample - target) * double(sample - target);
                    trial.nibbles[i] = uint8_t(raw);
                    older = previous;
                    previous = sample;
                    delta = std::clamp<int64_t>((adaptation[raw] * delta) >> 8, 16, INT32_MAX);
                    if (best.error >= 0.0 && trial.error >= best.error)
                        break;
                }
                if (best.error < 0.0 || trial.error < best.error)
                    best = trial;
            }
        const auto write16 = [&block](size_t offset, int value) {
            block[offset] = uint8_t(value & 0xFF);
            block[offset + 1] = uint8_t((value >> 8) & 0xFF);
        };
        block[ch] = uint8_t(best.predictor);
        write16(channels + 2 * ch, best.delta);
        write16(3 * channels + 2 * ch, sampleAt(1, ch)); // previous (iSamp1)
        write16(5 * channels + 2 * ch, sampleAt(0, ch)); // older (iSamp2), the first sample played
        uint8_t *encoded = block.data() + 7 * channels;
        for (unsigned int i = 2; i < count; ++i)
        {
            const size_t nibbleIndex = size_t(i - 2) * channels + ch;
            if (nibbleIndex % 2 == 0)
                encoded[nibbleIndex / 2] |= uint8_t(best.nibbles[i] << 4);
            else
                encoded[nibbleIndex / 2] |= best.nibbles[i];
        }
    }
    return true;
}
}

