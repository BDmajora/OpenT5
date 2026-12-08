// record_snd_out.cpp - voice chat recording through the portable audio layer. Replaces record_dsound.cpp off Windows:
// the same functions and globals, with an audio capture stream where DirectSound had a capture buffer.
//
// DSOUNDRecord_Frame() drains whatever the capture stream holds and hands it to the recording callback as 16-bit PCM
// (audioSample_t), exactly as the DirectSound version did from its capture buffer.
#include "record_dsound.h"
#include "record.h"
#include "snd_out_voice.h"
#include <qcommon/common.h>
#include <snd_out/snd_out.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

bool g_recording_initialized;

int g_sound_channels = 1;
int g_sound_recordFrequency = 8192;
int g_sound_recordBufferSize = 51200;
int g_sound_recordVolume = 255;

bool g_currently_recording;

dsound_sample_t *g_current_sample;
dsound_sample_t *s_recordingSamplePtr;

dsound_sample_t s_recordingSamples[33];

namespace
{
std::mutex g_captureLock;
std::unordered_map<dsound_sample_t *, std::unique_ptr<audio::Stream>> g_captureStreams;
} // namespace

void __cdecl DSOUNDRecord_UpdateSample(dsound_sample_t *pRecSample)
{
    if (!g_recording_initialized || !pRecSample)
        return;
    std::unique_lock<std::mutex> lock(g_captureLock);
    auto it = g_captureStreams.find(pRecSample);
    if (it == g_captureStreams.end())
        return;
    audio::Stream &stream = *it->second;
    const int channels = std::max(1, g_sound_channels);
    const size_t frames = stream.QueuedFrames();
    if (frames == 0)
        return;
    std::vector<float> samples(frames * channels);
    const size_t got = stream.Read(std::span<float>(samples.data(), samples.size()));
    lock.unlock(); // the callback may start or stop recording
    if (got == 0)
        return;
    std::vector<int16_t> pcm(got * channels);
    for (size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = (int16_t)std::lrintf(std::max(-1.0f, std::min(1.0f, samples[i])) * 32767.0f);

    audioSample_t audioSample;
    audioSample.stereo = channels > 1;
    audioSample.bytesPerSample = 2;
    audioSample.frequency = g_sound_recordFrequency;
    audioSample.sampleOffset = 0;
    audioSample.channels = g_sound_channels;
    audioSample.lengthInSamples = (int)got;
    audioSample.lengthInBytes = (int)(pcm.size() * sizeof(int16_t));
    audioSample.buffer = reinterpret_cast<unsigned __int8 *>(pcm.data());
    if (current_audioCallback)
        current_audioCallback(&audioSample);
}

void __cdecl DSOUNDRecord_Frame()
{
    if (g_recording_initialized && g_currently_recording && g_current_sample)
        DSOUNDRecord_UpdateSample(g_current_sample);
}

dsound_sample_t *__cdecl DSOUNDRecord_NewSample()
{
    iassert(s_recordingSamplePtr - s_recordingSamples <= 33);
    dsound_sample_t *pRecSample = s_recordingSamplePtr++;
    memset((unsigned __int8 *)pRecSample, 0, sizeof(dsound_sample_t));
    pRecSample->frequency = g_sound_recordFrequency;
    pRecSample->volume = g_sound_recordVolume;
    pRecSample->pan = 128;
    pRecSample->channels = g_sound_channels;
    pRecSample->stopPosition = -1;
    pRecSample->playMode = 2;
    return pRecSample;
}

int __cdecl DSOUNDRecord_DestroySample(dsound_sample_t *pRecSample)
{
    if (!g_recording_initialized)
        return 0;
    SndOutVoice_ReleasePlayback(pRecSample);
    return 1;
}

HRESULT __cdecl DSOUNDRecord_Start(dsound_sample_t *pRecSample)
{
    if (!g_recording_initialized || !pRecSample)
        return -1;
    audio::StreamDesc desc;
    desc.sampleRate = g_sound_recordFrequency;
    desc.channels = std::max(1, g_sound_channels);
    desc.bufferFrames = (size_t)std::max(1, g_sound_recordBufferSize / (2 * desc.channels));
    std::string error;
    std::unique_ptr<audio::Stream> stream = audio::OpenStream(audio::Direction::Capture, desc, &error);
    if (!stream || !stream->SetPaused(false))
    {
        Com_PrintError(9, "error: Failed to start the capture stream: %s\n", error.c_str());
        return -1;
    }
    {
        std::lock_guard<std::mutex> lock(g_captureLock);
        g_captureStreams[pRecSample] = std::move(stream);
    }
    pRecSample->dwCaptureOffset = 0;
    pRecSample->dwBufferSize = (unsigned int)g_sound_recordBufferSize;
    g_current_sample = pRecSample;
    g_currently_recording = true;
    return 0;
}

HRESULT __cdecl DSOUNDRecord_Stop(dsound_sample_t *pRecSample)
{
    if (!g_recording_initialized || !pRecSample)
        return -1;
    std::lock_guard<std::mutex> lock(g_captureLock);
    auto it = g_captureStreams.find(pRecSample);
    if (it == g_captureStreams.end())
        return -1;
    g_captureStreams.erase(it);
    if (g_current_sample == pRecSample)
    {
        g_current_sample = nullptr;
        g_currently_recording = false;
    }
    return 0;
}

int __cdecl DSOUNDRecord_Init(bool)
{
    s_recordingSamplePtr = s_recordingSamples;
    g_recording_initialized = true; // devices are opened per recording, in DSOUNDRecord_Start
    return 1;
}

void __cdecl DSOUNDRecord_Shutdown()
{
    std::lock_guard<std::mutex> lock(g_captureLock);
    g_captureStreams.clear();
    g_current_sample = nullptr;
    g_currently_recording = false;
}
