// bink_dynamic.cpp - the Bink API entry points the cinematic player (gfx_d3d/r_cinematic.cpp) calls, bound at run time to
// RAD's Bink runtime library on non-Windows builds. Bink is a closed SDK that this repository cannot contain, so there is
// nothing to link against: the library is looked up by name the first time any entry point is used.
//
// A compatible RAD runtime takes precedence. The Linux fallback decodes local movies through FFmpeg.
// NOTE: the HBINK structure the engine reads fields from is the one in bink.h; a runtime built with a different structure
// layout (for example a 64-bit build of a newer SDK) must be paired with a matching header. No runtime was available when
// this was written, so the forwarding itself is unverified.
#include "bink_dynamic.h"
#include "bink_portable.h"

#include <platform/pcompat_paths.h>
#include <dlfcn.h>

#include <memory>
#include <mutex>

namespace
{
struct BinkApi
{
    char *(*GetError)(void) = nullptr;
    HBINK (*Open)(const char *, U32) = nullptr;
    void (*GetFrameBuffersInfo)(HBINK, BINKFRAMEBUFFERS *) = nullptr;
    void (*RegisterFrameBuffers)(HBINK, BINKFRAMEBUFFERS *) = nullptr;
    S32 (*DoFrame)(HBINK) = nullptr;
    void (*NextFrame)(HBINK) = nullptr;
    S32 (*Wait)(HBINK) = nullptr;
    void (*Close)(HBINK) = nullptr;
    S32 (*Pause)(HBINK, S32) = nullptr;
    void (*SetVolume)(HBINK, U32, S32) = nullptr;
    S32 (*ShouldSkip)(HBINK) = nullptr;
    S32 (*ControlBackgroundIO)(HBINK, U32) = nullptr;
    void (*GetRealtime)(HBINK, BINKREALTIME *, U32) = nullptr;
    void (*SetSoundTrack)(U32, U32 *) = nullptr;
    void (*SetIOSize)(U32) = nullptr;
    void (*SetMemory)(BINKMEMALLOC, BINKMEMFREE) = nullptr;
    bool loaded = false;
};

BinkApi g_bink;
std::once_flag g_once;
char kUnavailable[] = "Bink video requires a compatible native runtime or FFmpeg";
char kOpenFailed[] = "FFmpeg could not open or decode the Bink clip";
thread_local bool openFailed = false;

template <class Fn>
void Bind(void *lib, const char *name, Fn &fn)
{
    fn = reinterpret_cast<Fn>(dlsym(lib, name));
}

const BinkApi &Api()
{
    std::call_once(g_once, [] {
        for (const char *name : {"libbinkw64.so", "libbink.so"})
        {
            void *lib = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (!lib)
                continue;
            BinkApi candidate;
            Bind(lib, "BinkGetError", candidate.GetError);
            Bind(lib, "BinkOpen", candidate.Open);
            Bind(lib, "BinkGetFrameBuffersInfo", candidate.GetFrameBuffersInfo);
            Bind(lib, "BinkRegisterFrameBuffers", candidate.RegisterFrameBuffers);
            Bind(lib, "BinkDoFrame", candidate.DoFrame);
            Bind(lib, "BinkNextFrame", candidate.NextFrame);
            Bind(lib, "BinkWait", candidate.Wait);
            Bind(lib, "BinkClose", candidate.Close);
            Bind(lib, "BinkPause", candidate.Pause);
            Bind(lib, "BinkSetVolume", candidate.SetVolume);
            Bind(lib, "BinkShouldSkip", candidate.ShouldSkip);
            Bind(lib, "BinkControlBackgroundIO", candidate.ControlBackgroundIO);
            Bind(lib, "BinkGetRealtime", candidate.GetRealtime);
            Bind(lib, "BinkSetSoundTrack", candidate.SetSoundTrack);
            Bind(lib, "BinkSetIOSize", candidate.SetIOSize);
            Bind(lib, "BinkSetMemory", candidate.SetMemory);
            candidate.loaded = candidate.GetError && candidate.Open && candidate.Close && candidate.DoFrame &&
                               candidate.NextFrame && candidate.Wait && candidate.Pause && candidate.ShouldSkip &&
                               candidate.GetFrameBuffersInfo && candidate.RegisterFrameBuffers && candidate.GetRealtime &&
                               candidate.SetVolume && candidate.SetSoundTrack && candidate.ControlBackgroundIO;
            if (candidate.loaded)
            {
                g_bink = candidate;
                return;
            }
            dlclose(lib);
        }
    });
    return g_bink;
}
} // namespace

bool BinkRuntimeAvailable()
{
    return Api().loaded || media::BinkPortableAvailable();
}

bool BinkUsingPortableDecoder()
{
    return !Api().loaded && media::BinkPortableAvailable();
}

char *BinkGetError(void)
{
    const BinkApi &api = Api();
    if (api.loaded && api.GetError)
        return api.GetError();
    return media::BinkPortableAvailable() ? (openFailed ? kOpenFailed : nullptr) : kUnavailable;
}

HBINK BinkOpen(const char *name, U32 flags)
{
    const BinkApi &api = Api();
    if (api.loaded)
        return api.Open(name, flags);
    HBINK clip = nullptr;
    if (media::BinkPortableAvailable() && name && !(flags & BINKFROMMEMORY))
    {
        try
        {
            clip = media::OpenBinkPortable(Sys_PlatFopen(name, "rb"), flags);
        }
        catch (const std::bad_alloc &)
        {
        }
    }
    openFailed = !clip;
    return clip;
}

HBINK BinkOpenMemory(const char *data, size_t size, U32 flags)
{
    if (Api().loaded)
        return Api().Open(data, flags);
    HBINK clip = nullptr;
    if (media::BinkPortableAvailable() && data && size)
    {
        try
        {
            std::unique_ptr<FILE, decltype(&std::fclose)> input(std::tmpfile(), std::fclose);
            if (input && fwrite(data, 1, size, input.get()) == size && fseek(input.get(), 0, SEEK_SET) == 0)
                clip = media::OpenBinkPortable(input.release(), flags);
        }
        catch (const std::bad_alloc &)
        {
        }
    }
    openFailed = !clip;
    return clip;
}

void BinkGetFrameBuffersInfo(HBINK bink, BINKFRAMEBUFFERS *set)
{
    const BinkApi &api = Api();
    if (api.loaded && api.GetFrameBuffersInfo)
        api.GetFrameBuffersInfo(bink, set);
    else if (bink)
        media::GetBinkPortableBuffers(bink, set);
}

void BinkRegisterFrameBuffers(HBINK bink, BINKFRAMEBUFFERS *set)
{
    const BinkApi &api = Api();
    if (api.loaded && api.RegisterFrameBuffers)
        api.RegisterFrameBuffers(bink, set);
    else if (bink)
        bink->FrameBuffers = set;
}

S32 BinkDoFrame(HBINK bink)
{
    const BinkApi &api = Api();
    if (!bink)
        return 0;
    if (api.loaded)
        return api.DoFrame(bink);
    try
    {
        return media::DecodeBinkPortableFrame(bink);
    }
    catch (const std::bad_alloc &)
    {
        bink->ReadError = 1;
        return 1;
    }
}

void BinkNextFrame(HBINK bink)
{
    const BinkApi &api = Api();
    if (api.loaded && bink)
        api.NextFrame(bink);
    else if (bink)
        media::AdvanceBinkPortableFrame(bink);
}

S32 BinkWait(HBINK bink)
{
    const BinkApi &api = Api();
    if (!bink)
        return 0;
    return api.loaded ? (api.Wait ? api.Wait(bink) : 0) : media::WaitBinkPortable(bink);
}

void BinkClose(HBINK bink)
{
    const BinkApi &api = Api();
    if (api.loaded && bink)
        api.Close(bink);
    else if (bink)
        media::CloseBinkPortable(bink);
}

S32 BinkPause(HBINK bink, S32 pause)
{
    const BinkApi &api = Api();
    if (!bink)
        return 0;
    return api.loaded ? (api.Pause ? api.Pause(bink, pause) : 0) : media::PauseBinkPortable(bink, pause);
}

void BinkSetVolume(HBINK bink, U32 track, S32 volume)
{
    const BinkApi &api = Api();
    if (api.loaded && bink && api.SetVolume)
        api.SetVolume(bink, track, volume);
    else if (!api.loaded && bink)
        media::SetBinkPortableVolume(bink, track, volume);
}

S32 BinkShouldSkip(HBINK bink)
{
    const BinkApi &api = Api();
    if (!bink)
        return 0;
    return api.loaded ? (api.ShouldSkip ? api.ShouldSkip(bink) : 0) : media::SkipBinkPortable(bink);
}

S32 BinkControlBackgroundIO(HBINK bink, U32 control)
{
    const BinkApi &api = Api();
    return api.loaded && bink && api.ControlBackgroundIO ? api.ControlBackgroundIO(bink, control) : 0;
}

void BinkGetRealtime(HBINK bink, BINKREALTIME *run, U32 frames)
{
    const BinkApi &api = Api();
    if (api.loaded && bink && api.GetRealtime)
        api.GetRealtime(bink, run, frames);
    else if (bink && run)
    {
        *run = {};
        run->FrameNum = bink->LastFrameNum;
        run->FrameRate = bink->FrameRate;
        run->FrameRateDiv = bink->FrameRateDiv;
    }
}

void BinkSetSoundTrack(U32 total, U32 *tracks)
{
    const BinkApi &api = Api();
    if (api.loaded && api.SetSoundTrack)
        api.SetSoundTrack(total, tracks);
    else if (!api.loaded)
        media::SetBinkPortableTracks(total, tracks);
}

void BinkSetIOSize(U32 size)
{
    const BinkApi &api = Api();
    if (api.loaded && api.SetIOSize)
        api.SetIOSize(size);
}

void BinkSetMemory(BINKMEMALLOC alloc, BINKMEMFREE free)
{
    const BinkApi &api = Api();
    if (api.loaded && api.SetMemory)
        api.SetMemory(alloc, free);
}
