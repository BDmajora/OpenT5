#include "snd_out.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>

#include <algorithm>
#include <array>
#include <limits>
#include <vector>

namespace audio
{
namespace
{

class StreamLock
{
public:
    explicit StreamLock(SDL_AudioStream *stream) : stream(SDL_LockAudioStream(stream) ? stream : nullptr) {}
    ~StreamLock()
    {
        if (stream)
            SDL_UnlockAudioStream(stream);
    }
    explicit operator bool() const { return stream != nullptr; }

    StreamLock(const StreamLock &) = delete;
    StreamLock &operator=(const StreamLock &) = delete;

private:
    SDL_AudioStream *stream;
};

class SDLStream final : public Stream
{
public:
    SDLStream(Direction direction, const StreamDesc &desc)
        : m_direction(direction), m_channels(desc.channels), m_capacity(desc.bufferFrames),
          m_recorded(direction == Direction::Capture ? m_capacity * m_channels : 0)
    {
    }

    ~SDLStream() override
    {
        if (m_stream)
            SDL_DestroyAudioStream(m_stream);
        if (m_initialized)
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    bool Open(int sampleRate)
    {
        m_initialized = SDL_InitSubSystem(SDL_INIT_AUDIO);
        if (!m_initialized)
            return false;
        SDL_AudioSpec spec{};
        spec.format = SDL_AUDIO_F32;
        spec.channels = static_cast<int>(m_channels);
        spec.freq = sampleRate;
        const bool capture = m_direction == Direction::Capture;
        m_stream = SDL_OpenAudioDeviceStream(capture ? SDL_AUDIO_DEVICE_DEFAULT_RECORDING : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                            &spec, capture ? Receive : nullptr, this);
        return m_stream != nullptr;
    }

    bool SetPaused(bool paused) override
    {
        return paused ? SDL_PauseAudioStreamDevice(m_stream) : SDL_ResumeAudioStreamDevice(m_stream);
    }

    bool Clear() override
    {
        const StreamLock lock(m_stream);
        if (!lock || !SDL_ClearAudioStream(m_stream))
            return false;
        m_readFrame = m_recordedFrames = 0;
        return true;
    }

    size_t QueuedFrames() const override
    {
        const StreamLock lock(m_stream);
        if (!lock)
            return 0;
        if (m_direction == Direction::Capture)
            return m_recordedFrames;
        return PlaybackFrames();
    }

    size_t Write(std::span<const float> samples) override
    {
        if (m_direction != Direction::Playback || samples.size() % m_channels)
            return 0;
        const StreamLock lock(m_stream);
        if (!lock)
            return 0;
        const auto frames = std::min(samples.size() / m_channels, m_capacity - PlaybackFrames());
        if (!frames || !SDL_PutAudioStreamData(m_stream, samples.data(), static_cast<int>(frames * FrameBytes())))
            return 0;
        return frames;
    }

    size_t Read(std::span<float> samples) override
    {
        if (m_direction != Direction::Capture || samples.empty() || samples.size() % m_channels)
            return 0;
        const StreamLock lock(m_stream);
        if (!lock)
            return 0;
        const size_t frames = std::min(samples.size() / m_channels, m_recordedFrames);
        const size_t first = std::min(frames, m_capacity - m_readFrame);
        std::copy_n(m_recorded.data() + m_readFrame * m_channels, first * m_channels, samples.data());
        std::copy_n(m_recorded.data(), (frames - first) * m_channels, samples.data() + first * m_channels);
        m_readFrame = (m_readFrame + frames) % m_capacity;
        m_recordedFrames -= frames;
        return frames;
    }

private:
    size_t FrameBytes() const { return m_channels * sizeof(float); }

    size_t PlaybackFrames() const
    {
        const int bytes = SDL_GetAudioStreamQueued(m_stream);
        if (bytes < 0)
            return m_capacity;
        return std::min(m_capacity, (static_cast<size_t>(bytes) + FrameBytes() - 1) / FrameBytes());
    }

    static void SDLCALL Receive(void *context, SDL_AudioStream *stream, int, int)
    {
        auto &self = *static_cast<SDLStream *>(context);
        std::array<float, 1024> samples;
        const auto chunkFrames = samples.size() / self.m_channels;
        const auto bytes = static_cast<int>(chunkFrames * self.FrameBytes());
        for (;;)
        {
            const int received = SDL_GetAudioStreamData(stream, samples.data(), bytes);
            if (received <= 0)
                break;
            self.Store(samples.data(), static_cast<size_t>(received) / self.FrameBytes());
        }
    }

    void Store(const float *samples, size_t frames)
    {
        if (frames > m_capacity)
        {
            samples += (frames - m_capacity) * m_channels;
            frames = m_capacity;
        }
        const size_t writeFrame = (m_readFrame + m_recordedFrames) % m_capacity;
        const size_t first = std::min(frames, m_capacity - writeFrame);
        std::copy_n(samples, first * m_channels, m_recorded.data() + writeFrame * m_channels);
        std::copy_n(samples + first * m_channels, (frames - first) * m_channels, m_recorded.data());
        const size_t total = m_recordedFrames + frames;
        m_recordedFrames = std::min(total, m_capacity);
        m_readFrame = (m_readFrame + total - m_recordedFrames) % m_capacity;
    }

    const Direction m_direction;
    const size_t m_channels;
    const size_t m_capacity;
    std::vector<float> m_recorded;
    size_t m_readFrame = 0, m_recordedFrames = 0;
    bool m_initialized = false;
    SDL_AudioStream *m_stream = nullptr;
};

} // namespace

std::unique_ptr<Stream> OpenStream(Direction direction, const StreamDesc &desc, std::string *error)
{
    if (error)
        error->clear();
    if ((direction != Direction::Playback && direction != Direction::Capture) ||
        desc.sampleRate <= 0 || desc.channels < 1 || desc.channels > 8 ||
        desc.bufferFrames == 0 ||
        desc.bufferFrames > std::numeric_limits<int>::max() / (sizeof(float) * desc.channels))
    {
        if (error)
            *error = "Invalid PCM stream format or buffer size";
        return nullptr;
    }
    auto stream = std::make_unique<SDLStream>(direction, desc);
    if (!stream->Open(desc.sampleRate))
    {
        if (error)
            *error = SDL_GetError();
        return nullptr;
    }
    return stream;
}

} // namespace audio
