// snd_out_xaudio2_api.h - the XAudio2 2.7 / XAPO API the sound driver uses, declared for non-Windows builds.
//
// src/sound/snd_driver_xaudio2*.cpp is written against XAudio2 (voices, submixes, XAPO effects for the master
// bus, radverb and dynamics). The port keeps that API as the sound interface: on Windows it is the SDK's,
// elsewhere it is this header implemented in software by
// src/sound/xaudio2_soft.cpp (a portable mixer: resampling, ADPCM decode, output matrices, effect chains) that
// writes one float PCM stream to an snd_out backend (src/sound/snd_out.h).
//
// Layouts and constants match the June 2010 SDK headers.
#pragma once
#if defined(_WIN32)
#error "snd_out_xaudio2_api.h is for non-Windows builds; Windows uses the SDK's XAudio2.h"
#endif

#include "../platform/win_types.h"

#define STDMETHODCALLTYPE
#define THIS_
#define THIS void
#define PURE = 0
#define STDMETHOD(m) virtual HRESULT m
#define STDMETHOD_(t, m) virtual t m
#define STDMETHODIMP HRESULT
#define STDMETHODIMP_(t) t
#define DECLSPEC_UUID(x)
#define DECLSPEC_NOVTABLE
#ifndef E_POINTER
#define E_POINTER ((HRESULT)0x80004003)
#endif
#ifndef E_NOINTERFACE
#define E_NOINTERFACE ((HRESULT)0x80004002)
#endif

// __uuidof(T) is MSVC-only; interfaces used with it get an IID_T constant here.
extern const IID IID_IUnknown;
extern const IID IID_IXAPO;
extern const IID IID_IXAPOParameters;
#define __uuidof(T) IID_##T
static inline bool operator==(const GUID &a, const GUID &b) { return memcmp(&a, &b, sizeof(GUID)) == 0; }
static inline bool operator!=(const GUID &a, const GUID &b) { return !(a == b); }

// ----------------------------------------------------------------------------------------------------------------
// Wave formats
// ----------------------------------------------------------------------------------------------------------------
#define WAVE_FORMAT_PCM 0x0001
#define WAVE_FORMAT_ADPCM 0x0002
#define WAVE_FORMAT_IEEE_FLOAT 0x0003
#define WAVE_FORMAT_WMAUDIO2 0x0161
#define WAVE_FORMAT_WMAUDIO3 0x0162
#define WAVE_FORMAT_XMA2 0x0166
#define WAVE_FORMAT_EXTENSIBLE 0xFFFE

typedef struct {
    WAVEFORMATEX Format;
    union {
        WORD wValidBitsPerSample;
        WORD wSamplesPerBlock;
        WORD wReserved;
    } Samples;
    DWORD dwChannelMask;
    GUID SubFormat;
} WAVEFORMATEXTENSIBLE, *PWAVEFORMATEXTENSIBLE;

typedef struct adpcmcoef_tag {
    short iCoef1;
    short iCoef2;
} ADPCMCOEFSET;

typedef struct adpcmwaveformat_tag {
    WAVEFORMATEX wfx;
    WORD wSamplesPerBlock;
    WORD wNumCoef;
    ADPCMCOEFSET aCoef[1];
} ADPCMWAVEFORMAT;

#define SPEAKER_FRONT_LEFT 0x1
#define SPEAKER_FRONT_RIGHT 0x2
#define SPEAKER_FRONT_CENTER 0x4
#define SPEAKER_LOW_FREQUENCY 0x8
#define SPEAKER_BACK_LEFT 0x10
#define SPEAKER_BACK_RIGHT 0x20
#define SPEAKER_SIDE_LEFT 0x200
#define SPEAKER_SIDE_RIGHT 0x400
#define SPEAKER_STEREO (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT)
#define SPEAKER_5POINT1 (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER | SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT)
#define SPEAKER_7POINT1_SURROUND (SPEAKER_5POINT1 | SPEAKER_SIDE_LEFT | SPEAKER_SIDE_RIGHT)

// ----------------------------------------------------------------------------------------------------------------
// XAudio2
// ----------------------------------------------------------------------------------------------------------------
#define XAUDIO2_MAX_BUFFER_BYTES 0x80000000
#define XAUDIO2_MAX_QUEUED_BUFFERS 64
#define XAUDIO2_MAX_AUDIO_CHANNELS 64
#define XAUDIO2_MIN_SAMPLE_RATE 1000
#define XAUDIO2_MAX_SAMPLE_RATE 200000
#define XAUDIO2_MAX_VOLUME_LEVEL 16777216.0f
#define XAUDIO2_MIN_FREQ_RATIO (1 / 1024.0f)
#define XAUDIO2_MAX_FREQ_RATIO 1024.0f
#define XAUDIO2_DEFAULT_FREQ_RATIO 2.0f
#define XAUDIO2_COMMIT_NOW 0
#define XAUDIO2_COMMIT_ALL 0
#define XAUDIO2_NO_LOOP_REGION 0
#define XAUDIO2_LOOP_INFINITE 255
#define XAUDIO2_DEFAULT_CHANNELS 0
#define XAUDIO2_DEFAULT_SAMPLERATE 0

#define XAUDIO2_DEBUG_ENGINE 0x0001
#define XAUDIO2_VOICE_NOPITCH 0x0002
#define XAUDIO2_VOICE_NOSRC 0x0004
#define XAUDIO2_VOICE_USEFILTER 0x0008
#define XAUDIO2_VOICE_MUSIC 0x0010
#define XAUDIO2_PLAY_TAILS 0x0020
#define XAUDIO2_END_OF_STREAM 0x0040
#define XAUDIO2_SEND_USEFILTER 0x0080

#define XAUDIO2_E_INVALID_CALL ((HRESULT)0x88960001)
#define XAUDIO2_E_XMA_DECODER_ERROR ((HRESULT)0x88960002)
#define XAUDIO2_E_XAPO_CREATION_FAILED ((HRESULT)0x88960003)
#define XAUDIO2_E_DEVICE_INVALIDATED ((HRESULT)0x88960004)

typedef enum XAUDIO2_WINDOWS_PROCESSOR_SPECIFIER {
    Processor1 = 0x00000001, Processor2 = 0x00000002, Processor3 = 0x00000004, Processor4 = 0x00000008,
    Processor5 = 0x00000010, Processor6 = 0x00000020, Processor7 = 0x00000040, Processor8 = 0x00000080,
    XAUDIO2_ANY_PROCESSOR = 0xffffffff,
    XAUDIO2_DEFAULT_PROCESSOR = XAUDIO2_ANY_PROCESSOR
} XAUDIO2_WINDOWS_PROCESSOR_SPECIFIER, XAUDIO2_PROCESSOR;

typedef enum XAUDIO2_DEVICE_ROLE {
    NotDefaultDevice = 0x0, DefaultConsoleDevice = 0x1, DefaultMultimediaDevice = 0x2,
    DefaultCommunicationsDevice = 0x4, DefaultGameDevice = 0x8, GlobalDefaultDevice = 0xf,
    InvalidDeviceRole = ~GlobalDefaultDevice
} XAUDIO2_DEVICE_ROLE;

typedef struct XAUDIO2_DEVICE_DETAILS {
    WCHAR DeviceID[256];
    WCHAR DisplayName[256];
    XAUDIO2_DEVICE_ROLE Role;
    WAVEFORMATEXTENSIBLE OutputFormat;
} XAUDIO2_DEVICE_DETAILS;

typedef struct XAUDIO2_VOICE_DETAILS {
    UINT32 CreationFlags;
    UINT32 InputChannels;
    UINT32 InputSampleRate;
} XAUDIO2_VOICE_DETAILS;

struct IXAudio2Voice;

typedef struct XAUDIO2_SEND_DESCRIPTOR {
    UINT32 Flags;
    IXAudio2Voice *pOutputVoice;
} XAUDIO2_SEND_DESCRIPTOR;

typedef struct XAUDIO2_VOICE_SENDS {
    UINT32 SendCount;
    XAUDIO2_SEND_DESCRIPTOR *pSends;
} XAUDIO2_VOICE_SENDS;

typedef struct XAUDIO2_EFFECT_DESCRIPTOR {
    IUnknown *pEffect;
    BOOL InitialState;
    UINT32 OutputChannels;
} XAUDIO2_EFFECT_DESCRIPTOR;

typedef struct XAUDIO2_EFFECT_CHAIN {
    UINT32 EffectCount;
    XAUDIO2_EFFECT_DESCRIPTOR *pEffectDescriptors;
} XAUDIO2_EFFECT_CHAIN;

typedef enum XAUDIO2_FILTER_TYPE { LowPassFilter, BandPassFilter, HighPassFilter, NotchFilter } XAUDIO2_FILTER_TYPE;

typedef struct XAUDIO2_FILTER_PARAMETERS {
    XAUDIO2_FILTER_TYPE Type;
    float Frequency;
    float OneOverQ;
} XAUDIO2_FILTER_PARAMETERS;

typedef struct XAUDIO2_BUFFER {
    UINT32 Flags;
    UINT32 AudioBytes;
    const BYTE *pAudioData;
    UINT32 PlayBegin;
    UINT32 PlayLength;
    UINT32 LoopBegin;
    UINT32 LoopLength;
    UINT32 LoopCount;
    void *pContext;
} XAUDIO2_BUFFER;

typedef struct XAUDIO2_BUFFER_WMA {
    const UINT32 *pDecodedPacketCumulativeBytes;
    UINT32 PacketCount;
} XAUDIO2_BUFFER_WMA;

typedef struct XAUDIO2_VOICE_STATE {
    void *pCurrentBufferContext;
    UINT32 BuffersQueued;
    UINT64 SamplesPlayed;
} XAUDIO2_VOICE_STATE;

typedef struct XAUDIO2_PERFORMANCE_DATA {
    UINT64 AudioCyclesSinceLastQuery;
    UINT64 TotalCyclesSinceLastQuery;
    UINT32 MinimumCyclesPerQuantum;
    UINT32 MaximumCyclesPerQuantum;
    UINT32 MemoryUsageInBytes;
    UINT32 CurrentLatencyInSamples;
    UINT32 GlitchesSinceEngineStarted;
    UINT32 ActiveSourceVoiceCount;
    UINT32 TotalSourceVoiceCount;
    UINT32 ActiveSubmixVoiceCount;
    UINT32 ActiveResamplerCount;
    UINT32 ActiveMatrixMixCount;
    UINT32 ActiveXmaSourceVoices;
    UINT32 ActiveXmaStreams;
} XAUDIO2_PERFORMANCE_DATA;

typedef struct XAUDIO2_DEBUG_CONFIGURATION {
    UINT32 TraceMask;
    UINT32 BreakMask;
    BOOL LogThreadID;
    BOOL LogFileline;
    BOOL LogFunctionName;
    BOOL LogTiming;
} XAUDIO2_DEBUG_CONFIGURATION;

struct IXAudio2VoiceCallback {
    virtual void OnVoiceProcessingPassStart(UINT32 BytesRequired) {}
    virtual void OnVoiceProcessingPassEnd() {}
    virtual void OnStreamEnd() {}
    virtual void OnBufferStart(void *pBufferContext) {}
    virtual void OnBufferEnd(void *pBufferContext) {}
    virtual void OnLoopEnd(void *pBufferContext) {}
    virtual void OnVoiceError(void *pBufferContext, HRESULT Error) {}
};

struct IXAudio2EngineCallback {
    virtual void OnProcessingPassStart() {}
    virtual void OnProcessingPassEnd() {}
    virtual void OnCriticalError(HRESULT Error) {}
};

struct IXAudio2Voice {
    virtual void GetVoiceDetails(XAUDIO2_VOICE_DETAILS *pVoiceDetails) = 0;
    virtual HRESULT SetOutputVoices(const XAUDIO2_VOICE_SENDS *pSendList) = 0;
    virtual HRESULT SetEffectChain(const XAUDIO2_EFFECT_CHAIN *pEffectChain) = 0;
    virtual HRESULT EnableEffect(UINT32 EffectIndex, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual HRESULT DisableEffect(UINT32 EffectIndex, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual void GetEffectState(UINT32 EffectIndex, BOOL *pEnabled) = 0;
    virtual HRESULT SetEffectParameters(UINT32 EffectIndex, const void *pParameters, UINT32 ParametersByteSize, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual HRESULT GetEffectParameters(UINT32 EffectIndex, void *pParameters, UINT32 ParametersByteSize) = 0;
    virtual HRESULT SetFilterParameters(const XAUDIO2_FILTER_PARAMETERS *pParameters, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual void GetFilterParameters(XAUDIO2_FILTER_PARAMETERS *pParameters) = 0;
    virtual HRESULT SetOutputFilterParameters(IXAudio2Voice *pDestinationVoice, const XAUDIO2_FILTER_PARAMETERS *pParameters, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual void GetOutputFilterParameters(IXAudio2Voice *pDestinationVoice, XAUDIO2_FILTER_PARAMETERS *pParameters) = 0;
    virtual HRESULT SetVolume(float Volume, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual void GetVolume(float *pVolume) = 0;
    virtual HRESULT SetChannelVolumes(UINT32 Channels, const float *pVolumes, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual void GetChannelVolumes(UINT32 Channels, float *pVolumes) = 0;
    virtual HRESULT SetOutputMatrix(IXAudio2Voice *pDestinationVoice, UINT32 SourceChannels, UINT32 DestinationChannels, const float *pLevelMatrix, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual void GetOutputMatrix(IXAudio2Voice *pDestinationVoice, UINT32 SourceChannels, UINT32 DestinationChannels, float *pLevelMatrix) = 0;
    virtual void DestroyVoice() = 0;
};

struct IXAudio2SourceVoice : IXAudio2Voice {
    virtual HRESULT Start(UINT32 Flags = 0, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual HRESULT Stop(UINT32 Flags = 0, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual HRESULT SubmitSourceBuffer(const XAUDIO2_BUFFER *pBuffer, const XAUDIO2_BUFFER_WMA *pBufferWMA = nullptr) = 0;
    virtual HRESULT FlushSourceBuffers() = 0;
    virtual HRESULT Discontinuity() = 0;
    virtual HRESULT ExitLoop(UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual void GetState(XAUDIO2_VOICE_STATE *pVoiceState) = 0;
    virtual HRESULT SetFrequencyRatio(float Ratio, UINT32 OperationSet = XAUDIO2_COMMIT_NOW) = 0;
    virtual void GetFrequencyRatio(float *pRatio) = 0;
    virtual HRESULT SetSourceSampleRate(UINT32 NewSourceSampleRate) = 0;
};

struct IXAudio2SubmixVoice : IXAudio2Voice {};
struct IXAudio2MasteringVoice : IXAudio2Voice {};

struct IXAudio2 : IUnknown {
    virtual HRESULT GetDeviceCount(UINT32 *pCount) = 0;
    virtual HRESULT GetDeviceDetails(UINT32 Index, XAUDIO2_DEVICE_DETAILS *pDeviceDetails) = 0;
    virtual HRESULT Initialize(UINT32 Flags = 0, XAUDIO2_PROCESSOR XAudio2Processor = XAUDIO2_DEFAULT_PROCESSOR) = 0;
    virtual HRESULT RegisterForCallbacks(IXAudio2EngineCallback *pCallback) = 0;
    virtual void UnregisterForCallbacks(IXAudio2EngineCallback *pCallback) = 0;
    virtual HRESULT CreateSourceVoice(IXAudio2SourceVoice **ppSourceVoice, const WAVEFORMATEX *pSourceFormat, UINT32 Flags = 0,
                                      float MaxFrequencyRatio = XAUDIO2_DEFAULT_FREQ_RATIO, IXAudio2VoiceCallback *pCallback = nullptr,
                                      const XAUDIO2_VOICE_SENDS *pSendList = nullptr, const XAUDIO2_EFFECT_CHAIN *pEffectChain = nullptr) = 0;
    virtual HRESULT CreateSubmixVoice(IXAudio2SubmixVoice **ppSubmixVoice, UINT32 InputChannels, UINT32 InputSampleRate, UINT32 Flags = 0,
                                      UINT32 ProcessingStage = 0, const XAUDIO2_VOICE_SENDS *pSendList = nullptr,
                                      const XAUDIO2_EFFECT_CHAIN *pEffectChain = nullptr) = 0;
    virtual HRESULT CreateMasteringVoice(IXAudio2MasteringVoice **ppMasteringVoice, UINT32 InputChannels = XAUDIO2_DEFAULT_CHANNELS,
                                         UINT32 InputSampleRate = XAUDIO2_DEFAULT_SAMPLERATE, UINT32 Flags = 0, UINT32 DeviceIndex = 0,
                                         const XAUDIO2_EFFECT_CHAIN *pEffectChain = nullptr) = 0;
    virtual HRESULT StartEngine() = 0;
    virtual void StopEngine() = 0;
    virtual HRESULT CommitChanges(UINT32 OperationSet) = 0;
    virtual void GetPerformanceData(XAUDIO2_PERFORMANCE_DATA *pPerfData) = 0;
    virtual void SetDebugConfiguration(const XAUDIO2_DEBUG_CONFIGURATION *pDebugConfiguration, void *pReserved = nullptr) = 0;
};

// Implemented by src/sound/xaudio2_soft.cpp.
HRESULT XAudio2Create(IXAudio2 **ppXAudio2, UINT32 Flags = 0, XAUDIO2_PROCESSOR XAudio2Processor = XAUDIO2_DEFAULT_PROCESSOR);

// ----------------------------------------------------------------------------------------------------------------
// XAPO
// ----------------------------------------------------------------------------------------------------------------
#define XAPO_MIN_CHANNELS 1
#define XAPO_MAX_CHANNELS 64
#define XAPO_MIN_FRAMERATE 1000
#define XAPO_MAX_FRAMERATE 200000
#define XAPO_REGISTRATION_STRING_LENGTH 256

#define XAPO_FLAG_CHANNELS_MUST_MATCH 0x00000001
#define XAPO_FLAG_FRAMERATE_MUST_MATCH 0x00000002
#define XAPO_FLAG_BITSPERSAMPLE_MUST_MATCH 0x00000004
#define XAPO_FLAG_BUFFERCOUNT_MUST_MATCH 0x00000008
#define XAPO_FLAG_INPLACE_SUPPORTED 0x00000010
#define XAPO_FLAG_INPLACE_REQUIRED 0x00000020
#define XAPOBASE_DEFAULT_FORMAT_TAG WAVE_FORMAT_IEEE_FLOAT
#define XAPOBASE_DEFAULT_FORMAT_BITSPERSAMPLE 32
#define XAPOBASE_DEFAULT_FLAG (XAPO_FLAG_CHANNELS_MUST_MATCH | XAPO_FLAG_FRAMERATE_MUST_MATCH | XAPO_FLAG_BITSPERSAMPLE_MUST_MATCH | XAPO_FLAG_BUFFERCOUNT_MUST_MATCH | XAPO_FLAG_INPLACE_SUPPORTED)
#define XAPOBASE_DEFAULT_BUFFER_COUNT 1

typedef struct XAPO_REGISTRATION_PROPERTIES {
    CLSID clsid;
    WCHAR FriendlyName[XAPO_REGISTRATION_STRING_LENGTH];
    WCHAR CopyrightInfo[XAPO_REGISTRATION_STRING_LENGTH];
    UINT32 MajorVersion;
    UINT32 MinorVersion;
    UINT32 Flags;
    UINT32 MinInputBufferCount;
    UINT32 MaxInputBufferCount;
    UINT32 MinOutputBufferCount;
    UINT32 MaxOutputBufferCount;
} XAPO_REGISTRATION_PROPERTIES;

typedef struct XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS {
    const WAVEFORMATEX *pFormat;
    UINT32 MaxFrameCount;
} XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS;

typedef enum XAPO_BUFFER_FLAGS { XAPO_BUFFER_SILENT, XAPO_BUFFER_VALID } XAPO_BUFFER_FLAGS;

typedef struct XAPO_PROCESS_BUFFER_PARAMETERS {
    void *pBuffer;
    XAPO_BUFFER_FLAGS BufferFlags;
    UINT32 ValidFrameCount;
} XAPO_PROCESS_BUFFER_PARAMETERS;

struct IXAPO : IUnknown {
    virtual HRESULT GetRegistrationProperties(XAPO_REGISTRATION_PROPERTIES **ppRegistrationProperties) = 0;
    virtual HRESULT IsInputFormatSupported(const WAVEFORMATEX *pOutputFormat, const WAVEFORMATEX *pRequestedInputFormat, WAVEFORMATEX **ppSupportedInputFormat) = 0;
    virtual HRESULT IsOutputFormatSupported(const WAVEFORMATEX *pInputFormat, const WAVEFORMATEX *pRequestedOutputFormat, WAVEFORMATEX **ppSupportedOutputFormat) = 0;
    virtual HRESULT Initialize(const void *pData, UINT32 DataByteSize) = 0;
    virtual void Reset() = 0;
    virtual HRESULT LockForProcess(UINT32 InputLockedParameterCount, const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *pInputLockedParameters,
                                   UINT32 OutputLockedParameterCount, const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *pOutputLockedParameters) = 0;
    virtual void UnlockForProcess() = 0;
    virtual void Process(UINT32 InputProcessParameterCount, const XAPO_PROCESS_BUFFER_PARAMETERS *pInputProcessParameters,
                         UINT32 OutputProcessParameterCount, XAPO_PROCESS_BUFFER_PARAMETERS *pOutputProcessParameters, BOOL IsEnabled) = 0;
    virtual UINT32 CalcInputFrames(UINT32 OutputFrameCount) = 0;
    virtual UINT32 CalcOutputFrames(UINT32 InputFrameCount) = 0;
};

struct IXAPOParameters : IUnknown {
    virtual void SetParameters(const void *pParameters, UINT32 ParameterByteSize) = 0;
    virtual void GetParameters(void *pParameters, UINT32 ParameterByteSize) = 0;
};

// The SDK's XAPO helper base class (XAPOBase.lib), reimplemented in xaudio2_soft.cpp with the same behaviour.
class CXAPOBase : public IXAPO {
  private:
    const XAPO_REGISTRATION_PROPERTIES *m_pRegistrationProperties;
    void *m_pfnMatrixMixFunction;
    float *m_pfl32MatrixCoefficients;
    UINT32 m_nSrcFormatType;
    BOOL m_fIsScalarMatrix;
    BOOL m_fIsLocked;

  protected:
    LONG m_lReferenceCount;

    virtual HRESULT ValidateFormatDefault(WAVEFORMATEX *pFormat, BOOL fOverwrite);
    virtual HRESULT ValidateFormatPair(const WAVEFORMATEX *pSupportedFormat, WAVEFORMATEX *pRequestedFormat, BOOL fOverwrite);
    virtual void ProcessThru(void *pInputBuffer, float *pOutputBuffer, UINT32 FrameCount, WORD InputChannelCount,
                             WORD OutputChannelCount, BOOL MixWithOutput);
    const XAPO_REGISTRATION_PROPERTIES *GetRegistrationPropertiesInternal() { return m_pRegistrationProperties; }
    BOOL IsLocked() { return m_fIsLocked; }

  public:
    CXAPOBase(const XAPO_REGISTRATION_PROPERTIES *pRegistrationProperties);
    virtual ~CXAPOBase();

    HRESULT QueryInterface(REFIID riid, void **ppInterface) override;
    ULONG AddRef() override;
    ULONG Release() override;

    HRESULT GetRegistrationProperties(XAPO_REGISTRATION_PROPERTIES **ppRegistrationProperties) override;
    HRESULT IsInputFormatSupported(const WAVEFORMATEX *pOutputFormat, const WAVEFORMATEX *pRequestedInputFormat, WAVEFORMATEX **ppSupportedInputFormat) override;
    HRESULT IsOutputFormatSupported(const WAVEFORMATEX *pInputFormat, const WAVEFORMATEX *pRequestedOutputFormat, WAVEFORMATEX **ppSupportedOutputFormat) override;
    HRESULT Initialize(const void *pData, UINT32 DataByteSize) override;
    void Reset() override {}
    HRESULT LockForProcess(UINT32 InputLockedParameterCount, const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *pInputLockedParameters,
                           UINT32 OutputLockedParameterCount, const XAPO_LOCKFORPROCESS_BUFFER_PARAMETERS *pOutputLockedParameters) override;
    void UnlockForProcess() override;
    UINT32 CalcInputFrames(UINT32 OutputFrameCount) override { return OutputFrameCount; }
    UINT32 CalcOutputFrames(UINT32 InputFrameCount) override { return InputFrameCount; }
};

// COM runtime pieces the driver calls; no COM apartment exists off Windows.
#define COINIT_MULTITHREADED 0x0
#define COINIT_APARTMENTTHREADED 0x2
static inline HRESULT CoInitializeEx(void *, DWORD) { return S_OK; }
static inline HRESULT CoInitialize(void *) { return S_OK; }
static inline void CoUninitialize() {}
HRESULT CLSIDFromString(const wchar_t *str, CLSID *clsid);

// CoTaskMem*, used by XAPO format negotiation.
void *CoTaskMemAlloc(SIZE_T cb);
void CoTaskMemFree(void *pv);
