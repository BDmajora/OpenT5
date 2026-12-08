// MS ADPCM encoder (src/sound/ms_adpcm.h) round trip through the engine's decoder: the load-time transcode of imported
// xWMA clips (t4_convert_sound.cpp) relies on it producing the native 262-byte / 512-frame blocks the driver plays.
#include "../../src/sound/ms_adpcm.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

static int failures;

static void Expect(bool ok, const char *what)
{
    if (!ok)
    {
        fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

// Encodes `frames` (interleaved) block by block, decodes, returns the SNR in dB (inf for an exact match).
static double RoundTrip(const std::vector<int16_t> &input, unsigned int channels, std::vector<int16_t> *outDecoded = nullptr)
{
    using namespace sound;
    const size_t frames = input.size() / channels;
    const size_t blockBytes = size_t(kMsAdpcmBlockBytesPerChannel) * channels;
    const size_t blocks = (frames + kMsAdpcmFramesPerBlock - 1) / kMsAdpcmFramesPerBlock;
    std::vector<uint8_t> encoded(blocks * blockBytes);
    std::vector<int16_t> decoded(blocks * kMsAdpcmFramesPerBlock * channels);
    for (size_t b = 0; b < blocks; ++b)
    {
        const size_t first = b * kMsAdpcmFramesPerBlock;
        const size_t count = std::min<size_t>(kMsAdpcmFramesPerBlock, frames - first);
        Expect(EncodeMsAdpcmBlock({input.data() + first * channels, count * channels}, channels,
                                  {encoded.data() + b * blockBytes, blockBytes}), "encode");
        int16_t *out = decoded.data() + first * channels;
        Expect(DecodeMsAdpcmBlock({encoded.data() + b * blockBytes, blockBytes}, channels, kMsAdpcmFramesPerBlock,
                                  kMsAdpcmStandardCoefficients, [out](size_t i, int16_t s) { out[i] = s; }), "decode");
    }
    double signal = 0, noise = 0;
    for (size_t i = 0; i < input.size(); ++i)
    {
        signal += double(input[i]) * input[i];
        noise += double(input[i] - decoded[i]) * (input[i] - decoded[i]);
    }
    if (outDecoded)
        *outDecoded = decoded;
    return noise == 0 ? INFINITY : 10.0 * std::log10(signal / noise);
}

int main()
{
    // A tone, mono, several blocks with a partial last block.
    std::vector<int16_t> tone(48000 + 123);
    for (size_t i = 0; i < tone.size(); ++i)
        tone[i] = int16_t(12000 * std::sin(i * 2 * M_PI * 440.0 / 48000.0));
    const double toneSnr = RoundTrip(tone, 1);
    printf("tone mono SNR %.1f dB\n", toneSnr);
    Expect(toneSnr > 30.0, "440 Hz tone keeps > 30 dB SNR");

    // Stereo: different signal per channel (channel order must survive).
    std::vector<int16_t> stereo(2 * 10000);
    for (size_t i = 0; i < 10000; ++i)
    {
        stereo[2 * i] = int16_t(8000 * std::sin(i * 2 * M_PI * 220.0 / 44100.0));
        stereo[2 * i + 1] = int16_t(-8000 * std::sin(i * 2 * M_PI * 1000.0 / 44100.0));
    }
    std::vector<int16_t> decoded;
    const double stereoSnr = RoundTrip(stereo, 2, &decoded);
    printf("stereo SNR %.1f dB\n", stereoSnr);
    Expect(stereoSnr > 25.0, "stereo keeps > 25 dB SNR");
    double crossLeft = 0;
    for (size_t i = 0; i < 10000; ++i)
        crossLeft += double(decoded[2 * i]) * stereo[2 * i];
    Expect(crossLeft > 0, "left channel stays left");

    // White noise at full scale: the worst case for ADPCM, must not blow up or clip to garbage.
    std::mt19937 rng(7);
    std::uniform_int_distribution<int> dist(-32768, 32767);
    std::vector<int16_t> noise(4096);
    for (auto &s : noise)
        s = int16_t(dist(rng));
    const double noiseSnr = RoundTrip(noise, 1);
    printf("noise SNR %.1f dB\n", noiseSnr);
    Expect(noiseSnr > 5.0, "full-scale noise keeps > 5 dB SNR");

    // Silence is exact; a single frame (shorter than a block) round trips its sample.
    Expect(std::isinf(RoundTrip(std::vector<int16_t>(1500, 0), 1)), "silence is exact");
    std::vector<int16_t> one{1234};
    std::vector<int16_t> oneOut;
    RoundTrip(one, 1, &oneOut);
    Expect(oneOut[0] == 1234, "first sample of a 1-frame clip is stored exactly");

    // Bad arguments.
    std::vector<uint8_t> block(262);
    Expect(!sound::EncodeMsAdpcmBlock(tone, 3, block), "3 channels rejected");
    Expect(!sound::EncodeMsAdpcmBlock(tone, 2, block), "wrong block size rejected");
    Expect(!sound::EncodeMsAdpcmBlock({}, 1, block), "empty input rejected");

    if (failures)
        return 1;
    printf("ms_adpcm_test: PASS\n");
    return 0;
}
