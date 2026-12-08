// play_snd_out.cpp - voice chat playback through the portable audio layer. Replaces play_dsound.cpp off Windows: the
// same functions, with an audio output stream where DirectSound had a streaming sound buffer.
//
// The jitter-buffer behaviour is the original's: a sample starts playing once COMFORTABLE_BUFFER_AMOUNT bytes are queued
// and stops again (to rebuffer) when the queue runs dry. DirectSound's +-1 % playback-rate trim that kept the queue near
// that level has no counterpart on this layer; a queue that overfills simply refuses further data.
#include "play_dsound.h"
#include "record_dsound.h"
#include "snd_out_voice.h"
#include <qcommon/common.h>
#include <snd_out/snd_out.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

bool dsoundplay_initialized;

int COMFORTABLE_BUFFER_AMOUNT = 6000;
unsigned int g_sound_playBufferSize = 51200u;

namespace
{
std::mutex g_playLock;
std::unordered_map<dsound_sample_t *, std::unique_ptr<audio::Stream>> g_playStreams;

size_t BytesPerFrame(const dsound_sample_t *sample) { return 2 * (size_t)std::max(1, sample->channels); }
} // namespace

void SndOutVoice_ReleasePlayback(dsound_sample_t *sample)
{
    std::lock_guard<std::mutex> lock(g_playLock);
    g_playStreams.erase(sample);
    sample->playing = false;
    sample->bytesBuffered = 0;
}

int __cdecl DSound_GetBytesLeft(dsound_sample_t *sample) { return sample->bytesBuffered; }

unsigned int __cdecl DSound_UpdateSample(dsound_sample_t *sample, char *data, signed int data_len)
{
    if (!dsoundplay_initialized)
        return (unsigned int)-1;
    if (data_len <= 0)
        return 0;
    std::lock_guard<std::mutex> lock(g_playLock);
    auto it = g_playStreams.find(sample);
    if (it == g_playStreams.end())
        return (unsigned int)-1;
    audio::Stream &stream = *it->second;
    const size_t frameBytes = BytesPerFrame(sample);
    const size_t frames = (size_t)data_len / frameBytes;
    if (frames == 0)
        return 0;
    const int channels = std::max(1, sample->channels);
    std::vector<float> samples(frames * channels);
    const int16_t *pcm = reinterpret_cast<const int16_t *>(data);
    for (size_t i = 0; i < samples.size(); ++i)
        samples[i] = (float)pcm[i] * (1.0f / 32768.0f) * ((float)sample->volume / 255.0f);
    const size_t written = stream.Write(std::span<const float>(samples.data(), samples.size()));
    sample->bytesBuffered = (int)(stream.QueuedFrames() * frameBytes);
    return (unsigned int)(written * frameBytes); // the bytes the queue accepted; the caller keeps the rest
}

bool __cdecl DSound_BufferUnderrunOccurred(dsound_sample_t *sample) { return sample->bytesBuffered <= 0; }

void __cdecl DSound_HandleBufferUnderrun(dsound_sample_t *sample)
{
    auto it = g_playStreams.find(sample);
    if (it != g_playStreams.end())
    {
        it->second->SetPaused(true);
        it->second->Clear();
    }
    sample->playing = false;
    sample->bytesBuffered = 0;
}

void __cdecl DSound_SampleFrame(dsound_sample_t *sample)
{
    if (!dsoundplay_initialized)
        return;
    std::lock_guard<std::mutex> lock(g_playLock);
    auto it = g_playStreams.find(sample);
    if (it == g_playStreams.end())
        return;
    audio::Stream &stream = *it->second;
    sample->bytesBuffered = (int)(stream.QueuedFrames() * BytesPerFrame(sample));
    if (!sample->playing && sample->bytesBuffered >= COMFORTABLE_BUFFER_AMOUNT)
    {
        if (!stream.SetPaused(false))
        {
            Com_Printf(9, "Error: Failed to start the voice playback stream\n");
            return;
        }
        sample->playing = true;
        sample->playMode = 2;
    }
    else if (sample->playing && DSound_BufferUnderrunOccurred(sample))
        DSound_HandleBufferUnderrun(sample); // ran dry: stop and rebuffer
}

dsound_sample_t *__cdecl DSound_NewSample()
{
    if (!dsoundplay_initialized)
        return nullptr;
    dsound_sample_t *sample = DSOUNDRecord_NewSample();
    sample->dwBufferSize = g_sound_playBufferSize;
    audio::StreamDesc desc;
    desc.sampleRate = sample->frequency;
    desc.channels = std::max(1, sample->channels);
    desc.bufferFrames = std::max<size_t>(1, g_sound_playBufferSize / BytesPerFrame(sample));
    std::string error;
    std::unique_ptr<audio::Stream> stream = audio::OpenStream(audio::Direction::Playback, desc, &error);
    if (!stream)
    {
        Com_Printf(9, "Error: Failed to create the voice playback stream: %s\n", error.c_str());
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_playLock);
    g_playStreams[sample] = std::move(stream);
    return sample;
}

char __cdecl DSound_StopSample(dsound_sample_t *sample)
{
    if (!dsoundplay_initialized || !sample->playing)
        return 0;
    std::lock_guard<std::mutex> lock(g_playLock);
    auto it = g_playStreams.find(sample);
    if (it != g_playStreams.end())
    {
        it->second->SetPaused(true);
        it->second->Clear();
    }
    sample->stopPosition = -1;
    sample->channel = -1;
    sample->playing = false;
    sample->bytesBuffered = 0;
    return 1;
}

int __cdecl DSound_Init(bool, HWND__ *)
{
    dsoundplay_initialized = true; // output devices are opened per sample, in DSound_NewSample
    return 1;
}

void __cdecl DSound_Shutdown()
{
    std::lock_guard<std::mutex> lock(g_playLock);
    g_playStreams.clear();
    dsoundplay_initialized = false;
}
