#include <binklib/bink_portable.h>
#include <platform/posix/media_process.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sys/wait.h>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using media::Process;

static void Check(bool condition, const char *message)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

static void CheckNoChildren()
{
    Check(waitpid(-1, nullptr, WNOHANG) == -1 && errno == ECHILD, "decoder children are reaped");
}

static void CheckProcessTimeout()
{
    std::unique_ptr<FILE, decltype(&std::fclose)> input(std::tmpfile(), std::fclose);
    Check(bool(input), "open decoder input");
    const auto start = Process::Clock::now();
    {
        Process process;
        const char *command[] = {"/bin/sleep", "5"};
        Check(process.Start(command, fileno(input.get())), "start a child process");
        std::array<uint8_t, 16> output;
        Check(process.Read(output, start + 40ms) == -1, "time out on a child which does not write output");
    }
    Check(Process::Clock::now() - start < 2s, "cancel a stalled child promptly");
    CheckNoChildren();
}

static void CheckMalformedClip()
{
    // A plausible container header with no valid frame. It must fail after starting the decoder.
    std::array<uint8_t, 52> header{};
    std::memcpy(header.data(), "BIKi", 4);
    header[4] = 44;
    header[8] = header[16] = 1;
    header[12] = 8;
    header[20] = header[24] = 16;
    header[28] = 30;
    header[32] = 1;
    FILE *input = std::tmpfile();
    Check(input && fwrite(header.data(), 1, header.size(), input) == header.size(), "generate a malformed clip");
    std::rewind(input);
    Check(media::OpenBinkPortable(input, 0) == nullptr, "reject a missing video frame");
    CheckNoChildren();
}

static void CheckClip(const char *path, bool audio, bool synthetic)
{
    U32 track = 0;
    media::SetBinkPortableTracks(audio ? 1 : 0, &track);
    std::unique_ptr<BINK, decltype(&media::CloseBinkPortable)> clip(
        media::OpenBinkPortable(std::fopen(path, "rb"), 0), media::CloseBinkPortable);
    Check(bool(clip), "open a local cinematic fixture");
    BINKFRAMEBUFFERS buffers;
    media::GetBinkPortableBuffers(clip.get(), &buffers);
    Check(buffers.TotalFrames == 2 && buffers.YABufferWidth == clip->Width && buffers.YABufferHeight == clip->Height,
          "expose video dimensions and two frame buffers");
    const auto allocate = [](BINKPLANE &plane, std::vector<uint8_t> &data, U32 width, U32 height) {
        plane.BufferPitch = width + 8;
        data.assign(size_t(plane.BufferPitch) * height, 0xA5);
        plane.Buffer = data.data();
    };
    std::vector<uint8_t> planes[2][4];
    for (int i = 0; i < 2; ++i)
    {
        auto &frame = buffers.Frames[i];
        allocate(frame.YPlane, planes[i][0], buffers.YABufferWidth, buffers.YABufferHeight);
        allocate(frame.cBPlane, planes[i][1], buffers.cRcBBufferWidth, buffers.cRcBBufferHeight);
        allocate(frame.cRPlane, planes[i][2], buffers.cRcBBufferWidth, buffers.cRcBBufferHeight);
        if (frame.APlane.Allocate)
            allocate(frame.APlane, planes[i][3], buffers.YABufferWidth, buffers.YABufferHeight);
    }
    clip->FrameBuffers = &buffers;
    media::SetBinkPortableVolume(clip.get(), 0, 32768);
    Check(media::DecodeBinkPortableFrame(clip.get()) == 0 && clip->LastFrameNum == 1, "decode the first video frame");
    Check(std::any_of(planes[0][0].begin(), planes[0][0].begin() + clip->Width, [](auto value) { return value != 0xA5; }),
          "populate the luma plane");
    Check(std::all_of(planes[0][0].begin() + clip->Width, planes[0][0].begin() + clip->Width + 8,
                      [](auto value) { return value == 0xA5; }), "leave row padding intact");
    if (synthetic)
    {
        const std::array<uint8_t, 4> expected{32, 90, 170, 218};
        for (int plane = 0; plane < expected.size(); ++plane)
            Check(!planes[0][plane].empty() && planes[0][plane].front() == expected[plane],
                  "copy each synthetic Y/U/V/alpha plane in order");
    }

    const auto firstFrame = planes[0][0];
    const auto frames = std::min(clip->Frames, audio ? 36u : 12u);
    for (U32 index = 2; index <= frames; ++index)
    {
        media::AdvanceBinkPortableFrame(clip.get());
        if (index == 2)
        {
            Check(media::PauseBinkPortable(clip.get(), 1) && media::WaitBinkPortable(clip.get()), "pause the video clock");
            std::this_thread::sleep_for(50ms);
            Check(!media::PauseBinkPortable(clip.get(), 0), "resume the video clock");
        }
        const auto deadline = Process::Clock::now() + 4s;
        while (media::WaitBinkPortable(clip.get()) && Process::Clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        Check(Process::Clock::now() < deadline, "video clock reached the next frame");
        Check(media::DecodeBinkPortableFrame(clip.get()) == 0 && clip->LastFrameNum == index,
              "decode successive video frames");
    }
    if (frames == clip->Frames)
    {
        media::AdvanceBinkPortableFrame(clip.get());
        Check(media::DecodeBinkPortableFrame(clip.get()) == 0 && clip->LastFrameNum == 1 && planes[0][0] == firstFrame,
              "restart from the first frame after the last frame");
    }
    clip.reset();
    CheckNoChildren();
}

int main(int argc, char **argv)
{
    CheckProcessTimeout();
    if (!media::BinkPortableAvailable())
    {
        std::puts("FFmpeg is required for the portable decoder test");
        return 77;
    }
    const bool synthetic = argc > 3 && std::strcmp(argv[3], "synthetic") == 0;
    if (!synthetic)
        CheckMalformedClip();
    if (argc > 1)
        CheckClip(argv[1], argc > 2, synthetic);
    std::puts("PASS: portable cinematic decoding and child cleanup");
}
