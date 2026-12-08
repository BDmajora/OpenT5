// xaudio2_soft.cpp - a software implementation of the XAudio2 2.7 / XAPO API subset the sound driver uses
// (snd_out_xaudio2_api.h), mixing to one float PCM stream on the portable audio layer (src/snd_out).
//
// Model (the graph XAudio2 has): source voices decode queued buffers, resample them to the engine rate (frequency ratio
// included), run their effect chain, filter and volume, and send to submix voices and the mastering voice through output
// matrices; submix and mastering voices sum their inputs, run effects and volume and send on. The graph is processed in
// 10 ms quanta: sources first, then submix voices by ascending processing stage, then the mastering voice.
//
// Formats: PCM 8/16/24/32-bit, IEEE float, Microsoft ADPCM and independent xWMA clips.
// Resampling is linear interpolation. Effects run at the engine rate on float32 buffers, in place when the effect allows
// it. Voice callbacks run on the mixing thread, outside the graph lock. Operation sets apply immediately, so CommitChanges
// has nothing left to commit.
#include "xaudio2_soft.h"
#include "ms_adpcm.h"
#include "xwma_decode.h"

#include "../snd_out/snd_out.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

// June 2010 SDK values (XAudio2 2.7), as the sound driver's effects check them; 2.8 renumbered both.
extern const IID IID_IXAPO = {0xA90BC001, 0xE897, 0xE897, {0x55, 0xE4, 0x9E, 0x47, 0x00, 0x00, 0x00, 0x00}};
extern const IID IID_IXAPOParameters = {0xA90BC001, 0xE897, 0xE897, {0x55, 0xE4, 0x9E, 0x47, 0x00, 0x00, 0x00, 0x01}};

void *CoTaskMemAlloc(SIZE_T cb) { return malloc(cb ? cb : 1); }
void CoTaskMemFree(void *pv) { free(pv); }

#define XAPO_E_FORMAT_UNSUPPORTED ((HRESULT)0x88970001)
#define XAPO_E_INVALID_BUFFER_COUNT ((HRESULT)0x88970003)

// ====================================================================================================================
// CXAPOBase: the XAPO helper base class (XAPOBase.lib in the SDK)
// ====================================================================================================================
CXAPOBase::CXAPOBase(const XAPO_REGISTRATION_PROPERTIES *pRegistrationProperties)
    : m_pRegistrationProperties(pRegistrationProperties), m_pfnMatrixMixFunction(nullptr), m_pfl32MatrixCoefficients(nullptr),
      m_nSrcFormatType(0), m_fIsScalarMatrix(FALSE), m_fIsLocked(FALSE), m_lReferenceCount(1)
{
}

CXAPOBase::~CXAPOBase() { free(m_pfl32MatrixCoefficients); }

HRESULT CXAPOBase::QueryInterface(REFIID riid, void **ppInterface)
{
    if (!ppInterface)
        return E_POINTER;
    if (riid == IID_IXAPO || riid == IID_IUnknown)
    {
        *ppInterface = static_cast<IXAPO *>(this);
        AddRef();
        return S_OK;
    }
    *ppInterface = nullptr;
    return E_NOINTERFACE;
}

ULONG CXAPOBase::AddRef() { return (ULONG)__atomic_add_fetch(&m_lReferenceCount, 1, __ATOMIC_SEQ_CST); }

ULONG CXAPOBase::Release()
{
    const LONG count = __atomic_sub_fetch(&m_lReferenceCount, 1, __ATOMIC_SEQ_CST);
    if (count == 0)
        delete this;
    return (ULONG)count;
}

HRESULT CXAPOBase::GetRegistrationProperties(XAPO_REGISTRATION_PROPERTIES **ppRegistrationProperties)
{
    if (!ppRegistrationProperties)
        return E_POINTER;
    *ppRegistrationProperties = static_cast<XAPO_REGISTRATION_PROPERTIES *>(CoTaskMemAlloc(sizeof(XAPO_REGISTRATION_PROPERTIES)));
    if (!*ppRegistrationProperties)
        return E_OUTOFMEMORY;
    memcpy(*ppRegistrationProperties, m_pRegistrationProperties, sizeof(XAPO_REGISTRATION_PROPERTIES));
    return S_OK;
}

// A format is acceptable to the default implementation when it is 32-bit float PCM with a sensible channel count and rate.
HRESULT CXAPOBase::ValidateFormatDefault(WAVEFORMATEX *pFormat, BOOL fOverwrite)
{
    if (!pFormat)
        return E_POINTER;
    HRESULT hr = S_OK;
    const bool isFloat = pFormat->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                         (pFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE && pFormat->wBitsPerSample == 32);
    if (!isFloat || pFormat->wBitsPerSample != XAPOBASE_DEFAULT_FORMAT_BITSPERSAMPLE)
    {
        if (fOverwrite)
        {
            pFormat->wFormatTag = XAPOBASE_DEFAULT_FORMAT_TAG;
            pFormat->wBitsPerSample = XAPOBASE_DEFAULT_FORMAT_BITSPERSAMPLE;
        }
        hr = XAPO_E_FORMAT_UNSUPPORTED;
    }
    if (pFormat->nChannels < XAPO_MIN_CHANNELS || pFormat->nChannels > XAPO_MAX_CHANNELS)
    {
        if (fOverwrite)
            pFormat->nChannels = pFormat->nChannels < XAPO_MIN_CHANNELS ? XAPO_MIN_CHANNELS : XAPO_MAX_CHANNELS;
        hr = XAPO_E_FORMAT_UNSUPPORTED;
    }
    if (pFormat->nSamplesPerSec < XAPO_MIN_FRAMERATE || pFormat->nSamplesPerSec > XAPO_MAX_FRAMERATE)
    {
        if (fOverwrite)
            pFormat->nSamplesPerSec = pFormat->nSamplesPerSec < XAPO_MIN_FRAMERATE ? XAPO_MIN_FRAMERATE : XAPO_MAX_FRAMERATE;
        hr = XAPO_E_FORMAT_UNSUPPORTED;
    }
    if (fOverwrite)
    {
        pFormat->nBlockAlign = (WORD)(pFormat->nChannels * pFormat->wBitsPerSample / 8);
        pFormat->nAvgBytesPerSec = pFormat->nSamplesPerSec * pFormat->nBlockAlign;
    }
    return hr;
}

HRESULT CXAPOBase::ValidateFormatPair(const WAVEFORMATEX *pSupportedFormat, WAVEFORMATEX *pRequestedFormat, BOOL fOverwrite)
{
    if (!pSupportedFormat || !pRequestedFormat)
        return E_POINTER;
    HRESULT hr = ValidateFormatDefault(pRequestedFormat, fOverwrite);
    const UINT32 flags = m_pRegistrationProperties->Flags;
    if ((flags & XAPO_FLAG_CHANNELS_MUST_MATCH) && pRequestedFormat->nChannels != pSupportedFormat->nChannels)
    {
        if (fOverwrite)
            pRequestedFormat->nChannels = pSupportedFormat->nChannels;
        hr = XAPO_E_FORMAT_UNSUPPORTED;
    }
    if ((flags & XAPO_FLAG_FRAMERATE_MUST_MATCH) && pRequestedFormat->nSamplesPerSec != pSupportedFormat->nSamplesPerSec)
    {
        if (fOverwrite)
            pRequestedFormat->nSamplesPerSec = pSupportedFormat->nSamplesPerSec;
        hr = XAPO_E_FORMAT_UNSUPPORTED;
    }
    if ((flags & XAPO_FLAG_BITSPERSAMPLE_MUST_MATCH) && pRequestedFormat->wBitsPerSample != pSupportedFormat->wBitsPerSample)
    {
        if (fOverwrite)
            pRequestedFormat->wBitsPerSample = pSupportedFormat->wBitsPerSample;
        hr = XAPO_E_FORMAT_UNSUPPORTED;
    }
    if (fOverwrite)
    {
        pRequestedFormat->nBlockAlign = (WORD)(pRequestedFormat->nChannels * pRequestedFormat->wBitsPerSample / 8);
        pRequestedFormat->nAvgBytesPerSec = pRequestedFormat->nSamplesPerSec * pRequestedFormat->nBlockAlign;
    }
    return hr;
}

static HRESULT NegotiateFormat(CXAPOBase *self, const WAVEFORMATEX *fixed, const WAVEFORMATEX *requested,
                               WAVEFORMATEX **ppSupported,
                               HRESULT (CXAPOBase::*validate)(const WAVEFORMATEX *, WAVEFORMATEX *, BOOL))
{
    if (!fixed || !requested)
        return E_POINTER;
    WAVEFORMATEX copy = *requested;
    const HRESULT hr = (self->*validate)(fixed, &copy, FALSE);
    if (hr != S_OK && ppSupported)
    {
        *ppSupported = static_cast<WAVEFORMATEX *>(CoTaskMemAlloc(sizeof(WAVEFORMATEX)));
        if (*ppSupported)
        {
            **ppSupported = *requested;
            (self->*validate)(fixed, *ppSupported, TRUE); // the closest format this XAPO supports
        }
    }
    return hr;
}

HRESULT CXAPOBase::IsInputFormatSupported(const WAVEFORMATEX *pOutputFormat, const WAVEFORMATEX *pRequestedInputFormat,
                                          WAVEFORMATEX **ppSupportedInputFormat)
{
    return NegotiateFormat(this, pOutputFormat, pRequestedInputFormat, ppSupportedInputFormat, &CXAPOBase::ValidateFormatPair);
}

HRESULT CXAPOBase::IsOutputFormatSupported(const WAVEFORMATEX *pInputFormat, const WAVEFORMATEX *pRequestedOutputFormat,
                                           WAVEFORMATEX **ppSupportedOutputFormat)
{
    return NegotiateFormat(this, pInputFormat, pRequestedOutputFormat, ppSupportedOutputFormat, &CXAPOBase::ValidateFormatPair);
}

HRESULT CXAPOBase::Initialize(const void *, UINT32) { return S_OK; }

HRESULT CXAPOBase::LockForProcess(UINT32 inputCount, const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *pInput, UINT32 outputCount,
                                  const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *pOutput)
{
    if (!pInput || !pOutput)
        return E_POINTER;
    const XAPO_REGISTRATION_PROPERTIES *p = m_pRegistrationProperties;
    if (inputCount < p->MinInputBufferCount || inputCount > p->MaxInputBufferCount || outputCount < p->MinOutputBufferCount ||
        outputCount > p->MaxOutputBufferCount)
        return XAPO_E_INVALID_BUFFER_COUNT;
    if ((p->Flags & XAPO_FLAG_BUFFERCOUNT_MUST_MATCH) && inputCount != outputCount)
        return XAPO_E_INVALID_BUFFER_COUNT;
    for (UINT32 i = 0; i < inputCount; ++i)
    {
        WAVEFORMATEX in = *pInput[i].pFormat;
        if (ValidateFormatDefault(&in, FALSE) != S_OK)
            return XAPO_E_FORMAT_UNSUPPORTED;
    }
    for (UINT32 i = 0; i < outputCount; ++i)
    {
        WAVEFORMATEX out = *pOutput[i].pFormat;
        if (ValidateFormatDefault(&out, FALSE) != S_OK)
            return XAPO_E_FORMAT_UNSUPPORTED;
        if (inputCount > 0 && ValidateFormatPair(pInput[i < inputCount ? i : 0].pFormat, &out, FALSE) != S_OK)
            return XAPO_E_FORMAT_UNSUPPORTED;
    }
    m_fIsLocked = TRUE;
    return S_OK;
}

void CXAPOBase::UnlockForProcess() { m_fIsLocked = FALSE; }

// Copies (or adds, with MixWithOutput) the input to the output, converting the channel count with the default mixing
// rules: equal counts pass through, mono feeds the front pair, stereo folds to mono, other counts map channel to channel.
void CXAPOBase::ProcessThru(void *pInputBuffer, float *pOutputBuffer, UINT32 frames, WORD inCh, WORD outCh, BOOL mixWithOutput)
{
    const float *in = static_cast<const float *>(pInputBuffer);
    for (UINT32 f = 0; f < frames; ++f)
    {
        for (WORD o = 0; o < outCh; ++o)
        {
            float v = 0.0f;
            if (inCh == outCh)
                v = in[f * inCh + o];
            else if (inCh == 1)
                v = o < 2 ? in[f] : 0.0f;
            else if (outCh == 1)
                v = inCh == 2 ? 0.5f * (in[f * 2] + in[f * 2 + 1]) : in[f * inCh];
            else if (o < inCh)
                v = in[f * inCh + o];
            float &dst = pOutputBuffer[f * outCh + o];
            dst = mixWithOutput ? dst + v : v;
        }
    }
}

// ====================================================================================================================
// The engine
// ====================================================================================================================
namespace
{
constexpr int kQuantumsPerSecond = 100; // 10 ms processing quanta, as XAudio2

enum class VoiceType { Source, Submix, Master };

class SoftXAudio2;
struct VoiceCore;

struct Send
{
    VoiceCore *dest = nullptr;
    UINT32 flags = 0;
    std::vector<float> matrix; // [srcChannels x dstChannels] as matrix[dst * srcChannels + src]; empty: default mapping
    UINT32 matrixSrc = 0, matrixDst = 0;
};

struct Effect
{
    IXAPO *xapo = nullptr; // holds a reference
    bool enabled = true;
    UINT32 inChannels = 0, outChannels = 0;
    bool inPlace = false;
    bool locked = false;
    std::vector<float> outBuffer;
};

struct VoiceCore
{
    virtual ~VoiceCore() = default; // voices are deleted through their VoiceCore / VoiceMethods base
    SoftXAudio2 *engine = nullptr;
    IXAudio2Voice *iface = nullptr; // the public interface pointer callers hold for this voice
    VoiceType type = VoiceType::Source;
    UINT32 creationFlags = 0;
    UINT32 inputChannels = 0, inputRate = 0;
    UINT32 stage = 0;
    float volume = 1.0f;
    std::vector<float> channelVolumes;
    std::vector<Send> sends;
    std::vector<Effect> effects;
    XAUDIO2_FILTER_PARAMETERS filter{LowPassFilter, 1.0f, 1.0f};
    bool filterActive = false;
    std::vector<float> filterLow, filterBand;
    std::vector<float> input; // submix / mastering: input accumulated during the current quantum
    std::vector<float> work;  // the voice's signal while it is processed

    UINT32 OutputChannels() const { return effects.empty() ? inputChannels : effects.back().outChannels; }
};

// ---- sample access ---------------------------------------------------------------------------------------------------
struct FormatInfo
{
    WORD tag = 0;
    UINT32 channels = 0, rate = 0, bits = 0, blockAlign = 0;
    WORD samplesPerBlock = 0;
    sound::MsAdpcmCoefficient coef[7] = {};
    WORD numCoef = 0;
    media::XwmaFormat xwma;
};

struct AdpcmBlockCache
{
    long block = -1;
    std::vector<float> samples; // samplesPerBlock x channels
};

void DecodeAdpcmBlock(const FormatInfo &f, const BYTE *src, std::vector<float> &out)
{
    out.assign(size_t(f.samplesPerBlock) * f.channels, 0.0f);
    if (!sound::DecodeMsAdpcmBlock({src, f.blockAlign}, f.channels, f.samplesPerBlock, {f.coef, f.numCoef},
                                  [&out](size_t index, int16_t sample) { out[index] = float(sample) / 32768.0f; }))
        std::fill(out.begin(), out.end(), 0.0f);
}

struct QueuedBuffer
{
    XAUDIO2_BUFFER desc{};
    UINT32 totalFrames = 0;
    UINT32 playBegin = 0, playEnd = 0;
    UINT32 loopBegin = 0, loopEnd = 0;
    UINT32 loopsLeft = 0;
    double pos = 0.0; // read position in frames from the start of the data
    bool started = false;
    AdpcmBlockCache adpcm[2];
    int adpcmNext = 0;
    std::shared_ptr<const media::XwmaResult> decoding;
    std::shared_ptr<const std::vector<uint8_t>> decoded;

    void SetFrames(UINT32 frames)
    {
        totalFrames = frames;
        playBegin = std::min(desc.PlayBegin, totalFrames);
        const UINT32 remaining = totalFrames - playBegin;
        playEnd = playBegin + (desc.PlayLength ? std::min(desc.PlayLength, remaining) : remaining);
        if (desc.LoopCount)
        {
            loopBegin = std::min(desc.LoopBegin, playEnd);
            const UINT32 loopRemaining = playEnd - loopBegin;
            loopEnd = loopBegin + (desc.LoopLength ? std::min(desc.LoopLength, loopRemaining) : loopRemaining);
            loopsLeft = loopEnd > loopBegin ? desc.LoopCount : 0;
        }
        pos += playBegin;
    }
};

struct PendingCallback
{
    std::function<void()> run;
};

// ---- voices --------------------------------------------------------------------------------------------------------
// Every public voice object derives from its XAudio2 interface and from VoiceCore (the graph state). The IXAudio2Voice
// methods are identical for the three kinds and live here.
template <class Interface>
struct VoiceMethods : Interface, VoiceCore
{
    void GetVoiceDetails(XAUDIO2_VOICE_DETAILS *details) override;
    HRESULT SetOutputVoices(const XAUDIO2_VOICE_SENDS *sendList) override;
    HRESULT SetEffectChain(const XAUDIO2_EFFECT_CHAIN *chain) override;
    HRESULT EnableEffect(UINT32 index, UINT32) override;
    HRESULT DisableEffect(UINT32 index, UINT32) override;
    void GetEffectState(UINT32 index, BOOL *enabled) override;
    HRESULT SetEffectParameters(UINT32 index, const void *parameters, UINT32 size, UINT32) override;
    HRESULT GetEffectParameters(UINT32 index, void *parameters, UINT32 size) override;
    HRESULT SetFilterParameters(const XAUDIO2_FILTER_PARAMETERS *parameters, UINT32) override;
    void GetFilterParameters(XAUDIO2_FILTER_PARAMETERS *parameters) override;
    HRESULT SetOutputFilterParameters(IXAudio2Voice *, const XAUDIO2_FILTER_PARAMETERS *, UINT32) override { return S_OK; }
    void GetOutputFilterParameters(IXAudio2Voice *, XAUDIO2_FILTER_PARAMETERS *parameters) override;
    HRESULT SetVolume(float v, UINT32) override;
    void GetVolume(float *v) override;
    HRESULT SetChannelVolumes(UINT32 channels, const float *volumes, UINT32) override;
    void GetChannelVolumes(UINT32 channels, float *volumes) override;
    HRESULT SetOutputMatrix(IXAudio2Voice *dest, UINT32 src, UINT32 dst, const float *levels, UINT32) override;
    void GetOutputMatrix(IXAudio2Voice *dest, UINT32 src, UINT32 dst, float *levels) override;
    void DestroyVoice() override;
};

struct SourceVoiceImpl final : VoiceMethods<IXAudio2SourceVoice>
{
    FormatInfo format;
    IXAudio2VoiceCallback *callback = nullptr;
    float frequencyRatio = 1.0f, maxFrequencyRatio = 2.0f;
    bool running = false;
    std::vector<std::unique_ptr<QueuedBuffer>> queue;
    double samplesPlayed = 0.0;

    HRESULT Start(UINT32, UINT32) override;
    HRESULT Stop(UINT32, UINT32) override;
    HRESULT SubmitSourceBuffer(const XAUDIO2_BUFFER *buffer, const XAUDIO2_BUFFER_WMA *) override;
    HRESULT FlushSourceBuffers() override;
    HRESULT Discontinuity() override { return S_OK; }
    HRESULT ExitLoop(UINT32) override;
    void GetState(XAUDIO2_VOICE_STATE *state) override;
    HRESULT SetFrequencyRatio(float ratio, UINT32) override;
    void GetFrequencyRatio(float *ratio) override;
    HRESULT SetSourceSampleRate(UINT32 rate) override;

    void Fetch(QueuedBuffer &b, UINT32 frame, float *out);
    void Render(UINT32 frames, UINT32 engineRate, std::vector<PendingCallback> &callbacks);
};

struct SubmixVoiceImpl final : VoiceMethods<IXAudio2SubmixVoice> {};
struct MasteringVoiceImpl final : VoiceMethods<IXAudio2MasteringVoice> {};

class SoftXAudio2 final : public IXAudio2
{
  public:
    ~SoftXAudio2() { StopEngine(); }

    // IUnknown
    HRESULT QueryInterface(REFIID riid, void **ppv) override
    {
        if (!ppv)
            return E_POINTER;
        if (riid == IID_IUnknown)
        {
            *ppv = static_cast<IXAudio2 *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG AddRef() override { return (ULONG)++m_refs; }
    ULONG Release() override
    {
        const ULONG n = (ULONG)--m_refs;
        if (n == 0)
            delete this;
        return n;
    }

    HRESULT GetDeviceCount(UINT32 *count) override
    {
        *count = 1;
        return S_OK;
    }
    HRESULT GetDeviceDetails(UINT32 index, XAUDIO2_DEVICE_DETAILS *details) override;
    HRESULT Initialize(UINT32, XAUDIO2_PROCESSOR) override { return S_OK; }
    HRESULT RegisterForCallbacks(IXAudio2EngineCallback *) override { return S_OK; }
    void UnregisterForCallbacks(IXAudio2EngineCallback *) override {}
    HRESULT CreateSourceVoice(IXAudio2SourceVoice **out, const WAVEFORMATEX *format, UINT32 flags, float maxRatio,
                              IXAudio2VoiceCallback *callback, const XAUDIO2_VOICE_SENDS *sends,
                              const XAUDIO2_EFFECT_CHAIN *chain) override;
    HRESULT CreateSubmixVoice(IXAudio2SubmixVoice **out, UINT32 channels, UINT32 rate, UINT32 flags, UINT32 stage,
                              const XAUDIO2_VOICE_SENDS *sends, const XAUDIO2_EFFECT_CHAIN *chain) override;
    HRESULT CreateMasteringVoice(IXAudio2MasteringVoice **out, UINT32 channels, UINT32 rate, UINT32 flags, UINT32 deviceIndex,
                                 const XAUDIO2_EFFECT_CHAIN *chain) override;
    HRESULT StartEngine() override;
    void StopEngine() override;
    HRESULT CommitChanges(UINT32) override { return S_OK; }
    void GetPerformanceData(XAUDIO2_PERFORMANCE_DATA *data) override;
    void SetDebugConfiguration(const XAUDIO2_DEBUG_CONFIGURATION *, void *) override {}

    // ---- internals ------------------------------------------------------------------------------------------------
    std::recursive_mutex m_lock; // the graph lock: held by every API call and by each mixing quantum
    std::vector<VoiceCore *> m_voices;
    MasteringVoiceImpl *m_master = nullptr;
    bool m_manual = false;

    VoiceCore *CoreOf(IXAudio2Voice *iface)
    {
        for (VoiceCore *v : m_voices)
            if (v->iface == iface)
                return v;
        return nullptr;
    }
    UINT32 EngineRate() const { return m_master ? m_master->inputRate : 48000; }
    void Attach(VoiceCore *v, IXAudio2Voice *iface)
    {
        v->engine = this;
        v->iface = iface;
        m_voices.push_back(v);
    }
    void Detach(VoiceCore *v);
    HRESULT ApplySends(VoiceCore &v, const XAUDIO2_VOICE_SENDS *sends);
    HRESULT ApplyEffects(VoiceCore &v, const XAUDIO2_EFFECT_CHAIN *chain);
    void ClearEffects(VoiceCore &v);
    void ProcessQuantum(std::vector<float> &masterOut, std::vector<PendingCallback> &callbacks);
    size_t Render(float *out, size_t frames);

  private:
    std::atomic<int> m_refs{1};
    std::mutex m_lifecycleLock; // taken before the graph lock when starting or stopping the mixer
    std::condition_variable_any m_streamChanged;
    std::thread m_thread;
    bool m_run = false;
    std::unique_ptr<audio::Stream> m_stream;
    std::vector<float> m_pending; // mixed audio not yet accepted by the stream (or not yet pulled in manual mode)
    HRESULT StartEngineLocked();
    void MixLoop();
    void MixVoice(VoiceCore &v, UINT32 engineRate, std::vector<PendingCallback> &callbacks);
    void SendTo(VoiceCore &from, UINT32 frames, UINT32 fromRate);
};

#define LOCK_ENGINE std::lock_guard<std::recursive_mutex> lock(this->engine->m_lock)

// ---- VoiceMethods ----------------------------------------------------------------------------------------------------
template <class I>
void VoiceMethods<I>::GetVoiceDetails(XAUDIO2_VOICE_DETAILS *d)
{
    d->CreationFlags = creationFlags;
    d->InputChannels = inputChannels;
    d->InputSampleRate = inputRate;
}

template <class I>
HRESULT VoiceMethods<I>::SetOutputVoices(const XAUDIO2_VOICE_SENDS *sendList)
{
    LOCK_ENGINE;
    return engine->ApplySends(*this, sendList);
}

template <class I>
HRESULT VoiceMethods<I>::SetEffectChain(const XAUDIO2_EFFECT_CHAIN *chain)
{
    LOCK_ENGINE;
    return engine->ApplyEffects(*this, chain);
}

template <class I>
HRESULT VoiceMethods<I>::EnableEffect(UINT32 index, UINT32)
{
    LOCK_ENGINE;
    if (index >= effects.size())
        return XAUDIO2_E_INVALID_CALL;
    effects[index].enabled = true;
    return S_OK;
}

template <class I>
HRESULT VoiceMethods<I>::DisableEffect(UINT32 index, UINT32)
{
    LOCK_ENGINE;
    if (index >= effects.size())
        return XAUDIO2_E_INVALID_CALL;
    effects[index].enabled = false;
    return S_OK;
}

template <class I>
void VoiceMethods<I>::GetEffectState(UINT32 index, BOOL *enabled)
{
    LOCK_ENGINE;
    *enabled = index < effects.size() && effects[index].enabled;
}

static IXAPOParameters *ParametersOf(IXAPO *xapo)
{
    IXAPOParameters *p = nullptr;
    if (xapo->QueryInterface(IID_IXAPOParameters, reinterpret_cast<void **>(&p)) != S_OK)
        return nullptr;
    return p;
}

template <class I>
HRESULT VoiceMethods<I>::SetEffectParameters(UINT32 index, const void *parameters, UINT32 size, UINT32)
{
    LOCK_ENGINE;
    if (index >= effects.size())
        return XAUDIO2_E_INVALID_CALL;
    IXAPOParameters *p = ParametersOf(effects[index].xapo);
    if (!p)
        return XAUDIO2_E_INVALID_CALL;
    p->SetParameters(parameters, size);
    p->Release();
    return S_OK;
}

template <class I>
HRESULT VoiceMethods<I>::GetEffectParameters(UINT32 index, void *parameters, UINT32 size)
{
    LOCK_ENGINE;
    if (index >= effects.size())
        return XAUDIO2_E_INVALID_CALL;
    IXAPOParameters *p = ParametersOf(effects[index].xapo);
    if (!p)
        return XAUDIO2_E_INVALID_CALL;
    p->GetParameters(parameters, size);
    p->Release();
    return S_OK;
}

template <class I>
HRESULT VoiceMethods<I>::SetFilterParameters(const XAUDIO2_FILTER_PARAMETERS *p, UINT32)
{
    LOCK_ENGINE;
    if (!(creationFlags & XAUDIO2_VOICE_USEFILTER) || !p)
        return XAUDIO2_E_INVALID_CALL;
    filter = *p;
    filterActive = true;
    return S_OK;
}

template <class I>
void VoiceMethods<I>::GetFilterParameters(XAUDIO2_FILTER_PARAMETERS *p)
{
    LOCK_ENGINE;
    *p = filter;
}

template <class I>
void VoiceMethods<I>::GetOutputFilterParameters(IXAudio2Voice *, XAUDIO2_FILTER_PARAMETERS *p)
{
    LOCK_ENGINE;
    *p = filter;
}

template <class I>
HRESULT VoiceMethods<I>::SetVolume(float v, UINT32)
{
    LOCK_ENGINE;
    volume = std::max(-XAUDIO2_MAX_VOLUME_LEVEL, std::min(XAUDIO2_MAX_VOLUME_LEVEL, v));
    return S_OK;
}

template <class I>
void VoiceMethods<I>::GetVolume(float *v)
{
    LOCK_ENGINE;
    *v = volume;
}

template <class I>
HRESULT VoiceMethods<I>::SetChannelVolumes(UINT32 channels, const float *volumes, UINT32)
{
    LOCK_ENGINE;
    if (channels != OutputChannels() || !volumes)
        return XAUDIO2_E_INVALID_CALL;
    channelVolumes.assign(volumes, volumes + channels);
    return S_OK;
}

template <class I>
void VoiceMethods<I>::GetChannelVolumes(UINT32 channels, float *volumes)
{
    LOCK_ENGINE;
    for (UINT32 c = 0; c < channels; ++c)
        volumes[c] = c < channelVolumes.size() ? channelVolumes[c] : 1.0f;
}

template <class I>
HRESULT VoiceMethods<I>::SetOutputMatrix(IXAudio2Voice *dest, UINT32 src, UINT32 dst, const float *levels, UINT32)
{
    LOCK_ENGINE;
    if (!levels || src != OutputChannels())
        return XAUDIO2_E_INVALID_CALL;
    VoiceCore *target = dest ? engine->CoreOf(dest) : nullptr;
    if (!target && !dest && sends.size() == 1)
        target = sends[0].dest; // a null destination addresses the only send
    for (Send &s : sends)
        if (s.dest == target && target && dst == target->inputChannels)
        {
            s.matrixSrc = src;
            s.matrixDst = dst;
            s.matrix.assign(levels, levels + (size_t)src * dst);
            return S_OK;
        }
    return XAUDIO2_E_INVALID_CALL;
}

template <class I>
void VoiceMethods<I>::GetOutputMatrix(IXAudio2Voice *dest, UINT32 src, UINT32 dst, float *levels)
{
    LOCK_ENGINE;
    VoiceCore *target = dest ? engine->CoreOf(dest) : nullptr;
    for (Send &s : sends)
        if (s.dest == target && s.matrixSrc == src && s.matrixDst == dst && s.matrix.size() == (size_t)src * dst)
        {
            memcpy(levels, s.matrix.data(), s.matrix.size() * sizeof(float));
            return;
        }
    for (UINT32 d = 0; d < dst; ++d)
        for (UINT32 s = 0; s < src; ++s)
            levels[d * src + s] = d == s ? 1.0f : 0.0f;
}

template <class I>
void VoiceMethods<I>::DestroyVoice()
{
    SoftXAudio2 *owner = engine;
    {
        std::lock_guard<std::recursive_mutex> lock(owner->m_lock);
        owner->Detach(this);
    }
    delete this;
}

// ---- source voices ---------------------------------------------------------------------------------------------------
HRESULT SourceVoiceImpl::Start(UINT32, UINT32)
{
    LOCK_ENGINE;
    running = true;
    return S_OK;
}

HRESULT SourceVoiceImpl::Stop(UINT32, UINT32)
{
    LOCK_ENGINE;
    running = false;
    return S_OK;
}

HRESULT SourceVoiceImpl::SubmitSourceBuffer(const XAUDIO2_BUFFER *buffer, const XAUDIO2_BUFFER_WMA *wma)
{
    LOCK_ENGINE;
    if (!buffer || !buffer->pAudioData || buffer->AudioBytes == 0 || queue.size() >= XAUDIO2_MAX_QUEUED_BUFFERS)
        return XAUDIO2_E_INVALID_CALL;
    auto b = std::make_unique<QueuedBuffer>();
    b->desc = *buffer;
    if (format.tag == WAVE_FORMAT_WMAUDIO2)
    {
        if (!(b->desc.Flags & XAUDIO2_END_OF_STREAM) || !wma || !wma->pDecodedPacketCumulativeBytes ||
            b->desc.AudioBytes % format.blockAlign != 0 ||
            wma->PacketCount != b->desc.AudioBytes / format.blockAlign)
            return XAUDIO2_E_INVALID_CALL;
        try
        {
            b->decoding = media::QueueXwma(format.xwma, {b->desc.pAudioData, b->desc.AudioBytes},
                                            {wma->pDecodedPacketCumulativeBytes, wma->PacketCount});
        }
        catch (const std::bad_alloc &)
        {
            return E_OUTOFMEMORY;
        }
        catch (const std::system_error &)
        {
            return XAUDIO2_E_INVALID_CALL;
        }
        if (!b->decoding)
            return XAUDIO2_E_INVALID_CALL;
    }
    else if (format.tag == WAVE_FORMAT_ADPCM)
        b->SetFrames((UINT32)((size_t)(buffer->AudioBytes / format.blockAlign) * format.samplesPerBlock));
    else
        b->SetFrames(buffer->AudioBytes / format.blockAlign);
    queue.push_back(std::move(b));
    return S_OK;
}

HRESULT SourceVoiceImpl::FlushSourceBuffers()
{
    std::vector<PendingCallback> callbacks;
    {
        LOCK_ENGINE;
        // The buffer being played stays while the voice runs; everything behind it (or everything, if stopped) goes.
        const size_t keep = running && !queue.empty() ? 1 : 0;
        for (size_t i = keep; i < queue.size(); ++i)
            if (callback)
                callbacks.push_back({[cb = callback, ctx = queue[i]->desc.pContext] { cb->OnBufferEnd(ctx); }});
        queue.resize(std::min(keep, queue.size()));
    }
    for (PendingCallback &c : callbacks)
        c.run();
    return S_OK;
}

HRESULT SourceVoiceImpl::ExitLoop(UINT32)
{
    LOCK_ENGINE;
    if (!queue.empty())
    {
        queue.front()->loopsLeft = 0;
        queue.front()->desc.LoopCount = 0;
    }
    return S_OK;
}

void SourceVoiceImpl::GetState(XAUDIO2_VOICE_STATE *state)
{
    LOCK_ENGINE;
    state->pCurrentBufferContext = queue.empty() ? nullptr : queue.front()->desc.pContext;
    state->BuffersQueued = (UINT32)queue.size();
    state->SamplesPlayed = (UINT64)samplesPlayed;
}

HRESULT SourceVoiceImpl::SetFrequencyRatio(float ratio, UINT32)
{
    LOCK_ENGINE;
    if (!(ratio >= XAUDIO2_MIN_FREQ_RATIO && ratio <= maxFrequencyRatio))
        return XAUDIO2_E_INVALID_CALL;
    frequencyRatio = ratio;
    return S_OK;
}

void SourceVoiceImpl::GetFrequencyRatio(float *ratio)
{
    LOCK_ENGINE;
    *ratio = frequencyRatio;
}

HRESULT SourceVoiceImpl::SetSourceSampleRate(UINT32 rate)
{
    LOCK_ENGINE;
    if (!queue.empty() || rate < XAUDIO2_MIN_SAMPLE_RATE || rate > XAUDIO2_MAX_SAMPLE_RATE)
        return XAUDIO2_E_INVALID_CALL;
    inputRate = format.rate = rate;
    return S_OK;
}

// One frame of the buffer as float, any supported format.
void SourceVoiceImpl::Fetch(QueuedBuffer &b, UINT32 frame, float *out)
{
    const UINT32 ch = format.channels;
    if (frame >= b.totalFrames)
    {
        for (UINT32 c = 0; c < ch; ++c)
            out[c] = 0.0f;
        return;
    }
    if (format.tag == WAVE_FORMAT_ADPCM)
    {
        const long block = (long)(frame / format.samplesPerBlock);
        AdpcmBlockCache *cache = nullptr;
        for (AdpcmBlockCache &c : b.adpcm)
            if (c.block == block)
                cache = &c;
        if (!cache)
        {
            cache = &b.adpcm[b.adpcmNext];
            b.adpcmNext ^= 1;
            DecodeAdpcmBlock(format, b.desc.pAudioData + (size_t)block * format.blockAlign, cache->samples);
            cache->block = block;
        }
        const size_t at = (size_t)(frame % format.samplesPerBlock) * ch;
        for (UINT32 c = 0; c < ch; ++c)
            out[c] = cache->samples[at + c];
        return;
    }
    const BYTE *p = b.decoded ? b.decoded->data() + static_cast<size_t>(frame) * ch * 2u :
                                b.desc.pAudioData + static_cast<size_t>(frame) * format.blockAlign;
    const UINT32 bytes = format.bits / 8;
    for (UINT32 c = 0; c < ch; ++c, p += bytes)
    {
        if (format.tag == WAVE_FORMAT_IEEE_FLOAT)
        {
            float v;
            memcpy(&v, p, sizeof(v));
            out[c] = std::isfinite(v) ? v : 0.0f;
        }
        else if (format.bits == 8)
            out[c] = ((int)p[0] - 128) / 128.0f;
        else if (format.bits == 16)
            out[c] = (int16_t)(p[0] | (p[1] << 8)) / 32768.0f;
        else if (format.bits == 24)
            out[c] = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) / 2147483648.0f;
        else
            out[c] = (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24) / 2147483648.0f;
    }
}

// Produces `frames` frames at the engine rate into `work`.
void SourceVoiceImpl::Render(UINT32 frames, UINT32 engineRate, std::vector<PendingCallback> &callbacks)
{
    const UINT32 ch = format.channels;
    work.assign((size_t)frames * ch, 0.0f);
    if (!running)
        return;
    const double ratio = (double)format.rate * frequencyRatio / (double)engineRate;

    // Settles the read position of the front buffer: loops back, or finishes buffers (callbacks included) until the front
    // buffer has data left to read. Returns it, or null when the queue is empty.
    auto settle = [&]() -> QueuedBuffer * {
        for (;;)
        {
            if (queue.empty())
                return nullptr;
            QueuedBuffer *b = queue.front().get();
            if (b->decoding)
            {
                if (!b->decoding->ready.load(std::memory_order_acquire))
                    return nullptr;
                b->decoded = b->decoding->samples;
                b->decoding.reset();
                if (!b->decoded)
                {
                    if (callback)
                        callbacks.push_back({[cb = callback, ctx = b->desc.pContext] { cb->OnVoiceError(ctx, XAUDIO2_E_INVALID_CALL); }});
                    queue.erase(queue.begin());
                    if (queue.empty())
                        samplesPlayed = 0;
                    continue;
                }
                b->SetFrames(static_cast<UINT32>(b->decoded->size() / (2u * ch)));
            }
            if (!b->started)
            {
                b->started = true;
                if (callback)
                    callbacks.push_back({[cb = callback, ctx = b->desc.pContext] { cb->OnBufferStart(ctx); }});
            }
            const double limit = b->loopsLeft != 0 ? b->loopEnd : b->playEnd;
            if (b->pos < limit)
                return b;
            if (b->loopsLeft != 0)
            {
                if (b->loopsLeft != XAUDIO2_LOOP_INFINITE)
                    --b->loopsLeft;
                b->pos = b->loopBegin + (b->pos - b->loopEnd);
                if (callback)
                    callbacks.push_back({[cb = callback, ctx = b->desc.pContext] { cb->OnLoopEnd(ctx); }});
                continue;
            }
            const double over = b->pos - b->playEnd;
            if (callback)
            {
                callbacks.push_back({[cb = callback, ctx = b->desc.pContext] { cb->OnBufferEnd(ctx); }});
                if (b->desc.Flags & XAUDIO2_END_OF_STREAM)
                    callbacks.push_back({[cb = callback] { cb->OnStreamEnd(); }});
            }
            queue.erase(queue.begin());
            if (queue.empty())
                samplesPlayed = 0.0; // the queue drained: the played-sample count starts over
            else
                queue.front()->pos = queue.front()->playBegin + over;
        }
    };

    float s0[64], s1[64];
    for (UINT32 i = 0; i < frames; ++i)
    {
        QueuedBuffer *b = settle();
        if (!b)
            break; // No decoded buffer is ready. The rest of the quantum is already silent.
        const UINT32 i0 = (UINT32)b->pos;
        const float frac = (float)(b->pos - i0);
        UINT32 i1 = i0 + 1;
        const UINT32 limit = b->loopsLeft != 0 ? b->loopEnd : b->playEnd;
        if (i1 >= limit)
            i1 = b->loopsLeft != 0 ? b->loopBegin : i0;
        Fetch(*b, i0, s0);
        Fetch(*b, i1, s1);
        for (UINT32 c = 0; c < ch; ++c)
            work[(size_t)i * ch + c] = s0[c] + (s1[c] - s0[c]) * frac;
        b->pos += ratio;
        samplesPlayed += ratio;
        settle(); // a buffer that just played its last frame ends now, not on the next frame
    }
}

// ---- engine ----------------------------------------------------------------------------------------------------------
HRESULT SoftXAudio2::GetDeviceDetails(UINT32 index, XAUDIO2_DEVICE_DETAILS *details)
{
    if (index != 0 || !details)
        return XAUDIO2_E_INVALID_CALL;
    memset(details, 0, sizeof(*details));
    const wchar_t id[] = L"default";
    const wchar_t name[] = L"Default Audio Device";
    memcpy(details->DeviceID, id, sizeof(id));
    memcpy(details->DisplayName, name, sizeof(name));
    details->Role = GlobalDefaultDevice;
    details->OutputFormat.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    details->OutputFormat.Format.nChannels = 2;
    details->OutputFormat.Format.nSamplesPerSec = 48000;
    details->OutputFormat.Format.wBitsPerSample = 32;
    details->OutputFormat.Format.nBlockAlign = 8;
    details->OutputFormat.Format.nAvgBytesPerSec = 48000 * 8;
    details->OutputFormat.Format.cbSize = 22;
    details->OutputFormat.Samples.wValidBitsPerSample = 32;
    details->OutputFormat.dwChannelMask = SPEAKER_STEREO;
    details->OutputFormat.SubFormat = GUID{3, 0, 0x10, {0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71}}; // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
    return S_OK;
}

void SoftXAudio2::GetPerformanceData(XAUDIO2_PERFORMANCE_DATA *data)
{
    memset(data, 0, sizeof(*data));
    std::lock_guard<std::recursive_mutex> lock(m_lock);
    for (VoiceCore *v : m_voices)
    {
        if (v->type == VoiceType::Source)
        {
            ++data->TotalSourceVoiceCount;
            if (static_cast<SourceVoiceImpl *>(static_cast<VoiceMethods<IXAudio2SourceVoice> *>(v))->running)
                ++data->ActiveSourceVoiceCount;
        }
        else if (v->type == VoiceType::Submix)
            ++data->ActiveSubmixVoiceCount;
    }
}

void SoftXAudio2::Detach(VoiceCore *v)
{
    if (v->type == VoiceType::Source)
        static_cast<SourceVoiceImpl *>(static_cast<VoiceMethods<IXAudio2SourceVoice> *>(v))->running = false;
    m_voices.erase(std::remove(m_voices.begin(), m_voices.end(), v), m_voices.end());
    for (VoiceCore *other : m_voices) // sends into a destroyed voice go away with it
        other->sends.erase(std::remove_if(other->sends.begin(), other->sends.end(), [v](const Send &s) { return s.dest == v; }),
                           other->sends.end());
    ClearEffects(*v);
    if (v->type == VoiceType::Master)
    {
        m_master = nullptr;
        m_stream.reset();
        m_pending.clear();
    }
}

void SoftXAudio2::ClearEffects(VoiceCore &v)
{
    for (Effect &e : v.effects)
    {
        if (e.locked)
            e.xapo->UnlockForProcess();
        e.xapo->Release();
    }
    v.effects.clear();
}

HRESULT SoftXAudio2::ApplySends(VoiceCore &v, const XAUDIO2_VOICE_SENDS *list)
{
    if (v.type == VoiceType::Master)
        return list && list->SendCount ? XAUDIO2_E_INVALID_CALL : S_OK;
    std::vector<Send> sends;
    if (!list || list->SendCount == 0)
    {
        if (!m_master)
            return XAUDIO2_E_INVALID_CALL;
        Send s;
        s.dest = m_master;
        sends.push_back(std::move(s));
    }
    else
    {
        for (UINT32 i = 0; i < list->SendCount; ++i)
        {
            VoiceCore *dest = CoreOf(list->pSends[i].pOutputVoice);
            if (!dest || dest == &v || dest->type == VoiceType::Source)
                return XAUDIO2_E_INVALID_CALL;
            Send s;
            s.dest = dest;
            s.flags = list->pSends[i].Flags;
            sends.push_back(std::move(s));
        }
    }
    v.sends = std::move(sends);
    return S_OK;
}

HRESULT SoftXAudio2::ApplyEffects(VoiceCore &v, const XAUDIO2_EFFECT_CHAIN *chain)
{
    ClearEffects(v);
    if (!chain || chain->EffectCount == 0)
        return S_OK;
    const UINT32 rate = v.type == VoiceType::Source ? EngineRate() : v.inputRate;
    UINT32 channels = v.inputChannels;
    for (UINT32 i = 0; i < chain->EffectCount; ++i)
    {
        const XAUDIO2_EFFECT_DESCRIPTOR &d = chain->pEffectDescriptors[i];
        IXAPO *xapo = nullptr;
        if (!d.pEffect || d.pEffect->QueryInterface(IID_IXAPO, reinterpret_cast<void **>(&xapo)) != S_OK || !xapo ||
            d.OutputChannels == 0 || d.OutputChannels > XAPO_MAX_CHANNELS)
        {
            ClearEffects(v);
            return XAUDIO2_E_XAPO_CREATION_FAILED;
        }
        XAPO_REGISTRATION_PROPERTIES *props = nullptr;
        UINT32 flags = XAPOBASE_DEFAULT_FLAG;
        if (xapo->GetRegistrationProperties(&props) == S_OK && props)
        {
            flags = props->Flags;
            CoTaskMemFree(props);
        }
        Effect e;
        e.xapo = xapo;
        e.enabled = d.InitialState != 0;
        e.inChannels = channels;
        e.outChannels = d.OutputChannels;
        e.inPlace = (flags & XAPO_FLAG_INPLACE_REQUIRED) || ((flags & XAPO_FLAG_INPLACE_SUPPORTED) && channels == d.OutputChannels);

        WAVEFORMATEX in = {}, out = {};
        for (WAVEFORMATEX *f : {&in, &out})
        {
            f->wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            f->nSamplesPerSec = rate;
            f->wBitsPerSample = 32;
        }
        in.nChannels = (WORD)channels;
        out.nChannels = (WORD)d.OutputChannels;
        for (WAVEFORMATEX *f : {&in, &out})
        {
            f->nBlockAlign = (WORD)(f->nChannels * 4);
            f->nAvgBytesPerSec = f->nSamplesPerSec * f->nBlockAlign;
        }
        const UINT32 maxFrames = rate / kQuantumsPerSecond;
        const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS lockIn{&in, maxFrames}, lockOut{&out, maxFrames};
        if (xapo->LockForProcess(1, &lockIn, 1, &lockOut) != S_OK)
        {
            xapo->Release();
            ClearEffects(v);
            return XAUDIO2_E_XAPO_CREATION_FAILED;
        }
        e.locked = true;
        v.effects.push_back(std::move(e));
        channels = d.OutputChannels;
    }
    v.channelVolumes.clear();
    return S_OK;
}

HRESULT SoftXAudio2::CreateSourceVoice(IXAudio2SourceVoice **out, const WAVEFORMATEX *wf, UINT32 flags, float maxRatio,
                                       IXAudio2VoiceCallback *callback, const XAUDIO2_VOICE_SENDS *sends,
                                       const XAUDIO2_EFFECT_CHAIN *chain)
{
    if (!out || !wf)
        return E_POINTER;
    FormatInfo f;
    f.tag = wf->wFormatTag;
    f.channels = wf->nChannels;
    f.rate = wf->nSamplesPerSec;
    f.bits = wf->wBitsPerSample;
    f.blockAlign = wf->nBlockAlign;
    if (f.tag == WAVE_FORMAT_EXTENSIBLE)
    {
        const auto *ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(wf);
        f.tag = ext->SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM;
    }
    if (f.tag == WAVE_FORMAT_ADPCM)
    {
        const auto *ad = reinterpret_cast<const ADPCMWAVEFORMAT *>(wf);
        f.samplesPerBlock = ad->wSamplesPerBlock;
        f.numCoef = std::min<WORD>(ad->wNumCoef, 7);
        const ADPCMCOEFSET *coef = ad->aCoef;
        for (WORD i = 0; i < f.numCoef; ++i)
            f.coef[i] = {coef[i].iCoef1, coef[i].iCoef2};
        if (f.channels < 1 || f.channels > 2 || f.blockAlign == 0 || f.samplesPerBlock < 2)
            return XAUDIO2_E_INVALID_CALL;
    }
    else if (f.tag == WAVE_FORMAT_WMAUDIO2)
    {
        if (!f.blockAlign || f.bits != 16 || !wf->nAvgBytesPerSec)
            return XAUDIO2_E_INVALID_CALL;
        f.xwma = {f.rate, wf->nAvgBytesPerSec, wf->nChannels, wf->nBlockAlign, {}};
        const auto *extra = reinterpret_cast<const BYTE *>(wf) + sizeof(*wf);
        f.xwma.extra.assign(extra, extra + wf->cbSize);
    }
    else
    {
        const bool pcm = f.tag == WAVE_FORMAT_PCM && (f.bits == 8 || f.bits == 16 || f.bits == 24 || f.bits == 32);
        const bool flt = f.tag == WAVE_FORMAT_IEEE_FLOAT && f.bits == 32;
        if (!pcm && !flt)
        {
            static std::atomic<bool> warned{false};
            if (!warned.exchange(true))
                fprintf(stderr, "XAudio2 (software): sound format tag 0x%X is not supported; such sounds are not played\n", f.tag);
            return XAUDIO2_E_INVALID_CALL;
        }
        f.blockAlign = f.channels * (f.bits / 8);
    }
    if (f.channels < 1 || f.channels > XAUDIO2_MAX_AUDIO_CHANNELS || f.rate < XAUDIO2_MIN_SAMPLE_RATE || f.rate > XAUDIO2_MAX_SAMPLE_RATE ||
        !(maxRatio >= XAUDIO2_MIN_FREQ_RATIO && maxRatio <= XAUDIO2_MAX_FREQ_RATIO))
        return XAUDIO2_E_INVALID_CALL;

    std::lock_guard<std::recursive_mutex> lock(m_lock);
    if (!m_master)
        return XAUDIO2_E_INVALID_CALL;
    auto *v = new SourceVoiceImpl();
    v->type = VoiceType::Source;
    v->creationFlags = flags;
    v->format = f;
    v->inputChannels = f.channels;
    v->inputRate = f.rate;
    v->callback = callback;
    v->maxFrequencyRatio = maxRatio;
    Attach(v, static_cast<IXAudio2SourceVoice *>(v));
    HRESULT hr = ApplySends(*v, sends);
    if (hr == S_OK)
        hr = ApplyEffects(*v, chain);
    if (hr != S_OK)
    {
        Detach(v);
        delete v;
        return hr;
    }
    *out = v;
    return S_OK;
}

HRESULT SoftXAudio2::CreateSubmixVoice(IXAudio2SubmixVoice **out, UINT32 channels, UINT32 rate, UINT32 flags, UINT32 stage,
                                       const XAUDIO2_VOICE_SENDS *sends, const XAUDIO2_EFFECT_CHAIN *chain)
{
    if (!out)
        return E_POINTER;
    if (channels < 1 || channels > XAUDIO2_MAX_AUDIO_CHANNELS || rate < XAUDIO2_MIN_SAMPLE_RATE || rate > XAUDIO2_MAX_SAMPLE_RATE)
        return XAUDIO2_E_INVALID_CALL;
    std::lock_guard<std::recursive_mutex> lock(m_lock);
    if (!m_master)
        return XAUDIO2_E_INVALID_CALL;
    auto *v = new SubmixVoiceImpl();
    v->type = VoiceType::Submix;
    v->creationFlags = flags;
    v->inputChannels = channels;
    v->inputRate = rate;
    v->stage = stage;
    Attach(v, static_cast<IXAudio2SubmixVoice *>(v));
    HRESULT hr = ApplySends(*v, sends);
    if (hr == S_OK)
        hr = ApplyEffects(*v, chain);
    if (hr != S_OK)
    {
        Detach(v);
        delete v;
        return hr;
    }
    *out = v;
    return S_OK;
}

HRESULT SoftXAudio2::CreateMasteringVoice(IXAudio2MasteringVoice **out, UINT32 channels, UINT32 rate, UINT32 flags, UINT32 deviceIndex,
                                          const XAUDIO2_EFFECT_CHAIN *chain)
{
    if (!out)
        return E_POINTER;
    if (deviceIndex != 0)
        return XAUDIO2_E_INVALID_CALL;
    if (channels == XAUDIO2_DEFAULT_CHANNELS)
        channels = 2;
    if (rate == XAUDIO2_DEFAULT_SAMPLERATE)
        rate = 48000;
    if (channels < 1 || channels > 8 || rate < XAUDIO2_MIN_SAMPLE_RATE || rate > XAUDIO2_MAX_SAMPLE_RATE)
        return XAUDIO2_E_INVALID_CALL;
    std::lock_guard lifecycle(m_lifecycleLock);
    std::lock_guard<std::recursive_mutex> lock(m_lock);
    if (m_master)
        return XAUDIO2_E_INVALID_CALL;
    auto *v = new MasteringVoiceImpl();
    v->type = VoiceType::Master;
    v->creationFlags = flags;
    v->inputChannels = channels;
    v->inputRate = rate;
    v->stage = 0xFFFFFFFFu;
    Attach(v, static_cast<IXAudio2MasteringVoice *>(v));
    m_master = v;
    HRESULT hr = ApplyEffects(*v, chain);
    if (hr == S_OK && !m_manual)
    {
        audio::StreamDesc desc;
        desc.sampleRate = (int)rate;
        desc.channels = (int)v->OutputChannels();
        desc.bufferFrames = rate / 4; // 250 ms of queue space
        std::string error;
        m_stream = audio::OpenStream(audio::Direction::Playback, desc, &error);
        if (!m_stream)
        {
            fprintf(stderr, "XAudio2 (software): no audio output: %s\n", error.c_str());
            hr = XAUDIO2_E_DEVICE_INVALIDATED;
        }
    }
    if (hr == S_OK)
        hr = StartEngineLocked();
    if (hr != S_OK)
    {
        Detach(v);
        delete v;
        return hr;
    }
    *out = v;
    return S_OK;
}

HRESULT SoftXAudio2::StartEngine()
{
    std::lock_guard lifecycle(m_lifecycleLock);
    std::lock_guard<std::recursive_mutex> lock(m_lock);
    return StartEngineLocked();
}

HRESULT SoftXAudio2::StartEngineLocked()
{
    if (m_manual || !m_master || !m_stream)
        return S_OK;
    if (!m_run)
    {
        try
        {
            m_thread = std::thread([this] { MixLoop(); });
        }
        catch (const std::system_error &)
        {
            return E_FAIL;
        }
        m_run = true;
    }
    m_stream->SetPaused(false);
    m_streamChanged.notify_one();
    return S_OK;
}

void SoftXAudio2::StopEngine()
{
    std::lock_guard lifecycle(m_lifecycleLock);
    {
        std::lock_guard<std::recursive_mutex> lock(m_lock);
        m_run = false;
        if (m_stream)
        {
            m_stream->SetPaused(true);
            m_stream->Clear();
        }
        m_pending.clear();
    }
    m_streamChanged.notify_one();
    if (m_thread.joinable())
        m_thread.join();
}

void SoftXAudio2::MixLoop()
{
    // BO1_SND_STATS=1: every 5 s print the graph size, the cost of a quantum and the device underruns (diagnostics).
    const bool stats = getenv("BO1_SND_STATS") && *getenv("BO1_SND_STATS") == '1';
    using StatClock = std::chrono::steady_clock;
    auto statStart = StatClock::now();
    double mixSeconds = 0.0, mixMax = 0.0;
    unsigned quanta = 0, underruns = 0, lockWaitsSlow = 0;
    bool primed = false;
    for (;;)
    {
        std::vector<PendingCallback> callbacks;
        bool idle = true;
        {
            const auto lockStart = StatClock::now();
            std::unique_lock<std::recursive_mutex> lock(m_lock);
            if (stats && StatClock::now() - lockStart > std::chrono::milliseconds(5))
                ++lockWaitsSlow;
            m_streamChanged.wait(lock, [this] { return !m_run || (m_master && m_stream); });
            if (!m_run)
                return;

            const UINT32 quantum = m_master->inputRate / kQuantumsPerSecond;
            const UINT32 channels = m_master->OutputChannels();
            const size_t queued = m_stream->QueuedFrames();
            if (stats && primed && queued == 0 && m_pending.empty())
                ++underruns;
            if (m_pending.empty() && queued < (size_t)quantum * 4)
            {
                const auto t0 = StatClock::now();
                ProcessQuantum(m_pending, callbacks);
                if (stats)
                {
                    const double s = std::chrono::duration<double>(StatClock::now() - t0).count();
                    mixSeconds += s;
                    mixMax = std::max(mixMax, s);
                    ++quanta;
                    primed = true;
                }
                idle = false;
            }
            if (stats && StatClock::now() - statStart > std::chrono::seconds(5))
            {
                unsigned sources = 0, running = 0, queuedBuffers = 0;
                for (VoiceCore *v : m_voices)
                    if (v->type == VoiceType::Source)
                    {
                        auto *s = static_cast<SourceVoiceImpl *>(static_cast<VoiceMethods<IXAudio2SourceVoice> *>(v));
                        ++sources;
                        running += s->running;
                        queuedBuffers += (unsigned)s->queue.size();
                    }
                fprintf(stderr,
                        "snd_stats: voices %zu sources %u running %u buffers %u | quanta %u mix avg %.3f ms max %.3f ms | "
                        "underruns %u slowlock %u queued %zu\n",
                        m_voices.size(), sources, running, queuedBuffers, quanta, quanta ? mixSeconds * 1000.0 / quanta : 0.0,
                        mixMax * 1000.0, underruns, lockWaitsSlow, queued);
                statStart = StatClock::now();
                mixSeconds = mixMax = 0.0;
                quanta = underruns = lockWaitsSlow = 0;
            }
            if (!m_pending.empty())
            {
                const size_t written = m_stream->Write(std::span<const float>(m_pending.data(), m_pending.size()));
                m_pending.erase(m_pending.begin(), m_pending.begin() + (ptrdiff_t)(written * channels));
                idle = idle && written == 0;
            }
        }
        for (PendingCallback &c : callbacks)
            c.run();
        if (idle)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// Linear-interpolating transfer of a quantum from one voice into another's input, through the send's output matrix.
void SoftXAudio2::SendTo(VoiceCore &from, UINT32 frames, UINT32 fromRate)
{
    const UINT32 srcCh = from.OutputChannels();
    for (const Send &s : from.sends)
    {
        VoiceCore &to = *s.dest;
        const UINT32 dstCh = to.inputChannels;
        const UINT32 dstFrames = to.inputRate / kQuantumsPerSecond;
        // matrix[dst * srcCh + src]
        std::vector<float> matrix;
        if (s.matrix.size() == (size_t)srcCh * dstCh && s.matrixSrc == srcCh && s.matrixDst == dstCh)
            matrix = s.matrix;
        else
        {
            matrix.assign((size_t)srcCh * dstCh, 0.0f);
            if (srcCh == dstCh)
                for (UINT32 c = 0; c < srcCh; ++c)
                    matrix[(size_t)c * srcCh + c] = 1.0f;
            else if (srcCh == 1)
                for (UINT32 d = 0; d < std::min<UINT32>(dstCh, 2); ++d)
                    matrix[d] = 1.0f;
            else if (dstCh == 1)
                for (UINT32 c = 0; c < srcCh && c < 2; ++c)
                    matrix[c] = srcCh == 2 ? 0.5f : 1.0f;
            else
                for (UINT32 c = 0; c < std::min(srcCh, dstCh); ++c)
                    matrix[(size_t)c * srcCh + c] = 1.0f;
        }
        const bool sameRate = fromRate == to.inputRate;
        for (UINT32 j = 0; j < dstFrames; ++j)
        {
            float sample[64];
            if (sameRate && j < frames)
                for (UINT32 c = 0; c < srcCh; ++c)
                    sample[c] = from.work[(size_t)j * srcCh + c];
            else
            {
                const double t = (double)j * frames / dstFrames;
                const UINT32 i0 = std::min<UINT32>((UINT32)t, frames - 1);
                const UINT32 i1 = std::min<UINT32>(i0 + 1, frames - 1);
                const float frac = (float)(t - i0);
                for (UINT32 c = 0; c < srcCh; ++c)
                {
                    const float a = from.work[(size_t)i0 * srcCh + c], b = from.work[(size_t)i1 * srcCh + c];
                    sample[c] = a + (b - a) * frac;
                }
            }
            for (UINT32 d = 0; d < dstCh; ++d)
            {
                float acc = 0.0f;
                for (UINT32 c = 0; c < srcCh; ++c)
                    acc += matrix[(size_t)d * srcCh + c] * sample[c];
                to.input[(size_t)j * dstCh + d] += acc;
            }
        }
    }
}

// Runs one voice's processing stages on the quantum already in `work`, then sends it on.
void SoftXAudio2::MixVoice(VoiceCore &v, UINT32 engineRate, std::vector<PendingCallback> &callbacks)
{
    (void)callbacks;
    const UINT32 rate = v.type == VoiceType::Source ? engineRate : v.inputRate;
    const UINT32 frames = rate / kQuantumsPerSecond;
    UINT32 channels = v.inputChannels;

    for (Effect &e : v.effects)
    {
        XAPO_PROCESS_BUFFER_PARAMETERS in{}, out{};
        in.BufferFlags = out.BufferFlags = XAPO_BUFFER_VALID;
        in.ValidFrameCount = out.ValidFrameCount = frames;
        in.pBuffer = v.work.data();
        if (e.inPlace)
            out.pBuffer = v.work.data();
        else
        {
            e.outBuffer.assign((size_t)frames * e.outChannels, 0.0f);
            out.pBuffer = e.outBuffer.data();
        }
        e.xapo->Process(1, &in, 1, &out, e.enabled ? TRUE : FALSE);
        if (!e.inPlace)
            v.work.swap(e.outBuffer);
        channels = e.outChannels;
    }

    if (v.filterActive && (v.creationFlags & XAUDIO2_VOICE_USEFILTER))
    {
        if (v.filterLow.size() != channels)
        {
            v.filterLow.assign(channels, 0.0f);
            v.filterBand.assign(channels, 0.0f);
        }
        const float f = v.filter.Frequency, q = v.filter.OneOverQ;
        for (UINT32 i = 0; i < frames; ++i)
            for (UINT32 c = 0; c < channels; ++c)
            {
                float &x = v.work[(size_t)i * channels + c];
                v.filterLow[c] += f * v.filterBand[c];
                const float high = x - v.filterLow[c] - q * v.filterBand[c];
                v.filterBand[c] += f * high;
                switch (v.filter.Type)
                {
                case LowPassFilter: x = v.filterLow[c]; break;
                case BandPassFilter: x = v.filterBand[c]; break;
                case HighPassFilter: x = high; break;
                case NotchFilter: x = v.filterLow[c] + high; break;
                }
            }
    }

    if (v.volume != 1.0f || !v.channelVolumes.empty())
        for (UINT32 i = 0; i < frames; ++i)
            for (UINT32 c = 0; c < channels; ++c)
                v.work[(size_t)i * channels + c] *= v.volume * (c < v.channelVolumes.size() ? v.channelVolumes[c] : 1.0f);

    if (v.type != VoiceType::Master)
        SendTo(v, frames, rate);
}

void SoftXAudio2::ProcessQuantum(std::vector<float> &masterOut, std::vector<PendingCallback> &callbacks)
{
    if (!m_master)
        return;
    const UINT32 engineRate = m_master->inputRate;
    std::vector<VoiceCore *> order = m_voices;
    const auto rank = [](const VoiceCore *v) { return v->type == VoiceType::Source ? 0 : (v->type == VoiceType::Submix ? 1 : 2); };
    std::stable_sort(order.begin(), order.end(), [&](const VoiceCore *a, const VoiceCore *b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : a->stage < b->stage;
    });
    for (VoiceCore *v : order)
        if (v->type != VoiceType::Source)
            v->input.assign((size_t)(v->inputRate / kQuantumsPerSecond) * v->inputChannels, 0.0f);

    for (VoiceCore *v : order)
    {
        if (v->type == VoiceType::Source)
        {
            auto *s = static_cast<SourceVoiceImpl *>(static_cast<VoiceMethods<IXAudio2SourceVoice> *>(v));
            if (s->callback)
                callbacks.push_back({[cb = s->callback] { cb->OnVoiceProcessingPassStart(0); }});
            s->Render(engineRate / kQuantumsPerSecond, engineRate, callbacks);
            if (!s->running)
                continue; // a stopped source contributes nothing and runs no effects
        }
        else
            v->work.swap(v->input);
        MixVoice(*v, engineRate, callbacks);
    }

    // The mastering voice's processed signal is the output: clamp to the legal range.
    const UINT32 channels = m_master->OutputChannels();
    const size_t at = masterOut.size();
    masterOut.resize(at + (size_t)(engineRate / kQuantumsPerSecond) * channels);
    for (size_t i = 0; i < (size_t)(engineRate / kQuantumsPerSecond) * channels && i < m_master->work.size(); ++i)
        masterOut[at + i] = std::max(-1.0f, std::min(1.0f, m_master->work[i]));
}

size_t SoftXAudio2::Render(float *out, size_t frames)
{
    std::vector<PendingCallback> callbacks;
    {
        std::lock_guard<std::recursive_mutex> lock(m_lock);
        if (!m_master)
        {
            return 0;
        }
        const UINT32 channels = m_master->OutputChannels();
        while (m_pending.size() < frames * channels)
            ProcessQuantum(m_pending, callbacks);
        memcpy(out, m_pending.data(), frames * channels * sizeof(float));
        m_pending.erase(m_pending.begin(), m_pending.begin() + (ptrdiff_t)(frames * channels));
    }
    for (PendingCallback &c : callbacks)
        c.run();
    return frames;
}
} // namespace

// ====================================================================================================================
// Public entry points
// ====================================================================================================================
HRESULT XAudio2Create(IXAudio2 **ppXAudio2, UINT32, XAUDIO2_PROCESSOR)
{
    if (!ppXAudio2)
        return E_POINTER;
    *ppXAudio2 = new SoftXAudio2();
    return S_OK;
}

void XAudio2Soft_UseManualClock(IXAudio2 *xa2) { static_cast<SoftXAudio2 *>(xa2)->m_manual = true; }

size_t XAudio2Soft_Render(IXAudio2 *xa2, float *out, size_t frames) { return static_cast<SoftXAudio2 *>(xa2)->Render(out, frames); }
