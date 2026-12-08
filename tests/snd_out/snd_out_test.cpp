#include <snd_out/snd_out.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <thread>

namespace
{

void Check(bool ok, const char *message)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

template <typename Condition>
bool WaitFor(Condition complete)
{
    using namespace std::chrono_literals;
    const auto timeout = std::chrono::steady_clock::now() + 2s;
    do
    {
        if (complete())
            return true;
        std::this_thread::sleep_for(2ms);
    } while (std::chrono::steady_clock::now() < timeout);
    return false;
}

} // namespace

int main()
{
    using namespace audio;
    std::string error;
    Check(!OpenStream(Direction::Playback, {48000, 0, 512}, &error) && !error.empty(), "reject an invalid PCM format");
    Check(!OpenStream(Direction::Capture, {48000, 8, std::numeric_limits<size_t>::max()}, &error),
          "reject frame capacity before calculating a byte count");
    auto output = OpenStream(Direction::Playback, {48000, 2, 512}, &error);
    Check(output != nullptr, error.c_str());
    Check(error.empty(), "clear a prior error on successful open");

    std::array<float, 1600> stereo;
    stereo.fill(0.25f);
    Check(output->Write(std::span(stereo).first(3)) == 0, "reject incomplete stereo frames");
    Check(output->Read(stereo) == 0, "only playback writes to the output");
    Check(output->Write(stereo) == 512 && output->QueuedFrames() == 512, "cap the output queue in frames");
    Check(output->Write(stereo) == 0, "apply backpressure to an already full queue");
    Check(output->Clear() && output->QueuedFrames() == 0, "discard queued output");
    Check(output->Write(stereo) == 512 && output->SetPaused(false), "resume playback");
    Check(WaitFor([&] { return output->QueuedFrames() == 0; }), "drain output on the audio thread");
    Check(output->SetPaused(true), "pause playback");

    auto capture = OpenStream(Direction::Capture, {16000, 1, 37}, &error);
    Check(capture != nullptr, error.c_str());
    Check(capture->QueuedFrames() == 0 && capture->Read(std::span<float>{}) == 0, "capture opens paused");
    Check(capture->Write(stereo) == 0 && capture->SetPaused(false), "resume capture");
    Check(WaitFor([&] { return capture->QueuedFrames() == 37; }), "capture and cap converted mono frames");
    output.reset();
    Check(capture->SetPaused(true), "pause capture after closing an independent playback device");
    std::array<float, 64> samples;
    samples.fill(42.0f);
    Check(capture->Read(std::span(samples).first(13)) == 13 && capture->QueuedFrames() == 24, "read part of the capture queue");
    Check(capture->Read(std::span(samples).subspan(13)) == 24 && capture->QueuedFrames() == 0, "drain capture across the ring boundary");
    Check(std::all_of(samples.begin(), samples.begin() + 37, [](float sample) { return sample == 0.0f; }),
          "dummy capture provides silence in the requested PCM format");
    Check(samples[37] == 42.0f, "leave untouched samples past the available frames");
    Check(capture->SetPaused(false) && WaitFor([&] { return capture->QueuedFrames() > 0; }), "resume paused capture");
    Check(capture->SetPaused(true) && capture->Clear() && capture->QueuedFrames() == 0, "discard captured frames");
    capture.reset();

    for (int cycle = 0; cycle < 16; ++cycle)
    {
        auto playback = OpenStream(Direction::Playback, {cycle % 2 ? 48000 : 44100, 2, 64}, &error);
        auto recording = OpenStream(Direction::Capture, {cycle % 2 ? 16000 : 44100, 1, 37}, &error);
        Check(playback && recording, "reopen playback and capture with different rates");
        Check(playback->Write(stereo) == 64 && playback->SetPaused(false) && recording->SetPaused(false),
              "resume both streams together");
        Check(WaitFor([&] { return playback->QueuedFrames() == 0 && recording->QueuedFrames() == 37; }),
              "drain playback while the capture ring fills");
    }

    std::puts("PASS: SDL playback, bounded capture, and independent stream lifecycle");
}
