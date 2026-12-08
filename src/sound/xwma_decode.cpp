#include "xwma_decode.h"

#include <platform/posix/media_process.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <list>
#include <mutex>
#include <string>
#include <thread>

namespace media
{
namespace
{
using Bytes = std::vector<uint8_t>;

void AppendText(Bytes &out, const char (&tag)[5])
{
    out.insert(out.end(), tag, tag + 4);
}

void Append16(Bytes &out, uint16_t value)
{
    out.push_back(static_cast<uint8_t>(value));
    out.push_back(static_cast<uint8_t>(value >> 8));
}

void Append32(Bytes &out, uint32_t value)
{
    Append16(out, static_cast<uint16_t>(value));
    Append16(out, static_cast<uint16_t>(value >> 16));
}

std::shared_ptr<const Bytes> Decode(const XwmaFormat &format, std::span<const uint8_t> packets, uint32_t pcmBytes)
{
    const size_t formatLength = 18 + format.extra.size();
    const size_t formatPadded = formatLength + (formatLength & 1);
    const size_t dataPadded = packets.size() + (packets.size() & 1);
    const size_t riffLength = 4 + 8 + formatPadded + 8 + dataPadded;
    if (riffLength > UINT32_MAX)
        return {};

    Bytes header;
    AppendText(header, "RIFF");
    Append32(header, static_cast<uint32_t>(riffLength));
    AppendText(header, "XWMA");
    AppendText(header, "fmt ");
    Append32(header, static_cast<uint32_t>(formatLength));
    Append16(header, 0x161);
    Append16(header, format.channels);
    Append32(header, format.sampleRate);
    Append32(header, format.averageBytesPerSecond);
    Append16(header, format.blockAlign);
    Append16(header, 16);
    Append16(header, static_cast<uint16_t>(format.extra.size()));
    header.insert(header.end(), format.extra.begin(), format.extra.end());
    if (formatLength & 1)
        header.push_back(0);
    AppendText(header, "data");
    Append32(header, static_cast<uint32_t>(packets.size()));

    std::unique_ptr<FILE, decltype(&fclose)> input(std::tmpfile(), fclose);
    if (!input || fwrite(header.data(), 1, header.size(), input.get()) != header.size() ||
        fwrite(packets.data(), 1, packets.size(), input.get()) != packets.size() ||
        ((packets.size() & 1) && fputc(0, input.get()) == EOF) || fseek(input.get(), 0, SEEK_SET) != 0)
        return {};

    const unsigned frameBytes = format.channels * 2u;
    const auto trim = "atrim=end_sample=" + std::to_string(pcmBytes / frameBytes);
    const char *command[] = {"ffmpeg", "-nostdin", "-v", "error", "-xerror", "-filter_threads", "1",
                             "-threads", "1", "-protocol_whitelist", "pipe", "-f", "xwma", "-i", "pipe:0",
                             "-map", "0:a:0", "-af", trim.c_str(), "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1"};
    Process process;
    if (!process.Start(command, fileno(input.get())))
        return {};
    input.reset();

    const auto deadline = Process::Clock::now() + std::chrono::seconds(5);
    auto pcm = std::make_shared<Bytes>();
    std::array<uint8_t, 8192> chunk;
    for (;;)
    {
        const auto read = process.Read(chunk, deadline);
        if (read == 0)
            break;
        if (read < 0 || static_cast<size_t>(read) > pcmBytes - pcm->size())
            return {};
        pcm->insert(pcm->end(), chunk.begin(), chunk.begin() + read);
    }
    return process.Finish(deadline) && !pcm->empty() && pcm->size() % frameBytes == 0 ? pcm : nullptr;
}

struct CacheEntry
{
    XwmaFormat format;
    Bytes packets;
    uint32_t pcmBytes;
    std::shared_ptr<const Bytes> samples;

    size_t Size() const { return packets.size() + format.extra.size() + samples->size(); }
};

constexpr size_t cacheLimit = 64 * 1024 * 1024;

class XwmaWorker
{
public:
    XwmaWorker() : thread_([this](std::stop_token stop) { Run(stop); }) {}

    std::shared_ptr<const XwmaResult> Submit(const XwmaFormat &format, std::span<const uint8_t> packets, uint32_t bytes)
    {
        auto result = std::make_shared<XwmaResult>();
        {
            std::lock_guard lock(lock_);
            std::erase_if(pending_, [](const Request &request) { return request.result.expired(); });
            pending_.push_back({format, {packets.begin(), packets.end()}, bytes, result});
        }
        ready_.notify_one();
        return result;
    }

private:
    struct Request
    {
        XwmaFormat format;
        Bytes packets;
        uint32_t bytes;
        std::weak_ptr<XwmaResult> result;
    };

    void Run(std::stop_token stop)
    {
        bool warned = false;
        while (!stop.stop_requested())
        {
            std::unique_lock lock(lock_);
            if (!ready_.wait(lock, stop, [this] { return !pending_.empty(); }) || stop.stop_requested())
                return;
            Request request = std::move(pending_.front());
            pending_.pop_front();
            lock.unlock();
            if (auto result = request.result.lock())
            {
                try
                {
                    result->samples = DecodeCached(request);
                }
                catch (const std::bad_alloc &)
                {
                }
                if (!result->samples && !warned)
                {
                    std::fprintf(stderr, "XAudio2 (software): FFmpeg could not decode an xWMA clip.\n");
                    warned = true;
                }
                result->ready.store(true, std::memory_order_release);
            }
        }
    }

    std::shared_ptr<const Bytes> DecodeCached(Request &request)
    {
        for (auto entry = cache_.begin(); entry != cache_.end(); ++entry)
        {
            if (entry->format == request.format && entry->pcmBytes == request.bytes && entry->packets == request.packets)
            {
                cache_.splice(cache_.begin(), cache_, entry);
                return cache_.front().samples;
            }
        }
        auto decoded = Decode(request.format, request.packets, request.bytes);
        if (!decoded || request.packets.size() + request.format.extra.size() + decoded->size() > cacheLimit)
            return decoded;
        cache_.push_front({std::move(request.format), std::move(request.packets), request.bytes, decoded});
        cachedBytes_ += cache_.front().Size();
        while (cachedBytes_ > cacheLimit)
        {
            cachedBytes_ -= cache_.back().Size();
            cache_.pop_back();
        }
        return decoded;
    }

    std::mutex lock_;
    std::condition_variable_any ready_;
    std::deque<Request> pending_;
    std::list<CacheEntry> cache_;
    size_t cachedBytes_ = 0;
    std::jthread thread_;
};
}

namespace
{
bool ValidRequest(const XwmaFormat &format, std::span<const uint8_t> packets, std::span<const uint32_t> decodedPacketEnds)
{
    if (format.channels == 0 || format.sampleRate == 0 || format.averageBytesPerSecond == 0 ||
        format.blockAlign == 0 || format.extra.size() > UINT16_MAX || decodedPacketEnds.empty() || packets.empty() ||
        packets.size() % format.blockAlign != 0 || packets.size() / format.blockAlign != decodedPacketEnds.size() ||
        !std::is_sorted(decodedPacketEnds.begin(), decodedPacketEnds.end()))
        return false;
    const uint32_t pcmBytes = decodedPacketEnds.back();
    return pcmBytes != 0 && pcmBytes % (format.channels * 2u) == 0;
}
}

std::shared_ptr<const std::vector<uint8_t>> DecodeXwmaNow(const XwmaFormat &format, std::span<const uint8_t> packets,
                                                          std::span<const uint32_t> decodedPacketEnds)
{
    if (!ValidRequest(format, packets, decodedPacketEnds))
        return {};
    try
    {
        const uint32_t pcmBytes = decodedPacketEnds.back();
        if (auto pcm = Decode(format, packets, pcmBytes))
            return pcm;
        if (!format.extra.empty())
            return {};
        // xWMA has no extradata, so the decoder assumes the usual WMA2 encoder flags. Some World at War clips were
        // encoded with others (bit reservoir only, with or without exponent VLC / variable block length) and fail
        // with the default. Try those flag sets; take a result only when it has the exact length the packet table
        // promises.
        for (const uint16_t flags : {0x0002, 0x0003, 0x000A, 0x000B, 0x0006, 0x0007, 0x000E, 0x000F})
        {
            XwmaFormat alternate = format;
            alternate.extra = {0, 0, 0, 0, static_cast<uint8_t>(flags), static_cast<uint8_t>(flags >> 8)};
            auto pcm = Decode(alternate, packets, pcmBytes);
            if (pcm && pcm->size() == pcmBytes)
                return pcm;
        }
        return {};
    }
    catch (const std::bad_alloc &)
    {
        return {};
    }
}

std::shared_ptr<const XwmaResult> QueueXwma(const XwmaFormat &format, std::span<const uint8_t> packets,
                                           std::span<const uint32_t> decodedPacketEnds)
{
    if (format.channels == 0 || format.sampleRate == 0 || format.averageBytesPerSecond == 0 ||
        format.blockAlign == 0 || format.extra.size() > UINT16_MAX || decodedPacketEnds.empty() || packets.empty() ||
        packets.size() % format.blockAlign != 0 || packets.size() / format.blockAlign != decodedPacketEnds.size() ||
        !std::is_sorted(decodedPacketEnds.begin(), decodedPacketEnds.end()))
        return {};
    const uint32_t pcmBytes = decodedPacketEnds.back();
    if (pcmBytes == 0 || pcmBytes % (format.channels * 2u) != 0)
        return {};

    static XwmaWorker worker;
    return worker.Submit(format, packets, pcmBytes);
}
}
