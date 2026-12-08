// pipeline_cache_test.cpp - the persistent pipeline cache through a real device, for any backend:
//   pipeline_cache_test <vulkan|gl|sdlgpu> <empty cache directory>
// Records on the first run, prebuilds on the next, and draws with prebuilt pipelines to check they render exactly
// like freshly built ones. Damaged and missing cache files, the prebuild switch, closing the device mid-prebuild and
// asking for pipelines while the prebuild runs are covered too.
#include <gfx_rhi/rhi.h>
#include <gfx_rhi/pipeline_store.h>
#if defined(RHI_WITH_VULKAN)
#include <gfx_rhi/shader/glsl_to_spirv.h>
#endif

#if defined(RHI_WITH_SDL3)
#include <SDL3/SDL.h>
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace rhi;
namespace fs = std::filesystem;

static int s_checks;
static void Check(bool ok, const char *what, int line)
{
    ++s_checks;
    if (!ok)
    {
        std::fprintf(stderr, "FAIL (line %d): %s\n", line, what);
        std::exit(1);
    }
}
#define CHECK(...) Check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

using DevicePtr = std::unique_ptr<Device, decltype(&DestroyDevice)>;

static Backend s_backend;
static fs::path s_root;

// Full-screen triangle from the vertex index; the pixel shader writes one constant colour.
struct Sources
{
    ShaderLanguage language;
    const char *vs, *psA, *psB, *entry;
};

static Sources SourcesFor(ShaderLanguage language)
{
    switch (language)
    {
    case ShaderLanguage::GLSL_GL330:
        return { language,
                 "#version 330 core\nvoid main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));"
                 " gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n",
                 "#version 330 core\nout vec4 color;\nvoid main() { color = vec4(0.25, 0.5, 0.75, 1.0); }\n",
                 "#version 330 core\nout vec4 color;\nvoid main() { color = vec4(1.0, 0.0, 0.375, 1.0); }\n", "main" };
    default: // GLSL_Vulkan, GLSL_SDLGPU
        return { language,
                 "#version 450\nvoid main() { vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));"
                 " gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n",
                 "#version 450\nlayout(location = 0) out vec4 color;\nvoid main() { color = vec4(0.25, 0.5, 0.75, 1.0); }\n",
                 "#version 450\nlayout(location = 0) out vec4 color;\nvoid main() { color = vec4(1.0, 0.0, 0.375, 1.0); }\n", "main" };
    }
}

// A pixel shader that reads its constant block and texture slot 0: c[0] * texture(s0, centre). Each language with
// the translator's resource layout for its backend (see src/gfx_rhi/shader/dxso.cpp).
static const char *ResourcePS(ShaderLanguage language)
{
    switch (language)
    {
    case ShaderLanguage::GLSL_GL330:
        return "#version 330 core\nlayout(std140) uniform PS { vec4 c[224]; } psc;\nuniform sampler2D s0;\nout vec4 color;\n"
               "void main() { color = psc.c[0] * texture(s0, vec2(0.5)); }\n";
    case ShaderLanguage::GLSL_SDLGPU:
        return "#version 450\nlayout(set = 3, binding = 0, std140) uniform PS { vec4 c[224]; } psc;\n"
               "layout(set = 2, binding = 0) uniform sampler2D s0;\nlayout(location = 0) out vec4 color;\n"
               "void main() { color = psc.c[0] * texture(s0, vec2(0.5)); }\n";
    default:
        return "#version 450\nlayout(set = 0, binding = 1, std140) uniform PS { vec4 c[224]; } psc;\n"
               "layout(set = 0, binding = 2) uniform sampler2D s0;\nlayout(location = 0) out vec4 color;\n"
               "void main() { color = psc.c[0] * texture(s0, vec2(0.5)); }\n";
    }
}

// Vertex input from two streams (position per vertex, colour per instance), vertex constants scaling the position and
// a vertex texture tinting the colour: every vertex-side part of a pipeline record.
struct FullSources
{
    const char *vs, *ps;
};
static FullSources FullFor(ShaderLanguage language)
{
    switch (language)
    {
    case ShaderLanguage::GLSL_GL330:
        return { "#version 330 core\nlayout(location = 0) in vec2 pos;\nlayout(location = 1) in vec4 col;\n"
                 "layout(std140) uniform VS { vec4 c[256]; } vsc;\nuniform sampler2D vs_s0;\nout vec4 vcol;\n"
                 "void main() { vcol = col * textureLod(vs_s0, vec2(0.5), 0.0); gl_Position = vec4(pos * vsc.c[0].x, 0.5, 1.0); }\n",
                 "#version 330 core\nin vec4 vcol;\nout vec4 color;\nvoid main() { color = vcol; }\n" };
    case ShaderLanguage::GLSL_SDLGPU:
        return { "#version 450\nlayout(location = 0) in vec2 pos;\nlayout(location = 1) in vec4 col;\n"
                 "layout(set = 1, binding = 0, std140) uniform VS { vec4 c[256]; } vsc;\n"
                 "layout(set = 0, binding = 0) uniform sampler2D vs_s0;\nlayout(location = 0) out vec4 vcol;\n"
                 "void main() { vcol = col * textureLod(vs_s0, vec2(0.5), 0.0); gl_Position = vec4(pos * vsc.c[0].x, 0.5, 1.0); }\n",
                 "#version 450\nlayout(location = 0) in vec4 vcol;\nlayout(location = 0) out vec4 color;\nvoid main() { color = vcol; }\n" };
    default:
        return { "#version 450\nlayout(location = 0) in vec2 pos;\nlayout(location = 1) in vec4 col;\n"
                 "layout(set = 0, binding = 0, std140) uniform VS { vec4 c[256]; } vsc;\n"
                 "layout(set = 0, binding = 18) uniform sampler2D vs_s0;\nlayout(location = 0) out vec4 vcol;\n"
                 "void main() { vcol = col * textureLod(vs_s0, vec2(0.5), 0.0); gl_Position = vec4(pos * vsc.c[0].x, 0.5, 1.0); }\n",
                 "#version 450\nlayout(location = 0) in vec4 vcol;\nlayout(location = 0) out vec4 color;\nvoid main() { color = vcol; }\n" };
    }
}

// Draws with a pipeline whose pixel shader reads constants and a texture; returns the centre pixel.
static uint32_t DrawResources(Device &device, Pipeline pipeline, Texture texture, Sampler sampler)
{
    CHECK(device.BeginFrame());
    RenderPassDesc rp;
    rp.colorCount = 1;
    rp.color[0].backbuffer = true;
    rp.clearFlags = CLEAR_COLOR;
    rp.clearColor[3] = 1.0f;
    device.BeginRenderPass(rp);
    device.SetViewport({ 0, 0, 32, 32, 0, 1 });
    device.SetScissor({ 0, 0, 32, 32 });
    device.SetPipeline(pipeline);
    static float vsc[4 * 256], psc[4 * 224];
    psc[0] = 0.5f, psc[1] = 1.0f, psc[2] = 0.25f, psc[3] = 1.0f;
    device.SetConstants(ShaderStage::Vertex, vsc, sizeof(vsc));
    device.SetConstants(ShaderStage::Pixel, psc, sizeof(psc));
    device.SetTexture(ShaderStage::Pixel, 0, texture, sampler);
    device.Draw(3, 0);
    device.EndRenderPass();
    std::vector<uint8_t> px(32 * 32 * 4);
    const bool read = device.ReadBackbuffer(px.data(), 32 * 4);
    device.EndFrame(false);
    CHECK(read);
    const uint8_t *p = &px[(16 * 32 + 16) * 4];
    return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

static DevicePtr Open(const fs::path &cache, bool prebuild = true, uint32_t maxPrebuilt = 8192)
{
    DeviceDesc desc;
    desc.backend = s_backend;
    desc.surface.headless = true;
    desc.surface.width = desc.surface.height = 32;
    const std::string dir = cache.string();
    desc.shaderCacheDirectory = cache.empty() ? nullptr : dir.c_str();
    desc.prebuildPipelines = prebuild;
    desc.maxPrebuiltPipelines = maxPrebuilt;
    DevicePtr device{ CreateDevice(desc), DestroyDevice };
    CHECK(device != nullptr);
    return device;
}

static DeviceStats Stats(Device &device)
{
    DeviceStats st;
    device.GetStats(st);
    return st;
}

// Frames until the prebuild is over (GL and SDL GPU build on the render thread, a slice per frame).
static DeviceStats Pump(Device &device)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    DeviceStats st;
    for (;;)
    {
        st = Stats(device);
        if (!st.pipelinePrebuildBusy)
            return st;
        CHECK(std::chrono::steady_clock::now() < deadline);
        if (device.BeginFrame())
            device.EndFrame(false);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

struct Shaders
{
    Shader vs, psA, psB;
};

static Shaders MakeShaders(Device &device)
{
    const Sources src = SourcesFor(device.Caps().shaderLanguage);
    ShaderDesc d;
    d.language = src.language;
    d.entryPoint = src.entry;
    d.stage = ShaderStage::Vertex;
    d.code = src.vs;
    Shaders s;
    s.vs = device.CreateShader(d);
    d.stage = ShaderStage::Pixel;
    d.code = src.psA;
    s.psA = device.CreateShader(d);
    d.code = src.psB;
    s.psB = device.CreateShader(d);
    CHECK(s.vs && s.psA && s.psB);
    return s;
}

static PipelineDesc Variant(Device &device, Shader vs, Shader ps, uint8_t writeMask, CullMode cull = CullMode::None,
                            bool blend = false)
{
    PipelineDesc p;
    p.vertexShader = vs;
    p.pixelShader = ps;
    p.colorFormats[0] = device.SwapchainFormat();
    p.depthStencil.depthTest = false;
    p.depthStencil.depthWrite = false;
    p.raster.cull = cull;
    p.blend[0].writeMask = writeMask;
    p.blend[0].enable = blend;
    p.blend[0].srcColor = BlendFactor::One;
    p.blend[0].dstColor = BlendFactor::One;
    return p;
}

// Draws the full-screen triangle over black and returns the centre pixel as 0xRRGGBB.
static uint32_t DrawCentre(Device &device, Pipeline pipeline)
{
    CHECK(device.BeginFrame());
    RenderPassDesc rp;
    rp.colorCount = 1;
    rp.color[0].backbuffer = true;
    rp.clearFlags = CLEAR_COLOR;
    rp.clearColor[3] = 1.0f;
    device.BeginRenderPass(rp);
    device.SetViewport({ 0, 0, 32, 32, 0, 1 });
    device.SetScissor({ 0, 0, 32, 32 });
    device.SetPipeline(pipeline);
    device.Draw(3, 0);
    device.EndRenderPass();
    std::vector<uint8_t> px(32 * 32 * 4);
    const bool read = device.ReadBackbuffer(px.data(), 32 * 4);
    device.EndFrame(false);
    CHECK(read);
    const uint8_t *p = &px[(16 * 32 + 16) * 4];
    return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

// Expected centre colour for a write mask over black: colour A is (64,128,191), B is (255,0,96).
static uint32_t Expect(bool b, uint8_t mask)
{
    const uint32_t r = b ? 255 : 64, g = b ? 0 : 128, bl = b ? 96 : 191;
    return ((mask & 1) ? r << 16 : 0) | ((mask & 2) ? g << 8 : 0) | ((mask & 4) ? bl : 0);
}

static bool Near(uint32_t got, uint32_t want)
{
    for (int shift = 0; shift < 24; shift += 8)
    {
        const int a = (int)((got >> shift) & 0xFF), b = (int)((want >> shift) & 0xFF);
        if (std::abs(a - b) > 2)
            return false;
    }
    return true;
}

static const uint8_t kMasks[] = { 0xF, 0x1, 0x2, 0x4, 0x6 };

static void DrawAll(Device &device, const Shaders &s, uint32_t expectHits)
{
    const uint32_t hitsBefore = Stats(device).pipelinePrebuildHits;
    uint32_t created = 0;
    for (bool b : { false, true })
        for (uint8_t mask : kMasks)
        {
            const Pipeline p = device.CreatePipeline(Variant(device, s.vs, b ? s.psB : s.psA, mask));
            CHECK(bool(p));
            ++created;
            const uint32_t got = DrawCentre(device, p);
            if (!Near(got, Expect(b, mask)))
                std::fprintf(stderr, "pixel %06X want %06X (mask %X, shader %c)\n", got, Expect(b, mask), mask, b ? 'B' : 'A');
            CHECK(Near(got, Expect(b, mask)));
            device.DestroyPipeline(p);
        }
    const uint32_t hits = Stats(device).pipelinePrebuildHits - hitsBefore;
    if (hits != expectHits)
        std::fprintf(stderr, "prebuilt pipelines used: %u of %u, expected %u\n", hits, created, expectHits);
    CHECK(hits == expectHits && created == 10);
}

// The module of pixel shader B: the only one holding 0.375, as text or as a SPIR-V/DXBC float constant.
static fs::path ModuleOfShaderB(const fs::path &dir)
{
    const float value = 0.375f;
    const std::string binary(reinterpret_cast<const char *>(&value), sizeof(value));
    for (const auto &entry : fs::directory_iterator(dir / "modules"))
    {
        std::ifstream f(entry.path(), std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(f)), {});
        if (bytes.find("0.375") != std::string::npos || bytes.find(binary) != std::string::npos)
            return entry.path();
    }
    return {};
}

// Keeps every key of a blob pack (GL program binaries, DXBC) but replaces each blob with bytes no driver accepts,
// framed and checksummed correctly: the backend must notice, rebuild from source, and replace the entry.
static size_t PoisonPack(const fs::path &path)
{
    std::ifstream f(path, std::ios::binary);
    const std::string file((std::istreambuf_iterator<char>(f)), {});
    f.close();
    size_t pos = 12; // magic, version
    auto next = [&](std::string &entry) {
        uint32_t size;
        if (file.size() - pos < 12)
            return false;
        std::memcpy(&size, file.data() + pos, 4);
        if (size > file.size() - pos - 12)
            return false;
        entry = file.substr(pos + 12, size);
        pos += 12 + size;
        return true;
    };
    std::string identity, entry;
    CHECK(next(identity));
    std::vector<ModuleId> keys;
    while (next(entry))
    {
        ModuleId key;
        std::memcpy(&key.a, entry.data(), 8);
        std::memcpy(&key.b, entry.data() + 8, 8);
        keys.push_back(key);
    }
    fs::remove(path);
    BlobPack pack;
    CHECK(pack.Open(path, identity));
    const std::string garbage = "POISONED-ENTRY-0123456789abcdef0123456789abcdef";
    for (const ModuleId &key : keys)
        CHECK(pack.Add(key, garbage.data(), garbage.size()));
    return keys.size();
}

static bool Contains(const fs::path &path, const std::string &needle)
{
    std::ifstream f(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), {}).find(needle) != std::string::npos;
}

// The folder each backend keeps its cache in: SDL GPU devices (Metal, Vulkan through SDL) use their own.
static std::string Folder(const Device &device)
{
    const ShaderLanguage l = device.Caps().shaderLanguage;
    if (l == ShaderLanguage::GLSL_SDLGPU || l == ShaderLanguage::MSL_SDLGPU)
        return std::string("sdlgpu-") + BackendName(device.Caps().backend);
    return BackendName(device.Caps().backend);
}

int main(int argc, char **argv)
{
    if (argc != 3)
    {
        std::fprintf(stderr, "usage: pipeline_cache_test <vulkan|gl|sdlgpu> <empty cache directory>\n");
        return 2;
    }
    const std::string api = argv[1];
    if (api == "null")
    {
        std::puts("SKIP: the null backend has no pipelines to cache");
        return 0;
    }
    s_backend = api == "gl" ? Backend::OpenGL : Backend::Vulkan;
#if defined(RHI_WITH_SDL3)
    CHECK(SDL_Init(SDL_INIT_VIDEO)); // SDL GPU devices (Vulkan through SDL) need it even without a window
#endif
    s_root = argv[2];
    fs::create_directories(s_root);
    const fs::path cache = s_root / "main";

    bool software = false;
    std::string folder;
    // run 1: nothing recorded yet; everything is built on demand and recorded once
    {
        DevicePtr device = Open(cache);
        software = device->Caps().softwareRenderer;
        folder = Folder(*device);
        std::printf("device: %s on %s\n", BackendName(device->Caps().backend), device->Caps().adapterName);
        CHECK(!Pump(*device).pipelinePrebuildBusy);
        const Shaders s = MakeShaders(*device);
        DrawAll(*device, s, 0);
        DrawAll(*device, s, 0); // the same pipelines again: no new records
        const DeviceStats st = Stats(*device);
        CHECK(st.pipelinesRecorded == 10 && st.pipelinesPrebuilt == 0);
    }
    const fs::path dir = cache / folder;
    CHECK(fs::exists(dir / "pipelines.bin") && fs::is_directory(dir / "modules"));
    CHECK(std::distance(fs::directory_iterator(dir / "modules"), fs::directory_iterator()) == 3);

    // run 2: the ten are built before they are asked for, and render the same
    {
        DevicePtr device = Open(cache);
        const DeviceStats st = Pump(*device);
        CHECK(st.pipelinesRecorded == 10);
        CHECK(st.pipelinesPrebuilt == (software ? 0u : 10u));
        const Shaders s = MakeShaders(*device);
        DrawAll(*device, s, software ? 0 : 10);
        CHECK(Stats(*device).pipelinesPrebuilt == 0);
        // a new pipeline is recorded for next time
        const Pipeline p = device->CreatePipeline(Variant(*device, s.vs, s.psA, 0x3, CullMode::Back));
        CHECK(bool(p) && Stats(*device).pipelinesRecorded == 11);
    }
    // run 3: prebuild off: nothing held, all still works
    {
        DevicePtr device = Open(cache, false);
        CHECK(Pump(*device).pipelinesPrebuilt == 0);
        DrawAll(*device, MakeShaders(*device), 0);
    }
    // run 4: a missing shader module drops only the pipelines that use it; using them records it again
    const fs::path psB = ModuleOfShaderB(dir);
    CHECK(!psB.empty());
    fs::remove(psB);
    {
        DevicePtr device = Open(cache);
        CHECK(Pump(*device).pipelinesPrebuilt == (software ? 0u : 6u)); // 5 A variants + the culled one
        DrawAll(*device, MakeShaders(*device), software ? 0 : 5);       // the 5 B variants are built on use
    }
    CHECK(fs::exists(psB));
    // run 5: a damaged module (same size, one byte changed) is not used
    {
        std::fstream f(psB, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(-3, std::ios::end);
        f.put('#');
    }
    {
        DevicePtr device = Open(cache);
        CHECK(Pump(*device).pipelinesPrebuilt == (software ? 0u : 6u));
    }
    fs::remove(psB);
    {
        DevicePtr device = Open(cache, false);
        MakeShaders(*device); // writes it back
    }
    // run 6: a torn record file keeps the records before the tear
    {
        const fs::path manifest = dir / "pipelines.bin";
        fs::resize_file(manifest, fs::file_size(manifest) - 5);
        DevicePtr device = Open(cache);
        const DeviceStats st = Pump(*device);
        CHECK(st.pipelinesRecorded == 10 && st.pipelinesPrebuilt == (software ? 0u : 10u));
    }
    // run 6b: compiler/driver output that is framed right but rejected by the runtime: everything still builds from
    // source, renders, and the entries are replaced
    for (const char *packName : { "programs.pack", "shaders.pack" })
    {
        const fs::path pack = dir / packName;
        if (!fs::exists(pack))
            continue;
        CHECK(PoisonPack(pack) > 0);
        {
            DevicePtr device = Open(cache);
            const DeviceStats st = Pump(*device);
            CHECK(st.pipelinesPrebuilt == (software ? 0u : 10u));
            DrawAll(*device, MakeShaders(*device), software ? 0 : 10);
        }
        {
            DevicePtr device = Open(cache, false); // reopening compacts the pack: the last entry per key wins
            MakeShaders(*device);
        }
        CHECK(!Contains(pack, "POISONED-ENTRY"));
        std::printf("%s: rejected entries rebuilt and replaced\n", packName);
    }
    // run 6c: a driver pipeline cache from another driver or damaged: ignored and rebuilt (Vulkan)
    for (const auto &entry : fs::directory_iterator(dir))
    {
        if (entry.path().filename().string().rfind("driver-", 0) != 0)
            continue;
        for (int damage = 0; damage < 3; ++damage)
        {
            {
                std::fstream f(entry.path(), std::ios::in | std::ios::out | std::ios::binary);
                if (damage == 0)
                {
                    f.seekp(16); // the pipeline cache UUID
                    f.put('\x5A');
                }
                else if (damage == 1)
                {
                    f.seekp(8); // vendor id
                    f.put('\x01');
                }
            }
            if (damage == 2)
                fs::resize_file(entry.path(), 20); // shorter than the header
            DevicePtr device = Open(cache);
            CHECK(Pump(*device).pipelinesPrebuilt == (software ? 0u : 10u));
            DrawAll(*device, MakeShaders(*device), software ? 0 : 10);
        }
        std::printf("damaged driver pipeline cache ignored and rewritten\n");
    }
    // resources through a prebuilt pipeline: constant block and sampler bindings survive (GL re-applies them to a
    // program loaded from its binary; SDL GPU and D3D keep the slot masks of the recorded shaders)
    {
        const fs::path res = s_root / "resources";
        for (int run = 0; run < 3; ++run)
        {
            DevicePtr device = Open(res);
            const DeviceStats before = Pump(*device);
            CHECK(before.pipelinesPrebuilt == (run == 0 || software ? 0u : 1u));
            const Sources src = SourcesFor(device->Caps().shaderLanguage);
            ShaderDesc d;
            d.language = src.language;
            d.entryPoint = src.entry;
            d.code = src.vs;
            const Shader vs = device->CreateShader(d);
            d.stage = ShaderStage::Pixel;
            d.code = ResourcePS(src.language);
            d.uniformBlocks = 1;
            d.samplerMask = 1;
            const Shader ps = device->CreateShader(d);
            CHECK(vs && ps);
            const Pipeline p = device->CreatePipeline(Variant(*device, vs, ps, 0xF));
            CHECK(bool(p));
            TextureDesc td;
            td.format = Format::RGBA8_UNORM;
            td.width = td.height = 1;
            const Texture tex = device->CreateTexture(td);
            const uint32_t texel = 0xFF4080FF; // R 255, G 128, B 64 (little endian RGBA)
            device->UpdateTexture(tex, TextureRegion{}, &texel);
            const Sampler smp = device->CreateSampler(SamplerDesc{});
            const uint32_t got = DrawResources(*device, p, tex, smp);
            if (!Near(got, 0x808010))
                std::fprintf(stderr, "resources run %d: pixel %06X want 808010\n", run, got);
            CHECK(Near(got, 0x808010)); // (0.5, 1, 0.25) * (1, 0.5, 0.25)
            CHECK(Stats(*device).pipelinePrebuildHits == before.pipelinesPrebuilt);
        }
        std::printf("constants and textures through prebuilt pipelines: ok\n");
    }
    // the full pipeline (two vertex streams, one instanced; vertex constants and texture; depth with bias) recorded,
    // prebuilt and drawn: (255,128,255) x texel (255,255,128) = (255,128,128)
    {
        const fs::path full = s_root / "full";
        for (int run = 0; run < 3; ++run)
        {
            DevicePtr device = Open(full);
            const DeviceStats before = Pump(*device);
            CHECK(before.pipelinesPrebuilt == (run == 0 || software ? 0u : 1u));
            const ShaderLanguage language = device->Caps().shaderLanguage;
            const FullSources src = FullFor(language);
            ShaderDesc d;
            d.language = language;
            d.code = src.vs;
            d.uniformBlocks = 1;
            d.samplerMask = 1;
            const Shader vs = device->CreateShader(d);
            d.stage = ShaderStage::Pixel;
            d.code = src.ps;
            d.uniformBlocks = 0;
            d.samplerMask = 0;
            const Shader ps = device->CreateShader(d);
            CHECK(vs && ps);
            PipelineDesc p = Variant(*device, vs, ps, 0xF);
            p.vertexLayout.attributeCount = 2;
            p.vertexLayout.attributes[0] = { 0, 0, VertexFormat::Float2, 0 };
            p.vertexLayout.attributes[1] = { 1, 1, VertexFormat::UByte4N_BGRA, 0 };
            p.vertexLayout.strides[0] = 8;
            p.vertexLayout.strides[1] = 4;
            p.vertexLayout.instanced[1] = 1;
            p.depthFormat = Format::D24_UNORM_S8_UINT;
            p.depthStencil.depthTest = true;
            p.depthStencil.depthWrite = true;
            p.depthStencil.depthFunc = CompareFunc::LessEqual;
            p.raster.depthBias = 0.0001f;
            p.raster.slopeScaledBias = 1.0f;
            const Pipeline pipe = device->CreatePipeline(p);
            CHECK(bool(pipe));
            const float positions[6] = { -0.5f, -0.5f, 1.5f, -0.5f, -0.5f, 1.5f }; // x2 by the constant: full screen
            const uint32_t colour = 0xFFFF80FF;                                     // D3DCOLOR (255,128,255)
            BufferDesc bd;
            bd.usage = BUFFER_VERTEX;
            bd.size = sizeof(positions);
            const Buffer vb0 = device->CreateBuffer(bd, positions);
            bd.size = sizeof(colour);
            const Buffer vb1 = device->CreateBuffer(bd, &colour);
            TextureDesc td;
            td.format = Format::RGBA8_UNORM;
            td.width = td.height = 1;
            const Texture tex = device->CreateTexture(td);
            const uint32_t texel = 0xFF80FFFF; // (255,255,128)
            device->UpdateTexture(tex, TextureRegion{}, &texel);
            td.format = Format::D24_UNORM_S8_UINT;
            td.width = td.height = 32;
            td.usage = TEXTURE_DEPTH_STENCIL;
            const Texture depth = device->CreateTexture(td);
            const Sampler smp = device->CreateSampler(SamplerDesc{});
            CHECK(device->BeginFrame());
            RenderPassDesc rp;
            rp.colorCount = 1;
            rp.color[0].backbuffer = true;
            rp.hasDepth = true;
            rp.depth.texture = depth;
            rp.clearFlags = CLEAR_COLOR | CLEAR_DEPTH;
            rp.clearColor[3] = 1.0f;
            device->BeginRenderPass(rp);
            device->SetViewport({ 0, 0, 32, 32, 0, 1 });
            device->SetScissor({ 0, 0, 32, 32 });
            device->SetPipeline(pipe);
            static float vsc[4 * 256], psc[4 * 224];
            vsc[0] = 2.0f;
            device->SetConstants(ShaderStage::Vertex, vsc, sizeof(vsc));
            device->SetConstants(ShaderStage::Pixel, psc, sizeof(psc));
            device->SetTexture(ShaderStage::Vertex, 0, tex, smp);
            device->SetVertexBuffer(0, vb0, 0, 8);
            device->SetVertexBuffer(1, vb1, 0, 4);
            device->Draw(3, 0, 1);
            device->EndRenderPass();
            std::vector<uint8_t> px(32 * 32 * 4);
            CHECK(device->ReadBackbuffer(px.data(), 32 * 4));
            device->EndFrame(false);
            const uint8_t *c = &px[(16 * 32 + 16) * 4];
            const uint32_t got = (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
            if (!Near(got, 0xFF8080))
                std::fprintf(stderr, "full pipeline run %d: pixel %06X want FF8080\n", run, got);
            CHECK(Near(got, 0xFF8080));
            CHECK(Stats(*device).pipelinePrebuildHits == before.pipelinesPrebuilt);
        }
        std::printf("vertex streams, vertex resources and depth bias through prebuilt pipelines: ok\n");
    }
    // what must not be recorded: shaders that do not compile, pipelines that do not build, foreign languages
    {
        DevicePtr device = Open(cache);
        Pump(*device);
        const auto modules = std::distance(fs::directory_iterator(dir / "modules"), fs::directory_iterator());
        const uint32_t recorded = Stats(*device).pipelinesRecorded;
        const Sources src = SourcesFor(device->Caps().shaderLanguage);
        ShaderDesc bad;
        bad.language = src.language;
        bad.entryPoint = src.entry;
        bad.code = "this is not a shader in any language";
        CHECK(!device->CreateShader(bad));
        bad.stage = ShaderStage::Pixel;
        CHECK(!device->CreateShader(bad));
        bad.code = src.vs;
        bad.stage = ShaderStage::Vertex;
        bad.language = src.language == ShaderLanguage::GLSL_GL330 ? ShaderLanguage::MSL : ShaderLanguage::GLSL_GL330;
        CHECK(!device->CreateShader(bad));
        bad.language = src.language;
        bad.code = nullptr;
        CHECK(!device->CreateShader(bad));
        CHECK(std::distance(fs::directory_iterator(dir / "modules"), fs::directory_iterator()) == modules);
        // unknown shader handles
        const Shaders s = MakeShaders(*device);
        PipelineDesc p = Variant(*device, Shader{ 999999 }, s.psA, 0xF);
        CHECK(!device->CreatePipeline(p));
        p = Variant(*device, s.vs, Shader{ 999999 }, 0xF);
        CHECK(!device->CreatePipeline(p));
        // stages that disagree on a varying's type: a link error on GL (required by the GLSL spec)
        if (src.language == ShaderLanguage::GLSL_GL330)
        {
            ShaderDesc mismatch;
            mismatch.language = src.language;
            mismatch.code = "#version 330 core\nout vec4 v;\nvoid main() { v = vec4(1.0); gl_Position = vec4(0.0); }\n";
            const Shader vs = device->CreateShader(mismatch);
            mismatch.stage = ShaderStage::Pixel;
            mismatch.code = "#version 330 core\nin vec2 v;\nout vec4 color;\nvoid main() { color = vec4(v, 0.0, 1.0); }\n";
            const Shader ps = device->CreateShader(mismatch);
            CHECK(vs && ps);
            CHECK(!device->CreatePipeline(Variant(*device, vs, ps, 0xF)));
        }
        // descriptions no backend accepts: refused before they reach a driver, and not recorded
        for (int which = 0; which < 7; ++which)
        {
            PipelineDesc v = Variant(*device, s.vs, s.psA, 0xF);
            switch (which)
            {
            case 6: v.colorFormats[0] = Format::BC3_UNORM; break;
            case 0: v.sampleCount = 3; break;
            case 1: v.sampleCount = 128; break;
            case 2: v.colorFormats[0] = Format::D32_FLOAT; break;
            case 3: v.depthFormat = Format::RGBA8_UNORM; break;
            case 4: v.vertexLayout.attributeCount = 1; v.vertexLayout.attributes[0] = { 16, 0, VertexFormat::Float4, 0 }; break;
            default: v.topology = static_cast<PrimitiveTopology>(42); break;
            }
            CHECK(!device->CreatePipeline(v));
        }
        CHECK(Stats(*device).pipelinesRecorded == recorded);
        // a stream that is read but has no stride: SDL GPU refuses it, the others read one element for every vertex;
        // either way it is recorded only if it was created
        {
            PipelineDesc v = Variant(*device, s.vs, s.psA, 0xF);
            v.vertexLayout.attributeCount = 1;
            v.vertexLayout.attributes[0] = { 0, 2, VertexFormat::Float4, 0 };
            const bool created = bool(device->CreatePipeline(v));
            const bool sdl = src.language == ShaderLanguage::GLSL_SDLGPU;
            if (created == sdl || Stats(*device).pipelinesRecorded != recorded + (created ? 1 : 0))
                std::fprintf(stderr, "stride 0: created %d, recorded %u (before %u)\n", created, Stats(*device).pipelinesRecorded, recorded);
            CHECK(created == !sdl && Stats(*device).pipelinesRecorded == recorded + (created ? 1 : 0));
        }
        // SPIR-V straight from a recorded module (what the Vulkan backend stores) is accepted as is
        if (device->Caps().backend == Backend::Vulkan)
        {
            int accepted = 0;
            for (const auto &entry : fs::directory_iterator(dir / "modules"))
            {
                std::ifstream f(entry.path(), std::ios::binary);
                const std::string bytes((std::istreambuf_iterator<char>(f)), {});
                StoredShader stored;
                if (!ParseShader(bytes, stored) || stored.language != ShaderLanguage::SPIRV)
                    continue;
                const Shader fromSpirv = device->CreateShader(stored.Desc());
                CHECK(bool(fromSpirv));
                ++accepted;
            }
            CHECK(accepted == (src.language == ShaderLanguage::GLSL_SDLGPU ? 0 : 3));
            CHECK(std::distance(fs::directory_iterator(dir / "modules"), fs::directory_iterator()) == modules);
        }
        std::printf("failures are not recorded: ok\n");
    }
    // a cap on prebuilt pipelines kept waiting: only that many are held, the rest are dropped (their driver output
    // stays cached), and every pipeline still works
    {
        DevicePtr device = Open(cache, true, 3);
        CHECK(Pump(*device).pipelinesPrebuilt == (software ? 0u : 3u));
        DrawAll(*device, MakeShaders(*device), software ? 0 : 3);
        device->DestroyPipeline(Pipeline{ 987654 }); // unknown handles are ignored
        device->DestroyShader(Shader{ 987654 });
    }
    // forged and damaged records next to good ones: a record that does not parse, one with its two shaders swapped
    // (a vertex module in the pixel stage) and, on GL, a pair that no longer links. Only the good one is prebuilt.
    {
        const fs::path forged = s_root / "forged";
        std::string good;
        ShaderDesc mismatchVS, mismatchPS;
        mismatchVS.language = mismatchPS.language = ShaderLanguage::GLSL_GL330;
        mismatchVS.code = "#version 330 core\nout vec4 v;\nvoid main() { v = vec4(1.0); gl_Position = vec4(0.0); }\n";
        mismatchPS.stage = ShaderStage::Pixel;
        mismatchPS.code = "#version 330 core\nin vec2 v;\nout vec4 color;\nvoid main() { color = vec4(v, 0.0, 1.0); }\n";
        bool gl = false;
        {
            DevicePtr device = Open(forged);
            const Shaders sh = MakeShaders(*device);
            CHECK(bool(device->CreatePipeline(Variant(*device, sh.vs, sh.psA, 0xF))));
            gl = device->Caps().backend == Backend::OpenGL;
            if (gl)
                CHECK(device->CreateShader(mismatchVS) && device->CreateShader(mismatchPS));
        }
        {
            PipelineStore store;
            CHECK(store.Open(forged / folder, [](void *) {}));
            CHECK(store.LoadedRecords().size() == 1);
            good = store.LoadedRecords()[0];
            std::string swapped = good;
            std::swap_ranges(swapped.begin(), swapped.begin() + 16, swapped.begin() + 16);
            CHECK(store.RecordPipeline("not a pipeline record") && store.RecordPipeline(swapped));
            if (gl)
            {
                PipelineDesc d;
                ModuleId vsId, psId;
                CHECK(ParsePipeline(good, d, vsId, psId));
                CHECK(store.RecordPipeline(SerializePipeline(d, ShaderId(mismatchVS), ShaderId(mismatchPS))));
            }
            store.RecordPipeline(SerializePipeline(PipelineDesc{}, ModuleId{ 1, 2 }, ModuleId{ 3, 4 })); // no such modules
            // a record that parses but asks for 64 samples (more than any device here): the driver never sees it
            PipelineDesc d;
            ModuleId vsId, psId;
            CHECK(ParsePipeline(good, d, vsId, psId));
            d.sampleCount = 64;
            CHECK(store.RecordPipeline(SerializePipeline(d, vsId, psId)));
        }
        DevicePtr device = Open(forged);
        const DeviceStats st = Pump(*device);
        CHECK(st.pipelinesRecorded == (gl ? 6u : 5u) && st.pipelinesPrebuilt == (software ? 0u : 1u));
        const Shaders sh = MakeShaders(*device);
        CHECK(Near(DrawCentre(*device, device->CreatePipeline(Variant(*device, sh.vs, sh.psA, 0xF))), Expect(false, 0xF)));
        CHECK(Stats(*device).pipelinePrebuildHits == (software ? 0u : 1u));
        std::printf("forged records skipped, the good one prebuilt\n");
    }
#if defined(RHI_WITH_VULKAN)
    // SPIR-V given directly (SDL GPU on Vulkan takes it as well as GLSL): recorded, prebuilt and drawn like any shader
    if (s_backend == Backend::Vulkan)
    {
        const fs::path spirvCache = s_root / "spirv";
        const Sources src = SourcesFor(ShaderLanguage::GLSL_Vulkan);
        std::vector<uint32_t> vsWords, psWords;
        CHECK(CompileGLSLToSPIRV(ShaderStage::Vertex, src.vs, "vs", &vsWords, nullptr, SpirvTarget::Vulkan10));
        CHECK(CompileGLSLToSPIRV(ShaderStage::Pixel, src.psA, "ps", &psWords, nullptr, SpirvTarget::Vulkan10));
        for (int run = 0; run < 2; ++run)
        {
            DevicePtr device = Open(spirvCache);
            CHECK(Pump(*device).pipelinesPrebuilt == (run == 0 || software ? 0u : 1u));
            ShaderDesc d;
            d.language = ShaderLanguage::SPIRV;
            d.code = vsWords.data();
            d.codeSize = vsWords.size() * 4;
            const Shader vs = device->CreateShader(d);
            d.stage = ShaderStage::Pixel;
            d.code = psWords.data();
            d.codeSize = psWords.size() * 4;
            const Shader ps = device->CreateShader(d);
            CHECK(vs && ps);
            CHECK(Near(DrawCentre(*device, device->CreatePipeline(Variant(*device, vs, ps, 0xF))), Expect(false, 0xF)));
        }
        std::printf("SPIR-V shaders: ok\n");
    }
#endif
    // run 7: asking for every pipeline while the prebuild is still running (no frames pumped): every request
    // succeeds, renders right, and nothing is built twice into the held set
    const fs::path many = s_root / "many";
    {
        DevicePtr device = Open(many);
        const Shaders s = MakeShaders(*device);
        for (uint8_t mask = 1; mask < 16; ++mask)
            for (CullMode cull : { CullMode::None, CullMode::Front, CullMode::Back })
                for (bool blend : { false, true })
                    device->DestroyPipeline(device->CreatePipeline(Variant(*device, s.vs, s.psA, mask, cull, blend)));
        CHECK(Stats(*device).pipelinesRecorded == 90);
    }
    {
        DevicePtr device = Open(many);
        const Shaders s = MakeShaders(*device);
        uint32_t made = 0;
        for (uint8_t mask = 1; mask < 16; ++mask)
            for (CullMode cull : { CullMode::None, CullMode::Front, CullMode::Back })
                for (bool blend : { false, true })
                {
                    const Pipeline p = device->CreatePipeline(Variant(*device, s.vs, s.psA, mask, cull, blend));
                    CHECK(bool(p));
                    ++made;
                    if (cull == CullMode::None && mask == 0x7 && !blend)
                        CHECK(Near(DrawCentre(*device, p), Expect(false, mask)));
                    device->DestroyPipeline(p);
                }
        const DeviceStats st = Pump(*device);
        CHECK(made == 90 && st.pipelinePrebuildHits <= 90 && st.pipelinesPrebuilt + st.pipelinePrebuildHits <= 90);
        std::printf("asked during the prebuild: %u of 90 were ready, %u left over\n", st.pipelinePrebuildHits, st.pipelinesPrebuilt);
    }
    // run 8: destroying the device while its prebuild runs
    for (int i = 0; i < 5; ++i)
    {
        DevicePtr device = Open(many);
        if (i & 1)
            std::this_thread::sleep_for(std::chrono::milliseconds(i * 3));
    }
    // a cache path that cannot be used: the device works without one
    {
        std::ofstream(s_root / "a-file") << "x";
        DevicePtr device = Open(s_root / "a-file");
        DrawAll(*device, MakeShaders(*device), 0);
        CHECK(Stats(*device).pipelinesRecorded == 0);
    }
    // no cache directory at all
    {
        DevicePtr device = Open({});
        DrawAll(*device, MakeShaders(*device), 0);
        CHECK(Stats(*device).pipelinesRecorded == 0);
    }
    // backend extras: the driver/compiler output kept beside the records
    if (folder == "vulkan" && !software)
    {
        bool driverData = false;
        for (const auto &entry : fs::directory_iterator(dir))
            driverData |= entry.path().filename().string().rfind("driver-", 0) == 0;
        CHECK(driverData);
    }
    if (folder == "opengl" && fs::exists(dir / "programs.pack"))
        CHECK(fs::file_size(dir / "programs.pack") > 64);
#if defined(RHI_WITH_SDL3)
    SDL_Quit();
#endif
    std::printf("PASS: pipeline cache on %s (%d checks)%s\n", api.c_str(), s_checks, software ? " [software renderer: prebuild off]" : "");
    return 0;
}
