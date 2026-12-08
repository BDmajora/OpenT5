#include "rhi_sdl_gpu.h"
#include "../shader/glsl_to_spirv.h"
#include "../pipeline_store.h"
#include "../shader/packed_formats.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_version.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <filesystem>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace rhi
{
namespace
{

constexpr SDL_GPUTextureFormat formats[] = {
    SDL_GPU_TEXTUREFORMAT_INVALID,
    SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTUREFORMAT_R8G8_UNORM, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
    SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
    SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
    SDL_GPU_TEXTUREFORMAT_R16_UNORM, SDL_GPU_TEXTUREFORMAT_R16G16_UNORM, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM,
    SDL_GPU_TEXTUREFORMAT_B5G6R5_UNORM, SDL_GPU_TEXTUREFORMAT_B5G5R5A1_UNORM, SDL_GPU_TEXTUREFORMAT_B4G4R4A4_UNORM,
    SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM, SDL_GPU_TEXTUREFORMAT_INVALID,
    SDL_GPU_TEXTUREFORMAT_R8G8_SNORM, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM, SDL_GPU_TEXTUREFORMAT_R16G16_SNORM,
    SDL_GPU_TEXTUREFORMAT_R16_FLOAT, SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
    SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT,
    SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT, SDL_GPU_TEXTUREFORMAT_R8_UINT, SDL_GPU_TEXTUREFORMAT_R16_UINT,
    SDL_GPU_TEXTUREFORMAT_R32_UINT, SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB,
    SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM_SRGB, SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM,
    SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB, SDL_GPU_TEXTUREFORMAT_BC4_R_UNORM, SDL_GPU_TEXTUREFORMAT_BC5_RG_UNORM,
    SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
    SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTUREFORMAT_R8_UNORM,
    SDL_GPU_TEXTUREFORMAT_R8G8_UNORM,
};
static_assert(RHI_SDLGPU_UNIFORM_BYTES == 256 * 16 && RHI_PS_CONSTANT_BYTES <= RHI_SDLGPU_UNIFORM_BYTES);
static_assert(std::size(formats) == static_cast<size_t>(Format::Count));

SDL_GPUTextureFormat Native(Format format)
{
    const auto index = static_cast<size_t>(format);
    return index < std::size(formats) ? formats[index] : SDL_GPU_TEXTUREFORMAT_INVALID;
}

SDL_GPUTextureType Native(TextureType type)
{
    switch (type)
    {
    case TextureType::Cube: return SDL_GPU_TEXTURETYPE_CUBE;
    case TextureType::Tex3D: return SDL_GPU_TEXTURETYPE_3D;
    default: return SDL_GPU_TEXTURETYPE_2D;
    }
}

SDL_GPUTextureUsageFlags NativeTextureUsage(uint32_t usage)
{
    SDL_GPUTextureUsageFlags flags = 0;
    if (usage & TEXTURE_SAMPLED)
        flags |= SDL_GPU_TEXTUREUSAGE_SAMPLER;
    if (usage & TEXTURE_RENDER_TARGET)
        flags |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    if (usage & TEXTURE_DEPTH_STENCIL)
        flags |= SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    return flags ? flags : SDL_GPU_TEXTUREUSAGE_SAMPLER;
}

SDL_GPUFilter Native(Filter filter) { return filter == Filter::Point ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR; }

SDL_GPUCompareOp Native(CompareFunc compare)
{
    constexpr SDL_GPUCompareOp choices[] = {SDL_GPU_COMPAREOP_NEVER, SDL_GPU_COMPAREOP_LESS, SDL_GPU_COMPAREOP_EQUAL,
        SDL_GPU_COMPAREOP_LESS_OR_EQUAL, SDL_GPU_COMPAREOP_GREATER, SDL_GPU_COMPAREOP_NOT_EQUAL,
        SDL_GPU_COMPAREOP_GREATER_OR_EQUAL, SDL_GPU_COMPAREOP_ALWAYS};
    return choices[static_cast<size_t>(compare)];
}

SDL_GPUStencilOp Native(StencilOp op)
{
    constexpr SDL_GPUStencilOp choices[] = {SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_ZERO, SDL_GPU_STENCILOP_REPLACE,
        SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP, SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP, SDL_GPU_STENCILOP_INVERT,
        SDL_GPU_STENCILOP_INCREMENT_AND_WRAP, SDL_GPU_STENCILOP_DECREMENT_AND_WRAP};
    return choices[static_cast<size_t>(op)];
}

SDL_GPUStencilOpState Native(const StencilFaceState &state)
{
    return {Native(state.fail), Native(state.pass), Native(state.depthFail), Native(state.func)};
}

SDL_GPUBlendFactor Native(BlendFactor factor)
{
    constexpr SDL_GPUBlendFactor choices[] = {SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE,
        SDL_GPU_BLENDFACTOR_SRC_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE,
        SDL_GPU_BLENDFACTOR_CONSTANT_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR};
    return choices[static_cast<size_t>(factor)];
}

SDL_GPUBlendOp Native(BlendOp op)
{
    constexpr SDL_GPUBlendOp choices[] = {SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_SUBTRACT, SDL_GPU_BLENDOP_REVERSE_SUBTRACT,
        SDL_GPU_BLENDOP_MIN, SDL_GPU_BLENDOP_MAX};
    return choices[static_cast<size_t>(op)];
}

SDL_GPUVertexElementFormat Native(VertexFormat format, bool usesDxsoConstants)
{
    if (!usesDxsoConstants)
    {
        switch (format)
        {
        case VertexFormat::UByte4: return SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4;
        case VertexFormat::Short2: return SDL_GPU_VERTEXELEMENTFORMAT_SHORT2;
        case VertexFormat::Short4: return SDL_GPU_VERTEXELEMENTFORMAT_SHORT4;
        case VertexFormat::UDec3:
        case VertexFormat::Dec3N: return SDL_GPU_VERTEXELEMENTFORMAT_INVALID;
        default: break;
        }
    }
    constexpr SDL_GPUVertexElementFormat choices[] = {SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
        SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM,
        SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, SDL_GPU_VERTEXELEMENTFORMAT_USHORT2_NORM, SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM,
        SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM, SDL_GPU_VERTEXELEMENTFORMAT_SHORT4_NORM,
        SDL_GPU_VERTEXELEMENTFORMAT_USHORT2_NORM, SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM,
        SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, SDL_GPU_VERTEXELEMENTFORMAT_HALF2, SDL_GPU_VERTEXELEMENTFORMAT_HALF4};
    return choices[static_cast<size_t>(format)];
}

SDL_GPUSampleCount Samples(uint32_t samples)
{
    return static_cast<SDL_GPUSampleCount>(std::countr_zero(samples));
}

uint32_t MipSize(uint32_t base, uint32_t level) { return std::max(1u, base >> std::min(31u, level)); }

struct GPUBuffer
{
    SDL_GPUBuffer *handle;
    uint32_t size;
    uint32_t usage;
    std::vector<uint8_t> indices;
};

struct GPUTexture
{
    SDL_GPUTexture *handle;
    TextureDesc desc;
};

struct GPUShader
{
    SDL_GPUShader *handle;
    uint16_t samplerMask;
    uint16_t cubeMask, volumeMask;
    uint8_t uniforms;
    bool usesDxsoConstants;
    ModuleId id;
};

// A shader translated for SDL: SPIR-V words or MSL text, ready for SDL_CreateGPUShader.
struct GPUCode
{
    SDL_GPUShaderFormat format = SDL_GPU_SHADERFORMAT_INVALID;
    std::string bytes;
};

struct GPUPipeline
{
    SDL_GPUGraphicsPipeline *handle;
    std::array<uint32_t, RHI_MAX_VERTEX_STREAMS> vertexStreams;
    uint32_t vertexStreamCount;
    uint16_t samplerMask[2];
    uint16_t cubeMask[2], volumeMask[2];
    uint8_t uniforms[2];
    bool scissor;
    bool triangleFan;
    bool usesDxsoConstants[2];
    PackedFormats vertexFormats;
};

template <typename T>
using Pool = std::unordered_map<uint32_t, T>;

template <typename T>
T *Find(Pool<T> &pool, uint32_t id)
{
    const auto it = pool.find(id);
    return it != pool.end() ? &it->second : nullptr;
}

class SDLGPUDevice final : public Device
{
  public:
    ~SDLGPUDevice() override;
    bool Init(const DeviceDesc &desc);
    const DeviceCaps &Caps() const override { return m_caps; }

    Buffer CreateBuffer(const BufferDesc &desc, const void *initial) override;
    void DestroyBuffer(Buffer b) override;
    void UpdateBuffer(Buffer b, uint64_t offset, const void *data, uint64_t size, bool discard) override;
    Texture CreateTexture(const TextureDesc &desc) override;
    void DestroyTexture(Texture t) override;
    void UpdateTexture(Texture t, const TextureRegion &region, const void *data, uint32_t rowPitch) override;
    void GenerateMips(Texture t) override;
    Sampler CreateSampler(const SamplerDesc &desc) override;
    void DestroySampler(Sampler s) override;
    Shader CreateShader(const ShaderDesc &desc) override;
    void DestroyShader(Shader s) override;
    Pipeline CreatePipeline(const PipelineDesc &desc) override;
    void DestroyPipeline(Pipeline p) override;

    bool BeginFrame() override;
    void EndFrame(bool present) override;
    void ResizeSwapchain(uint32_t width, uint32_t height, bool vsync) override;
    void GetSwapchainSize(uint32_t *width, uint32_t *height) const override { *width = m_width; *height = m_height; }
    void SetPresentAspect(float aspect) override { m_presentAspect = aspect; }
    Format SwapchainFormat() const override { return Format::RGBA8_UNORM; }

    void BeginRenderPass(const RenderPassDesc &desc) override;
    void EndRenderPass() override;
    void ClearAttachments(uint32_t flags, const float color[4], float depth, uint8_t stencil, const Rect *rect) override;
    void SetPipeline(Pipeline p) override { m_pipeline = p; }
    void SetViewport(const Viewport &v) override { m_viewport = {v.x, v.y, v.width, v.height, v.minDepth, v.maxDepth}; }
    void SetScissor(const Rect &r) override { m_scissor = {r.x, r.y, r.width, r.height}; }
    void SetStencilReference(uint8_t ref) override { m_stencilRef = ref; }
    void SetBlendConstant(const float rgba[4]) override { m_blend = {rgba[0], rgba[1], rgba[2], rgba[3]}; }
    void SetVertexBuffer(uint32_t stream, Buffer b, uint64_t offset, uint32_t stride) override;
    void SetIndexBuffer(Buffer b, uint64_t offset, bool index32) override;
    void SetConstants(ShaderStage stage, const void *data, uint32_t size) override;
    void SetTexture(ShaderStage stage, uint32_t slot, Texture t, Sampler s) override;
    void Draw(uint32_t count, uint32_t first, uint32_t instances) override;
    void DrawIndexed(uint32_t count, uint32_t first, int32_t base, uint32_t instances) override;

    void CopyTexture(Texture src, const TextureRegion &sr, Texture dst, const TextureRegion &dr, bool linear) override;
    void CopyBackbufferToTexture(Texture dst, const TextureRegion &dr, bool linear) override;
    bool ReadTexture(Texture t, const TextureRegion &region, void *out, uint32_t outRowPitch) override;
    bool ReadBackbuffer(void *out, uint32_t pitch) override { return ReadTexture(m_backbuffer, {}, out, pitch); }

    // SDL GPU has fences, but does not expose timestamp or occlusion query pools.
    Query CreateQuery(bool) override { return {}; }
    void DestroyQuery(Query) override {}
    void BeginQuery(Query) override {}
    void EndQuery(Query) override {}
    bool GetQueryResult(Query, uint64_t *, bool) override { return false; }
    void WaitIdle() override;
    void GetStats(DeviceStats &stats) const override
    {
        stats = DeviceStats{};
        stats.buffers = (uint32_t)m_buffers.size();
        stats.textures = (uint32_t)m_textures.size();
        stats.samplers = (uint32_t)m_samplers.size();
        stats.shaders = (uint32_t)m_shaders.size();
        stats.pipelines = (uint32_t)m_pipelines.size();
        const PipelineStoreStats store = m_store.Stats();
        stats.pipelinesPrebuilt = store.held;
        stats.pipelinesRecorded = store.recorded;
        stats.pipelinePrebuildHits = store.hits;
        stats.pipelinePrebuildBusy = store.busy;
    }

  private:
    struct BufferSlot { Buffer buffer; Uint32 offset = 0; };
    struct TextureSlot { Texture texture; Sampler sampler; };

    bool Command();
    bool Submit(bool wait);
    void SuspendPass();
    bool StartPass(const RenderPassDesc &desc);
    bool BindDraw();
    void DrawFan(uint32_t count, uint32_t first, int32_t base, uint32_t instances, const uint8_t *indices);
    void SetVsync(bool vsync);
    bool CreateDefaults();
    GPUTexture *Target(const RenderTargetView &view) { return Find(m_textures, (view.backbuffer ? m_backbuffer : view.texture).id); }
    SDL_GPUTransferBuffer *Transfer(Uint32 size, SDL_GPUTransferBufferUsage usage, const void *data = nullptr);
    void Blit(const SDL_GPUBlitRegion &src, const SDL_GPUBlitRegion &dst, bool linear);
    Texture Resolve(const GPUTexture &source, uint32_t level, uint32_t slice);
    bool RenderClear(uint32_t flags, const float color[4], float depth, uint8_t stencil, const Rect &rect);
    SDL_GPUTextureFormat TextureFormat(Format format) const;
    // shaders and pipelines, shared by CreateShader/CreatePipeline and the prebuild
    // any thread
    bool ShaderCode(const ShaderDesc &desc, GPUCode &out) const;
    SDL_GPUShader *CreateGPUShader(const ShaderDesc &desc, const GPUCode &code);
    bool BuildPipeline(const PipelineDesc &desc, const GPUShader &vs, const GPUShader &ps, GPUPipeline &out);
    void OpenPipelineStore(const DeviceDesc &desc);
    void PrebuildPipelines(PipelineStore &store);
    void ReportPrebuild();
    PipelineStore m_store;

    SDL_GPUDevice *m_device = nullptr;
    SDL_Window *m_window = nullptr;
    SDL_GPUCommandBuffer *m_command = nullptr;
    SDL_GPURenderPass *m_pass = nullptr;
    DeviceCaps m_caps;
    std::string m_cacheDirectory;
    Pool<GPUBuffer> m_buffers;
    Pool<GPUTexture> m_textures;
    Pool<SDL_GPUSampler *> m_samplers;
    Pool<GPUShader> m_shaders;
    Pool<GPUPipeline> m_pipelines;
    uint32_t m_nextId = 0;
    uint32_t m_width = 0, m_height = 0;
    float m_presentAspect = 0;
    SDL_GPUTextureFormat m_depth24Stencil = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
    Texture m_backbuffer, m_dummy[3];
    Sampler m_defaultSampler;
    bool m_frame = false, m_hasPass = false;
    RenderPassDesc m_targets;
    Rect m_passSize{};
    SDL_GPUViewport m_viewport{};
    SDL_Rect m_scissor{};
    SDL_FColor m_blend{};
    Uint8 m_stencilRef = 0;
    Pipeline m_pipeline;
    BufferSlot m_vertex[RHI_MAX_VERTEX_STREAMS], m_index;
    bool m_index32 = false;
    TextureSlot m_bindings[2][RHI_MAX_PS_SAMPLERS];
    std::vector<uint8_t> m_uniforms[2];
    Shader m_clearVS;
    struct ClearPipeline { Format colors[RHI_MAX_RENDER_TARGETS]; Format depth; uint32_t flags, samples; Pipeline pipeline; };
    std::vector<ClearPipeline> m_clearPipelines;
};

bool SDLGPUDevice::Init(const DeviceDesc &desc)
{
    const char *driver;
    SDL_GPUShaderFormat format;
    switch (desc.backend)
    {
    case Backend::Vulkan:
        driver = "vulkan";
        format = SDL_GPU_SHADERFORMAT_SPIRV;
        m_caps.shaderLanguage = ShaderLanguage::GLSL_SDLGPU;
        break;
    case Backend::Metal:
        driver = "metal";
        format = SDL_GPU_SHADERFORMAT_MSL;
        m_caps.shaderLanguage = ShaderLanguage::MSL_SDLGPU;
        break;
    default: return false;
    }
    m_device = SDL_CreateGPUDevice(format, desc.debug, driver);
    if (!m_device)
    {
        Log(2, "SDL GPU %s: %s", driver, SDL_GetError());
        return false;
    }

    if (!desc.surface.headless && desc.surface.window)
    {
        auto *window = static_cast<SDL_Window *>(desc.surface.window);
        if (!SDL_ClaimWindowForGPUDevice(m_device, window))
        {
            Log(2, "SDL GPU window: %s", SDL_GetError());
            return false;
        }
        m_window = window;
    }
    m_caps.backend = desc.backend;
    m_caps.supportsOcclusionQueries = false;
    const char *adapter = SDL_GetGPUDeviceDriver(m_device);
#if SDL_VERSION_ATLEAST(3, 4, 0)
    adapter = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(m_device), SDL_PROP_GPU_DEVICE_NAME_STRING, adapter);
#endif
    SDL_strlcpy(m_caps.adapterName, adapter ? adapter : driver, sizeof(m_caps.adapterName));
    // SDL GPU does not expose device-specific limits. Use portable limits for this backend.
    m_caps.maxTextureSize = 4096;
    m_caps.maxAnisotropy = 16;
    if (!SDL_GPUTextureSupportsFormat(m_device, m_depth24Stencil, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
        m_depth24Stencil = SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
    for (uint32_t i = 1; i < static_cast<uint32_t>(Format::Count); ++i)
    {
        const auto format = static_cast<Format>(i);
        const auto native = TextureFormat(format);
        if (native == SDL_GPU_TEXTUREFORMAT_INVALID)
            continue;
        m_caps.formatSupported[i] = SDL_GPUTextureSupportsFormat(m_device, native, SDL_GPU_TEXTURETYPE_2D,
            GetFormatInfo(format).depth ? SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET : SDL_GPU_TEXTUREUSAGE_SAMPLER);
    }
    const auto *bcFormats = m_caps.formatSupported + static_cast<size_t>(Format::BC1_UNORM);
    const auto *afterBCFormats = m_caps.formatSupported + static_cast<size_t>(Format::BC5_UNORM) + 1;
    m_caps.supportsBC = std::all_of(bcFormats, afterBCFormats, [](bool format) { return format; });
    for (uint32_t samples : {8u, 4u, 2u})
        if (SDL_GPUTextureSupportsSampleCount(m_device, Native(Format::RGBA8_UNORM), Samples(samples)) &&
            SDL_GPUTextureSupportsSampleCount(m_device, m_depth24Stencil, Samples(samples)))
        {
            m_caps.maxSampleCount = samples;
            break;
        }

    m_cacheDirectory = desc.shaderCacheDirectory ? desc.shaderCacheDirectory : "";
    ResizeSwapchain(desc.surface.width ? desc.surface.width : 1280, desc.surface.height ? desc.surface.height : 720, desc.surface.vsync);
    if (!m_backbuffer || !CreateDefaults())
        return false;
    OpenPipelineStore(desc);
    return true;
}

SDL_GPUTextureFormat SDLGPUDevice::TextureFormat(Format format) const
{
    return format == Format::D24_UNORM_S8_UINT ? m_depth24Stencil : Native(format);
}

SDLGPUDevice::~SDLGPUDevice()
{
    m_store.Close(); // held pipelines are released through m_device
    FlushDeferredLogs();
    if (!m_device)
        return;
    EndRenderPass();
    Submit(false);
    SDL_WaitForGPUIdle(m_device);
    for (const auto &[id, item] : m_pipelines)
        SDL_ReleaseGPUGraphicsPipeline(m_device, item.handle);
    for (const auto &[id, item] : m_shaders)
        SDL_ReleaseGPUShader(m_device, item.handle);
    for (const auto &[id, item] : m_buffers)
        SDL_ReleaseGPUBuffer(m_device, item.handle);
    for (const auto &[id, item] : m_textures)
        SDL_ReleaseGPUTexture(m_device, item.handle);
    for (const auto &[id, item] : m_samplers)
        SDL_ReleaseGPUSampler(m_device, item);
    if (m_window)
        SDL_ReleaseWindowFromGPUDevice(m_device, m_window);
    SDL_DestroyGPUDevice(m_device);
}

bool SDLGPUDevice::Command()
{
    if (!m_command)
        m_command = SDL_AcquireGPUCommandBuffer(m_device);
    if (!m_command)
        Log(2, "SDL GPU command buffer: %s", SDL_GetError());
    return m_command != nullptr;
}

void SDLGPUDevice::SuspendPass()
{
    if (m_pass)
    {
        SDL_EndGPURenderPass(m_pass);
        m_pass = nullptr;
    }
}

bool SDLGPUDevice::Submit(bool wait)
{
    SuspendPass();
    if (!m_command)
        return true;
    auto *command = m_command;
    m_command = nullptr;
    if (!wait)
        return SDL_SubmitGPUCommandBuffer(command);
    auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command);
    if (!fence)
        return false;
    const bool ok = SDL_WaitForGPUFences(m_device, true, &fence, 1);
    SDL_ReleaseGPUFence(m_device, fence);
    return ok;
}

void SDLGPUDevice::WaitIdle()
{
    Submit(false);
    SDL_WaitForGPUIdle(m_device);
}

SDL_GPUTransferBuffer *SDLGPUDevice::Transfer(Uint32 size, SDL_GPUTransferBufferUsage usage, const void *data)
{
    SDL_GPUTransferBufferCreateInfo info{};
    info.size = size;
    info.usage = usage;
    auto *transfer = SDL_CreateGPUTransferBuffer(m_device, &info);
    if (transfer && data)
    {
        auto *mapped = SDL_MapGPUTransferBuffer(m_device, transfer, false);
        if (!mapped)
        {
            SDL_ReleaseGPUTransferBuffer(m_device, transfer);
            return nullptr;
        }
        std::memcpy(mapped, data, size);
        SDL_UnmapGPUTransferBuffer(m_device, transfer);
    }
    return transfer;
}

Buffer SDLGPUDevice::CreateBuffer(const BufferDesc &desc, const void *initial)
{
    if (!desc.size || desc.size > std::numeric_limits<uint32_t>::max())
        return {};
    SDL_GPUBufferCreateInfo info{};
    info.size = static_cast<uint32_t>(desc.size);
    if (desc.usage & BUFFER_VERTEX)
        info.usage |= SDL_GPU_BUFFERUSAGE_VERTEX;
    if (desc.usage & BUFFER_INDEX)
        info.usage |= SDL_GPU_BUFFERUSAGE_INDEX;
    if (!info.usage)
        return {};
    auto *buffer = SDL_CreateGPUBuffer(m_device, &info);
    if (!buffer)
        return {};
    if (desc.debugName)
        SDL_SetGPUBufferName(m_device, buffer, desc.debugName);
    const Buffer id{++m_nextId};
    m_buffers.emplace(id.id, GPUBuffer{buffer, info.size, desc.usage, {}});
    if (initial)
        UpdateBuffer(id, 0, initial, desc.size, false);
    return id;
}

void SDLGPUDevice::DestroyBuffer(Buffer b)
{
    if (auto *buffer = Find(m_buffers, b.id))
    {
        SDL_ReleaseGPUBuffer(m_device, buffer->handle);
        m_buffers.erase(b.id);
    }
}

void SDLGPUDevice::UpdateBuffer(Buffer id, uint64_t offset, const void *data, uint64_t size, bool discard)
{
    auto *buffer = Find(m_buffers, id.id);
    if (!buffer || !data || !size || offset > buffer->size || size > buffer->size - offset || !Command())
        return;
    auto *transfer = Transfer(static_cast<uint32_t>(size), SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, data);
    if (!transfer)
        return;
    if (buffer->usage & BUFFER_INDEX)
    {
        if (buffer->indices.size() < offset + size)
            buffer->indices.resize(static_cast<size_t>(offset + size));
        std::memcpy(buffer->indices.data() + offset, data, static_cast<size_t>(size));
    }
    SuspendPass();
    auto *copy = SDL_BeginGPUCopyPass(m_command);
    const SDL_GPUTransferBufferLocation from{transfer, 0};
    const SDL_GPUBufferRegion to{buffer->handle, static_cast<uint32_t>(offset), static_cast<uint32_t>(size)};
    SDL_UploadToGPUBuffer(copy, &from, &to, discard && (buffer->usage & BUFFER_DYNAMIC));
    SDL_EndGPUCopyPass(copy);
    SDL_ReleaseGPUTransferBuffer(m_device, transfer);
}

Texture SDLGPUDevice::CreateTexture(const TextureDesc &desc)
{
    SDL_GPUTextureCreateInfo info{};
    info.format = TextureFormat(desc.format);
    info.type = Native(desc.type);
    info.usage = NativeTextureUsage(desc.usage);
    if (desc.sampleCount > 1)
    {
        if (desc.type != TextureType::Tex2D || desc.mipLevels != 1 || desc.depth != 1 ||
            !(desc.usage & (TEXTURE_RENDER_TARGET | TEXTURE_DEPTH_STENCIL)))
            return {};
        info.usage &= ~SDL_GPU_TEXTUREUSAGE_SAMPLER;
    }
    info.width = desc.width;
    info.height = desc.height;
    info.layer_count_or_depth = desc.type == TextureType::Cube ? 6 : desc.depth;
    info.num_levels = desc.mipLevels;
    if (!desc.width || !desc.height || !desc.depth || !desc.mipLevels ||
        !std::has_single_bit(desc.sampleCount) || desc.sampleCount > m_caps.maxSampleCount ||
        info.format == SDL_GPU_TEXTUREFORMAT_INVALID || !SDL_GPUTextureSupportsFormat(m_device, info.format, info.type, info.usage) ||
        !SDL_GPUTextureSupportsSampleCount(m_device, info.format, Samples(desc.sampleCount)))
        return {};
    info.sample_count = Samples(desc.sampleCount);
    auto *texture = SDL_CreateGPUTexture(m_device, &info);
    if (!texture)
        return {};
    if (desc.debugName)
        SDL_SetGPUTextureName(m_device, texture, desc.debugName);
    const Texture id{++m_nextId};
    m_textures.emplace(id.id, GPUTexture{texture, desc});
    return id;
}

void SDLGPUDevice::DestroyTexture(Texture t)
{
    if (auto *texture = Find(m_textures, t.id))
    {
        SuspendPass();
        SDL_ReleaseGPUTexture(m_device, texture->handle);
        m_textures.erase(t.id);
    }
}

bool Region(const GPUTexture &texture, const TextureRegion &r, SDL_GPUTextureRegion &region)
{
    const auto &desc = texture.desc;
    if (r.mipLevel >= desc.mipLevels || r.slice >= (desc.type == TextureType::Cube ? 6u : 1u))
        return false;
    const uint32_t width = MipSize(desc.width, r.mipLevel), height = MipSize(desc.height, r.mipLevel);
    const uint32_t depth = MipSize(desc.depth, r.mipLevel);
    if (r.x >= width || r.y >= height || r.z >= depth)
        return false;
    region = {texture.handle, r.mipLevel, r.slice, r.x, r.y, r.z,
              r.width ? r.width : width - r.x, r.height ? r.height : height - r.y, r.depth};
    return region.w <= width - r.x && region.h <= height - r.y && r.depth && r.depth <= depth - r.z;
}

void SDLGPUDevice::UpdateTexture(Texture t, const TextureRegion &r, const void *data, uint32_t rowPitch)
{
    const auto *texture = Find(m_textures, t.id);
    SDL_GPUTextureRegion region{};
    if (!texture || !data || texture->desc.sampleCount != 1 || GetFormatInfo(texture->desc.format).depth ||
        !Region(*texture, r, region) || !Command())
        return;
    const auto &fi = GetFormatInfo(texture->desc.format);
    const uint32_t pitch = FormatRowPitch(texture->desc.format, region.w);
    const uint32_t rows = (region.h + fi.blockHeight - 1) / fi.blockHeight;
    const uint64_t bytes = static_cast<uint64_t>(pitch) * rows * region.d;
    if ((rowPitch && rowPitch < pitch) || bytes > std::numeric_limits<uint32_t>::max())
        return;
    auto *transfer = Transfer(static_cast<uint32_t>(bytes), SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
    if (!transfer)
        return;
    if (auto *mapped = static_cast<uint8_t *>(SDL_MapGPUTransferBuffer(m_device, transfer, false)))
    {
        const auto *src = static_cast<const uint8_t *>(data);
        for (size_t row = 0; row < static_cast<size_t>(rows) * region.d; ++row)
            std::memcpy(mapped + row * pitch, src + row * (rowPitch ? rowPitch : pitch), pitch);
        SDL_UnmapGPUTransferBuffer(m_device, transfer);
        SuspendPass();
        auto *copy = SDL_BeginGPUCopyPass(m_command);
        const SDL_GPUTextureTransferInfo from{transfer, 0, 0, 0};
        SDL_UploadToGPUTexture(copy, &from, &region, false);
        SDL_EndGPUCopyPass(copy);
    }
    SDL_ReleaseGPUTransferBuffer(m_device, transfer);
}

void SDLGPUDevice::GenerateMips(Texture t)
{
    if (const auto *texture = Find(m_textures, t.id); texture && texture->desc.mipLevels > 1 &&
        (texture->desc.usage & TEXTURE_RENDER_TARGET) && Command())
    {
        SuspendPass();
        SDL_GenerateMipmapsForGPUTexture(m_command, texture->handle);
    }
}

Sampler SDLGPUDevice::CreateSampler(const SamplerDesc &desc)
{
    const auto address = [](AddressMode mode) {
        switch (mode)
        {
        case AddressMode::Wrap: return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        case AddressMode::Mirror: return SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
        default: return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        }
    };
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = Native(desc.minFilter);
    info.mag_filter = Native(desc.magFilter);
    info.mipmap_mode = desc.mipFilter == MipFilter::Linear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = address(desc.addressU);
    info.address_mode_v = address(desc.addressV);
    info.address_mode_w = address(desc.addressW);
    info.min_lod = desc.minLod;
    info.max_lod = desc.mipFilter == MipFilter::None ? desc.minLod : 1000.0f;
    info.mip_lod_bias = desc.mipLodBias;
    info.enable_anisotropy = desc.maxAnisotropy > 1;
    info.max_anisotropy = static_cast<float>(std::clamp(desc.maxAnisotropy, 1u, m_caps.maxAnisotropy));
    info.enable_compare = desc.compare;
    info.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    auto *sampler = SDL_CreateGPUSampler(m_device, &info);
    if (!sampler)
        return {};
    const Sampler id{++m_nextId};
    m_samplers.emplace(id.id, sampler);
    return id;
}

void SDLGPUDevice::DestroySampler(Sampler s)
{
    if (auto *sampler = Find(m_samplers, s.id))
    {
        SDL_ReleaseGPUSampler(m_device, *sampler);
        m_samplers.erase(s.id);
    }
}

// The code SDL takes for desc on this device: compiled SPIR-V (glslang, with its disk cache) or the MSL
// text. Touches no device state, so the prebuild threads call it.
bool SDLGPUDevice::ShaderCode(const ShaderDesc &desc, GPUCode &out) const
{
    constexpr uint32_t vertexSamplerMask = (1u << RHI_MAX_VS_SAMPLERS) - 1;
    if (!desc.code || !desc.entryPoint || desc.uniformBlocks > 1 ||
        (desc.stage == ShaderStage::Vertex && (desc.samplerMask & ~vertexSamplerMask)))
        return false;
    const auto text = static_cast<const char *>(desc.code);
#ifdef RHI_WITH_VULKAN
    if (desc.language == ShaderLanguage::GLSL_SDLGPU && m_caps.backend == Backend::Vulkan)
    {
        std::vector<uint32_t> spirv;
        if (!CompileGLSLToSPIRV(desc.stage, text, desc.debugName, &spirv, m_cacheDirectory.c_str(),
                                SpirvTarget::Vulkan10)) // SDL creates a Vulkan 1.0 instance
            return false;
        out.format = SDL_GPU_SHADERFORMAT_SPIRV;
        out.bytes.assign(reinterpret_cast<const char *>(spirv.data()), spirv.size() * sizeof(uint32_t));
        return true;
    }
#endif
    if (desc.language == ShaderLanguage::SPIRV && m_caps.backend == Backend::Vulkan && desc.codeSize)
    {
        out.format = SDL_GPU_SHADERFORMAT_SPIRV;
        out.bytes.assign(static_cast<const char *>(desc.code), desc.codeSize);
        return true;
    }
    if (desc.language == ShaderLanguage::MSL_SDLGPU && m_caps.backend == Backend::Metal)
    {
        out.format = SDL_GPU_SHADERFORMAT_MSL;
        out.bytes = text;
        return true;
    }
    return false;
}

SDL_GPUShader *SDLGPUDevice::CreateGPUShader(const ShaderDesc &desc, const GPUCode &code)
{
    SDL_GPUShaderCreateInfo info{};
    info.entrypoint = desc.entryPoint;
    info.stage = desc.stage == ShaderStage::Vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_samplers = std::popcount(desc.samplerMask);
    const bool splitConstants = desc.uniformBlocks && desc.usesDxsoConstants && desc.stage == ShaderStage::Vertex;
    info.num_uniform_buffers = splitConstants ? 2 : desc.uniformBlocks;
    info.format = code.format;
    info.code = reinterpret_cast<const Uint8 *>(code.bytes.data());
    info.code_size = code.bytes.size();
    return SDL_CreateGPUShader(m_device, &info);
}

Shader SDLGPUDevice::CreateShader(const ShaderDesc &desc)
{
    const ModuleId id = m_store.IsOpen() ? ShaderId(desc) : ModuleId{};
    GPUCode code;
    if (!ShaderCode(desc, code))
        return {};
    auto *shader = CreateGPUShader(desc, code);
    if (!shader)
    {
        Log(2, "SDL GPU shader %s: %s", desc.debugName ? desc.debugName : "", SDL_GetError());
        return {};
    }
    m_store.RecordShader(desc); // only shaders that compile
    const Shader handle{++m_nextId};
    m_shaders.emplace(handle.id, GPUShader{shader, desc.samplerMask, desc.samplerCubeMask, desc.samplerVolumeMask,
                                         desc.uniformBlocks, desc.usesDxsoConstants, id});
    return handle;
}

void SDLGPUDevice::DestroyShader(Shader s)
{
    if (auto *shader = Find(m_shaders, s.id))
    {
        SDL_ReleaseGPUShader(m_device, shader->handle);
        m_shaders.erase(s.id);
    }
}

Pipeline SDLGPUDevice::CreatePipeline(const PipelineDesc &desc)
{
    const auto *vs = Find(m_shaders, desc.vertexShader.id), *ps = Find(m_shaders, desc.pixelShader.id);
    if (!vs || !ps || !PipelineDescValid(desc, m_caps))
        return {};
    GPUPipeline built{};
    std::unique_ptr<GPUPipeline> held;
    std::string record;
    if (m_store.IsOpen() && !vs->id.Empty() && !ps->id.Empty())
    {
        record = SerializePipeline(desc, vs->id, ps->id);
        held.reset(static_cast<GPUPipeline *>(m_store.Take(record)));
    }
    if (held)
        built = *held;
    else if (!BuildPipeline(desc, *vs, *ps, built))
        return {};
    m_store.RecordPipeline(record); // only pipelines that build
    const Pipeline id{++m_nextId};
    m_pipelines.emplace(id.id, built);
    return id;
}

// The SDL pipeline for desc with vs and ps. Only creates objects through m_device (render thread).
bool SDLGPUDevice::BuildPipeline(const PipelineDesc &desc, const GPUShader &vsShader, const GPUShader &psShader, GPUPipeline &out)
{
    const auto *vs = &vsShader, *ps = &psShader; // desc passed PipelineDescValid (sample count, tables, enums)

    SDL_GPUVertexAttribute attributes[RHI_MAX_VERTEX_ATTRIBUTES]{};
    SDL_GPUVertexBufferDescription buffers[RHI_MAX_VERTEX_STREAMS]{};
    std::array<uint32_t, RHI_MAX_VERTEX_STREAMS> slotForStream;
    slotForStream.fill(RHI_MAX_VERTEX_STREAMS);
    std::array<uint32_t, RHI_MAX_VERTEX_STREAMS> streamForSlot{};
    uint32_t bufferCount = 0;
    PackedFormats vertexFormats;
    for (uint32_t i = 0; i < desc.vertexLayout.attributeCount; ++i)
    {
        const auto &a = desc.vertexLayout.attributes[i];
        const auto format = Native(a.format, vs->usesDxsoConstants);
        if (format == SDL_GPU_VERTEXELEMENTFORMAT_INVALID || !desc.vertexLayout.strides[a.stream])
            return false; // SDL needs a stride for every stream it reads
        auto &slot = slotForStream[a.stream];
        if (slot == RHI_MAX_VERTEX_STREAMS)
        {
            // SDL's Vulkan backend binds a contiguous range starting at slot zero.
            slot = bufferCount++;
            streamForSlot[slot] = a.stream;
            buffers[slot] = {slot, desc.vertexLayout.strides[a.stream],
                desc.vertexLayout.instanced[a.stream] ? SDL_GPU_VERTEXINPUTRATE_INSTANCE : SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
        }
        attributes[i] = {a.location, slot, format, a.offset};
        vertexFormats.Set(a.location, PackedVertexFormat(a.format));
    }

    SDL_GPUColorTargetDescription colors[RHI_MAX_RENDER_TARGETS]{};
    uint32_t colorCount = 0;
    for (; colorCount < RHI_MAX_RENDER_TARGETS && desc.colorFormats[colorCount] != Format::Unknown; ++colorCount)
    {
        auto &color = colors[colorCount];
        color.format = TextureFormat(desc.colorFormats[colorCount]);
        if (color.format == SDL_GPU_TEXTUREFORMAT_INVALID)
            return false;
        const auto &b = desc.blend[colorCount];
        auto &native = color.blend_state;
        native.enable_blend = b.enable;
        native.enable_color_write_mask = true;
        native.color_write_mask = b.writeMask;
        native.src_color_blendfactor = Native(b.srcColor);
        native.dst_color_blendfactor = Native(b.dstColor);
        native.color_blend_op = Native(b.colorOp);
        native.src_alpha_blendfactor = Native(b.srcAlpha);
        native.dst_alpha_blendfactor = Native(b.dstAlpha);
        native.alpha_blend_op = Native(b.alphaOp);
    }

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs->handle;
    info.fragment_shader = ps->handle;
    constexpr SDL_GPUPrimitiveType topologies[] = {SDL_GPU_PRIMITIVETYPE_POINTLIST, SDL_GPU_PRIMITIVETYPE_LINELIST,
        SDL_GPU_PRIMITIVETYPE_LINESTRIP, SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP};
    const bool triangleFan = desc.topology == PrimitiveTopology::TriangleFan;
    const auto topology = triangleFan ? PrimitiveTopology::TriangleList : desc.topology;
    info.primitive_type = topologies[static_cast<size_t>(topology)];
    info.vertex_input_state = {buffers, bufferCount, attributes, desc.vertexLayout.attributeCount};
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_CLOCKWISE;
    info.rasterizer_state.fill_mode = desc.raster.fill == FillMode::Wireframe ? SDL_GPU_FILLMODE_LINE : SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = desc.raster.cull == CullMode::Back ? SDL_GPU_CULLMODE_BACK :
                                      desc.raster.cull == CullMode::Front ? SDL_GPU_CULLMODE_FRONT : SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.enable_depth_clip = true;
    info.rasterizer_state.enable_depth_bias = desc.raster.depthBias != 0 || desc.raster.slopeScaledBias != 0;
    info.rasterizer_state.depth_bias_constant_factor = desc.raster.depthBias * 16777216.0f;
    info.rasterizer_state.depth_bias_slope_factor = desc.raster.slopeScaledBias;
    info.multisample_state.sample_count = Samples(desc.sampleCount);
    const auto &d = desc.depthStencil;
    const bool hasDepth = desc.depthFormat != Format::Unknown;
    auto &depth = info.depth_stencil_state;
    depth.enable_depth_test = hasDepth && d.depthTest;
    depth.enable_depth_write = hasDepth && d.depthWrite;
    depth.enable_stencil_test = hasDepth && d.stencilTest;
    depth.compare_op = Native(d.depthFunc);
    depth.front_stencil_state = Native(d.front);
    depth.back_stencil_state = Native(d.back);
    depth.compare_mask = d.stencilReadMask;
    depth.write_mask = d.stencilWriteMask;
    info.target_info = {colors, colorCount, TextureFormat(desc.depthFormat), hasDepth, 0, 0, 0};
    auto *pipeline = SDL_CreateGPUGraphicsPipeline(m_device, &info);
    if (!pipeline)
    {
        Log(2, "SDL GPU pipeline: %s", SDL_GetError());
        return false;
    }
    out = GPUPipeline{pipeline, streamForSlot, bufferCount, {vs->samplerMask, ps->samplerMask},
        {vs->cubeMask, ps->cubeMask}, {vs->volumeMask, ps->volumeMask}, {vs->uniforms, ps->uniforms}, desc.raster.scissor,
        triangleFan, {vs->usesDxsoConstants, ps->usesDxsoConstants}, vertexFormats};
    return true;
}

// ---- persistent pipeline cache ------------------------------------------------------------------------------------
// SDL does not promise that object creation is thread-safe, so the prebuild thread reads the records and compiles
// the shaders (glslang, the slow part) on a few threads, and the SDL shaders and pipelines are created
// on the render thread in short slices at the end of each frame.
void SDLGPUDevice::OpenPipelineStore(const DeviceDesc &desc)
{
    if (m_cacheDirectory.empty())
        return;
    const std::filesystem::path directory = std::filesystem::path(m_cacheDirectory) / (std::string("sdlgpu-") + BackendName(m_caps.backend));
    if (!m_store.Open(directory, [this](void *object) {
            auto *pipeline = static_cast<GPUPipeline *>(object);
            SDL_ReleaseGPUGraphicsPipeline(m_device, pipeline->handle);
            delete pipeline;
        }, desc.maxPrebuiltPipelines))
    {
        Log(1, "SDL GPU: no pipeline cache, cannot use %s", directory.string().c_str());
        return;
    }
    const size_t records = m_store.LoadedRecords().size();
    if (!records)
        return;
    if (!desc.prebuildPipelines || m_caps.softwareRenderer)
    {
        Log(0, "SDL GPU: pipeline prebuild off (%u pipelines recorded)", (unsigned)records);
        return;
    }
    Log(0, "SDL GPU: building %u recorded pipelines over the next frames", (unsigned)records);
    m_store.StartPrebuild([this](PipelineStore &store) { PrebuildPipelines(store); });
}

void SDLGPUDevice::PrebuildPipelines(PipelineStore &store)
{
    struct Module
    {
        StoredShader source;
        GPUCode code;
        bool ok = false;
    };
    struct Shared
    {
        std::unordered_map<ModuleId, Module, ModuleIdHash> modules;
        std::unordered_map<ModuleId, SDL_GPUShader *, ModuleIdHash> created;
        uint32_t built = 0, failed = 0, skipped = 0, records = 0;
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    };
    auto shared = std::make_shared<Shared>();
    struct Job
    {
        std::string record;
        PipelineDesc desc;
        ModuleId vs, ps;
    };
    std::vector<Job> jobs;
    const std::vector<std::string> &records = store.LoadedRecords();
    shared->records = (uint32_t)records.size();
    for (const std::string &record : records)
    {
        Job job;
        if (!ParsePipeline(record, job.desc, job.vs, job.ps) || !PipelineDescValid(job.desc, m_caps))
        {
            ++shared->skipped;
            continue;
        }
        job.record = record;
        shared->modules.emplace(job.vs, Module{});
        shared->modules.emplace(job.ps, Module{});
        jobs.push_back(std::move(job));
    }
    // load and compile every module once, in parallel
    std::vector<std::pair<const ModuleId, Module> *> pending;
    for (auto &module : shared->modules)
        pending.push_back(&module);
    std::atomic<bool> stop{false};
    PipelineStore::ParallelFor(pending.size(), PipelineStore::PrebuildThreads(), stop, [&](size_t i) {
        if (store.Stopping())
        {
            stop = true;
            return;
        }
        auto &[id, module] = *pending[i];
        module.ok = store.LoadShader(id, module.source) && ShaderCode(module.source.Desc(), module.code);
    });
    for (Job &job : jobs)
    {
        if (store.Stopping())
            return;
        const Module &vs = shared->modules.at(job.vs), &ps = shared->modules.at(job.ps);
        if (!vs.ok || !ps.ok || vs.source.stage != ShaderStage::Vertex || ps.source.stage != ShaderStage::Pixel)
        {
            ++shared->skipped;
            continue;
        }
        store.QueueRenderStep([this, &store, shared, job = std::move(job)]() {
            if (store.Claimed(job.record))
                return;
            auto shader = [&](const ModuleId &id) -> GPUShader {
                const Module &module = shared->modules.at(id);
                const ShaderDesc d = module.source.Desc();
                auto found = shared->created.find(id);
                if (found == shared->created.end())
                {
                    SDL_GPUShader *created = CreateGPUShader(d, module.code);
                    found = shared->created.emplace(id, created).first;
                }
                return GPUShader{found->second, d.samplerMask, d.samplerCubeMask, d.samplerVolumeMask, d.uniformBlocks,
                                 d.usesDxsoConstants, id};
            };
            const GPUShader vs = shader(job.vs), ps = shader(job.ps);
            auto pipeline = std::make_unique<GPUPipeline>();
            if (!vs.handle || !ps.handle || !BuildPipeline(job.desc, vs, ps, *pipeline))
            {
                ++shared->failed;
                return;
            }
            ++shared->built;
            if (store.Offer(job.record, pipeline.get()))
                pipeline.release();
            else
                SDL_ReleaseGPUGraphicsPipeline(m_device, pipeline->handle);
        });
    }
    store.QueueRenderStep([this, &store, shared]() {
        for (auto &created : shared->created) // pipelines keep what they need; the shaders can go
            if (created.second)
                SDL_ReleaseGPUShader(m_device, created.second);
        shared->created.clear();
        char summary[256];
        snprintf(summary, sizeof(summary), "SDL GPU: prebuilt %u of %u recorded pipelines in %.2f s (%u without saved shaders, %u failed)",
                 shared->built, shared->records,
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - shared->start).count(), shared->skipped, shared->failed);
        store.SetSummary(summary);
    });
}

void SDLGPUDevice::ReportPrebuild()
{
    FlushDeferredLogs();
    std::string summary;
    if (m_store.TakeSummary(summary))
        Log(0, "%s", summary.c_str());
}


void SDLGPUDevice::DestroyPipeline(Pipeline p)
{
    if (auto *pipeline = Find(m_pipelines, p.id))
    {
        SDL_ReleaseGPUGraphicsPipeline(m_device, pipeline->handle);
        m_pipelines.erase(p.id);
    }
}

bool SDLGPUDevice::CreateDefaults()
{
    m_defaultSampler = CreateSampler({});
    if (!m_defaultSampler)
        return false;
    const uint32_t black = 0xFF000000;
    for (uint32_t i = 0; i < 3; ++i)
    {
        TextureDesc desc;
        desc.type = static_cast<TextureType>(i);
        m_dummy[i] = CreateTexture(desc);
        if (!m_dummy[i])
            return false;
        for (uint32_t face = 0; face < (desc.type == TextureType::Cube ? 6u : 1u); ++face)
        {
            TextureRegion region;
            region.slice = face;
            UpdateTexture(m_dummy[i], region, &black, 0);
        }
    }
    return Submit(true);
}

void SDLGPUDevice::SetVsync(bool vsync)
{
    if (!m_window)
        return;
    const auto mode = !vsync && SDL_WindowSupportsGPUPresentMode(m_device, m_window, SDL_GPU_PRESENTMODE_IMMEDIATE)
                      ? SDL_GPU_PRESENTMODE_IMMEDIATE : SDL_GPU_PRESENTMODE_VSYNC;
    SDL_SetGPUSwapchainParameters(m_device, m_window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode);
}

void SDLGPUDevice::ResizeSwapchain(uint32_t width, uint32_t height, bool vsync)
{
    EndRenderPass();
    Submit(false);
    m_frame = false;
    if (!width || !height)
        return;
    if (width != m_width || height != m_height)
    {
        TextureDesc desc;
        desc.width = width;
        desc.height = height;
        desc.usage = TEXTURE_SAMPLED | TEXTURE_RENDER_TARGET | TEXTURE_READBACK;
        const auto replacement = CreateTexture(desc);
        if (!replacement)
            return;
        DestroyTexture(m_backbuffer);
        m_backbuffer = replacement;
        m_width = width;
        m_height = height;
    }
    SetVsync(vsync);
}

bool SDLGPUDevice::BeginFrame()
{
    if (m_frame)
        return false;
    if (m_window)
    {
        int width = 0, height = 0;
        if (!SDL_GetWindowSizeInPixels(m_window, &width, &height) || width <= 0 || height <= 0 ||
            (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED))
            return false;
    }
    m_frame = Command();
    return m_frame;
}

void SDLGPUDevice::EndFrame(bool present)
{
    EndRenderPass();
    m_store.RunRenderSteps(0.002); // a slice of the pipeline prebuild per frame
    ReportPrebuild();
    if (m_frame && present && m_window && Command())
    {
        SDL_GPUTexture *image = nullptr;
        Uint32 width = 0, height = 0;
        if (SDL_WaitAndAcquireGPUSwapchainTexture(m_command, m_window, &image, &width, &height) && image)
        {
            const auto *source = Find(m_textures, m_backbuffer.id);
            const Rect area = FitAspect(width, height, m_presentAspect);
            if (area.width != static_cast<int32_t>(width) || area.height != static_cast<int32_t>(height))
            {
                SDL_GPUColorTargetInfo black{};
                black.texture = image;
                black.clear_color = {0, 0, 0, 1};
                black.load_op = SDL_GPU_LOADOP_CLEAR;
                black.store_op = SDL_GPU_STOREOP_STORE;
                SDL_EndGPURenderPass(SDL_BeginGPURenderPass(m_command, &black, 1, nullptr));
            }
            Blit({source->handle, 0, 0, 0, 0, m_width, m_height},
                 {image, 0, 0, static_cast<Uint32>(area.x), static_cast<Uint32>(area.y), static_cast<Uint32>(area.width),
                  static_cast<Uint32>(area.height)}, true);
        }
    }
    Submit(false);
    m_frame = false;
}

bool SDLGPUDevice::StartPass(const RenderPassDesc &desc)
{
    if (!Command() || desc.colorCount > RHI_MAX_RENDER_TARGETS)
        return false;
    SDL_GPUColorTargetInfo colors[RHI_MAX_RENDER_TARGETS]{};
    SDL_GPUDepthStencilTargetInfo z{};
    uint32_t width = 0, height = 0, samples = 0;
    const auto compatible = [&](const GPUTexture *texture, const RenderTargetView &view, uint32_t usage) {
        if (!texture || !(texture->desc.usage & usage) || view.mipLevel >= texture->desc.mipLevels)
            return false;
        const auto &td = texture->desc;
        const uint32_t slices = td.type == TextureType::Cube ? 6 : MipSize(td.depth, view.mipLevel);
        if (view.slice >= slices)
            return false;
        const uint32_t w = MipSize(td.width, view.mipLevel);
        const uint32_t h = MipSize(td.height, view.mipLevel);
        if (!samples)
        {
            width = w;
            height = h;
            samples = td.sampleCount;
        }
        return width == w && height == h && samples == td.sampleCount;
    };
    for (uint32_t i = 0; i < desc.colorCount; ++i)
    {
        const auto &view = desc.color[i];
        const auto *texture = Target(view);
        if (!compatible(texture, view, TEXTURE_RENDER_TARGET))
            return false;
        auto &color = colors[i];
        color.texture = texture->handle;
        color.mip_level = view.mipLevel;
        color.layer_or_depth_plane = view.slice;
        color.load_op = desc.clearFlags & CLEAR_COLOR ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        color.store_op = SDL_GPU_STOREOP_STORE;
        const auto *rgba = desc.clearColor;
        color.clear_color = {rgba[0], rgba[1], rgba[2], rgba[3]};
    }
    if (desc.hasDepth)
    {
        const auto *texture = Target(desc.depth);
        if (!compatible(texture, desc.depth, TEXTURE_DEPTH_STENCIL) || desc.depth.mipLevel > 255 || desc.depth.slice > 255)
            return false;
        z.texture = texture->handle;
#if SDL_VERSION_ATLEAST(3, 4, 0)
        z.mip_level = static_cast<Uint8>(desc.depth.mipLevel);
        z.layer = static_cast<Uint8>(desc.depth.slice);
#else
        if (desc.depth.mipLevel || desc.depth.slice)
            return false;
#endif
        z.load_op = desc.clearFlags & CLEAR_DEPTH ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        z.store_op = SDL_GPU_STOREOP_STORE;
        if (GetFormatInfo(texture->desc.format).stencil)
        {
            z.stencil_load_op = desc.clearFlags & CLEAR_STENCIL ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
            z.stencil_store_op = SDL_GPU_STOREOP_STORE;
            z.clear_stencil = desc.clearStencil;
        }
        z.clear_depth = desc.clearDepth;
    }
    if (!samples)
        return false;
    m_passSize = {0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
    m_pass = SDL_BeginGPURenderPass(m_command, colors, desc.colorCount, desc.hasDepth ? &z : nullptr);
    return m_pass != nullptr;
}

void SDLGPUDevice::BeginRenderPass(const RenderPassDesc &desc)
{
    EndRenderPass();
    m_hasPass = StartPass(desc);
    m_targets = desc;
    m_targets.clearFlags = 0;
    m_viewport = {0, 0, static_cast<float>(m_passSize.width), static_cast<float>(m_passSize.height), 0, 1};
    m_scissor = {0, 0, m_passSize.width, m_passSize.height};
}

void SDLGPUDevice::EndRenderPass()
{
    SuspendPass();
    m_hasPass = false;
}

void SDLGPUDevice::ClearAttachments(uint32_t flags, const float color[4], float depth, uint8_t stencil, const Rect *rect)
{
    if (!m_hasPass)
        return;
    const auto *depthTarget = m_targets.hasDepth ? Target(m_targets.depth) : nullptr;
    if (!depthTarget)
        flags &= ~(CLEAR_DEPTH | CLEAR_STENCIL);
    else if (!GetFormatInfo(depthTarget->desc.format).stencil)
        flags &= ~CLEAR_STENCIL;
    if (!m_targets.colorCount)
        flags &= ~CLEAR_COLOR;
    if (!flags)
        return;
    if (rect)
    {
        const SDL_Rect full{0, 0, m_passSize.width, m_passSize.height};
        const SDL_Rect requested{rect->x, rect->y, rect->width, rect->height};
        SDL_Rect clipped{};
        if (!SDL_GetRectIntersection(&full, &requested, &clipped))
            return;
        if (!SDL_RectsEqual(&full, &clipped))
        {
            if (!RenderClear(flags, color, depth, stencil, {clipped.x, clipped.y, clipped.w, clipped.h}))
                Log(2, "SDL GPU rectangular clear failed");
            return;
        }
    }
    SuspendPass();
    RenderPassDesc clear = m_targets;
    clear.clearFlags = flags;
    clear.clearDepth = depth;
    clear.clearStencil = stencil;
    if (flags & CLEAR_COLOR)
        std::memcpy(clear.clearColor, color, sizeof(clear.clearColor));
    if (StartPass(clear))
        SuspendPass();
}

static std::string ClearFragment(ShaderLanguage lang, unsigned colors, uint32_t flags)
{
    const bool color = flags & CLEAR_COLOR;
    const bool depth = flags & CLEAR_DEPTH;
    if (lang == ShaderLanguage::GLSL_SDLGPU)
    {
        std::string code = "#version 450\n";
        if (color || depth)
            code += "layout(set=3,binding=0,std140) uniform Clear { vec4 rgba; vec4 depth; } data;\n";
        if (color)
            for (unsigned i = 0; i < colors; ++i)
                code += "layout(location=" + std::to_string(i) + ") out vec4 c" + std::to_string(i) + ";\n";
        code += "void main() {\n";
        if (color)
            for (unsigned i = 0; i < colors; ++i)
                code += "c" + std::to_string(i) + " = data.rgba;\n";
        if (depth)
            code += "gl_FragDepth = data.depth.x;\n";
        return code + "}\n";
    }
    const bool metal = lang == ShaderLanguage::MSL_SDLGPU;
    std::string code = metal ? "#include <metal_stdlib>\nusing namespace metal;\n" : "";
    if (!color && !depth)
        return code + (metal ? "fragment void main0() {}\n" : "void main() {}\n");
    code += metal ? "struct Clear { float4 rgba; float4 depth; };\n" :
                    "cbuffer Clear : register(b0, space3) { float4 rgba; float4 depth; };\n";
    code += "struct Output {\n";
    if (color)
        for (unsigned i = 0; i < colors; ++i)
        {
            const auto n = std::to_string(i);
            code += "float4 c" + n + (metal ? " [[color(" + n + ")]];\n" : " : SV_Target" + n + ";\n");
        }
    if (depth)
        code += metal ? "float d [[depth(any)]];\n" : "float d : SV_Depth;\n";
    code += metal ? "};\nfragment Output main0(constant Clear &data [[buffer(0)]]) {\n" : "};\nOutput main() {\n";
    code += "Output result;\n";
    const std::string prefix = metal ? "data." : "";
    if (color)
        for (unsigned i = 0; i < colors; ++i)
            code += "result.c" + std::to_string(i) + " = " + prefix + "rgba;\n";
    if (depth)
        code += "result.d = " + prefix + "depth.x;\n";
    return code + "return result;\n}\n";
}

bool SDLGPUDevice::RenderClear(uint32_t flags, const float color[4], float depth, uint8_t stencil, const Rect &rect)
{
    if (!m_pass && !StartPass(m_targets))
        return false;
    PipelineDesc desc{};
    uint32_t samples = 1;
    for (uint32_t i = 0; i < m_targets.colorCount; ++i)
    {
        const auto &target = Target(m_targets.color[i])->desc;
        desc.colorFormats[i] = target.format;
        desc.blend[i].writeMask = flags & CLEAR_COLOR ? 0xF : 0;
        samples = target.sampleCount;
    }
    if (m_targets.hasDepth)
    {
        const auto &target = Target(m_targets.depth)->desc;
        desc.depthFormat = target.format;
        samples = target.sampleCount;
    }
    desc.sampleCount = samples;
    const auto existing = std::find_if(m_clearPipelines.begin(), m_clearPipelines.end(), [&](const auto &entry) {
        return entry.depth == desc.depthFormat && entry.flags == flags && entry.samples == samples &&
               std::equal(std::begin(entry.colors), std::end(entry.colors), std::begin(desc.colorFormats));
    });
    Pipeline pipeline = existing == m_clearPipelines.end() ? Pipeline{} : existing->pipeline;
    const bool usesUniforms = flags & (CLEAR_COLOR | CLEAR_DEPTH);
    if (!pipeline)
    {
        ShaderDesc shader;
        shader.language = m_caps.shaderLanguage;
        if (shader.language == ShaderLanguage::MSL_SDLGPU)
            shader.entryPoint = "main0";
        if (!m_clearVS)
        {
            switch (shader.language)
            {
            case ShaderLanguage::GLSL_SDLGPU:
                shader.code = "#version 450\nvoid main() { gl_Position=vec4(gl_VertexIndex == 1 ? 3.0 : -1.0,"
                              "gl_VertexIndex == 2 ? 3.0 : -1.0,0.0,1.0); }\n";
                break;
            case ShaderLanguage::MSL_SDLGPU:
                shader.code = "#include <metal_stdlib>\nusing namespace metal;\n"
                              "vertex float4 main0(uint i [[vertex_id]]) { return float4(i==1 ? 3.0 : -1.0,i==2 ? 3.0 : -1.0,0.0,1.0); }";
                break;
            default: return false;
            }
            shader.debugName = "rectangular clear vertex";
            m_clearVS = CreateShader(shader);
            if (!m_clearVS)
                return false;
        }
        const auto code = ClearFragment(shader.language, m_targets.colorCount, flags);
        shader.code = code.c_str();
        shader.stage = ShaderStage::Pixel;
        shader.uniformBlocks = usesUniforms;
        shader.debugName = "rectangular clear fragment";
        desc.vertexShader = m_clearVS;
        desc.pixelShader = CreateShader(shader);
        if (!desc.pixelShader)
            return false;
        desc.raster.cull = CullMode::None;
        desc.depthStencil.depthTest = desc.depthStencil.depthWrite = (flags & CLEAR_DEPTH) != 0;
        desc.depthStencil.depthFunc = CompareFunc::Always;
        desc.depthStencil.stencilTest = flags & CLEAR_STENCIL;
        desc.depthStencil.front.pass = desc.depthStencil.back.pass = StencilOp::Replace;
        pipeline = CreatePipeline(desc);
        DestroyShader(desc.pixelShader);
        if (!pipeline)
            return false;
        ClearPipeline entry{};
        std::copy(std::begin(desc.colorFormats), std::end(desc.colorFormats), std::begin(entry.colors));
        entry.depth = desc.depthFormat;
        entry.flags = flags;
        entry.samples = samples;
        entry.pipeline = pipeline;
        m_clearPipelines.push_back(entry);
    }
    SDL_BindGPUGraphicsPipeline(m_pass, Find(m_pipelines, pipeline.id)->handle);
    const SDL_GPUViewport viewport{0, 0, static_cast<float>(m_passSize.width), static_cast<float>(m_passSize.height), 0, 1};
    SDL_SetGPUViewport(m_pass, &viewport);
    const SDL_Rect scissor{rect.x, rect.y, rect.width, rect.height};
    SDL_SetGPUScissor(m_pass, &scissor);
    SDL_SetGPUStencilReference(m_pass, stencil);
    if (usesUniforms)
    {
        float data[8]{};
        if (flags & CLEAR_COLOR)
            std::copy_n(color, 4, data);
        data[4] = depth;
        SDL_PushGPUFragmentUniformData(m_command, 0, data, sizeof(data));
    }
    SDL_DrawGPUPrimitives(m_pass, 3, 1, 0, 0);
    return true;
}

void SDLGPUDevice::SetVertexBuffer(uint32_t stream, Buffer b, uint64_t offset, uint32_t)
{
    if (stream < RHI_MAX_VERTEX_STREAMS && offset <= std::numeric_limits<uint32_t>::max())
        m_vertex[stream] = {b, static_cast<Uint32>(offset)};
}

void SDLGPUDevice::SetIndexBuffer(Buffer b, uint64_t offset, bool index32)
{
    if (offset <= std::numeric_limits<uint32_t>::max())
    {
        m_index = {b, static_cast<Uint32>(offset)};
        m_index32 = index32;
    }
}

void SDLGPUDevice::SetConstants(ShaderStage stage, const void *data, uint32_t size)
{
    const bool splitVertexBlock = stage == ShaderStage::Vertex && size == RHI_VS_CONSTANT_BYTES;
    if (!data || size % 16 || (size > RHI_SDLGPU_UNIFORM_BYTES && !splitVertexBlock))
        return;
    auto &uniforms = m_uniforms[static_cast<size_t>(stage)];
    const auto *begin = static_cast<const uint8_t *>(data);
    uniforms.assign(begin, begin + size);
}

void SDLGPUDevice::SetTexture(ShaderStage stage, uint32_t slot, Texture t, Sampler s)
{
    if (slot < (stage == ShaderStage::Vertex ? RHI_MAX_VS_SAMPLERS : RHI_MAX_PS_SAMPLERS))
        m_bindings[static_cast<size_t>(stage)][slot] = {t, s};
}

bool SDLGPUDevice::BindDraw()
{
    if (!m_hasPass || (!m_pass && !StartPass(m_targets)))
        return false;
    auto *pipeline = Find(m_pipelines, m_pipeline.id);
    if (!pipeline)
        return false;
    SDL_BindGPUGraphicsPipeline(m_pass, pipeline->handle);
    SDL_SetGPUViewport(m_pass, &m_viewport);
    const SDL_Rect full{0, 0, m_passSize.width, m_passSize.height};
    SDL_Rect scissor = full;
    if (pipeline->scissor && !SDL_GetRectIntersection(&full, &m_scissor, &scissor))
        return false;
    SDL_SetGPUScissor(m_pass, &scissor);
    SDL_SetGPUBlendConstants(m_pass, m_blend);
    SDL_SetGPUStencilReference(m_pass, m_stencilRef);
    SDL_GPUBufferBinding vertexBindings[RHI_MAX_VERTEX_STREAMS];
    for (uint32_t slot = 0; slot < pipeline->vertexStreamCount; ++slot)
    {
        const auto &stream = m_vertex[pipeline->vertexStreams[slot]];
        const auto *buffer = Find(m_buffers, stream.buffer.id);
        if (!buffer || !(buffer->usage & BUFFER_VERTEX) || stream.offset >= buffer->size)
            return false;
        vertexBindings[slot] = {buffer->handle, stream.offset};
    }
    if (pipeline->vertexStreamCount)
        SDL_BindGPUVertexBuffers(m_pass, 0, vertexBindings, pipeline->vertexStreamCount);
    for (uint32_t stage = 0; stage < 2; ++stage)
    {
        PackedFormats sampledFormats;
        SDL_GPUTextureSamplerBinding bindings[RHI_MAX_PS_SAMPLERS]{};
        uint32_t count = 0;
        for (uint32_t slot = 0; slot < RHI_MAX_PS_SAMPLERS; ++slot)
        {
            const auto bit = 1u << slot;
            if (!(pipeline->samplerMask[stage] & bit))
                continue;
            const auto &state = m_bindings[stage][slot];
            const auto type = pipeline->cubeMask[stage] & bit ? TextureType::Cube :
                              pipeline->volumeMask[stage] & bit ? TextureType::Tex3D : TextureType::Tex2D;
            const auto *texture = Find(m_textures, state.texture.id);
            if (!texture || texture->desc.type != type || !(texture->desc.usage & TEXTURE_SAMPLED) || texture->desc.sampleCount != 1)
                texture = Find(m_textures, m_dummy[static_cast<size_t>(type)].id);
            const auto *sampler = Find(m_samplers, state.sampler.id);
            if (!sampler)
                sampler = Find(m_samplers, m_defaultSampler.id);
            bindings[count++] = {texture->handle, *sampler};
            sampledFormats.Set(slot, SampleSwizzle(texture->desc.format));
        }
        if (pipeline->uniforms[stage])
        {
            auto &uniforms = m_uniforms[stage];
            if (uniforms.empty())
                return false;
            if (pipeline->usesDxsoConstants[stage])
            {
                const size_t blockSize = stage ? RHI_PS_CONSTANT_BYTES : RHI_VS_CONSTANT_BYTES;
                if (uniforms.size() != blockSize)
                    return false;
                // The last two vec4s carry per-slot vertex and sampling formats.
                if (!stage)
                    pipeline->vertexFormats.Write(uniforms.data() + blockSize - 32);
                sampledFormats.Write(uniforms.data() + blockSize - 16);
            }
            auto push = stage ? SDL_PushGPUFragmentUniformData : SDL_PushGPUVertexUniformData;
            // Only the translator's vertex block is larger than one slot. A larger custom block cannot be bound.
            const auto size = static_cast<Uint32>(uniforms.size());
            const Uint32 head = std::min<Uint32>(size, RHI_SDLGPU_UNIFORM_BYTES);
            if (head < size && !pipeline->usesDxsoConstants[stage])
                return false;
            push(m_command, 0, uniforms.data(), head);
            if (head < size)
                push(m_command, 1, uniforms.data() + head, size - head);
        }
        if (count)
        {
            auto bind = stage ? SDL_BindGPUFragmentSamplers : SDL_BindGPUVertexSamplers;
            bind(m_pass, 0, bindings, count);
        }
    }
    return true;
}

void SDLGPUDevice::Draw(uint32_t count, uint32_t first, uint32_t instances)
{
    const auto *pipeline = Find(m_pipelines, m_pipeline.id);
    if (!pipeline || !count || !instances)
        return;
    if (pipeline->triangleFan)
        DrawFan(count, first, 0, instances, nullptr);
    else if (BindDraw())
        SDL_DrawGPUPrimitives(m_pass, count, instances, first, 0);
}

void SDLGPUDevice::DrawIndexed(uint32_t count, uint32_t first, int32_t base, uint32_t instances)
{
    const auto *buffer = Find(m_buffers, m_index.buffer.id);
    const auto *pipeline = Find(m_pipelines, m_pipeline.id);
    const uint32_t indexSize = m_index32 ? 4 : 2;
    const auto end = (static_cast<uint64_t>(first) + count) * indexSize + m_index.offset;
    if (!pipeline || !buffer || !(buffer->usage & BUFFER_INDEX) || !count || !instances || end > buffer->size)
        return;
    if (pipeline->triangleFan)
    {
        if (end <= buffer->indices.size())
            DrawFan(count, first, base, instances, buffer->indices.data() + m_index.offset);
        return;
    }
    if (!BindDraw())
        return;
    const SDL_GPUBufferBinding bind{buffer->handle, m_index.offset};
    SDL_BindGPUIndexBuffer(m_pass, &bind, m_index32 ? SDL_GPU_INDEXELEMENTSIZE_32BIT : SDL_GPU_INDEXELEMENTSIZE_16BIT);
    SDL_DrawGPUIndexedPrimitives(m_pass, count, instances, first, base, 0);
}

void SDLGPUDevice::DrawFan(uint32_t count, uint32_t first, int32_t base, uint32_t instances, const uint8_t *indices)
{
    if (!m_hasPass || count < 3 || uint64_t(first) + count - 1 > std::numeric_limits<uint32_t>::max() ||
        uint64_t(count - 2) * 3 * sizeof(uint32_t) > std::numeric_limits<uint32_t>::max())
        return;
    const auto readIndex = [&](uint32_t vertex) -> uint32_t {
        const auto offset = static_cast<size_t>(first) + vertex;
        if (!indices)
            return static_cast<uint32_t>(offset);
        if (m_index32)
        {
            uint32_t value;
            std::memcpy(&value, indices + offset * sizeof(value), sizeof(value));
            return value;
        }
        uint16_t value;
        std::memcpy(&value, indices + offset * sizeof(value), sizeof(value));
        return value;
    };
    std::vector<uint32_t> expanded;
    expanded.reserve((count - 2) * 3);
    const uint32_t anchor = readIndex(0);
    for (uint32_t i = 1; i + 1 < count; ++i)
    {
        expanded.push_back(anchor);
        expanded.push_back(readIndex(i));
        expanded.push_back(readIndex(i + 1));
    }
    const Buffer buffer = CreateBuffer({expanded.size() * sizeof(uint32_t), BUFFER_INDEX}, expanded.data());
    if (buffer && BindDraw())
    {
        const SDL_GPUBufferBinding binding{Find(m_buffers, buffer.id)->handle, 0};
        SDL_BindGPUIndexBuffer(m_pass, &binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        SDL_DrawGPUIndexedPrimitives(m_pass, static_cast<Uint32>(expanded.size()), instances, 0, base, 0);
    }
    DestroyBuffer(buffer);
}

void SDLGPUDevice::Blit(const SDL_GPUBlitRegion &src, const SDL_GPUBlitRegion &dst, bool linear)
{
    SDL_GPUBlitInfo info{};
    info.source = src;
    info.destination = dst;
    info.load_op = SDL_GPU_LOADOP_LOAD;
    info.filter = linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
    SDL_BlitGPUTexture(m_command, &info);
}

Texture SDLGPUDevice::Resolve(const GPUTexture &source, uint32_t level, uint32_t slice)
{
    if (!(source.desc.usage & TEXTURE_RENDER_TARGET) || GetFormatInfo(source.desc.format).depth || !Command())
        return {};
    const auto handle = source.handle;
    TextureDesc desc;
    desc.format = source.desc.format;
    desc.width = MipSize(source.desc.width, level);
    desc.height = MipSize(source.desc.height, level);
    desc.usage = TEXTURE_RENDER_TARGET | TEXTURE_SAMPLED | TEXTURE_READBACK;
    const auto resolved = CreateTexture(desc);
    if (!resolved)
        return {};
    SuspendPass();
    SDL_GPUColorTargetInfo color{};
    color.texture = handle;
    color.mip_level = level;
    color.layer_or_depth_plane = slice;
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
    color.resolve_texture = Find(m_textures, resolved.id)->handle;
    if (auto *pass = SDL_BeginGPURenderPass(m_command, &color, 1, nullptr))
    {
        SDL_EndGPURenderPass(pass);
        return resolved;
    }
    DestroyTexture(resolved);
    return {};
}

void SDLGPUDevice::CopyTexture(Texture src, const TextureRegion &sr, Texture dst, const TextureRegion &dr, bool linear)
{
    const auto *source = Find(m_textures, src.id), *dest = Find(m_textures, dst.id);
    SDL_GPUTextureRegion a{}, b{};
    if (!source || !dest || dest->desc.sampleCount != 1 ||
        !Region(*source, sr, a) || !Region(*dest, dr, b) || src.id == dst.id || !Command())
        return;
    if (source->desc.sampleCount > 1)
    {
        if (const auto resolved = Resolve(*source, a.mip_level, a.layer))
        {
            auto region = sr;
            region.mipLevel = region.slice = 0;
            CopyTexture(resolved, region, dst, dr, linear);
            DestroyTexture(resolved);
        }
        return;
    }
    SuspendPass();
    if (a.w == b.w && a.h == b.h && a.d == b.d && TextureFormat(source->desc.format) == TextureFormat(dest->desc.format))
    {
        const SDL_GPUTextureLocation from{a.texture, a.mip_level, a.layer, a.x, a.y, a.z};
        const SDL_GPUTextureLocation to{b.texture, b.mip_level, b.layer, b.x, b.y, b.z};
        auto *copy = SDL_BeginGPUCopyPass(m_command);
        SDL_CopyGPUTextureToTexture(copy, &from, &to, a.w, a.h, a.d, false);
        SDL_EndGPUCopyPass(copy);
    }
    else if (!GetFormatInfo(source->desc.format).depth && !GetFormatInfo(dest->desc.format).depth &&
             (source->desc.usage & TEXTURE_SAMPLED) && (dest->desc.usage & TEXTURE_RENDER_TARGET) && a.d == 1 && b.d == 1)
        Blit({a.texture, a.mip_level, a.layer + a.z, a.x, a.y, a.w, a.h},
             {b.texture, b.mip_level, b.layer + b.z, b.x, b.y, b.w, b.h}, linear);
}

void SDLGPUDevice::CopyBackbufferToTexture(Texture dst, const TextureRegion &dr, bool linear)
{
    CopyTexture(m_backbuffer, {}, dst, dr, linear);
}

bool SDLGPUDevice::ReadTexture(Texture id, const TextureRegion &r, void *out, uint32_t outPitch)
{
    const auto *texture = Find(m_textures, id.id);
    SDL_GPUTextureRegion region{};
    if (!texture || !out || GetFormatInfo(texture->desc.format).depth ||
        !Region(*texture, r, region) || !Command())
        return false;
    if (texture->desc.sampleCount > 1)
    {
        const auto resolved = Resolve(*texture, region.mip_level, region.layer);
        if (!resolved)
            return false;
        auto source = r;
        source.mipLevel = source.slice = 0;
        const bool ok = ReadTexture(resolved, source, out, outPitch);
        DestroyTexture(resolved);
        return ok;
    }
    const auto &fi = GetFormatInfo(texture->desc.format);
    const uint32_t pitch = FormatRowPitch(texture->desc.format, region.w);
    const size_t rows = static_cast<size_t>((region.h + fi.blockHeight - 1) / fi.blockHeight) * region.d;
    if ((outPitch && outPitch < pitch) || rows * pitch > std::numeric_limits<uint32_t>::max())
        return false;
    auto *transfer = Transfer(static_cast<uint32_t>(rows * pitch), SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
    if (!transfer)
        return false;
    SuspendPass();
    auto *copy = SDL_BeginGPUCopyPass(m_command);
    const SDL_GPUTextureTransferInfo destination{transfer, 0, 0, 0};
    SDL_DownloadFromGPUTexture(copy, &region, &destination);
    SDL_EndGPUCopyPass(copy);
    const bool submitted = Submit(true);
    const auto *mapped = submitted ? static_cast<const uint8_t *>(SDL_MapGPUTransferBuffer(m_device, transfer, false)) : nullptr;
    const bool ok = mapped != nullptr;
    if (ok)
    {
        auto *bytes = static_cast<uint8_t *>(out);
        for (size_t row = 0; row < rows; ++row)
            std::memcpy(bytes + row * (outPitch ? outPitch : pitch), mapped + row * pitch, pitch);
        SDL_UnmapGPUTransferBuffer(m_device, transfer);
    }
    SDL_ReleaseGPUTransferBuffer(m_device, transfer);
    return ok;
}

} // namespace

Device *CreateSDLGPUDevice(const DeviceDesc &desc)
{
    auto device = std::make_unique<SDLGPUDevice>();
    return device->Init(desc) ? device.release() : nullptr;
}

} // namespace rhi
