#include "bink_portable.h"

#include <platform/posix/media_process.h>
#include <snd_out/snd_out.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace media
{
namespace
{
using Clock = Process::Clock;
using namespace std::chrono_literals;
using File = std::unique_ptr<FILE, decltype(&std::fclose)>;

constexpr int sampleRate = 48000;
constexpr int audioChannels = 2;
constexpr size_t audioQueueFrames = sampleRate / 10;
constexpr size_t shortClipCacheBytes = 16 * 1024 * 1024;
constexpr size_t maximumFrameBytes = 64 * 1024 * 1024;
U32 requestedTracks = 0;
U32 firstTrack = 0;

U32 Read32(const uint8_t *bytes)
{
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

bool ReadExact(Process &process, std::span<uint8_t> destination, Clock::time_point deadline)
{
    while (!destination.empty())
    {
        const auto count = process.Read(destination, deadline);
        if (count <= 0)
            return false;
        destination = destination.subspan(static_cast<size_t>(count));
    }
    return true;
}

struct Clip : BINK
{
    explicit Clip(FILE *input) : BINK{}, file(input, std::fclose) {}

    File file;
    std::unique_ptr<Process> video;
    std::unique_ptr<Process> audioDecoder;
    std::unique_ptr<audio::Stream> audioOutput;
    std::vector<uint8_t> image, cachedFrames;
    std::array<uint8_t, 4096> soundBytes{};
    std::array<float, 2048> samples{};
    size_t pendingAudioBytes = 0;
    uint64_t audioFramesSubmitted = 0;
    size_t lumaBytes = 0, chromaBytes = 0;
    U32 chromaWidth = 0, chromaHeight = 0;
    U32 decodedFrame = 0, audioTrack = 0;
    bool hasAlpha = false, cacheVideo = false, audioWanted = false, audioStarted = false, audioPlaying = false;
    bool nextLoop = false;
    float gain = 0.0f;
    Clock::time_point start{}, pauseTime{}, audioStarvedAt{};

    auto FrameTime(U32 frame) const
    {
        const auto seconds = std::chrono::duration<double>((frame - 1) * double(FrameRateDiv) / FrameRate);
        return start + std::chrono::duration_cast<Clock::duration>(seconds);
    }

    bool StartDecoder(std::unique_ptr<Process> &decoder, std::span<const char *const> command)
    {
        // Each decoder needs a separate file offset, including paths backed by an unlinked temporary file.
        const auto path = "/proc/self/fd/" + std::to_string(fileno(file.get()));
        File input(std::fopen(path.c_str(), "rb"), std::fclose);
        auto next = std::make_unique<Process>();
        if (!input || !next->Start(command, fileno(input.get())))
            return false;
        decoder = std::move(next);
        return true;
    }

    bool StartVideo()
    {
        const auto count = std::to_string(Frames);
        const char *command[] = {"ffmpeg", "-nostdin", "-v", "error", "-xerror", "-threads", "1",
                                 "-protocol_whitelist", "pipe", "-f", "bink", "-i", "pipe:0",
                                 "-map", "0:v:0", "-an", "-frames:v", count.c_str(), "-pix_fmt", hasAlpha ? "yuva420p" : "yuv420p",
                                 "-c:v", "rawvideo", "-threads", "1", "-fps_mode", "passthrough", "-f", "rawvideo", "pipe:1"};
        return StartDecoder(video, command);
    }

    bool LoadFrame()
    {
        if (decodedFrame == FrameNum)
            return true;
        if (cacheVideo && FrameNum <= cachedFrames.size() / image.size())
        {
            std::copy_n(cachedFrames.begin() + (FrameNum - 1) * image.size(), image.size(), image.begin());
        }
        else
        {
            if ((!video && !StartVideo()) || !ReadExact(*video, image, Clock::now() + 3s))
                return false;
            if (cacheVideo)
                cachedFrames.insert(cachedFrames.end(), image.begin(), image.end());
            if (FrameNum == Frames)
            {
                const bool finished = video->Finish(Clock::now() + 1s);
                video.reset();
                if (!finished)
                    return false;
            }
        }
        decodedFrame = FrameNum;
        return true;
    }

    void UpdateClock()
    {
        if (!audioPlaying || nextLoop)
            return;
        const auto queued = audioOutput->QueuedFrames();
        const auto played = audioFramesSubmitted - std::min<uint64_t>(audioFramesSubmitted, queued);
        const auto audioTime = std::chrono::duration<double>(double(played) / sampleRate);
        const auto now = Clock::now();
        start = now - std::chrono::duration_cast<Clock::duration>(audioTime);
        if (queued)
        {
            audioStarvedAt = {};
            return;
        }
        if (audioStarvedAt == Clock::time_point{})
            audioStarvedAt = now;
        if (!audioDecoder || now - audioStarvedAt >= 500ms)
        {
            // Resume at the last audio position if the decoder stops supplying PCM.
            audioDecoder.reset();
            audioOutput.reset();
            audioPlaying = false;
        }
    }

    void BeginLoop()
    {
        nextLoop = false;
        audioDecoder.reset();
        audioOutput.reset();
        audioStarted = audioPlaying = false;
        pendingAudioBytes = 0;
        audioFramesSubmitted = 0;
        audioStarvedAt = {};
    }

    void PumpAudio(Clock::duration timeout)
    {
        if (Paused || nextLoop || !audioWanted || (!audioStarted && gain <= 0.0f))
            return;
        if (!audioStarted)
        {
            audioStarted = true;
            audioOutput = audio::OpenStream(audio::Direction::Playback, {sampleRate, audioChannels, audioQueueFrames});
            if (!audioOutput)
                return;
            const auto track = "0:a:i:" + std::to_string(audioTrack);
            const char *command[] = {"ffmpeg", "-nostdin", "-v", "error", "-xerror", "-threads", "1",
                                     "-protocol_whitelist", "pipe", "-f", "bink", "-i", "pipe:0",
                                     "-map", track.c_str(), "-vn", "-ar", "48000", "-ac", "2",
                                     "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1"};
            if (!StartDecoder(audioDecoder, command))
                return;
        }
        if (!audioOutput)
            return;
        const auto deadline = Clock::now() + timeout;
        constexpr size_t frameBytes = audioChannels * 2;
        for (;;)
        {
            const auto space = (audioQueueFrames - audioOutput->QueuedFrames()) * frameBytes;
            if (!space)
                break;
            const auto readyBytes = std::min(space, pendingAudioBytes - pendingAudioBytes % frameBytes);
            if (readyBytes)
            {
                for (size_t i = 0; i < readyBytes / 2; ++i)
                    samples[i] = static_cast<int16_t>(soundBytes[i * 2] | (soundBytes[i * 2 + 1] << 8)) * (gain / 32768.0f);
                const auto frames = audioOutput->Write(std::span(samples).first(readyBytes / 2));
                if (!frames)
                    break;
                audioFramesSubmitted += frames;
                const auto consumed = frames * frameBytes;
                pendingAudioBytes -= consumed;
                std::memmove(soundBytes.data(), soundBytes.data() + consumed, pendingAudioBytes);
                continue;
            }
            if (!audioDecoder)
                break;
            const auto requested = std::min(space - pendingAudioBytes, soundBytes.size() - pendingAudioBytes);
            const auto count = audioDecoder->Read(std::span(soundBytes).subspan(pendingAudioBytes, requested), deadline);
            if (count == 0)
            {
                audioDecoder->Finish(deadline);
                audioDecoder.reset();
                break;
            }
            if (count < 0)
                break;
            pendingAudioBytes += static_cast<size_t>(count);
        }
        if (!audioPlaying && audioOutput->QueuedFrames())
            audioPlaying = audioOutput->SetPaused(false);
    }
};

void CopyPlane(const BINKPLANE &plane, const uint8_t *source, U32 width, U32 height)
{
    auto *target = static_cast<uint8_t *>(plane.Buffer);
    for (U32 row = 0; row < height; ++row)
        std::memcpy(target + size_t(row) * plane.BufferPitch, source + size_t(row) * width, width);
}

bool CanWrite(const BINKPLANE &plane, U32 width)
{
    return plane.Buffer && plane.BufferPitch >= width;
}
}

bool BinkPortableAvailable()
{
    static const bool available = [] {
        File input(std::fopen("/dev/null", "rb"), std::fclose);
        Process process;
        const char *command[] = {"ffmpeg", "-version"};
        if (!input || !process.Start(command, fileno(input.get())))
            return false;
        const auto deadline = Clock::now() + 2s;
        std::array<uint8_t, 4096> output;
        size_t bytes = 0;
        while (bytes < 64 * 1024)
        {
            const auto count = process.Read(output, deadline);
            if (count <= 0)
                return count == 0 && process.Finish(deadline);
            bytes += static_cast<size_t>(count);
        }
        return false;
    }();
    return available;
}

HBINK OpenBinkPortable(FILE *file, U32 flags)
{
    File owned(file, std::fclose);
    std::array<uint8_t, 44> header;
    if (!owned || fread(header.data(), 1, header.size(), owned.get()) != header.size() ||
        std::memcmp(header.data(), "BIK", 3) != 0)
        return nullptr;
    const auto bytes = uint64_t(Read32(header.data() + 4)) + 8;
    if (bytes < header.size() || fseeko(owned.get(), 0, SEEK_END) != 0)
        return nullptr;
    const auto size = ftello(owned.get());
    if (size < 0 || static_cast<uint64_t>(size) < bytes)
        return nullptr;

    auto clip = std::unique_ptr<Clip>(new Clip(owned.release()));
    clip->OpenFlags = flags;
    clip->Frames = Read32(header.data() + 8);
    clip->FrameNum = 1;
    clip->Width = Read32(header.data() + 20);
    clip->Height = Read32(header.data() + 24);
    clip->FrameRate = Read32(header.data() + 28);
    clip->FrameRateDiv = Read32(header.data() + 32);
    clip->hasAlpha = (Read32(header.data() + 36) & BINKALPHA) != 0;
    const auto tracks = Read32(header.data() + 40);
    if (!clip->Frames || clip->Frames == UINT32_MAX || !clip->Width || !clip->Height || clip->Width > 32767 || clip->Height > 32767 ||
        !clip->FrameRate || !clip->FrameRateDiv || tracks > INT_MAX ||
        double(clip->Frames) * clip->FrameRateDiv / clip->FrameRate > std::chrono::duration<double>(Clock::duration::max()).count() / 2)
        return nullptr;
    clip->NumTracks = static_cast<S32>(tracks);
    clip->audioWanted = requestedTracks != 0 && tracks != 0;
    clip->audioTrack = firstTrack;
    clip->chromaWidth = (clip->Width + 1) / 2;
    clip->chromaHeight = (clip->Height + 1) / 2;
    clip->lumaBytes = size_t(clip->Width) * clip->Height;
    clip->chromaBytes = size_t(clip->chromaWidth) * clip->chromaHeight;
    const size_t imageSize = clip->lumaBytes * (clip->hasAlpha ? 2 : 1) + 2 * clip->chromaBytes;
    if (imageSize > maximumFrameBytes)
        return nullptr;
    clip->cacheVideo = clip->Frames <= shortClipCacheBytes / imageSize;
    clip->image.resize(imageSize);
    if (clip->cacheVideo)
        clip->cachedFrames.reserve(imageSize * clip->Frames);
    if (!clip->LoadFrame())
        return nullptr;
    return clip.release();
}

void CloseBinkPortable(HBINK clip) { delete static_cast<Clip *>(clip); }

void GetBinkPortableBuffers(HBINK bink, BINKFRAMEBUFFERS *buffers)
{
    const auto &clip = *static_cast<Clip *>(bink);
    *buffers = {};
    buffers->TotalFrames = BINKMAXFRAMEBUFFERS;
    buffers->YABufferWidth = clip.Width;
    buffers->YABufferHeight = clip.Height;
    buffers->cRcBBufferWidth = clip.chromaWidth;
    buffers->cRcBBufferHeight = clip.chromaHeight;
    for (auto &planes : buffers->Frames)
    {
        planes.YPlane.Allocate = planes.cBPlane.Allocate = planes.cRPlane.Allocate = 1;
        planes.APlane.Allocate = clip.hasAlpha;
    }
}

S32 DecodeBinkPortableFrame(HBINK bink)
{
    auto &clip = *static_cast<Clip *>(bink);
    auto *buffers = clip.FrameBuffers;
    if (!buffers || buffers->TotalFrames != BINKMAXFRAMEBUFFERS || !clip.LoadFrame())
    {
        clip.ReadError = 1;
        return 1;
    }
    const auto index = (clip.FrameNum - 1) % BINKMAXFRAMEBUFFERS;
    const auto &planes = buffers->Frames[index];
    if (!CanWrite(planes.YPlane, clip.Width) || !CanWrite(planes.cBPlane, clip.chromaWidth) ||
        !CanWrite(planes.cRPlane, clip.chromaWidth) || (clip.hasAlpha && !CanWrite(planes.APlane, clip.Width)))
    {
        clip.ReadError = 1;
        return 1;
    }
    const auto *y = clip.image.data();
    const auto *cb = y + clip.lumaBytes;
    const auto *cr = cb + clip.chromaBytes;
    CopyPlane(planes.YPlane, y, clip.Width, clip.Height);
    CopyPlane(planes.cBPlane, cb, clip.chromaWidth, clip.chromaHeight);
    CopyPlane(planes.cRPlane, cr, clip.chromaWidth, clip.chromaHeight);
    if (clip.hasAlpha)
        CopyPlane(planes.APlane, cr + clip.chromaBytes, clip.Width, clip.Height);
    buffers->FrameNum = index;
    clip.LastFrameNum = clip.FrameNum;
    if (clip.nextLoop)
        clip.BeginLoop();
    if (clip.start == Clock::time_point{})
    {
        clip.PumpAudio(70ms);
        clip.start = Clock::now();
    }
    else
        clip.PumpAudio(2ms);
    clip.UpdateClock();
    return 0;
}

void AdvanceBinkPortableFrame(HBINK bink)
{
    auto &clip = *static_cast<Clip *>(bink);
    if (clip.FrameNum < clip.Frames)
        ++clip.FrameNum;
    else
    {
        clip.start = std::max(clip.FrameTime(clip.Frames + 1), Clock::now());
        clip.FrameNum = 1;
        clip.LastFrameNum = 0;
        clip.decodedFrame = 0;
        clip.nextLoop = true;
    }
}

S32 WaitBinkPortable(HBINK bink)
{
    auto &clip = *static_cast<Clip *>(bink);
    if (clip.Paused)
        return 1;
    if (clip.start == Clock::time_point{})
        return 0;
    clip.PumpAudio(1ms);
    clip.UpdateClock();
    const U32 frame = clip.LastFrameNum == clip.Frames && clip.FrameNum == clip.Frames ? clip.FrameNum + 1 : clip.FrameNum;
    return Clock::now() < clip.FrameTime(frame);
}

S32 SkipBinkPortable(HBINK bink)
{
    const auto &clip = *static_cast<Clip *>(bink);
    return clip.FrameNum < clip.Frames && Clock::now() >= clip.FrameTime(clip.FrameNum + 1);
}

S32 PauseBinkPortable(HBINK bink, S32 paused)
{
    auto &clip = *static_cast<Clip *>(bink);
    if (bool(paused) != bool(clip.Paused))
    {
        const auto now = Clock::now();
        if (paused)
            clip.pauseTime = now;
        else
        {
            const auto pausedFor = now - clip.pauseTime;
            if (clip.start != Clock::time_point{})
                clip.start += pausedFor;
            if (clip.audioStarvedAt != Clock::time_point{})
                clip.audioStarvedAt += pausedFor;
        }
        if (clip.audioPlaying)
            clip.audioOutput->SetPaused(paused != 0);
        clip.Paused = paused;
    }
    return clip.Paused;
}

void SetBinkPortableVolume(HBINK bink, U32 track, S32 volume)
{
    auto &clip = *static_cast<Clip *>(bink);
    if (track == clip.audioTrack)
        clip.gain = std::clamp(volume / 32768.0f, 0.0f, 1.0f);
}

void SetBinkPortableTracks(U32 count, const U32 *tracks)
{
    requestedTracks = tracks ? count : 0;
    firstTrack = requestedTracks ? tracks[0] : 0;
}
}
