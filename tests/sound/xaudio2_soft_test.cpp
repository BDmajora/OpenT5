// Tests for the software XAudio2 engine (src/sound/xaudio2_soft.cpp) against XAudio2's contract. The engine is pulled in
// manual-clock mode, so no audio device is involved. Synthetic fixtures only (generated tones and hand-built buffers).
#include "sound/xaudio2_soft.h"

#include <atomic>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <thread>
#include <vector>

extern const IID IID_IXAPO, IID_IXAPOParameters;

static int g_checks = 0;
#define CHECK(cond)                                                                      \
    do                                                                                   \
    {                                                                                    \
        ++g_checks;                                                                      \
        if (!(cond))                                                                     \
        {                                                                                \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            std::exit(1);                                                                \
        }                                                                                \
    } while (0)
#define CHECK_NEAR(a, b, tol) CHECK(std::fabs((double)(a) - (double)(b)) <= (tol))

static const float kPi = 3.14159265358979f;
constexpr UINT32 kRate = 48000;

struct Engine
{
    IXAudio2 *xa = nullptr;
    IXAudio2MasteringVoice *master = nullptr;
    explicit Engine(UINT32 channels = 2, UINT32 rate = kRate)
    {
        CHECK(XAudio2Create(&xa) == S_OK);
        XAudio2Soft_UseManualClock(xa);
        CHECK(xa->CreateMasteringVoice(&master, channels, rate) == S_OK);
    }
    ~Engine()
    {
        if (master)
            master->DestroyVoice();
        xa->Release();
    }
    std::vector<float> Render(size_t frames, UINT32 channels = 2)
    {
        std::vector<float> out(frames * channels);
        CHECK(XAudio2Soft_Render(xa, out.data(), frames) == frames);
        return out;
    }
};

static WAVEFORMATEX Pcm16(UINT32 channels, UINT32 rate)
{
    WAVEFORMATEX f = {};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = (WORD)channels;
    f.nSamplesPerSec = rate;
    f.wBitsPerSample = 16;
    f.nBlockAlign = (WORD)(channels * 2);
    f.nAvgBytesPerSec = rate * f.nBlockAlign;
    return f;
}

static std::vector<int16_t> Tone16(double hz, UINT32 rate, size_t frames, double amplitude, UINT32 channels = 1)
{
    std::vector<int16_t> data(frames * channels);
    for (size_t i = 0; i < frames; ++i)
        for (UINT32 c = 0; c < channels; ++c)
            data[i * channels + c] = (int16_t)std::lround(amplitude * 32767.0 * std::sin(2.0 * kPi * hz * (double)i / rate));
    return data;
}

static XAUDIO2_BUFFER BufferOf(const void *data, size_t bytes)
{
    XAUDIO2_BUFFER b = {};
    b.pAudioData = static_cast<const BYTE *>(data);
    b.AudioBytes = (UINT32)bytes;
    return b;
}

// peak amplitude and rising zero crossings of channel `c` over the whole block
static float Peak(const std::vector<float> &x, UINT32 channels, UINT32 c)
{
    float peak = 0;
    for (size_t i = c; i < x.size(); i += channels)
        peak = std::max(peak, std::fabs(x[i]));
    return peak;
}
static int RisingCrossings(const std::vector<float> &x, UINT32 channels, UINT32 c)
{
    int n = 0;
    for (size_t i = c + channels; i < x.size(); i += channels)
        n += x[i - channels] < 0 && x[i] >= 0;
    return n;
}

struct Recorder : IXAudio2VoiceCallback
{
    int bufferStart = 0, bufferEnd = 0, loopEnd = 0, streamEnd = 0, passes = 0;
    void *lastContext = nullptr;
    void OnVoiceProcessingPassStart(UINT32) override { ++passes; }
    void OnStreamEnd() override { ++streamEnd; }
    void OnBufferStart(void *c) override { ++bufferStart; lastContext = c; }
    void OnBufferEnd(void *c) override { ++bufferEnd; lastContext = c; }
    void OnLoopEnd(void *) override { ++loopEnd; }
};

// ---- sources and the master bus -----------------------------------------------------------------------------------
static void TestToneAndVolume()
{
    Engine e;
    const auto tone = Tone16(1000, kRate, 4800, 0.5);
    const WAVEFORMATEX fmt = Pcm16(1, kRate);
    IXAudio2SourceVoice *v = nullptr;
    CHECK(e.xa->CreateSourceVoice(&v, &fmt) == S_OK);
    XAUDIO2_BUFFER b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    CHECK(e.Render(480)[0] == 0.0f); // not started: silence, position untouched
    CHECK(v->Start() == S_OK);
    const auto out = e.Render(4800);
    // the default mono-to-stereo send puts the signal on both channels at full level
    CHECK_NEAR(Peak(out, 2, 0), 0.5, 0.01);
    CHECK_NEAR(Peak(out, 2, 1), 0.5, 0.01);
    CHECK(RisingCrossings(out, 2, 0) == 100 - 1 || RisingCrossings(out, 2, 0) == 100); // 1 kHz for 0.1 s
    for (size_t i = 0; i < out.size(); i += 2)
        CHECK(out[i] == out[i + 1]);
    XAUDIO2_VOICE_STATE state;
    v->GetState(&state);
    CHECK(state.BuffersQueued == 0 && state.SamplesPlayed == 0); // the queue drained

    // volume scales the signal; a clipped master output stays within [-1, 1]
    CHECK(v->SetVolume(0.5f) == S_OK);
    b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    CHECK_NEAR(Peak(e.Render(4800), 2, 0), 0.25, 0.01);
    CHECK(v->SetVolume(8.0f) == S_OK);
    b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    CHECK(Peak(e.Render(4800), 2, 0) == 1.0f);
    float volume = 0;
    v->GetVolume(&volume);
    CHECK(volume == 8.0f);
    v->DestroyVoice();
}

static void TestOutputMatrixAndChannelVolumes()
{
    Engine e;
    const auto stereo = Tone16(500, kRate, 4800, 0.4, 2);
    std::vector<int16_t> data = stereo;
    for (size_t i = 1; i < data.size(); i += 2)
        data[i] = 0; // right channel silent: only the left carries the tone
    const WAVEFORMATEX fmt = Pcm16(2, kRate);
    IXAudio2SourceVoice *v = nullptr;
    CHECK(e.xa->CreateSourceVoice(&v, &fmt) == S_OK);
    // route source left -> master right (level 1), source right -> master left (level 0)
    const float matrix[4] = {0, 0, /* dst L from src L,R */ 1, 0 /* dst R from src L,R */};
    CHECK(v->SetOutputMatrix(e.master, 2, 2, matrix) == S_OK);
    XAUDIO2_BUFFER b = BufferOf(data.data(), data.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
    const auto out = e.Render(4800);
    CHECK(Peak(out, 2, 0) == 0.0f);
    CHECK_NEAR(Peak(out, 2, 1), 0.4, 0.01);
    CHECK(v->SetOutputMatrix(e.master, 3, 2, matrix) != S_OK); // wrong source channel count

    const float volumes[2] = {0.25f, 1.0f}; // per source channel, before the matrix: the tone is on channel 0
    CHECK(v->SetChannelVolumes(2, volumes) == S_OK);
    b = BufferOf(data.data(), data.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    CHECK_NEAR(Peak(e.Render(4800), 2, 1), 0.4 * 0.25, 0.01); // channel volumes apply to the source channels, ahead of the output matrix
    v->DestroyVoice();
}

static void TestResamplingAndPitch()
{
    Engine e;
    // 2.4 kHz of source frames at 24 kHz is 0.1 s: it must last 4800 output frames, at the same pitch
    const auto tone = Tone16(1000, 24000, 2400, 0.5);
    const WAVEFORMATEX fmt = Pcm16(1, 24000);
    IXAudio2SourceVoice *v = nullptr;
    Recorder rec;
    CHECK(e.xa->CreateSourceVoice(&v, &fmt, 0, std::numeric_limits<float>::quiet_NaN(), &rec) != S_OK);
    CHECK(e.xa->CreateSourceVoice(&v, &fmt, 0, 2.0f, &rec) == S_OK);
    XAUDIO2_BUFFER b = BufferOf(tone.data(), tone.size() * 2);
    b.pContext = (void *)0x1234;
    CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
    const auto out = e.Render(9600); // twice the duration: the second half must be silent
    std::vector<float> first(out.begin(), out.begin() + 4800 * 2 - 40), second(out.begin() + 4900 * 2, out.end());
    CHECK_NEAR(Peak(first, 2, 0), 0.5, 0.02);
    CHECK(Peak(second, 2, 0) == 0.0f);
    const int crossings = RisingCrossings(first, 2, 0);
    CHECK(crossings >= 97 && crossings <= 100); // 1 kHz over ~0.1 s
    CHECK(rec.bufferStart == 1 && rec.bufferEnd == 1 && rec.lastContext == (void *)0x1234 && rec.passes > 0);

    // a frequency ratio of 2 doubles the pitch and halves the duration
    CHECK(v->SetFrequencyRatio(2.0f) == S_OK);
    b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    const auto fast = e.Render(2400);
    const int fastCrossings = RisingCrossings(fast, 2, 0);
    CHECK(fastCrossings >= 94 && fastCrossings <= 100); // 2 kHz over 0.05 s
    CHECK(v->SetFrequencyRatio(3.0f) != S_OK);         // above the voice's maximum
    CHECK(v->SetFrequencyRatio(std::numeric_limits<float>::quiet_NaN()) != S_OK);
    float ratio = 0;
    v->GetFrequencyRatio(&ratio);
    CHECK(ratio == 2.0f);
    v->DestroyVoice();
}

static void TestLoopsRegionsAndCallbacks()
{
    Engine e;
    std::vector<int16_t> ramp(480);
    for (size_t i = 0; i < ramp.size(); ++i)
        ramp[i] = (int16_t)(i * 50); // distinct value per frame so positions can be read back
    const WAVEFORMATEX fmt = Pcm16(1, kRate);
    Recorder rec;
    IXAudio2SourceVoice *v = nullptr;
    CHECK(e.xa->CreateSourceVoice(&v, &fmt, 0, 2.0f, &rec) == S_OK);

    // play range: frames 100..200 only
    XAUDIO2_BUFFER b = BufferOf(ramp.data(), ramp.size() * 2);
    b.PlayBegin = 100;
    b.PlayLength = 100;
    CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
    auto out = e.Render(480);
    CHECK_NEAR(out[0], 100 * 50 / 32768.0, 1e-4);
    CHECK_NEAR(out[2 * 99], 199 * 50 / 32768.0, 1e-4);
    CHECK(out[2 * 100] == 0.0f); // the region ended
    CHECK(rec.bufferEnd == 1);

    // two extra loops over frames 0..100 of a 200-frame play range: 100 + 2 * 100 + 100 = 400 frames, three loop passes
    rec = Recorder();
    b = BufferOf(ramp.data(), ramp.size() * 2);
    b.PlayLength = 200;
    b.LoopBegin = 0;
    b.LoopLength = 100;
    b.LoopCount = 2;
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    out = e.Render(480);
    CHECK(rec.loopEnd == 2 && rec.bufferEnd == 1);
    CHECK_NEAR(out[2 * 100], 0.0, 1e-4);                 // second pass starts again at frame 0
    CHECK_NEAR(out[2 * 299 + 0], 99 * 50 / 32768.0, 2e-4); // last frame of the final loop pass
    CHECK_NEAR(out[2 * 300], 100 * 50 / 32768.0, 2e-4);  // after the loops the tail of the play range follows
    CHECK(out[2 * 400] == 0.0f);

    // END_OF_STREAM raises OnStreamEnd; infinite loops go on until ExitLoop
    rec = Recorder();
    b = BufferOf(ramp.data(), ramp.size() * 2);
    b.Flags = XAUDIO2_END_OF_STREAM;
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    e.Render(960);
    CHECK(rec.streamEnd == 1 && rec.bufferEnd == 1);
    b = BufferOf(ramp.data(), ramp.size() * 2);
    b.LoopCount = XAUDIO2_LOOP_INFINITE;
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    e.Render(4800);
    XAUDIO2_VOICE_STATE state;
    v->GetState(&state);
    CHECK(state.BuffersQueued == 1 && state.SamplesPlayed >= 4800);
    CHECK(v->ExitLoop() == S_OK);
    e.Render(960);
    v->GetState(&state);
    CHECK(state.BuffersQueued == 0);

    // Stop keeps the queue and the position; Flush removes everything when stopped and reports each buffer end
    rec = Recorder();
    for (int i = 0; i < 3; ++i)
    {
        b = BufferOf(ramp.data(), ramp.size() * 2);
        b.pContext = (void *)(intptr_t)(i + 1);
        CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    }
    CHECK(v->Stop() == S_OK);
    CHECK(e.Render(480)[0] == 0.0f);
    v->GetState(&state);
    CHECK(state.BuffersQueued == 3);
    CHECK(v->FlushSourceBuffers() == S_OK && rec.bufferEnd == 3);
    v->GetState(&state);
    CHECK(state.BuffersQueued == 0);
    CHECK(v->SubmitSourceBuffer(nullptr) != S_OK); // invalid arguments are rejected
    v->DestroyVoice();
}

// ---- formats ------------------------------------------------------------------------------------------------------
// A Microsoft ADPCM encoder (the standard algorithm) so the engine's decoder is checked against independent code.
static const ADPCMCOEFSET kCoef[7] = {{256, 0}, {512, -256}, {0, 0}, {192, 64}, {240, 0}, {460, -208}, {392, -232}};
static const int kAdapt[16] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};

static std::vector<BYTE> EncodeAdpcm(const std::vector<int16_t> &pcm, UINT32 channels, UINT32 samplesPerBlock, UINT32 blockAlign,
                                     std::vector<int16_t> &reconstructed)
{
    const size_t frames = pcm.size() / channels;
    const size_t blocks = frames / samplesPerBlock;
    std::vector<BYTE> out(blocks * blockAlign, 0);
    reconstructed.assign(blocks * samplesPerBlock * channels, 0);
    for (size_t blk = 0; blk < blocks; ++blk)
    {
        BYTE *p = out.data() + blk * blockAlign;
        const int16_t *src = pcm.data() + blk * samplesPerBlock * channels;
        int16_t *rec = reconstructed.data() + blk * samplesPerBlock * channels;
        int predictor[2] = {0, 0}, delta[2], s1[2], s2[2];
        for (UINT32 c = 0; c < channels; ++c)
        {
            p[c] = (BYTE)predictor[c];
            delta[c] = 16;
            s2[c] = src[c];
            s1[c] = src[channels + c];
            rec[c] = (int16_t)s2[c];
            rec[channels + c] = (int16_t)s1[c];
        }
        BYTE *h = p + channels;
        auto put16 = [&h](int v) { h[0] = (BYTE)(v & 0xFF); h[1] = (BYTE)((v >> 8) & 0xFF); h += 2; };
        for (UINT32 c = 0; c < channels; ++c) put16(delta[c]);
        for (UINT32 c = 0; c < channels; ++c) put16(s1[c]);
        for (UINT32 c = 0; c < channels; ++c) put16(s2[c]);
        int nibbleIndex = 0;
        for (UINT32 f = 2; f < samplesPerBlock; ++f)
            for (UINT32 c = 0; c < channels; ++c)
            {
                const int predicted = (s1[c] * kCoef[predictor[c]].iCoef1 + s2[c] * kCoef[predictor[c]].iCoef2) >> 8;
                int nib = (int)std::lround((double)(src[f * channels + c] - predicted) / delta[c]);
                nib = std::max(-8, std::min(7, nib));
                int sample = std::max(-32768, std::min(32767, predicted + nib * delta[c]));
                rec[f * channels + c] = (int16_t)sample;
                const int nibbleBits = nib & 0xF;
                if (nibbleIndex & 1)
                    *h++ |= (BYTE)nibbleBits;
                else
                    *h = (BYTE)(nibbleBits << 4);
                ++nibbleIndex;
                s2[c] = s1[c];
                s1[c] = sample;
                delta[c] = std::max(16, (kAdapt[nibbleBits] * delta[c]) >> 8);
            }
    }
    return out;
}

static void TestFormats()
{
    Engine e;
    // 8-bit, 24-bit, 32-bit PCM and float all decode to the same value
    {
        const BYTE u8[4] = {128 + 64, 128 + 64, 128 + 64, 128 + 64};
        const BYTE s24[12] = {0, 0, 0x40, 0, 0, 0x40, 0, 0, 0x40, 0, 0, 0x40}; // 0x400000 / 2^23 = 0.5
        const int32_t s32[4] = {0x40000000, 0x40000000, 0x40000000, 0x40000000};
        const float f32[4] = {0.5f, 0.5f, 0.5f, 0.5f};
        struct Case { UINT32 tag, bits; const void *data; size_t bytes; } cases[] = {
            {WAVE_FORMAT_PCM, 8, u8, sizeof(u8)}, {WAVE_FORMAT_PCM, 24, s24, sizeof(s24)},
            {WAVE_FORMAT_PCM, 32, s32, sizeof(s32)}, {WAVE_FORMAT_IEEE_FLOAT, 32, f32, sizeof(f32)}};
        for (const Case &c : cases)
        {
            WAVEFORMATEX f = Pcm16(1, kRate);
            f.wFormatTag = (WORD)c.tag;
            f.wBitsPerSample = (WORD)c.bits;
            f.nBlockAlign = (WORD)(c.bits / 8);
            IXAudio2SourceVoice *v = nullptr;
            CHECK(e.xa->CreateSourceVoice(&v, &f) == S_OK);
            XAUDIO2_BUFFER b = BufferOf(c.data, c.bytes);
            CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
            CHECK_NEAR(e.Render(480)[0], 0.5, 0.01);
            v->DestroyVoice();
        }
    }

    {
        WAVEFORMATEX format = Pcm16(1, kRate);
        format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        format.wBitsPerSample = 32;
        format.nBlockAlign = sizeof(float);
        format.nAvgBytesPerSec = kRate * sizeof(float);
        const float data[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                              -std::numeric_limits<float>::infinity(), 0.25f};
        IXAudio2SourceVoice *voice = nullptr;
        CHECK(e.xa->CreateSourceVoice(&voice, &format) == S_OK);
        const XAUDIO2_BUFFER buffer = BufferOf(data, sizeof(data));
        CHECK(voice->SubmitSourceBuffer(&buffer) == S_OK && voice->Start() == S_OK);
        const auto output = e.Render(480);
        CHECK(output[0] == 0.0f && output[2] == 0.0f && output[4] == 0.0f && output[6] == 0.25f);
        voice->DestroyVoice();
    }

    // MS ADPCM, mono and stereo: decoded audio matches the encoder's own reconstruction sample for sample
    for (UINT32 channels : {1u, 2u})
    {
        // Exercise the larger blocks found in imported World at War WAVs as well as the native 512-frame blocks.
        const UINT32 blockAlign = (channels == 2 ? 1024 : 262) * channels;
        const UINT32 samplesPerBlock = 2 * (blockAlign - 7 * channels) / channels + 2;
        const size_t frames = (size_t)samplesPerBlock * 4;
        std::vector<int16_t> pcm(frames * channels);
        for (size_t i = 0; i < frames; ++i)
            for (UINT32 c = 0; c < channels; ++c)
                pcm[i * channels + c] = (int16_t)std::lround(12000 * std::sin(2 * kPi * (300.0 + 100 * c) * i / 22050.0));
        std::vector<int16_t> reconstructed;
        const std::vector<BYTE> encoded = EncodeAdpcm(pcm, channels, samplesPerBlock, blockAlign, reconstructed);

        ADPCMWAVEFORMAT fmt = {};
        fmt.wfx.wFormatTag = WAVE_FORMAT_ADPCM;
        fmt.wfx.nChannels = (WORD)channels;
        fmt.wfx.nSamplesPerSec = 22050;
        fmt.wfx.nBlockAlign = (WORD)blockAlign;
        fmt.wfx.wBitsPerSample = 4;
        fmt.wfx.cbSize = 32;
        fmt.wSamplesPerBlock = (WORD)samplesPerBlock;
        fmt.wNumCoef = 7;
        // aCoef is declared with one element but carries seven (as in the SDK header): build a buffer that holds all of them
        std::vector<BYTE> storage(sizeof(ADPCMWAVEFORMAT) + 7 * sizeof(ADPCMCOEFSET));
        auto *wf = reinterpret_cast<ADPCMWAVEFORMAT *>(storage.data());
        *wf = fmt;
        for (int i = 0; i < 7; ++i)
            (&wf->aCoef[0])[i] = kCoef[i];
        IXAudio2SourceVoice *v = nullptr;
        // render at the source rate so the output is the decoded audio itself
        Engine same(2, 22050);
        CHECK(same.xa->CreateSourceVoice(&v, &wf->wfx) == S_OK);
        XAUDIO2_BUFFER b = BufferOf(encoded.data(), encoded.size());
        CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
        // the engine lives at 22050 Hz here: a 441-frame quantum
        const auto out = same.Render(frames - 2);
        double maxError = 0;
        for (size_t i = 0; i < frames - 2; ++i)
            for (UINT32 c = 0; c < channels; ++c)
            {
                const float got = channels == 1 ? out[i * 2] : out[i * 2 + c];
                maxError = std::max(maxError, (double)std::fabs(got - reconstructed[i * channels + c] / 32768.0f));
            }
        CHECK(maxError < 1e-4);
        // the fixture's encoder follows the original: the codec's RMS error stays far below the tone's 12000 amplitude
        double squared = 0;
        for (size_t i = 0; i < pcm.size(); ++i)
            squared += ((double)pcm[i] - reconstructed[i]) * ((double)pcm[i] - reconstructed[i]);
        CHECK(std::sqrt(squared / pcm.size()) < 1500);
        v->DestroyVoice();
    }

    // formats the port cannot decode are refused at creation
    WAVEFORMATEX wma = Pcm16(2, kRate);
    wma.wFormatTag = WAVE_FORMAT_WMAUDIO3;
    IXAudio2SourceVoice *none = nullptr;
    CHECK(e.xa->CreateSourceVoice(&none, &wma) == XAUDIO2_E_INVALID_CALL && none == nullptr);
    WAVEFORMATEX mp3 = Pcm16(2, kRate);
    mp3.wFormatTag = 0x55;
    CHECK(e.xa->CreateSourceVoice(&none, &mp3) == XAUDIO2_E_INVALID_CALL);
}

// ---- submixes, effects and filters --------------------------------------------------------------------------------
static const XAPO_REGISTRATION_PROPERTIES kGainProps = {{}, L"gain", L"test", 1, 0,
                                                        XAPOBASE_DEFAULT_FLAG, 1, 1, 1, 1};
static const XAPO_REGISTRATION_PROPERTIES kExpandProps = {{}, L"expand", L"test", 1, 0, XAPO_FLAG_FRAMERATE_MUST_MATCH |
                                                          XAPO_FLAG_BITSPERSAMPLE_MUST_MATCH | XAPO_FLAG_BUFFERCOUNT_MUST_MATCH, 1, 1, 1, 1};

// IXAPOParameters as the June 2010 SDK identifies it. The sound driver's effects answer exactly this value; a mixer
// asking with another never delivers their settings (the master equalizer then multiplies every sample by zero).
static const GUID kXapoParameters27 = {0xA90BC001, 0xE897, 0xE897, {0x55, 0xE4, 0x9E, 0x47, 0x00, 0x00, 0x00, 0x01}};

// in-place gain with a parameter, as the driver's effects are built
struct GainXapo : CXAPOBase, IXAPOParameters
{
    float gain = 0.5f;
    UINT32 lockedChannels = 0, lockedRate = 0, lockedFrames = 0;
    int processed = 0;
    GainXapo() : CXAPOBase(&kGainProps) {}
    void Thru(void *in, float *out, UINT32 frames, WORD inCh, WORD outCh, BOOL mix) { ProcessThru(in, out, frames, inCh, outCh, mix); }
    HRESULT QueryInterface(REFIID riid, void **pp) override
    {
        if (riid == kXapoParameters27)
        {
            *pp = static_cast<IXAPOParameters *>(this);
            AddRef();
            return S_OK;
        }
        return CXAPOBase::QueryInterface(riid, pp);
    }
    ULONG AddRef() override { return CXAPOBase::AddRef(); }
    ULONG Release() override { return CXAPOBase::Release(); }
    void SetParameters(const void *p, UINT32 size) override
    {
        if (size == sizeof(float))
            memcpy(&gain, p, sizeof(float));
    }
    void GetParameters(void *p, UINT32 size) override
    {
        if (size == sizeof(float))
            memcpy(p, &gain, sizeof(float));
    }
    HRESULT LockForProcess(UINT32 ic, const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *in, UINT32 oc,
                           const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *out) override
    {
        lockedChannels = in[0].pFormat->nChannels;
        lockedRate = in[0].pFormat->nSamplesPerSec;
        lockedFrames = in[0].MaxFrameCount;
        return CXAPOBase::LockForProcess(ic, in, oc, out);
    }
    void Process(UINT32, const XAPO_PROCESS_BUFFER_PARAMETERS *in, UINT32, XAPO_PROCESS_BUFFER_PARAMETERS *out, BOOL enabled) override
    {
        ++processed;
        const WORD ch = (WORD)lockedChannels;
        float *buf = static_cast<float *>(out->pBuffer);
        if (in->pBuffer != out->pBuffer)
            ProcessThru(in->pBuffer, buf, in->ValidFrameCount, ch, ch, FALSE);
        if (enabled)
            for (UINT32 i = 0; i < in->ValidFrameCount * ch; ++i)
                buf[i] *= gain;
        out->BufferFlags = XAPO_BUFFER_VALID;
        out->ValidFrameCount = in->ValidFrameCount;
    }
};

// mono -> stereo: left = input, right = input / 2 (the effect changes the channel count)
struct ExpandXapo : CXAPOBase
{
    ExpandXapo() : CXAPOBase(&kExpandProps) {}
    void Process(UINT32, const XAPO_PROCESS_BUFFER_PARAMETERS *in, UINT32, XAPO_PROCESS_BUFFER_PARAMETERS *out, BOOL) override
    {
        const float *src = static_cast<const float *>(in->pBuffer);
        float *dst = static_cast<float *>(out->pBuffer);
        for (UINT32 i = 0; i < in->ValidFrameCount; ++i)
        {
            dst[2 * i] = src[i];
            dst[2 * i + 1] = 0.5f * src[i];
        }
        out->BufferFlags = XAPO_BUFFER_VALID;
        out->ValidFrameCount = in->ValidFrameCount;
    }
};

static void TestSubmixAndEffects()
{
    Engine e;
    const auto tone = Tone16(1000, kRate, 4800, 0.5);
    const WAVEFORMATEX fmt = Pcm16(1, kRate);

    // source -> submix (stage 1, gain effect) -> master
    GainXapo *gain = new GainXapo();
    XAUDIO2_EFFECT_DESCRIPTOR desc = {static_cast<IXAPO *>(gain), TRUE, 2};
    XAUDIO2_EFFECT_CHAIN chain = {1, &desc};
    IXAudio2SubmixVoice *submix = nullptr;
    XAUDIO2_SEND_DESCRIPTOR toMaster = {0, e.master};
    XAUDIO2_VOICE_SENDS masterSends = {1, &toMaster};
    CHECK(e.xa->CreateSubmixVoice(&submix, 2, kRate, 0, 1, &masterSends, &chain) == S_OK);
    CHECK(gain->lockedChannels == 2 && gain->lockedRate == kRate && gain->lockedFrames == 480);
    XAUDIO2_SEND_DESCRIPTOR toSubmix = {0, submix};
    XAUDIO2_VOICE_SENDS submixSends = {1, &toSubmix};
    IXAudio2SourceVoice *v = nullptr;
    CHECK(e.xa->CreateSourceVoice(&v, &fmt, 0, 2.0f, nullptr, &submixSends) == S_OK);
    XAUDIO2_BUFFER b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
    auto out = e.Render(4800);
    CHECK_NEAR(Peak(out, 2, 0), 0.25, 0.01); // 0.5 tone * 0.5 effect gain
    CHECK(gain->processed >= 10);

    // parameters reach the effect; disabling it bypasses the processing
    const float full = 1.0f;
    CHECK(submix->SetEffectParameters(0, &full, sizeof(full)) == S_OK);
    b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    CHECK_NEAR(Peak(e.Render(4800), 2, 0), 0.5, 0.01);
    float readBack = 0;
    CHECK(submix->GetEffectParameters(0, &readBack, sizeof(readBack)) == S_OK && readBack == 1.0f);
    CHECK(submix->SetEffectParameters(5, &full, sizeof(full)) != S_OK);
    const float half = 0.5f;
    submix->SetEffectParameters(0, &half, sizeof(half));
    CHECK(submix->DisableEffect(0) == S_OK);
    BOOL enabled = TRUE;
    submix->GetEffectState(0, &enabled);
    CHECK(!enabled);
    b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    CHECK_NEAR(Peak(e.Render(4800), 2, 0), 0.5, 0.01); // disabled: the XAPO passes the signal through
    CHECK(submix->EnableEffect(0) == S_OK);

    // a second source on the same submix adds
    IXAudio2SourceVoice *w = nullptr;
    CHECK(e.xa->CreateSourceVoice(&w, &fmt, 0, 2.0f, nullptr, &submixSends) == S_OK);
    for (IXAudio2SourceVoice *s : {v, w})
    {
        b = BufferOf(tone.data(), tone.size() * 2);
        CHECK(s->SubmitSourceBuffer(&b) == S_OK);
        CHECK(s->Start() == S_OK);
    }
    CHECK_NEAR(Peak(e.Render(4800), 2, 0), 0.5, 0.01); // two 0.5 tones, gain 0.5 each way: (0.5 + 0.5) * 0.5

    // destroying the submix drops sends into it: the sources fall silent instead of crashing
    submix->DestroyVoice();
    b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK);
    CHECK(Peak(e.Render(4800), 2, 0) == 0.0f);
    v->DestroyVoice();
    w->DestroyVoice();
    gain->Release();

    // an effect that changes the channel count: mono source -> stereo effect output
    ExpandXapo *expand = new ExpandXapo();
    XAUDIO2_EFFECT_DESCRIPTOR expandDesc = {static_cast<IXAPO *>(expand), TRUE, 2};
    XAUDIO2_EFFECT_CHAIN expandChain = {1, &expandDesc};
    CHECK(e.xa->CreateSourceVoice(&v, &fmt, 0, 2.0f, nullptr, nullptr, &expandChain) == S_OK);
    b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
    out = e.Render(4800);
    CHECK_NEAR(Peak(out, 2, 0), 0.5, 0.01);
    CHECK_NEAR(Peak(out, 2, 1), 0.25, 0.01);
    v->DestroyVoice();
    expand->Release();
}

static void TestFilterAndPerformanceData()
{
    Engine e;
    const WAVEFORMATEX fmt = Pcm16(1, kRate);
    auto peakThroughLowPass = [&](double hz) {
        IXAudio2SourceVoice *v = nullptr;
        CHECK(e.xa->CreateSourceVoice(&v, &fmt, XAUDIO2_VOICE_USEFILTER) == S_OK);
        XAUDIO2_FILTER_PARAMETERS p = {LowPassFilter, 2.0f * std::sin(kPi * 1000.0f / kRate), 1.0f}; // 1 kHz, Q = 1
        CHECK(v->SetFilterParameters(&p) == S_OK);
        const auto tone = Tone16(hz, kRate, 9600, 0.5);
        XAUDIO2_BUFFER b = BufferOf(tone.data(), tone.size() * 2);
        CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
        auto out = e.Render(9600);
        out.erase(out.begin(), out.begin() + 9600); // skip the filter's settling time
        v->DestroyVoice();
        return Peak(out, 2, 0);
    };
    const float pass = peakThroughLowPass(100);
    const float stop = peakThroughLowPass(10000);
    CHECK(pass > 0.4f);        // well below the cut-off: nearly unchanged
    CHECK(stop < pass * 0.1f); // two decades above it: strongly attenuated

    IXAudio2SourceVoice *plain = nullptr;
    CHECK(e.xa->CreateSourceVoice(&plain, &fmt) == S_OK);
    XAUDIO2_FILTER_PARAMETERS p = {LowPassFilter, 0.5f, 1.0f};
    CHECK(plain->SetFilterParameters(&p) != S_OK); // the voice was not created with USEFILTER
    XAUDIO2_PERFORMANCE_DATA perf;
    e.xa->GetPerformanceData(&perf);
    CHECK(perf.TotalSourceVoiceCount == 1 && perf.ActiveSourceVoiceCount == 0);
    plain->DestroyVoice();

    // device description and voice details
    UINT32 devices = 0;
    CHECK(e.xa->GetDeviceCount(&devices) == S_OK && devices == 1);
    XAUDIO2_DEVICE_DETAILS details;
    CHECK(e.xa->GetDeviceDetails(0, &details) == S_OK && details.OutputFormat.Format.nChannels == 2);
    CHECK(e.xa->GetDeviceDetails(1, &details) != S_OK);
    XAUDIO2_VOICE_DETAILS vd;
    e.master->GetVoiceDetails(&vd);
    CHECK(vd.InputChannels == 2 && vd.InputSampleRate == kRate);
    IXAudio2MasteringVoice *second = nullptr;
    CHECK(e.xa->CreateMasteringVoice(&second, 2, kRate) != S_OK); // one mastering voice at a time
}

// ---- the XAPO base class ----------------------------------------------------------------------------------------
static void TestXapoBase()
{
    GainXapo xapo;
    XAPO_REGISTRATION_PROPERTIES *props = nullptr;
    CHECK(xapo.GetRegistrationProperties(&props) == S_OK && props && props->MaxInputBufferCount == 1);
    CoTaskMemFree(props);

    WAVEFORMATEX stereo = {};
    stereo.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    stereo.nChannels = 2;
    stereo.nSamplesPerSec = 48000;
    stereo.wBitsPerSample = 32;
    stereo.nBlockAlign = 8;
    WAVEFORMATEX mono = stereo;
    mono.nChannels = 1;
    mono.nBlockAlign = 4;
    WAVEFORMATEX *supported = nullptr;
    CHECK(xapo.IsInputFormatSupported(&stereo, &stereo, &supported) == S_OK);
    CHECK(xapo.IsInputFormatSupported(&stereo, &mono, &supported) != S_OK && supported && supported->nChannels == 2); // channels must match
    CoTaskMemFree(supported);
    WAVEFORMATEX pcm16 = stereo;
    pcm16.wFormatTag = WAVE_FORMAT_PCM;
    pcm16.wBitsPerSample = 16;
    supported = nullptr;
    CHECK(xapo.IsOutputFormatSupported(&stereo, &pcm16, &supported) != S_OK && supported && supported->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);
    CoTaskMemFree(supported);

    void *iface = nullptr;
    CHECK(xapo.QueryInterface(IID_IXAPO, &iface) == S_OK && iface);
    xapo.Release();
    CHECK(xapo.QueryInterface(IID_IXAPOParameters, &iface) == S_OK);
    xapo.Release();
    CHECK(xapo.CXAPOBase::QueryInterface(IID_IXAPOParameters, &iface) == E_NOINTERFACE && iface == nullptr);

    const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS in{&stereo, 480}, out{&mono, 480};
    CHECK(xapo.CXAPOBase::LockForProcess(1, &in, 1, &out) != S_OK);  // the pair violates CHANNELS_MUST_MATCH
    CHECK(xapo.CXAPOBase::LockForProcess(2, &in, 2, &in) != S_OK);   // buffer counts outside the registration
    CHECK(xapo.CXAPOBase::LockForProcess(1, &in, 1, &in) == S_OK);
    xapo.UnlockForProcess();

    // ProcessThru: mono -> stereo duplicates to the front pair, stereo -> mono averages
    float monoData[3] = {1, 2, 3}, stereoData[6] = {};
    xapo.Thru(monoData, stereoData, 3, 1, 2, FALSE);
    CHECK(stereoData[0] == 1 && stereoData[1] == 1 && stereoData[4] == 3 && stereoData[5] == 3);
    float folded[3] = {};
    xapo.Thru(stereoData, folded, 3, 2, 1, FALSE);
    CHECK(folded[0] == 1 && folded[2] == 3);
    xapo.Thru(monoData, folded, 3, 1, 1, TRUE); // mixes with the existing output
    CHECK(folded[0] == 2 && folded[1] == 4);
}

// ---- the real-time path: the mixing thread feeding the SDL audio stream (dummy audio driver, real time) ----------------
struct AtomicRecorder : IXAudio2VoiceCallback
{
    std::atomic<int> bufferEnd{0};
    std::atomic<bool> fromOtherThread{false};
    std::thread::id mainThread = std::this_thread::get_id();
    void OnBufferEnd(void *) override
    {
        fromOtherThread = std::this_thread::get_id() != mainThread;
        ++bufferEnd;
    }
};

static void TestRealtimeThread()
{
    IXAudio2 *xa = nullptr;
    CHECK(XAudio2Create(&xa) == S_OK);
    IXAudio2MasteringVoice *master = nullptr;
    CHECK(xa->CreateMasteringVoice(&master, 2, kRate) == S_OK); // opens the default (dummy) output device
    const WAVEFORMATEX fmt = Pcm16(1, kRate);
    AtomicRecorder rec;
    IXAudio2SourceVoice *v = nullptr;
    CHECK(xa->CreateSourceVoice(&v, &fmt, 0, 2.0f, &rec) == S_OK);
    const auto tone = Tone16(440, kRate, kRate / 5, 0.3); // 0.2 s
    XAUDIO2_BUFFER b = BufferOf(tone.data(), tone.size() * 2);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
    for (int i = 0; i < 300 && rec.bufferEnd == 0; ++i) // up to 3 s for 0.2 s of audio
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(rec.bufferEnd == 1 && rec.fromOtherThread);
    xa->StopEngine();
    CHECK(xa->StartEngine() == S_OK);
    XAUDIO2_VOICE_STATE state;
    v->GetState(&state);
    CHECK(state.BuffersQueued == 0);
    v->DestroyVoice();
    master->DestroyVoice();
    CHECK(xa->CreateMasteringVoice(&master, 1, 44100) == S_OK);
    CHECK(xa->CreateSourceVoice(&v, &fmt, 0, 2.0f, &rec) == S_OK);
    CHECK(v->SubmitSourceBuffer(&b) == S_OK && v->Start() == S_OK);
    for (int i = 0; i < 300 && rec.bufferEnd == 1; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(rec.bufferEnd == 2);
    v->DestroyVoice();
    master->DestroyVoice();
    CHECK(xa->Release() == 0);
}

static void TestMasterRecreationClearsPendingAudio()
{
    Engine e;
    const WAVEFORMATEX fmt = Pcm16(1, kRate);
    IXAudio2SourceVoice *source = nullptr;
    CHECK(e.xa->CreateSourceVoice(&source, &fmt) == S_OK);
    const std::vector<int16_t> audio(kRate / 100, 16384);
    const XAUDIO2_BUFFER buffer = BufferOf(audio.data(), audio.size() * sizeof(int16_t));
    CHECK(source->SubmitSourceBuffer(&buffer) == S_OK && source->Start() == S_OK);
    CHECK(e.Render(1)[0] == 0.5f); // leave most of the mixed quantum in the pending queue
    source->DestroyVoice();
    e.master->DestroyVoice();
    e.master = nullptr;
    CHECK(e.xa->CreateMasteringVoice(&e.master, 1, 44100) == S_OK);
    CHECK(e.Render(1, 1)[0] == 0.0f);
}

static std::vector<unsigned char> ReadFixture(const char *path)
{
    std::ifstream file(path, std::ios::binary);
    CHECK(file.is_open());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

static void TestXwma(const char *packetsPath, const char *referencePath, const char *extraPath, int blockAlign)
{
    const auto packets = ReadFixture(packetsPath);
    const auto reference = ReadFixture(referencePath);
    const auto extra = ReadFixture(extraPath);
    CHECK(!packets.empty() && !reference.empty() && reference.size() % 2 == 0 && blockAlign > 0);
    CHECK(packets.size() % blockAlign == 0);

    constexpr UINT32 rate = 44100;
    struct ExtendedWave
    {
        WAVEFORMATEX wave;
        std::array<BYTE, 64> extra;
    } format{};
    static_assert(offsetof(ExtendedWave, extra) == sizeof(WAVEFORMATEX));
    CHECK(extra.size() <= format.extra.size());
    format.wave = Pcm16(1, rate);
    format.wave.wFormatTag = WAVE_FORMAT_WMAUDIO2;
    format.wave.nBlockAlign = static_cast<WORD>(blockAlign);
    format.wave.nAvgBytesPerSec = 6000;
    format.wave.cbSize = static_cast<WORD>(extra.size());
    std::copy(extra.begin(), extra.end(), format.extra.begin());

    std::vector<UINT32> ends(packets.size() / blockAlign);
    for (size_t i = 0; i < ends.size(); ++i)
        ends[i] = static_cast<UINT32>(reference.size() * (i + 1) / ends.size());
    const XAUDIO2_BUFFER_WMA seek{ends.data(), static_cast<UINT32>(ends.size())};
    auto buffer = BufferOf(packets.data(), packets.size());
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    Engine engine(1, rate);
    Recorder recorder;
    IXAudio2SourceVoice *voice = nullptr;
    CHECK(engine.xa->CreateSourceVoice(&voice, &format.wave, 0, 2.0f, &recorder) == S_OK);
    CHECK(voice->SubmitSourceBuffer(&buffer) != S_OK);
    auto truncated = buffer;
    --truncated.AudioBytes;
    CHECK(voice->SubmitSourceBuffer(&truncated, &seek) != S_OK);
    CHECK(voice->Start() == S_OK);
    for (int playback = 0; playback < 2; ++playback)
    {
        CHECK(voice->SubmitSourceBuffer(&buffer, &seek) == S_OK);
        const size_t frames = reference.size() / 2;
        const size_t quantum = rate / 100;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        auto mixed = engine.Render(quantum, 1);
        while (recorder.bufferStart == playback && std::chrono::steady_clock::now() < deadline)
        {
            CHECK(Peak(mixed, 1, 0) == 0.0f);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            mixed = engine.Render(quantum, 1);
        }
        CHECK(recorder.bufferStart == playback + 1);
        const auto tail = engine.Render(((frames + quantum - 1) / quantum - 1) * quantum, 1);
        mixed.insert(mixed.end(), tail.begin(), tail.end());
        CHECK(Peak(mixed, 1, 0) > 0.05f && RisingCrossings(mixed, 1, 0) > 100);
        for (size_t i = 0; i < frames; ++i)
        {
            const auto sample = static_cast<int16_t>(reference[i * 2] | (reference[i * 2 + 1] << 8));
            CHECK_NEAR(mixed[i], sample / 32768.0f, 1.0f / 32768.0f);
        }
        CHECK(recorder.bufferEnd == playback + 1 && recorder.streamEnd == playback + 1);
    }
    voice->DestroyVoice();
}

int main(int argc, char **argv)
{
    if (argc == 6 && std::strcmp(argv[1], "--xwma") == 0)
    {
        TestXwma(argv[2], argv[3], argv[4], std::atoi(argv[5]));
        std::printf("PASS: xWMA decoding and mixing (%d checks)\n", g_checks);
        return 0;
    }
    TestToneAndVolume();
    TestOutputMatrixAndChannelVolumes();
    TestResamplingAndPitch();
    TestLoopsRegionsAndCallbacks();
    TestFormats();
    TestSubmixAndEffects();
    TestFilterAndPerformanceData();
    TestXapoBase();
    TestMasterRecreationClearsPendingAudio();
    TestRealtimeThread();
    std::printf("PASS: software XAudio2 engine (%d checks)\n", g_checks);
    return 0;
}
