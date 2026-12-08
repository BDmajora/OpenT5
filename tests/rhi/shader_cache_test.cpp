#include <gfx_rhi/rhi.h>

#if defined(RHI_TEST_SDLGPU_VULKAN)
#include <SDL3/SDL.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

static std::vector<fs::path> Entries(const fs::path &directory)
{
    std::vector<fs::path> entries;
    for (const auto &entry : fs::directory_iterator(directory))
    {
        if (entry.is_directory())
            continue; // a backend's pipeline cache folder (vulkan/, sdlgpu-vulkan/): pipeline_cache_test checks those
        Check(entry.is_regular_file() && entry.path().extension() == ".cache", "cache contains only committed shader files");
        entries.push_back(entry.path());
    }
    std::sort(entries.begin(), entries.end());
    return entries;
}

#if !defined(RHI_TEST_SDLGPU_VULKAN)
// The Vulkan backend records every pipeline it is asked for and builds them again on background threads when the
// next device starts; asking for a recorded pipeline then uses the prebuilt one.
static void PipelineStore(const fs::path &root)
{
    using Device = std::unique_ptr<rhi::Device, decltype(&rhi::DestroyDevice)>;
    const auto directoryName = (root / "pipelines").string();
    rhi::DeviceDesc desc;
    desc.surface.headless = true;
    desc.surface.width = desc.surface.height = 16;
    desc.shaderCacheDirectory = directoryName.c_str();
    const char *vsSource = "#version 450\nvoid main() { gl_Position = vec4(0.0, 0.0, 0.0, 1.0); }\n";
    const char *psSource = "#version 450\nlayout(location = 0) out vec4 color;\nvoid main() { color = vec4(1.0); }\n";
    auto pipeline = [&](rhi::Device &device, rhi::BlendFactor dst) {
        rhi::ShaderDesc shader;
        shader.language = device.Caps().shaderLanguage;
        shader.code = vsSource;
        rhi::PipelineDesc p;
        p.vertexShader = device.CreateShader(shader);
        shader.stage = rhi::ShaderStage::Pixel;
        shader.code = psSource;
        p.pixelShader = device.CreateShader(shader);
        p.vertexLayout.strides[3] = 77; // a stream no attribute reads: not part of the pipeline
        p.blend[0].enable = true;
        p.blend[0].dstColor = dst;
        p.depthStencil.depthTest = false;
        p.colorFormats[0] = rhi::Format::RGBA8_UNORM;
        return device.CreatePipeline(p);
    };
    auto stats = [](rhi::Device &device, bool waitForPrebuild) {
        rhi::DeviceStats st;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        do
        {
            device.GetStats(st);
            if (!waitForPrebuild || !st.pipelinePrebuildBusy)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        } while (std::chrono::steady_clock::now() < deadline);
        return st;
    };
    {
        Device device{rhi::CreateDevice(desc), rhi::DestroyDevice};
        Check(device != nullptr, "create Vulkan device for the pipeline store");
        if (device->Caps().softwareRenderer)
        {
            std::puts("SKIP: pipeline prebuild (software renderer)");
            return;
        }
        Check(bool(pipeline(*device, rhi::BlendFactor::One)) && bool(pipeline(*device, rhi::BlendFactor::One)),
              "create a pipeline twice");
        Check(stats(*device, false).pipelinesRecorded == 1, "a pipeline is recorded once");
    }
    Check(fs::exists(root / "pipelines" / "vulkan" / "pipelines.bin"), "pipeline records are on disk");
    {
        Device device{rhi::CreateDevice(desc), rhi::DestroyDevice};
        Check(device != nullptr, "reopen Vulkan device");
        const rhi::DeviceStats before = stats(*device, true);
        Check(before.pipelinesRecorded == 1 && before.pipelinesPrebuilt == 1, "the recorded pipeline is built at start");
        Check(bool(pipeline(*device, rhi::BlendFactor::One)), "ask for the recorded pipeline");
        const rhi::DeviceStats after = stats(*device, false);
        Check(after.pipelinePrebuildHits == 1 && after.pipelinesPrebuilt == 0, "the prebuilt pipeline is used");
        Check(bool(pipeline(*device, rhi::BlendFactor::InvSrcAlpha)) && stats(*device, false).pipelinesRecorded == 2,
              "a new pipeline is added to the records");
    }
    {
        // a torn last record (a crash while appending) costs only that record
        const auto manifest = root / "pipelines" / "vulkan" / "pipelines.bin";
        fs::resize_file(manifest, fs::file_size(manifest) - 3);
        Device device{rhi::CreateDevice(desc), rhi::DestroyDevice};
        Check(device != nullptr, "reopen Vulkan device after a torn record");
        const rhi::DeviceStats st = stats(*device, true);
        Check(st.pipelinesRecorded == 1 && st.pipelinesPrebuilt == 1, "records before a torn one survive");
    }
    {
        rhi::DeviceDesc off = desc;
        off.prebuildPipelines = false;
        Device device{rhi::CreateDevice(off), rhi::DestroyDevice};
        Check(device != nullptr && stats(*device, true).pipelinesPrebuilt == 0, "prebuild can be turned off");
    }
    std::puts("PASS: Vulkan pipeline records and prebuild");
}
#endif

int main(int argc, char **argv)
{
    Check(argc == 2, "expected a fresh temporary cache root");
#if defined(RHI_TEST_SDLGPU_VULKAN)
    Check(SDL_Init(SDL_INIT_VIDEO), SDL_GetError());
    const struct SDLShutdown { ~SDLShutdown() { SDL_Quit(); } } sdlShutdown;
#endif
    using Device = std::unique_ptr<rhi::Device, decltype(&rhi::DestroyDevice)>;
    const fs::path root(argv[1]);
    const auto directory = root / "compiled";
    const auto directoryName = directory.string();
    rhi::DeviceDesc desc;
    desc.surface.headless = true;
    desc.surface.width = desc.surface.height = 16;
    desc.shaderCacheDirectory = directoryName.c_str();
    auto open = [&] {
        Device device{rhi::CreateDevice(desc), rhi::DestroyDevice};
        Check(device != nullptr, "create Vulkan device");
        return device;
    };

    const char *source = "#version 450\nvoid main() {}\n";
    rhi::ShaderDesc shader;
    shader.code = source;
    {
        auto device = open();
        shader.language = device->Caps().shaderLanguage;
        Check(bool(device->CreateShader(shader)), "compile and write the cold vertex shader");
    }
    const auto first = Entries(directory);
    Check(first.size() == 1, "one cold cache entry");
    const auto oldTime = fs::file_time_type::clock::now() - std::chrono::hours(24);
    fs::last_write_time(first[0], oldTime);
    const auto savedTime = fs::last_write_time(first[0]);

    auto device = open();
    Check(bool(device->CreateShader(shader)) && fs::last_write_time(first[0]) == savedTime,
          "a fresh device reuses the warm shader without writing it again");
    shader.stage = rhi::ShaderStage::Pixel;
    Check(bool(device->CreateShader(shader)), "compile the same source for the pixel stage");
    const auto second = Entries(directory);
    Check(second.size() == 2, "shader stages get distinct cache entries");
    const auto fragment = second[0] == first[0] ? second[1] : second[0];

    fs::copy_file(fragment, first[0], fs::copy_options::overwrite_existing);
    fs::last_write_time(first[0], oldTime);
    shader.stage = rhi::ShaderStage::Vertex;
    Check(bool(device->CreateShader(shader)) && fs::last_write_time(first[0]) != savedTime,
          "a cache entry copied from the wrong stage is rebuilt");

    std::ofstream(first[0], std::ios::binary | std::ios::trunc) << "interrupted write";
    Check(bool(device->CreateShader(shader)) && fs::file_size(first[0]) > 17, "a corrupt cache entry is rebuilt");
    shader.code = "this is not a shader";
    Check(!device->CreateShader(shader) && Entries(directory).size() == 2, "failed compilations are never cached");

    const auto notDirectory = root / "regular-file";
    std::ofstream(notDirectory) << "keep";
    const auto badPath = notDirectory.string();
    desc.shaderCacheDirectory = badPath.c_str();
    device = open();
    shader.code = source;
    Check(bool(device->CreateShader(shader)) && fs::file_size(notDirectory) == 4, "cache I/O failure does not prevent rendering");

    std::puts("PASS: Vulkan shader disk cache");
#if !defined(RHI_TEST_SDLGPU_VULKAN)
    if (device->Caps().backend == rhi::Backend::Vulkan)
    {
        device.reset();
        PipelineStore(root);
    }
#endif
}
