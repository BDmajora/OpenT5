#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace audio
{

enum class Direction { Playback, Capture };

struct StreamDesc
{
    int sampleRate = 48000;
    int channels = 2;
    size_t bufferFrames = 2048;
};

// Interleaved float PCM in the requested format. Calls exchange whole frames.
class Stream
{
public:
    virtual ~Stream() = default;
    virtual bool SetPaused(bool paused) = 0;
    virtual bool Clear() = 0;
    virtual size_t QueuedFrames() const = 0;
    // Playback accepts as many frames as fit in the buffer. The caller owns any remainder.
    virtual size_t Write(std::span<const float> samples) = 0;
    // Capture keeps the newest frames if the reader falls behind.
    virtual size_t Read(std::span<float> samples) = 0;
};

// Opens the system default device in a paused state.
std::unique_ptr<Stream> OpenStream(Direction direction, const StreamDesc &desc, std::string *error = nullptr);

} // namespace audio
