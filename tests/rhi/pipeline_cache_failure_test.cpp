// pipeline_cache_failure_test.cpp - the Vulkan pipeline cache when the driver fails or stalls:
//   pipeline_cache_failure_test <empty cache directory>
// The test defines the Vulkan entry points it controls, so the backend's calls reach these first (dlsym RTLD_NEXT
// forwards to the loader). Failures are chosen per thread: the prebuild runs on threads other than the test's.
#include <gfx_rhi/rhi.h>

#include <vulkan/vulkan.h>
#include <dlfcn.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

using namespace rhi;
namespace fs = std::filesystem;

namespace
{
enum class Mode { Pass, FailWorkers, FailMain, FailAll, GateWorkers };
std::atomic<Mode> s_pipelines{Mode::Pass}, s_modules{Mode::Pass};
std::atomic<bool> s_failCacheWithData{false}, s_failCacheAlways{false}, s_failCacheData{false};
std::atomic<bool> s_gateOpen{true};
std::atomic<int> s_gated{0}, s_pipelineCalls{0}, s_cacheDataCalls{0};
std::thread::id s_main;

bool Fails(const std::atomic<Mode> &mode)
{
    const bool main = std::this_thread::get_id() == s_main;
    switch (mode.load())
    {
    case Mode::FailWorkers: return !main;
    case Mode::FailMain: return main;
    case Mode::FailAll: return true;
    case Mode::GateWorkers:
        if (!main)
        {
            ++s_gated;
            while (!s_gateOpen)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    default: return false;
    }
}

int s_checks;
void Check(bool ok, const char *what, int line)
{
    ++s_checks;
    if (!ok)
    {
        std::fprintf(stderr, "FAIL (line %d): %s\n", line, what);
        std::exit(1);
    }
}
#define CHECK(...) Check((__VA_ARGS__), #__VA_ARGS__, __LINE__)
} // namespace

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateGraphicsPipelines(VkDevice device, VkPipelineCache cache, uint32_t count,
    const VkGraphicsPipelineCreateInfo *infos, const VkAllocationCallbacks *callbacks, VkPipeline *pipelines)
{
    ++s_pipelineCalls;
    if (Fails(s_pipelines))
    {
        for (uint32_t i = 0; i < count; ++i)
            pipelines[i] = VK_NULL_HANDLE;
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    static const auto create = reinterpret_cast<PFN_vkCreateGraphicsPipelines>(dlsym(RTLD_NEXT, "vkCreateGraphicsPipelines"));
    return create(device, cache, count, infos, callbacks, pipelines);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateShaderModule(VkDevice device, const VkShaderModuleCreateInfo *info,
    const VkAllocationCallbacks *callbacks, VkShaderModule *module)
{
    if (Fails(s_modules))
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    static const auto create = reinterpret_cast<PFN_vkCreateShaderModule>(dlsym(RTLD_NEXT, "vkCreateShaderModule"));
    return create(device, info, callbacks, module);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreatePipelineCache(VkDevice device, const VkPipelineCacheCreateInfo *info,
    const VkAllocationCallbacks *callbacks, VkPipelineCache *cache)
{
    if (s_failCacheAlways || (s_failCacheWithData && info->initialDataSize))
        return VK_ERROR_INITIALIZATION_FAILED;
    static const auto create = reinterpret_cast<PFN_vkCreatePipelineCache>(dlsym(RTLD_NEXT, "vkCreatePipelineCache"));
    return create(device, info, callbacks, cache);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkGetPipelineCacheData(VkDevice device, VkPipelineCache cache, size_t *size, void *data)
{
    ++s_cacheDataCalls;
    if (s_failCacheData)
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    static const auto get = reinterpret_cast<PFN_vkGetPipelineCacheData>(dlsym(RTLD_NEXT, "vkGetPipelineCacheData"));
    return get(device, cache, size, data);
}

using DevicePtr = std::unique_ptr<Device, decltype(&DestroyDevice)>;

static DevicePtr Open(const fs::path &cache)
{
    DeviceDesc desc;
    desc.backend = Backend::Vulkan;
    desc.surface.headless = true;
    desc.surface.width = desc.surface.height = 16;
    const std::string dir = cache.string();
    desc.shaderCacheDirectory = dir.c_str();
    return DevicePtr{ CreateDevice(desc), DestroyDevice };
}

static DeviceStats Pump(Device &device)
{
    DeviceStats st;
    for (int i = 0; i < 100000; ++i)
    {
        device.GetStats(st);
        if (!st.pipelinePrebuildBusy)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    device.EndFrame(false); // prints the prebuild's summary
    return st;
}

static const char *kVS = "#version 450\nvoid main() { gl_Position = vec4(0.0, 0.0, 0.0, 1.0); }\n";
static const char *kPS = "#version 450\nlayout(location = 0) out vec4 c;\nvoid main() { c = vec4(1.0); }\n";

static Pipeline Make(Device &device, uint8_t mask, bool expectShaders = true)
{
    ShaderDesc d;
    d.code = kVS;
    PipelineDesc p;
    p.vertexShader = device.CreateShader(d);
    d.stage = ShaderStage::Pixel;
    d.code = kPS;
    p.pixelShader = device.CreateShader(d);
    CHECK(bool(p.vertexShader && p.pixelShader) == expectShaders);
    p.colorFormats[0] = Format::RGBA8_UNORM;
    p.depthStencil.depthTest = false;
    p.blend[0].writeMask = mask;
    return device.CreatePipeline(p);
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    s_main = std::this_thread::get_id();
    const fs::path cache = fs::path(argv[1]) / "failure";
    fs::create_directories(cache);
    {
        DevicePtr device = Open(cache);
        CHECK(device != nullptr);
        if (device->Caps().softwareRenderer)
        {
            std::puts("SKIP: software renderer (no prebuild)");
            return 0;
        }
        for (uint8_t mask = 1; mask < 16; ++mask)
            CHECK(bool(Make(*device, mask)));
    }

    // the driver refuses the saved cache data: an empty cache is used, and everything still prebuilds
    s_failCacheWithData = true;
    {
        DevicePtr device = Open(cache);
        CHECK(device != nullptr);
        CHECK(Pump(*device).pipelinesPrebuilt == 15);
    }
    s_failCacheWithData = false;
    // no pipeline cache at all: the device cannot start (and says so, without crashing)
    s_failCacheAlways = true;
    CHECK(Open(cache) == nullptr);
    s_failCacheAlways = false;

    // the prebuild's pipelines fail: nothing is held, the game's own requests still work
    s_pipelines = Mode::FailWorkers;
    {
        DevicePtr device = Open(cache);
        const DeviceStats st = Pump(*device);
        CHECK(st.pipelinesPrebuilt == 0 && st.pipelinesRecorded == 15);
        CHECK(bool(Make(*device, 0x3)) && Pump(*device).pipelinePrebuildHits == 0);
    }
    // the prebuild cannot make shader modules: every record is skipped
    s_pipelines = Mode::Pass;
    s_modules = Mode::FailWorkers;
    {
        DevicePtr device = Open(cache);
        CHECK(Pump(*device).pipelinesPrebuilt == 0);
        CHECK(bool(Make(*device, 0x3)));
    }
    // the game's own calls fail: no shader, no pipeline, and nothing new is recorded
    s_modules = Mode::FailMain;
    {
        DevicePtr device = Open(cache);
        Pump(*device);
        CHECK(!Make(*device, 0x3, false));
    }
    s_modules = Mode::Pass;
    s_pipelines = Mode::FailAll;
    {
        DevicePtr device = Open(cache);
        Pump(*device);
        const uint32_t recorded = [&] { DeviceStats st; device->GetStats(st); return st.pipelinesRecorded; }();
        ShaderDesc d;
        d.code = "#version 450\nvoid main() { gl_Position = vec4(1.0); }\n"; // a new shader: a new record if it built
        PipelineDesc p;
        p.vertexShader = device->CreateShader(d);
        d.stage = ShaderStage::Pixel;
        d.code = kPS;
        p.pixelShader = device->CreateShader(d);
        p.colorFormats[0] = Format::RGBA8_UNORM;
        CHECK(!device->CreatePipeline(p));
        DeviceStats st;
        device->GetStats(st);
        CHECK(st.pipelinesRecorded == recorded);
    }
    s_pipelines = Mode::Pass;

    // destroying the device while the prebuild threads are inside the driver (building pipelines, or still making the
    // shader modules): Close waits for them, they stop at the next record, and nothing leaks or crashes
    for (std::atomic<Mode> *stage : { &s_pipelines, &s_modules })
    {
        *stage = Mode::GateWorkers;
        s_gateOpen = false;
        s_gated = 0;
        auto device = std::make_unique<DevicePtr>(Open(cache));
        while (s_gated == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::thread release([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            s_gateOpen = true;
        });
        const int callsBefore = s_pipelineCalls;
        device.reset(); // blocks until the gate opens and the prebuild has stopped
        release.join();
        CHECK(s_pipelineCalls - callsBefore < 15 + 1); // stopped before building all of them again
        *stage = Mode::Pass;
    }

    // the game asks for every pipeline while the prebuild threads are held inside the driver: the records it asked for
    // are claimed, so the prebuild skips them instead of building them a second time
    s_pipelines = Mode::GateWorkers;
    s_gateOpen = false;
    s_gated = 0;
    {
        DevicePtr device = Open(cache);
        while (s_gated == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const int callsBefore = s_pipelineCalls;
        for (uint8_t mask = 1; mask < 16; ++mask)
            CHECK(bool(Make(*device, mask)));
        const int mainCalls = s_pipelineCalls - callsBefore;
        s_gateOpen = true;
        const DeviceStats st = Pump(*device);
        // the prebuild finished only what it had started before the claims (at most one per thread)
        CHECK(s_pipelineCalls - callsBefore - mainCalls <= 4 && st.pipelinePrebuildHits == 0);
    }
    s_pipelines = Mode::Pass;
    // the driver cannot hand out its cache data: nothing is written, nothing breaks
    fs::remove_all(cache);
    s_failCacheData = true;
    {
        DevicePtr device = Open(cache);
        CHECK(bool(Make(*device, 0x1)));
    }
    s_failCacheData = false;
    bool driverFile = false;
    for (const auto &entry : fs::directory_iterator(cache / "vulkan"))
        driverFile |= entry.path().filename().string().rfind("driver-", 0) == 0;
    CHECK(!driverFile && s_cacheDataCalls > 0);
    std::printf("PASS: Vulkan pipeline cache under driver failures (%d checks)\n", s_checks);
    return 0;
}
