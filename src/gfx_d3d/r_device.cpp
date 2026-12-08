#include "r_device.h"
#include <gfx_rhi/backend_selection.h>
#include <gfx_rhi/shader/dxbc.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <utility>
#include <vector>

using namespace rhi;

namespace
{

constexpr uint32_t colorTargetCount = RHI_MAX_RENDER_TARGETS;
constexpr uint32_t streamCount = RHI_MAX_VERTEX_STREAMS;
constexpr uint32_t defaultInstances = 1024; // elements in the stream that feeds unprovided vertex inputs

template <size_t N>
struct Constants
{
    float values[N][4]{};
    int32_t integers[16][4]{};
    uint32_t booleans[16]{};
    float parameters[4][4]{};
};

static_assert(sizeof(Constants<256>) == RHI_VS_CONSTANT_BYTES);
static_assert(sizeof(Constants<224>) == RHI_PS_CONSTANT_BYTES);

struct Stream
{
    GfxBufferObj *buffer = nullptr;
    uint32_t offset = 0, stride = 0;
};

struct Binding
{
    GfxTextureObj *texture = nullptr;
    SamplerDesc desc;
    Sampler sampler;
};

struct PipelineKey
{
    std::array<uint32_t, 160> words{};
    size_t used = 0;

    template <typename... Values>
    void Add(Values... values)
    {
        ((words[used++] = static_cast<uint32_t>(values)), ...);
    }

    bool operator<(const PipelineKey &other) const { return words < other.words; }
};

struct DrawState
{
    std::array<GfxSurfaceObj *, colorTargetCount> color{};
    GfxSurfaceObj *depth = nullptr;
    std::array<Stream, streamCount> streams{};
    std::array<Binding, GFX_SAMPLER_SLOTS> bindings{};
    GfxShaderObj *vs = nullptr, *ps = nullptr;
    GfxVertexLayoutObj *layout = nullptr;
    GfxBufferObj *indices = nullptr;
    BlendState blend;
    DepthStencilState depthStencil;
    RasterState raster;
    Viewport viewport{};
    Rect scissor{};
    Constants<256> vertex;
    Constants<224> pixel;
    uint32_t stencilRef = 0, instances = 1, perInstanceStreams = 0;
    float blendConstant[4]{};
};

struct GraphicsDevice
{
    std::unique_ptr<Device, decltype(&DestroyDevice)> device{nullptr, DestroyDevice};
    GfxSurfaceObj backbuffer;
    GfxQueryObj *activeOcclusion = nullptr;
    DrawState draw;
    std::map<PipelineKey, Pipeline> pipelines;
    std::vector<std::pair<SamplerDesc, Sampler>> samplers; // one device sampler per distinct description
    bool vertexConstantsDirty = true, pixelConstantsDirty = true;
    std::unique_ptr<GfxBufferObj> uploadVertices, uploadIndices;
    std::unique_ptr<GfxBufferObj> defaultVertex; // (0, 0, 0, 1) for shader inputs no stream provides
    uint64_t generation = 0, frame = 0, events = 0, finishedEvents = 0;
    uint32_t nextShaderId = 0;
    bool frameAttempted = false, frameOpen = false, passOpen = false;
    bool (*gamma)(void *, const uint16_t *, const uint16_t *, const uint16_t *) = nullptr;
    void *windowContext = nullptr;
} gfx;

template <typename Object>
bool Live(const Object *object)
{
    return gfx.device && object && object->generation == gfx.generation;
}

void EndPass()
{
    if (gfx.passOpen)
    {
        if (auto *query = gfx.activeOcclusion)
        {
            gfx.device->EndQuery(query->query);
            query->issued = true;
            gfx.activeOcclusion = nullptr;
        }
        gfx.device->EndRenderPass();
        gfx.passOpen = false;
    }
}

// rhi_stats: the device's live objects and memory, and the C heap, printed on the render thread (which owns the device)
std::atomic<bool> statsOnce{false};
std::atomic<int> statsIntervalMs{0};
std::chrono::steady_clock::time_point statsLast;

void PrintDeviceStats()
{
    rhi::DeviceStats st;
    gfx.device->GetStats(st);
    const auto mb = [](uint64_t bytes) { return (double)bytes / (1024.0 * 1024.0); };
    rhi::Log(0, "rhi_stats frame %llu: buffers %u textures %u samplers %u shaders %u pipelines %u queries %u deferred %u "
                "descpools %u | device memory: %u blocks %.1f MB (%.1f MB free), %u dedicated %.1f MB, rings %.1f MB",
        (unsigned long long)gfx.frame, st.buffers, st.textures, st.samplers, st.shaders, st.pipelines, st.queries,
        st.deferredDeletes, st.descriptorPools, st.memoryBlocks, mb(st.memoryBlockBytes), mb(st.memoryBlockFreeBytes),
        st.dedicatedAllocations, mb(st.dedicatedBytes), mb(st.ringBytes));
    if (st.pipelinesRecorded)
        rhi::Log(0, "rhi_stats pipeline cache: %u recorded, %u prebuilt waiting, %u used from the prebuild%s",
            st.pipelinesRecorded, st.pipelinesPrebuilt, st.pipelinePrebuildHits, st.pipelinePrebuildBusy ? " (still building)" : "");
#if defined(__GLIBC__)
    const struct mallinfo2 mi = mallinfo2();
    rhi::Log(0, "rhi_stats heap: in use %.1f MB, free in arenas %.1f MB, mmapped %.1f MB", mb(mi.uordblks),
        mb(mi.fordblks), mb(mi.hblkhd));
#endif
}

void MaybePrintDeviceStats()
{
    const int interval = statsIntervalMs.load(std::memory_order_relaxed);
    const bool once = statsOnce.exchange(false, std::memory_order_relaxed);
    if (!once && interval <= 0)
        return;
    const auto now = std::chrono::steady_clock::now();
    if (once || now - statsLast >= std::chrono::milliseconds(interval))
    {
        statsLast = now;
        PrintDeviceStats();
    }
}

void EndFrame(bool present)
{
    EndPass();
    gfx.frameAttempted = false;
    if (gfx.frameOpen)
    {
        gfx.device->EndFrame(present);
        gfx.frameOpen = false;
        ++gfx.frame;
        MaybePrintDeviceStats();
    }
}

void UpdateBackbuffer()
{
    gfx.device->GetSwapchainSize(&gfx.backbuffer.width, &gfx.backbuffer.height);
    gfx.backbuffer.format = gfx.device->SwapchainFormat() == Format::RGBA8_UNORM ? GFX_FORMAT_A8B8G8R8 : GFX_FORMAT_X8R8G8B8;
}

void ResetArea(GfxSurfaceObj *surface)
{
    const auto width = surface ? surface->width : 0;
    const auto height = surface ? surface->height : 0;
    Gfx_SetViewport({0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1});
    Gfx_SetScissorRect({0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)});
}

uint32_t TextureUsageFor(uint32_t usage)
{
    uint32_t flags = TEXTURE_SAMPLED;
    if (usage & GFX_USAGE_RENDERTARGET)
        flags |= TEXTURE_RENDER_TARGET;
    if (usage & GFX_USAGE_DEPTHSTENCIL)
        flags |= TEXTURE_DEPTH_STENCIL;
    if (usage & GFX_USAGE_READBACK)
        flags |= TEXTURE_READBACK;
    return flags;
}

uint32_t LevelDimension(uint32_t dimension, uint32_t level)
{
    return std::max(1u, dimension >> std::min(level, 31u));
}

bool ValidLevel(const GfxTextureObj *texture, uint32_t face, uint32_t level)
{
    return Live(texture) && level < texture->levels && face < (texture->type == TextureType::Cube ? 6u : 1u);
}

TextureRegion Region(const GfxSurfaceObj &surface)
{
    TextureRegion region;
    region.mipLevel = surface.level;
    region.slice = surface.face;
    region.width = surface.width;
    region.height = surface.height;
    return region;
}

bool ApplyRect(TextureRegion &region, const Rect *rect)
{
    if (!rect)
        return true;
    if (rect->x < 0 || rect->y < 0 || rect->width <= 0 || rect->height <= 0 ||
        static_cast<uint64_t>(rect->x) + rect->width > region.width ||
        static_cast<uint64_t>(rect->y) + rect->height > region.height)
        return false;
    region.x = rect->x;
    region.y = rect->y;
    region.width = rect->width;
    region.height = rect->height;
    return true;
}

RenderTargetView Target(const GfxSurfaceObj &surface)
{
    return {surface.texture, surface.level, surface.face, surface.kind == GfxSurfaceObj::Backbuffer};
}

// A colour slot that is written: GFX_FORMAT_NULL targets only carry a size for depth-only passes.
bool Writable(const GfxSurfaceObj *surface) { return surface && surface->format != GFX_FORMAT_NULL; }

// The attachment that fixes the pass size and sample count: the first written colour target, else the depth buffer.
const GfxSurfaceObj *SizingTarget()
{
    for (const auto *surface : gfx.draw.color)
        if (Writable(surface))
            return surface;
    return gfx.draw.depth;
}

// Written colour targets share one size; the depth buffer must cover it. All share one sample count.
bool AttachmentsMatch(const GfxSurfaceObj &target)
{
    for (const auto *surface : gfx.draw.color)
        if (Writable(surface) && (surface->samples != target.samples || surface->width != target.width || surface->height != target.height))
            return false;
    const auto *depth = gfx.draw.depth;
    return !depth || (depth->samples == target.samples && depth->width >= target.width && depth->height >= target.height);
}

bool StartPass()
{
    if (gfx.passOpen)
        return true;
    Gfx_BeginScene();
    if (!gfx.frameOpen)
        return false;
    const auto *target = SizingTarget();
    if (!target || !AttachmentsMatch(*target))
        return false;
    RenderPassDesc pass;
    for (const auto *surface : gfx.draw.color)
        if (Writable(surface))
            pass.color[pass.colorCount++] = Target(*surface);
    if (gfx.draw.depth)
    {
        pass.hasDepth = true;
        pass.depth = Target(*gfx.draw.depth);
    }
    gfx.device->BeginRenderPass(pass);
    gfx.passOpen = true;
    return true;
}

std::array<float, 4> Color(uint32_t argb)
{
    return {((argb >> 16) & 255) / 255.0f, ((argb >> 8) & 255) / 255.0f,
            (argb & 255) / 255.0f, (argb >> 24) / 255.0f};
}

Rect Intersection(const Rect &a, const Rect &b)
{
    const int64_t left = std::max(a.x, b.x), top = std::max(a.y, b.y);
    const int64_t right = std::min(int64_t(a.x) + a.width, int64_t(b.x) + b.width);
    const int64_t bottom = std::min(int64_t(a.y) + a.height, int64_t(b.y) + b.height);
    return {static_cast<int32_t>(left), static_cast<int32_t>(top), static_cast<int32_t>(std::max<int64_t>(0, right - left)),
            static_cast<int32_t>(std::max<int64_t>(0, bottom - top))};
}

} // namespace

Format Gfx_ToRhiFormat(GfxFormat format)
{
    switch (format)
    {
    case GFX_FORMAT_A8R8G8B8: return Format::BGRA8_UNORM;
    case GFX_FORMAT_X8R8G8B8: return Format::BGRX8_UNORM;
    case GFX_FORMAT_A8B8G8R8: case GFX_FORMAT_X8B8G8R8: return Format::RGBA8_UNORM;
    case GFX_FORMAT_R5G6B5: return Format::B5G6R5_UNORM;
    case GFX_FORMAT_X1R5G5B5: case GFX_FORMAT_A1R5G5B5: return Format::B5G5R5A1_UNORM;
    case GFX_FORMAT_A4R4G4B4: case GFX_FORMAT_X4R4G4B4: return Format::B4G4R4A4_UNORM;
    case GFX_FORMAT_A2B10G10R10: return Format::RGB10A2_UNORM;
    case GFX_FORMAT_A2R10G10B10: return Format::BGR10A2_UNORM;
    case GFX_FORMAT_G16R16: return Format::RG16_UNORM;
    case GFX_FORMAT_A16B16G16R16: return Format::RGBA16_UNORM;
    case GFX_FORMAT_A8: return Format::A8_UNORM;
    case GFX_FORMAT_L8: return Format::L8_UNORM;
    case GFX_FORMAT_A8L8: return Format::L8A8_UNORM;
    case GFX_FORMAT_L16: return Format::R16_UNORM;
    case GFX_FORMAT_V8U8: return Format::RG8_SNORM;
    case GFX_FORMAT_Q8W8V8U8: return Format::RGBA8_SNORM;
    case GFX_FORMAT_V16U16: return Format::RG16_SNORM;
    case GFX_FORMAT_D16_LOCKABLE: case GFX_FORMAT_D16: case GFX_FORMAT_DF16: return Format::D16_UNORM;
    case GFX_FORMAT_D32: case GFX_FORMAT_D32F_LOCKABLE: return Format::D32_FLOAT;
    case GFX_FORMAT_D15S1: case GFX_FORMAT_D24S8: case GFX_FORMAT_D24X8: case GFX_FORMAT_D24X4S4:
    case GFX_FORMAT_D24FS8: case GFX_FORMAT_INTZ: case GFX_FORMAT_DF24: case GFX_FORMAT_RAWZ: return Format::D24_UNORM_S8_UINT;
    case GFX_FORMAT_INDEX16: return Format::R16_UINT;
    case GFX_FORMAT_INDEX32: return Format::R32_UINT;
    case GFX_FORMAT_R16F: return Format::R16_FLOAT;
    case GFX_FORMAT_G16R16F: return Format::RG16_FLOAT;
    case GFX_FORMAT_A16B16G16R16F: return Format::RGBA16_FLOAT;
    case GFX_FORMAT_R32F: return Format::R32_FLOAT;
    case GFX_FORMAT_G32R32F: return Format::RG32_FLOAT;
    case GFX_FORMAT_A32B32G32R32F: return Format::RGBA32_FLOAT;
    case GFX_FORMAT_DXT1: return Format::BC1_UNORM;
    case GFX_FORMAT_DXT2: case GFX_FORMAT_DXT3: return Format::BC2_UNORM;
    case GFX_FORMAT_DXT4: case GFX_FORMAT_DXT5: return Format::BC3_UNORM;
    case GFX_FORMAT_ATI1: return Format::BC4_UNORM;
    case GFX_FORMAT_ATI2: return Format::BC5_UNORM;
    default: return Format::Unknown;
    }
}

bool Gfx_IsDepthFormat(GfxFormat format) { return GetFormatInfo(Gfx_ToRhiFormat(format)).depth; }
uint32_t Gfx_RowPitch(GfxFormat format, uint32_t width) { return FormatRowPitch(Gfx_ToRhiFormat(format), width); }
uint32_t Gfx_LevelSize(GfxFormat format, uint32_t width, uint32_t height) { return FormatSliceSize(Gfx_ToRhiFormat(format), width, height); }

static Format AttachmentFormat(GfxFormat format)
{
    const auto native = Gfx_ToRhiFormat(format);
    if (native == Format::D24_UNORM_S8_UINT && gfx.device)
    {
        const auto &supported = gfx.device->Caps().formatSupported;
        if (!supported[static_cast<size_t>(native)] && supported[static_cast<size_t>(Format::D32_FLOAT_S8_UINT)])
            return Format::D32_FLOAT_S8_UINT;
    }
    return native;
}

bool Gfx_IsFormatSupported(GfxFormat format, uint32_t usage)
{
    const auto native = AttachmentFormat(format);
    if (native == Format::Unknown)
        return false;
    const auto &info = GetFormatInfo(native);
    if (usage & GFX_USAGE_DEPTHSTENCIL)
        return !(usage & (GFX_USAGE_RENDERTARGET | GFX_USAGE_CPU | GFX_USAGE_AUTOGENMIPS)) && info.depth &&
               gfx.device && gfx.device->Caps().formatSupported[static_cast<size_t>(native)];
    if (info.depth || ((usage & GFX_USAGE_RENDERTARGET) && (info.compressed || (usage & GFX_USAGE_CPU))))
        return false;
    return (usage & GFX_USAGE_CPU) || (gfx.device && gfx.device->Caps().formatSupported[static_cast<size_t>(native)]);
}

bool GfxDeviceDesc::SetBackendPreference(std::string_view value)
{
    BackendSelection selection;
    if (!ParseBackendSelection(value, selection))
        return false;
    backend = selection.preferred;
    allowFallback = selection.allowFallback;
    return true;
}

bool Gfx_CreateDevice(const GfxDeviceDesc &desc)
{
    if (gfx.device)
        return false;
    DeviceDesc options;
    options.backend = desc.backend;
    options.debug = desc.debug;
    options.shaderCacheDirectory = desc.shaderCacheDirectory;
    options.prebuildPipelines = desc.prebuildPipelines;
    options.surface.window = desc.window;
    options.surface.width = desc.width;
    options.surface.height = desc.height;
    options.surface.vsync = desc.vsync;
    options.surface.headless = desc.headless;
    options.surface.retainBackbuffer = true;
    options.surface.selectWindow = desc.selectWindow;
    options.surface.windowContext = desc.windowContext;
    gfx.device.reset(desc.allowFallback ? CreateDefaultDevice(options) : CreateDevice(options));
    if (!gfx.device)
        return false;
    ++gfx.generation;
    gfx.frame = gfx.events = gfx.finishedEvents = 0;
    gfx.nextShaderId = 0;
    gfx.gamma = desc.setGammaRamp;
    gfx.windowContext = desc.windowContext;
    gfx.backbuffer.kind = GfxSurfaceObj::Backbuffer;
    gfx.backbuffer.generation = gfx.generation;
    UpdateBackbuffer();
    Gfx_ResetState();
    return true;
}

void Gfx_DestroyDevice()
{
    if (!gfx.device)
        return;
    EndFrame(false);
    gfx.device->WaitIdle();
    gfx.device.reset();
    gfx.pipelines.clear();
    gfx.samplers.clear();
    gfx.uploadVertices.reset();
    gfx.uploadIndices.reset();
    gfx.defaultVertex.reset();
    gfx.draw = {};
    gfx.gamma = nullptr;
    gfx.windowContext = nullptr;
}

bool Gfx_HasDevice() { return static_cast<bool>(gfx.device); }
Device *Gfx_Rhi() { return gfx.device.get(); }
const DeviceCaps &Gfx_Caps()
{
    static const DeviceCaps absent{};
    return gfx.device ? gfx.device->Caps() : absent;
}
Backend Gfx_Backend() { return gfx.device ? gfx.device->Caps().backend : Backend::Count; }
uint64_t Gfx_FrameIndex() { return gfx.frame; }

void Gfx_BeginScene()
{
    if (!gfx.device || gfx.frameAttempted)
        return;
    gfx.frameAttempted = true;
    const auto oldWidth = gfx.backbuffer.width, oldHeight = gfx.backbuffer.height;
    gfx.frameOpen = gfx.device->BeginFrame();
    if (gfx.frameOpen)
    {
        gfx.vertexConstantsDirty = gfx.pixelConstantsDirty = true;
        UpdateBackbuffer();
        if (gfx.draw.color[0] == &gfx.backbuffer && (gfx.backbuffer.width != oldWidth || gfx.backbuffer.height != oldHeight))
            ResetArea(&gfx.backbuffer);
    }
}

void Gfx_RequestDeviceStats(int intervalMs)
{
    if (intervalMs < 0)
        statsOnce.store(true, std::memory_order_relaxed);
    else
        statsIntervalMs.store(intervalMs, std::memory_order_relaxed);
}

void Gfx_Present()
{
    Gfx_BeginScene();
    EndFrame(true);
}

void Gfx_ResizeBackbuffer(uint32_t width, uint32_t height, bool vsync)
{
    if (!gfx.device || !width || !height)
        return;
    EndFrame(false);
    gfx.device->ResizeSwapchain(width, height, vsync);
    UpdateBackbuffer();
    if (gfx.draw.color[0] == &gfx.backbuffer)
        ResetArea(&gfx.backbuffer);
}

void Gfx_GetBackbufferSize(uint32_t *width, uint32_t *height)
{
    if (width)
        *width = gfx.device ? gfx.backbuffer.width : 0;
    if (height)
        *height = gfx.device ? gfx.backbuffer.height : 0;
}

GfxSurfaceObj *Gfx_Backbuffer() { return gfx.device ? &gfx.backbuffer : nullptr; }

void Gfx_SetPresentAspect(float aspect)
{
    if (gfx.device)
        gfx.device->SetPresentAspect(aspect);
}

bool Gfx_SetGammaRamp(const uint16_t red[256], const uint16_t green[256], const uint16_t blue[256])
{
    return gfx.gamma && red && green && blue && gfx.gamma(gfx.windowContext, red, green, blue);
}

void Gfx_WaitIdle()
{
    if (!gfx.device)
        return;
    EndPass();
    gfx.device->WaitIdle();
    gfx.finishedEvents = gfx.events;
}

uint64_t Gfx_AvailableTextureMemory() { return gfx.device ? gfx.device->Caps().videoMemoryBytes : 0; }

GfxTextureObj *Gfx_CreateTexture(TextureType type, uint32_t width, uint32_t height, uint32_t depth, uint32_t levels,
                                 GfxFormat format, uint32_t usage, const char *debugName)
{
    if (!gfx.device || !width || !height || !depth || !Gfx_IsFormatSupported(format, usage) ||
        (type != TextureType::Tex3D && depth != 1) || (type == TextureType::Cube && width != height))
        return nullptr;
    const auto maxSize = std::min(gfx.device->Caps().maxTextureSize, 16384u);
    if (std::max({width, height, depth}) > maxSize)
        return nullptr;
    const uint32_t sliceBytes = Gfx_LevelSize(format, width, height);
    if (!sliceBytes || static_cast<uint64_t>(sliceBytes) * depth > std::numeric_limits<uint32_t>::max())
        return nullptr;
    const auto maxLevels = static_cast<uint32_t>(std::bit_width(std::max({width, height, depth})));
    if (levels > maxLevels)
        return nullptr;
    if (!levels)
        levels = maxLevels;

    auto object = std::make_unique<GfxTextureObj>();
    object->type = type;
    object->format = format;
    object->width = width;
    object->height = height;
    object->depth = depth;
    object->levels = levels;
    object->usage = usage;
    object->generation = gfx.generation;
    const uint32_t subresources = levels * (type == TextureType::Cube ? 6u : 1u);
    object->shadow.resize(subresources);
    object->locked.resize(subresources);
    object->surfaces.resize(subresources);
    if (!(usage & GFX_USAGE_CPU))
    {
        TextureDesc desc{type, AttachmentFormat(format), width, height, depth, levels, 1, TextureUsageFor(usage), debugName};
        object->texture = gfx.device->CreateTexture(desc);
        if (!object->texture)
            return nullptr;
    }
    return object.release();
}

void Gfx_AddRef(GfxTextureObj *texture)
{
    if (texture)
        ++texture->refs;
}

void Gfx_Release(GfxTextureObj *texture)
{
    if (!texture || --texture->refs)
        return;
    Gfx_Unbind(texture);
    for (auto *surface : texture->surfaces)
    {
        Gfx_Unbind(surface);
        delete surface;
    }
    if (Live(texture) && texture->texture)
        gfx.device->DestroyTexture(texture->texture);
    delete texture;
}

uint32_t Gfx_LevelWidth(const GfxTextureObj *texture, uint32_t level) { return texture ? LevelDimension(texture->width, level) : 0; }
uint32_t Gfx_LevelHeight(const GfxTextureObj *texture, uint32_t level) { return texture ? LevelDimension(texture->height, level) : 0; }

void *Gfx_LockTexture(GfxTextureObj *texture, uint32_t face, uint32_t level, uint32_t *rowPitch)
{
    if (!ValidLevel(texture, face, level) || Gfx_IsDepthFormat(texture->format))
        return nullptr;
    const auto index = face * texture->levels + level;
    if (texture->locked[index])
        return nullptr;
    const auto width = Gfx_LevelWidth(texture, level), height = Gfx_LevelHeight(texture, level);
    auto &data = texture->shadow[index];
    data.resize(static_cast<size_t>(Gfx_LevelSize(texture->format, width, height)) * LevelDimension(texture->depth, level));
    texture->locked[index] = true;
    if (rowPitch)
        *rowPitch = Gfx_RowPitch(texture->format, width);
    return data.data();
}

void Gfx_UnlockTexture(GfxTextureObj *texture, uint32_t face, uint32_t level)
{
    if (!ValidLevel(texture, face, level))
        return;
    const auto index = face * texture->levels + level;
    if (!texture->locked[index])
        return;
    texture->locked[index] = false;
    if (texture->texture)
    {
        Gfx_UploadTexture(texture, face, level, texture->shadow[index].data(), 0);
        // A volume keeps its CPU copy: the renderer patches the model lighting atlas a few blocks per frame. Other
        // textures are written whole, so their copy is released.
        if (texture->type != TextureType::Tex3D)
            std::vector<uint8_t>().swap(texture->shadow[index]);
    }
}

void Gfx_UploadTexture(GfxTextureObj *texture, uint32_t face, uint32_t level, const void *data, uint32_t rowPitch)
{
    if (!ValidLevel(texture, face, level) || !data || Gfx_IsDepthFormat(texture->format))
        return;
    TextureRegion region;
    region.mipLevel = level;
    region.slice = face;
    region.width = Gfx_LevelWidth(texture, level);
    region.height = Gfx_LevelHeight(texture, level);
    region.depth = LevelDimension(texture->depth, level);
    const uint32_t tightPitch = Gfx_RowPitch(texture->format, region.width);
    if (rowPitch && rowPitch < tightPitch)
        return;
    rowPitch = rowPitch ? rowPitch : tightPitch;
    if (texture->texture)
    {
        EndPass();
        gfx.device->UpdateTexture(texture->texture, region, data, rowPitch);
        if (!level && (texture->usage & GFX_USAGE_AUTOGENMIPS))
            Gfx_GenerateMips(texture);
    }
    else
    {
        const auto index = face * texture->levels + level;
        if (texture->locked[index])
            return;
        auto &shadow = texture->shadow[index];
        const auto rows = static_cast<size_t>(Gfx_LevelSize(texture->format, region.width, region.height) / tightPitch) * region.depth;
        shadow.resize(rows * tightPitch);
        for (size_t row = 0; row < rows; ++row)
            std::memcpy(shadow.data() + row * tightPitch, static_cast<const uint8_t *>(data) + row * rowPitch, tightPitch);
    }
}

void Gfx_CopyTextureLevels(GfxTextureObj *src, GfxTextureObj *dst)
{
    if (!Live(src) || !Live(dst) || src == dst || src->format != dst->format || src->type != dst->type ||
        src->width != dst->width || src->height != dst->height || src->depth != dst->depth)
        return;
    const uint32_t faces = src->type == TextureType::Cube ? 6u : 1u;
    for (uint32_t face = 0; face < faces; ++face)
        for (uint32_t level = 0; level < std::min(src->levels, dst->levels); ++level)
        {
            const auto index = face * src->levels + level;
            if (!src->shadow[index].empty() && !src->locked[index])
                Gfx_UploadTexture(dst, face, level, src->shadow[index].data(), 0);
        }
}

void Gfx_GenerateMips(GfxTextureObj *texture)
{
    if (Live(texture) && texture->texture && texture->levels > 1 && !Gfx_IsDepthFormat(texture->format) &&
        !GetFormatInfo(Gfx_ToRhiFormat(texture->format)).compressed)
    {
        EndPass();
        gfx.device->GenerateMips(texture->texture);
    }
}

namespace
{

GfxSurfaceObj *CreateSurface(GfxSurfaceObj::Kind kind, uint32_t width, uint32_t height, GfxFormat format, uint32_t samples)
{
    if (!gfx.device || !width || !height || width > std::min(gfx.device->Caps().maxTextureSize, 16384u) ||
        height > std::min(gfx.device->Caps().maxTextureSize, 16384u) || !std::has_single_bit(samples) ||
        samples > gfx.device->Caps().maxSampleCount)
        return nullptr;
    const uint32_t usage = kind == GfxSurfaceObj::DepthStencil ? GFX_USAGE_DEPTHSTENCIL :
                           kind == GfxSurfaceObj::Readback ? GFX_USAGE_CPU : GFX_USAGE_RENDERTARGET;
    const bool null = format == GFX_FORMAT_NULL && kind == GfxSurfaceObj::RenderTarget; // no memory behind it
    if (!null && !Gfx_IsFormatSupported(format, usage))
        return nullptr;
    const bool readback = kind == GfxSurfaceObj::Readback;
    const uint32_t readbackBytes = readback ? Gfx_LevelSize(format, width, height) : 0;
    if (readback && !readbackBytes)
        return nullptr;

    auto surface = std::make_unique<GfxSurfaceObj>();
    surface->kind = kind;
    surface->format = format;
    surface->width = width;
    surface->height = height;
    surface->samples = samples;
    surface->generation = gfx.generation;
    if (readback)
        surface->memory.resize(readbackBytes);
    else if (!null)
    {
        TextureDesc desc{TextureType::Tex2D, AttachmentFormat(format), width, height, 1, 1, samples,
                         TextureUsageFor(usage | GFX_USAGE_READBACK)};
        surface->texture = gfx.device->CreateTexture(desc);
        if (!surface->texture)
            return nullptr;
    }
    return surface.release();
}

bool TextureTarget(const GfxSurfaceObj *surface)
{
    return Live(surface) && surface->texture &&
           (!surface->owner || (surface->owner->usage & (GFX_USAGE_RENDERTARGET | GFX_USAGE_DEPTHSTENCIL)));
}

} // namespace

GfxSurfaceObj *Gfx_CreateRenderTarget(uint32_t w, uint32_t h, GfxFormat f, uint32_t n) { return CreateSurface(GfxSurfaceObj::RenderTarget, w, h, f, n); }
GfxSurfaceObj *Gfx_CreateDepthStencil(uint32_t w, uint32_t h, GfxFormat f, uint32_t n) { return CreateSurface(GfxSurfaceObj::DepthStencil, w, h, f, n); }
GfxSurfaceObj *Gfx_CreateReadbackSurface(uint32_t w, uint32_t h, GfxFormat f) { return CreateSurface(GfxSurfaceObj::Readback, w, h, f, 1); }

GfxSurfaceObj *Gfx_TextureSurface(GfxTextureObj *texture, uint32_t face, uint32_t level)
{
    if (!ValidLevel(texture, face, level) || texture->type == TextureType::Tex3D)
        return nullptr;
    auto &surface = texture->surfaces[face * texture->levels + level];
    if (!surface)
    {
        surface = new GfxSurfaceObj;
        surface->kind = GfxSurfaceObj::TextureLevel;
        surface->format = texture->format;
        surface->width = Gfx_LevelWidth(texture, level);
        surface->height = Gfx_LevelHeight(texture, level);
        surface->owner = texture;
        surface->texture = texture->texture;
        surface->face = face;
        surface->level = level;
        surface->generation = texture->generation;
        surface->refs = 0;
    }
    return surface;
}

void Gfx_AddRef(GfxSurfaceObj *surface)
{
    if (!surface || surface == &gfx.backbuffer)
        return;
    ++surface->refs;
    Gfx_AddRef(surface->owner);
}

void Gfx_Release(GfxSurfaceObj *surface)
{
    if (!surface || surface == &gfx.backbuffer || !surface->refs)
        return;
    --surface->refs;
    if (surface->owner)
    {
        Gfx_Release(surface->owner);
        return;
    }
    if (surface->refs)
        return;
    Gfx_Unbind(surface);
    if (Live(surface) && surface->texture)
        gfx.device->DestroyTexture(surface->texture);
    delete surface;
}

void *Gfx_LockSurface(GfxSurfaceObj *surface, uint32_t *rowPitch)
{
    if (!Live(surface))
        return nullptr;
    if (surface->owner)
        return Gfx_LockTexture(surface->owner, surface->face, surface->level, rowPitch);
    if (surface->kind != GfxSurfaceObj::Readback)
        return nullptr;
    if (rowPitch)
        *rowPitch = Gfx_RowPitch(surface->format, surface->width);
    return surface->memory.data();
}

void Gfx_UnlockSurface(GfxSurfaceObj *surface)
{
    if (Live(surface) && surface->owner)
        Gfx_UnlockTexture(surface->owner, surface->face, surface->level);
}

void Gfx_CopySurface(GfxSurfaceObj *src, const Rect *srcRect, GfxSurfaceObj *dst, const Rect *dstRect, bool linear)
{
    if (!Live(src) || !TextureTarget(dst) || src->texture.id == dst->texture.id)
        return;
    auto from = Region(*src), to = Region(*dst);
    if (!ApplyRect(from, srcRect) || !ApplyRect(to, dstRect) ||
        Gfx_IsDepthFormat(src->format) != Gfx_IsDepthFormat(dst->format))
        return;
    EndPass();
    if (src == &gfx.backbuffer && !from.x && !from.y && from.width == src->width && from.height == src->height && dst->samples == 1)
    {
        Gfx_BeginScene();
        if (gfx.frameOpen)
            gfx.device->CopyBackbufferToTexture(dst->texture, to, linear);
    }
    else if (TextureTarget(src))
    {
        const bool sameExtent = from.width == to.width && from.height == to.height;
        const bool sameFormat = AttachmentFormat(src->format) == AttachmentFormat(dst->format);
        if (Gfx_IsDepthFormat(src->format) && (!sameExtent || !sameFormat || src->samples != dst->samples))
            return;
        if ((src->samples > 1 || dst->samples > 1) &&
            (!sameExtent || !sameFormat || (src->samples != dst->samples && dst->samples != 1)))
            return;
        gfx.device->CopyTexture(src->texture, from, dst->texture, to, linear);
    }
}

bool Gfx_ReadSurface(GfxSurfaceObj *src, GfxSurfaceObj *dst)
{
    if (!Live(src) || !Live(dst) || dst->kind != GfxSurfaceObj::Readback || src->width != dst->width ||
        src->height != dst->height || src->samples != 1 || Gfx_IsDepthFormat(src->format))
        return false;
    const auto format = Gfx_ToRhiFormat(dst->format);
    const auto pitch = Gfx_RowPitch(dst->format, dst->width);
    EndPass();
    if (src == &gfx.backbuffer)
    {
        if (format != Format::RGBA8_UNORM && format != Format::BGRA8_UNORM && format != Format::BGRX8_UNORM)
            return false;
        if (!gfx.device->ReadBackbuffer(dst->memory.data(), pitch))
            return false;
        if (format != Format::RGBA8_UNORM)
            for (size_t offset = 0; offset < dst->memory.size(); offset += 4)
                std::swap(dst->memory[offset], dst->memory[offset + 2]);
        return true;
    }
    return TextureTarget(src) && Gfx_ToRhiFormat(src->format) == format &&
           gfx.device->ReadTexture(src->texture, Region(*src), dst->memory.data(), pitch);
}

void Gfx_UploadSurface(GfxSurfaceObj *src, const Rect *srcRect, GfxSurfaceObj *dst, int32_t x, int32_t y)
{
    if (!Live(src) || !Live(dst) || !dst->texture || dst->samples != 1 || x < 0 || y < 0 ||
        src->format != dst->format || Gfx_IsDepthFormat(dst->format))
        return;
    auto from = Region(*src);
    if (!ApplyRect(from, srcRect) || static_cast<uint64_t>(x) + from.width > dst->width ||
        static_cast<uint64_t>(y) + from.height > dst->height)
        return;
    const auto &format = GetFormatInfo(Gfx_ToRhiFormat(src->format));
    if (format.compressed && (from.x || from.y || x || y || from.width != dst->width || from.height != dst->height))
        return;
    const auto *data = src->memory.data();
    if (src->owner && (src->owner->usage & GFX_USAGE_CPU) &&
        !src->owner->locked[src->face * src->owner->levels + src->level])
        data = src->owner->shadow[src->face * src->owner->levels + src->level].data();
    else if (src->kind != GfxSurfaceObj::Readback)
        return;
    if (!data)
        return;
    auto to = Region(*dst);
    to.x = x;
    to.y = y;
    to.width = from.width;
    to.height = from.height;
    const auto pitch = Gfx_RowPitch(src->format, src->width);
    const auto offset = static_cast<size_t>(from.y / format.blockHeight) * pitch +
                        static_cast<size_t>(from.x / format.blockWidth) * format.blockBytes;
    EndPass();
    gfx.device->UpdateTexture(dst->texture, to, data + offset, pitch);
}

void Gfx_FillSurface(GfxSurfaceObj *surface, const Rect *rect, const float rgba[4])
{
    if (!Live(surface) || !rgba || Gfx_IsDepthFormat(surface->format) ||
        (surface != &gfx.backbuffer && !TextureTarget(surface)))
        return;
    auto region = Region(*surface);
    if (!ApplyRect(region, rect))
        return;
    EndPass();
    Gfx_BeginScene();
    if (!gfx.frameOpen)
        return;
    RenderPassDesc pass;
    pass.colorCount = 1;
    pass.color[0] = Target(*surface);
    if (!rect)
    {
        pass.clearFlags = CLEAR_COLOR;
        std::copy_n(rgba, 4, pass.clearColor);
    }
    gfx.device->BeginRenderPass(pass);
    if (rect)
        gfx.device->ClearAttachments(CLEAR_COLOR, rgba, 1, 0, rect);
    gfx.device->EndRenderPass();
}

namespace
{

GfxBufferObj *CreateBuffer(uint32_t bytes, uint32_t usage, bool index, bool index32, const void *data)
{
    if (!gfx.device || !bytes || (index && bytes % (index32 ? 4u : 2u)))
        return nullptr;
    auto buffer = std::make_unique<GfxBufferObj>();
    buffer->generation = gfx.generation;
    buffer->size = bytes;
    buffer->usage = usage;
    buffer->index = index;
    buffer->index32 = index32;
    uint32_t flags = index ? BUFFER_INDEX : BUFFER_VERTEX;
    if (usage & GFX_USAGE_DYNAMIC)
        flags |= BUFFER_DYNAMIC;
    if (data)
    {
        const auto *begin = static_cast<const uint8_t *>(data);
        buffer->shadow.assign(begin, begin + bytes);
    }
    buffer->buffer = gfx.device->CreateBuffer({bytes, flags}, data);
    return buffer->buffer ? buffer.release() : nullptr;
}

// The backend shader for a program, translated on first use. depthCompare selects the variant whose marked samplers
// are shadow lookups (see DxsoTranslate); a program that fails to translate is not retried.
Shader Compile(GfxShaderObj &shader, uint16_t depthCompare)
{
    if (!depthCompare && (shader.shader || shader.failed))
        return shader.shader;
    if (depthCompare)
        if (const auto found = shader.compareVariants.find(depthCompare); found != shader.compareVariants.end())
            return found->second;
    std::string error;
    const Shader native = shader.dxbc
        ? CreateDxbcShader(*gfx.device, shader.program.data(), shader.program.size() * sizeof(uint32_t), nullptr, error)
        : CreateDxsoShader(*gfx.device, shader.program.data(), shader.program.size(), shader.info, nullptr, error,
                           depthCompare);
    if (!error.empty())
        Log(2, "shader %u translation failed: %s", shader.id, error.c_str());
    if (depthCompare)
        shader.compareVariants.emplace(depthCompare, native);
    else
    {
        shader.shader = native;
        shader.failed = !native;
    }
    return native;
}

} // namespace

GfxBufferObj *Gfx_CreateVertexBuffer(uint32_t bytes, uint32_t usage, const void *data) { return CreateBuffer(bytes, usage, false, false, data); }
GfxBufferObj *Gfx_CreateIndexBuffer(uint32_t bytes, uint32_t usage, bool index32, const void *data) { return CreateBuffer(bytes, usage, true, index32, data); }

void Gfx_Release(GfxBufferObj *buffer)
{
    if (!buffer)
        return;
    Gfx_Unbind(buffer);
    if (Live(buffer))
        gfx.device->DestroyBuffer(buffer->buffer);
    delete buffer;
}

void *Gfx_LockBuffer(GfxBufferObj *buffer, uint32_t offset, uint32_t bytes, uint32_t flags)
{
    if (!Live(buffer) || offset >= buffer->size || bytes > buffer->size - offset ||
        ((flags & GFX_LOCK_DISCARD) && (flags & (GFX_LOCK_NOOVERWRITE | GFX_LOCK_READONLY))))
        return nullptr;
    const uint32_t length = bytes ? bytes : buffer->size - offset;
    if (!buffer->locks)
    {
        buffer->lockOffset = offset;
        buffer->lockSize = length;
        buffer->lockFlags = flags;
    }
    else
    {
        // nested locks upload the union of their ranges at the last unlock
        const uint32_t end = std::max(buffer->lockOffset + buffer->lockSize, offset + length);
        buffer->lockOffset = std::min(buffer->lockOffset, offset);
        buffer->lockSize = end - buffer->lockOffset;
        buffer->lockFlags &= flags;
    }
    ++buffer->locks;
    buffer->shadow.resize(buffer->size);
    return buffer->shadow.data() + offset;
}

void Gfx_UnlockBuffer(GfxBufferObj *buffer)
{
    if (!Live(buffer) || !buffer->locks || --buffer->locks || (buffer->lockFlags & GFX_LOCK_READONLY))
        return;
    // The backends order updates with draws themselves, so the render pass (and any occlusion query) stays open.
    const bool discard = (buffer->lockFlags & GFX_LOCK_DISCARD) != 0;
    if (discard && (buffer->lockOffset || buffer->lockSize != buffer->size))
        gfx.device->UpdateBuffer(buffer->buffer, 0, buffer->shadow.data(), buffer->size, true); // the new copy is complete
    else
        gfx.device->UpdateBuffer(buffer->buffer, buffer->lockOffset, buffer->shadow.data() + buffer->lockOffset,
                                 buffer->lockSize, discard);
}

GfxShaderObj *Gfx_CreateShader(ShaderStage stage, const uint32_t *program, uint32_t bytes)
{
    if (!gfx.device || !program || bytes % sizeof(uint32_t) || bytes < 2 * sizeof(uint32_t))
        return nullptr;
    auto shader = std::make_unique<GfxShaderObj>();
    if (IsDxbc(program, bytes))
    {
        // mod (T6 maps): Black Ops II materials carry Direct3D 10 shaders
        DxbcShaderInfo dxbc;
        if (!DxbcReflect(program, bytes, &dxbc, nullptr) || dxbc.stage != stage)
            return nullptr;
        shader->info = dxbc;
        shader->dxbc = true;
        shader->dxbcCompare = dxbc.compareMask;
    }
    else if (!DxsoReflect(program, bytes / sizeof(uint32_t), &shader->info, nullptr) || shader->info.stage != stage)
        return nullptr;
    shader->stage = stage;
    shader->program.assign(program, program + bytes / sizeof(uint32_t));
    shader->generation = gfx.generation;
    shader->id = ++gfx.nextShaderId;
    return shader.release();
}

void Gfx_Release(GfxShaderObj *shader)
{
    if (!shader)
        return;
    Gfx_Unbind(shader);
    if (Live(shader) && (shader->shader || !shader->compareVariants.empty()))
    {
        for (auto entry = gfx.pipelines.begin(); entry != gfx.pipelines.end();)
        {
            if (entry->first.words[0] == shader->id || entry->first.words[1] == shader->id)
            {
                gfx.device->DestroyPipeline(entry->second);
                entry = gfx.pipelines.erase(entry);
            }
            else
                ++entry;
        }
        if (shader->shader)
            gfx.device->DestroyShader(shader->shader);
        for (const auto &variant : shader->compareVariants)
            if (variant.second)
                gfx.device->DestroyShader(variant.second);
    }
    delete shader;
}

GfxVertexLayoutObj *Gfx_CreateVertexLayout(const GfxVertexElement *elements, uint32_t count)
{
    if (!gfx.device || !elements || !count || count > RHI_MAX_VERTEX_ATTRIBUTES)
        return nullptr;
    for (uint32_t i = 0; i < count; ++i)
        if (elements[i].stream >= RHI_MAX_VERTEX_STREAMS)
            return nullptr;
    auto layout = std::make_unique<GfxVertexLayoutObj>();
    layout->generation = gfx.generation;
    layout->elements.assign(elements, elements + count);
    return layout.release();
}

void Gfx_Release(GfxVertexLayoutObj *layout)
{
    Gfx_Unbind(layout);
    delete layout;
}

GfxQueryObj *Gfx_CreateQuery(GfxQueryType type)
{
    if (!gfx.device || (type == GFX_QUERY_TIMESTAMP && !Gfx_Caps().supportsTimestampQueries) ||
        (type == GFX_QUERY_OCCLUSION && !Gfx_Caps().supportsOcclusionQueries))
        return nullptr;
    auto query = std::make_unique<GfxQueryObj>();
    query->type = type;
    query->generation = gfx.generation;
    if (type != GFX_QUERY_EVENT)
    {
        query->query = gfx.device->CreateQuery(type == GFX_QUERY_OCCLUSION);
        if (!query->query)
            return nullptr;
    }
    else if (Gfx_Caps().supportsTimestampQueries)
        query->query = gfx.device->CreateQuery(false);
    return query.release();
}

void Gfx_Release(GfxQueryObj *query)
{
    if (query && gfx.activeOcclusion == query)
        Gfx_EndQuery(query);
    if (Live(query) && query->query)
        gfx.device->DestroyQuery(query->query);
    delete query;
}

void Gfx_BeginQuery(GfxQueryObj *query)
{
    if (Live(query) && query->type == GFX_QUERY_OCCLUSION && !gfx.activeOcclusion && StartPass())
    {
        gfx.device->BeginQuery(query->query);
        gfx.activeOcclusion = query;
        query->issued = false;
    }
}

void Gfx_EndQuery(GfxQueryObj *query)
{
    if (!Live(query))
        return;
    Gfx_BeginScene();
    if (!gfx.frameOpen || (query->type == GFX_QUERY_OCCLUSION && gfx.activeOcclusion != query))
        return;
    if (query->query)
        gfx.device->EndQuery(query->query);
    if (gfx.activeOcclusion == query)
        gfx.activeOcclusion = nullptr;
    query->issued = true;
    if (query->type == GFX_QUERY_EVENT)
        query->serial = ++gfx.events;
}

bool Gfx_GetQueryResult(GfxQueryObj *query, uint64_t *result, bool flush)
{
    if (!Live(query) || !query->issued || !result)
        return false;
    if (flush)
        EndPass();
    if (query->type != GFX_QUERY_EVENT)
        return gfx.device->GetQueryResult(query->query, result, flush);
    if (gfx.finishedEvents < query->serial)
    {
        if (query->query)
        {
            uint64_t timestamp;
            if (!gfx.device->GetQueryResult(query->query, &timestamp, flush))
                return false;
            gfx.finishedEvents = query->serial;
        }
        else if (flush)
            Gfx_WaitIdle();
        else
            return false;
    }
    *result = 1;
    return true;
}

void Gfx_SetBlend(bool enable, BlendFactor src, BlendFactor dst, BlendOp op, BlendFactor srcAlpha, BlendFactor dstAlpha, BlendOp alphaOp)
{
    gfx.draw.blend = {enable, src, dst, op, srcAlpha, dstAlpha, alphaOp, gfx.draw.blend.writeMask};
}
void Gfx_SetColorWriteMask(uint8_t mask) { gfx.draw.blend.writeMask = mask & 15; }
void Gfx_SetScaledOutputFactor(float factor)
{
    if (gfx.draw.pixel.parameters[2][0] != factor)
    {
        gfx.draw.pixel.parameters[2][0] = factor;
        gfx.pixelConstantsDirty = true;
    }
}

void Gfx_SetAlphaTest(bool enable, CompareFunc func, uint8_t ref)
{
    gfx.draw.pixel.parameters[0][0] = enable ? static_cast<float>(static_cast<unsigned>(func) + 1) : 0;
    gfx.draw.pixel.parameters[0][1] = ref / 255.0f;
    gfx.pixelConstantsDirty = true;
}
void Gfx_SetDepth(bool test, bool write, CompareFunc func)
{
    gfx.draw.depthStencil.depthTest = test;
    gfx.draw.depthStencil.depthWrite = write;
    gfx.draw.depthStencil.depthFunc = func;
}
void Gfx_SetStencil(bool enable, bool twoSided, const StencilFaceState &front, const StencilFaceState &back, uint8_t readMask, uint8_t writeMask)
{
    gfx.draw.depthStencil.stencilTest = enable;
    gfx.draw.depthStencil.front = front;
    gfx.draw.depthStencil.back = twoSided ? back : front;
    gfx.draw.depthStencil.stencilReadMask = readMask;
    gfx.draw.depthStencil.stencilWriteMask = writeMask;
}
void Gfx_SetStencilRef(uint8_t ref) { gfx.draw.stencilRef = ref; }
void Gfx_SetCull(CullMode cull) { gfx.draw.raster.cull = cull; }
void Gfx_SetFill(FillMode fill) { gfx.draw.raster.fill = fill; }
void Gfx_SetDepthBias(float bias, float slope)
{
    gfx.draw.raster.depthBias = bias;
    gfx.draw.raster.slopeScaledBias = slope;
}
void Gfx_SetScissorEnable(bool enable) { gfx.draw.raster.scissor = enable; }
void Gfx_SetScissorRect(const Rect &rect) { gfx.draw.scissor = rect; }
void Gfx_SetViewport(const Viewport &viewport)
{
    constexpr double limit = std::numeric_limits<int32_t>::max();
    const auto coordinate = [](float x) { return std::isfinite(x) && std::abs(static_cast<double>(x)) <= limit; };
    if (!coordinate(viewport.x) || !coordinate(viewport.y) || !coordinate(viewport.width) || !coordinate(viewport.height) ||
        viewport.width < 0 || viewport.height < 0 || !(viewport.minDepth >= 0 && viewport.minDepth <= viewport.maxDepth && viewport.maxDepth <= 1))
        return;
    gfx.draw.viewport = viewport;
    // Shader input is in the pixel-center convention of the original SM2/SM3 programs: D3D9 samples pixel i at i,
    // the RHI's APIs at i + 0.5, so geometry moves half a pixel right and down (clip space y is up). The other way
    // (left/up) left the last pixel column and row uncovered by every full-screen pass and 2D quad.
    gfx.draw.vertex.parameters[0][0] = viewport.width > 0 ? 1.0f / viewport.width : 0;
    gfx.draw.vertex.parameters[0][1] = viewport.height > 0 ? -1.0f / viewport.height : 0;
    gfx.vertexConstantsDirty = true;
}
const Viewport &Gfx_GetViewport() { return gfx.draw.viewport; }
void Gfx_SetBlendConstant(uint32_t argb)
{
    const auto color = Color(argb);
    std::copy(color.begin(), color.end(), gfx.draw.blendConstant);
}

void Gfx_SetRenderTarget(uint32_t index, GfxSurfaceObj *surface)
{
    if (index >= colorTargetCount || (surface && (Gfx_IsDepthFormat(surface->format) ||
        (Writable(surface) && surface != &gfx.backbuffer && !TextureTarget(surface)) || !Live(surface))))
        return;
    if (gfx.draw.color[index] != surface)
    {
        EndPass();
        gfx.draw.color[index] = surface;
        if (!index)
            ResetArea(surface ? surface : gfx.draw.depth);
    }
}

void Gfx_SetDepthStencil(GfxSurfaceObj *surface)
{
    if (surface && (!TextureTarget(surface) || !Gfx_IsDepthFormat(surface->format)))
        return;
    if (gfx.draw.depth != surface)
    {
        EndPass();
        gfx.draw.depth = surface;
        if (!gfx.draw.color[0])
            ResetArea(surface);
    }
}

GfxSurfaceObj *Gfx_GetRenderTarget(uint32_t i) { return i < colorTargetCount ? gfx.draw.color[i] : nullptr; }
GfxSurfaceObj *Gfx_GetDepthStencil() { return gfx.draw.depth; }

void Gfx_Clear(uint32_t flags, uint32_t argb, float depth, uint8_t stencil, const Rect *rects, uint32_t count)
{
    const auto *target = SizingTarget();
    if (!target || (count && !rects) || !StartPass())
        return;
    if (!Writable(gfx.draw.color[0]))
        flags &= ~CLEAR_COLOR;
    if (!gfx.draw.depth)
        flags &= ~(CLEAR_DEPTH | CLEAR_STENCIL);
    else if (!GetFormatInfo(Gfx_ToRhiFormat(gfx.draw.depth->format)).stencil)
        flags &= ~CLEAR_STENCIL;
    if (!flags)
        return;
    const auto &v = gfx.draw.viewport;
    const Rect viewport{static_cast<int32_t>(v.x), static_cast<int32_t>(v.y), static_cast<int32_t>(v.width), static_cast<int32_t>(v.height)};
    Rect area = Intersection(viewport, {0, 0, static_cast<int32_t>(target->width), static_cast<int32_t>(target->height)});
    if (gfx.draw.raster.scissor)
        area = Intersection(area, gfx.draw.scissor);
    const auto color = Color(argb);
    for (uint32_t i = 0; i < std::max(count, 1u); ++i)
    {
        const auto clipped = count ? Intersection(area, rects[i]) : area;
        if (clipped.width > 0 && clipped.height > 0)
            gfx.device->ClearAttachments(flags, color.data(), depth, stencil, &clipped);
    }
}

void Gfx_SetTexture(uint32_t slot, GfxTextureObj *texture)
{
    if (slot < GFX_SAMPLER_SLOTS && (!texture || (Live(texture) && texture->texture)))
        gfx.draw.bindings[slot].texture = texture;
}

GfxTextureObj *Gfx_GetTexture(uint32_t slot) { return slot < GFX_SAMPLER_SLOTS ? gfx.draw.bindings[slot].texture : nullptr; }

void Gfx_SetSampler(uint32_t slot, const SamplerDesc &desc)
{
    if (!gfx.device || slot >= GFX_SAMPLER_SLOTS)
        return;
    auto &binding = gfx.draw.bindings[slot];
    if (binding.desc == desc)
        return;
    binding.sampler = {};
    binding.desc = desc;
}

void Gfx_SetVertexShader(GfxShaderObj *shader)
{
    if (!shader || (Live(shader) && shader->stage == ShaderStage::Vertex))
        gfx.draw.vs = shader;
}

void Gfx_SetPixelShader(GfxShaderObj *shader)
{
    if (!shader || (Live(shader) && shader->stage == ShaderStage::Pixel))
        gfx.draw.ps = shader;
}

void Gfx_SetVertexLayout(GfxVertexLayoutObj *layout)
{
    if (!layout || Live(layout))
        gfx.draw.layout = layout;
}

namespace
{

template <size_t N>
void SetFloats(Constants<N> &constants, uint32_t first, const float *data, uint32_t count)
{
    if (data && first < N && count <= N - first)
        std::memcpy(constants.values[first], data, static_cast<size_t>(count) * sizeof(constants.values[0]));
}

template <size_t N>
void SetBools(Constants<N> &constants, uint32_t first, const int *data, uint32_t count)
{
    if (data && first < 16 && count <= 16 - first)
        for (uint32_t i = 0; i < count; ++i)
            constants.booleans[first + i] = data[i] != 0;
}

} // namespace

void Gfx_SetVertexConstants(uint32_t first, const float *data, uint32_t count)
{
    SetFloats(gfx.draw.vertex, first, data, count);
    gfx.vertexConstantsDirty = true;
}
void Gfx_SetPixelConstants(uint32_t first, const float *data, uint32_t count)
{
    SetFloats(gfx.draw.pixel, first, data, count);
    gfx.pixelConstantsDirty = true;
}
void Gfx_SetVertexBoolConstants(uint32_t first, const int *data, uint32_t count)
{
    SetBools(gfx.draw.vertex, first, data, count);
    gfx.vertexConstantsDirty = true;
}
void Gfx_SetPixelBoolConstants(uint32_t first, const int *data, uint32_t count)
{
    SetBools(gfx.draw.pixel, first, data, count);
    gfx.pixelConstantsDirty = true;
}

void Gfx_SetStream(uint32_t stream, GfxBufferObj *buffer, uint32_t offset, uint32_t stride)
{
    if (stream < streamCount && (!buffer || (Live(buffer) && !buffer->index && offset < buffer->size && stride && stride <= 65535)))
        gfx.draw.streams[stream] = buffer ? Stream{buffer, offset, stride} : Stream{};
}

void Gfx_SetIndices(GfxBufferObj *buffer)
{
    if (!buffer || (Live(buffer) && buffer->index))
        gfx.draw.indices = buffer;
}

void Gfx_SetInstancing(uint32_t instances, uint32_t streamMask)
{
    gfx.draw.instances = instances;
    gfx.draw.perInstanceStreams = streamMask & ~1u;
}

uint32_t Gfx_VertexCount(PrimitiveTopology topology, uint32_t count)
{
    if (!count)
        return 0;
    uint64_t vertices = count;
    switch (topology)
    {
    case PrimitiveTopology::PointList: break;
    case PrimitiveTopology::LineList: vertices *= 2; break;
    case PrimitiveTopology::LineStrip: ++vertices; break;
    case PrimitiveTopology::TriangleList: vertices *= 3; break;
    case PrimitiveTopology::TriangleStrip: case PrimitiveTopology::TriangleFan: vertices += 2; break;
    default: return 0;
    }
    return vertices <= std::numeric_limits<uint32_t>::max() ? static_cast<uint32_t>(vertices) : 0;
}

namespace
{

PipelineKey Key(const PipelineDesc &desc, uint16_t vsCompare, uint16_t psCompare)
{
    PipelineKey key;
    key.Add(gfx.draw.vs->id, gfx.draw.ps->id, vsCompare, psCompare, desc.topology, desc.depthFormat, desc.sampleCount,
            desc.vertexLayout.attributeCount);
    for (uint32_t i = 0; i < desc.vertexLayout.attributeCount; ++i)
    {
        const auto &attribute = desc.vertexLayout.attributes[i];
        key.Add(attribute.location, attribute.stream, attribute.format, attribute.offset);
    }
    for (uint32_t i = 0; i < streamCount; ++i)
        key.Add(desc.vertexLayout.strides[i], desc.vertexLayout.instanced[i]);
    for (uint32_t i = 0; i < colorTargetCount; ++i)
    {
        const auto &b = desc.blend[i];
        key.Add(desc.colorFormats[i], b.enable, b.srcColor, b.dstColor, b.colorOp, b.srcAlpha, b.dstAlpha, b.alphaOp, b.writeMask);
    }
    const auto &ds = desc.depthStencil;
    key.Add(ds.depthTest, ds.depthWrite, ds.depthFunc, ds.stencilTest, ds.stencilReadMask, ds.stencilWriteMask);
    for (const auto &face : {ds.front, ds.back})
        key.Add(face.fail, face.depthFail, face.pass, face.func);
    const auto &r = desc.raster;
    key.Add(r.cull, r.fill, r.scissor, std::bit_cast<uint32_t>(r.depthBias), std::bit_cast<uint32_t>(r.slopeScaledBias));
    return key;
}

// defaultStream: the stream index fed with the constant (0, 0, 0, 1), or -1 when every input has data.
void FillLayout(VertexLayout &layout, uint32_t &usedStreams, int &defaultStream)
{
    const auto &elements = gfx.draw.layout->elements;
    std::array<uint8_t, RHI_MAX_VERTEX_ATTRIBUTES> missing{};
    uint32_t missingCount = 0;
    for (const auto &input : gfx.draw.vs->info.inputs)
    {
        if (input.reg >= RHI_MAX_VERTEX_ATTRIBUTES)
            continue;
        const auto entry = std::find_if(elements.begin(), elements.end(), [&](const auto &element) {
            return static_cast<DxsoUsage>(element.usage) == input.usage && element.usageIndex == input.index;
        });
        if (entry == elements.end() || !gfx.draw.streams[entry->stream].buffer)
        {
            if (missingCount < missing.size())
                missing[missingCount++] = input.reg;
            continue;
        }
        if (layout.attributeCount == RHI_MAX_VERTEX_ATTRIBUTES)
            continue;
        layout.attributes[layout.attributeCount++] = {input.reg, entry->stream, entry->format, entry->offset};
        layout.strides[entry->stream] = static_cast<uint16_t>(gfx.draw.streams[entry->stream].stride);
        layout.instanced[entry->stream] = (gfx.draw.perInstanceStreams & (1u << entry->stream)) != 0;
        usedStreams |= 1u << entry->stream;
    }
    // OpenGL reads (0, 0, 0, 1) from an attribute that is not enabled; the other APIs require every input to be fed.
    if (!missingCount || gfx.device->Caps().backend == Backend::OpenGL)
        return;
    for (int stream = streamCount - 1; stream >= 0; --stream)
    {
        if (usedStreams & (1u << stream))
            continue;
        if (!gfx.defaultVertex)
        {
            std::vector<std::array<float, 4>> values(defaultInstances, {0, 0, 0, 1});
            gfx.defaultVertex.reset(CreateBuffer(defaultInstances * sizeof(values[0]), 0, false, false, values.data()));
        }
        if (!gfx.defaultVertex || gfx.draw.instances > defaultInstances)
            return;
        defaultStream = stream;
        // advanced per instance, so every vertex of an instance reads one element (stride 0 is not portable)
        layout.strides[stream] = 4 * sizeof(float);
        layout.instanced[stream] = 1;
        usedStreams |= 1u << stream;
        for (uint32_t i = 0; i < missingCount && layout.attributeCount < RHI_MAX_VERTEX_ATTRIBUTES; ++i)
            layout.attributes[layout.attributeCount++] = {missing[i], static_cast<uint8_t>(stream), VertexFormat::Float4, 0};
        return;
    }
}

Pipeline GetPipeline(PrimitiveTopology topology, uint16_t vsCompare, uint16_t psCompare, uint32_t &usedStreams,
                     int &defaultStream)
{
    PipelineDesc desc{};
    FillLayout(desc.vertexLayout, usedStreams, defaultStream);
    desc.vertexShader = Compile(*gfx.draw.vs, vsCompare);
    desc.pixelShader = Compile(*gfx.draw.ps, psCompare);
    desc.topology = topology;
    desc.raster = gfx.draw.raster;
    desc.depthStencil = gfx.draw.depthStencil;
    const auto *target = SizingTarget();
    if (!target || !AttachmentsMatch(*target))
        return {};
    desc.sampleCount = target->samples;
    uint32_t colors = 0;
    for (const auto *surface : gfx.draw.color)
        if (Writable(surface))
        {
            desc.colorFormats[colors] = surface == &gfx.backbuffer ? gfx.device->SwapchainFormat() : Gfx_ToRhiFormat(surface->format);
            desc.blend[colors++] = gfx.draw.blend;
        }
    if (gfx.draw.depth)
    {
        desc.depthFormat = AttachmentFormat(gfx.draw.depth->format);
        desc.depthStencil.stencilTest &= GetFormatInfo(desc.depthFormat).stencil;
    }
    else
    {
        desc.depthStencil.depthTest = false;
        desc.depthStencil.depthWrite = false;
        desc.depthStencil.stencilTest = false;
    }
    const auto key = Key(desc, vsCompare, psCompare);
    if (const auto found = gfx.pipelines.find(key); found != gfx.pipelines.end())
        return found->second;
    const auto pipeline = gfx.device->CreatePipeline(desc);
    if (pipeline)
        gfx.pipelines.emplace(key, pipeline);
    return pipeline;
}

// A dropped draw is a renderer bug: say why, once per reason.
bool Dropped(const char *reason, bool &reported)
{
    if (!reported)
    {
        reported = true;
        Log(2, "draw dropped: %s", reason);
    }
    return false;
}
#define DROP_DRAW(reason)                    \
    do                                       \
    {                                        \
        static bool reported;                \
        return Dropped(reason, reported);    \
    } while (0)

Sampler CachedSampler(const SamplerDesc &desc)
{
    for (const auto &entry : gfx.samplers)
        if (entry.first == desc)
            return entry.second;
    const auto sampler = gfx.device->CreateSampler(desc);
    gfx.samplers.emplace_back(desc, sampler);
    return sampler;
}

// Direct3D 9 compares when a shader samples a depth-stencil format (hardware shadow maps); the FourCC depth formats
// (INTZ, DF16, DF24) return the stored depth.
bool SamplesWithCompare(GfxFormat format)
{
    return Gfx_IsDepthFormat(format) && format != GFX_FORMAT_INTZ && format != GFX_FORMAT_DF16 && format != GFX_FORMAT_DF24;
}

// The sampler registers of a stage that read a shadow map with the textures bound now.
uint16_t DepthCompareMask(const GfxShaderObj &shader, uint32_t firstSlot, uint32_t slots)
{
    if (shader.dxbc)
        return shader.dxbcCompare; // Direct3D 10 shaders say which samplers compare
    uint16_t mask = 0;
    for (uint32_t i = 0; i < slots; ++i)
    {
        const auto *texture = gfx.draw.bindings[firstSlot + i].texture;
        if (shader.info.samplers[i] == DxsoSamplerType::Tex2D && texture && SamplesWithCompare(texture->format))
            mask |= static_cast<uint16_t>(1u << i);
    }
    return mask;
}

bool PrepareDraw(PrimitiveTopology topology, uint32_t first, uint32_t count, bool indexed)
{
    if (!count || !gfx.draw.instances)
        return false;
    if (!gfx.draw.vs || !gfx.draw.ps || !gfx.draw.layout)
        DROP_DRAW("no shaders or vertex layout bound");
    const uint16_t vsCompare = DepthCompareMask(*gfx.draw.vs, GFX_VS_SAMPLER0, GFX_SAMPLER_SLOTS - GFX_VS_SAMPLER0);
    const uint16_t psCompare = DepthCompareMask(*gfx.draw.ps, 0, GFX_VS_SAMPLER0 < 16 ? GFX_VS_SAMPLER0 : 16);
    if (!Compile(*gfx.draw.vs, vsCompare) || !Compile(*gfx.draw.ps, psCompare))
        DROP_DRAW("a shader did not translate");
    Gfx_BeginScene();
    if (!gfx.frameOpen)
        return false;
    if (indexed)
    {
        const auto *indices = gfx.draw.indices;
        if (!indices || (static_cast<uint64_t>(first) + count) * (indices->index32 ? 4u : 2u) > indices->size)
            DROP_DRAW("the index buffer is missing or too small");
    }
    uint32_t usedStreams = 0;
    int defaultStream = -1;
    const auto pipeline = GetPipeline(topology, vsCompare, psCompare, usedStreams, defaultStream);
    if (!pipeline)
        DROP_DRAW("no pipeline for the bound targets and state");
    for (uint32_t i = 0; i < streamCount; ++i)
    {
        if (!(usedStreams & (1u << i)) || static_cast<int>(i) == defaultStream)
            continue;
        const auto &stream = gfx.draw.streams[i];
        const bool perInstance = (gfx.draw.perInstanceStreams & (1u << i)) != 0;
        const uint64_t end = perInstance ? gfx.draw.instances : static_cast<uint64_t>(first) + count;
        if ((perInstance || !indexed) && end * stream.stride + stream.offset > stream.buffer->size)
            DROP_DRAW("a vertex buffer is too small");
    }
    if (!StartPass())
        DROP_DRAW("the render pass could not start");
    const auto &vp = gfx.draw.viewport;
    if (!(vp.width > 0 && vp.height > 0))
        return false;
    const auto *target = SizingTarget();
    const Rect full{0, 0, static_cast<int32_t>(target->width), static_cast<int32_t>(target->height)};
    const Rect scissor = Intersection(full, gfx.draw.scissor);
    if (gfx.draw.raster.scissor && (!scissor.width || !scissor.height))
        return false;

    auto &device = *gfx.device;
    device.SetPipeline(pipeline);
    device.SetViewport(vp);
    device.SetScissor(gfx.draw.raster.scissor ? scissor : full);
    device.SetStencilReference(gfx.draw.stencilRef);
    device.SetBlendConstant(gfx.draw.blendConstant);
    if (std::exchange(gfx.vertexConstantsDirty, false))
        device.SetConstants(ShaderStage::Vertex, &gfx.draw.vertex, sizeof(gfx.draw.vertex));
    if (std::exchange(gfx.pixelConstantsDirty, false))
        device.SetConstants(ShaderStage::Pixel, &gfx.draw.pixel, sizeof(gfx.draw.pixel));
    for (uint32_t slot = 0; slot < GFX_SAMPLER_SLOTS; ++slot)
    {
        const bool vertex = slot >= GFX_VS_SAMPLER0;
        const auto index = vertex ? slot - GFX_VS_SAMPLER0 : slot;
        const auto &info = vertex ? gfx.draw.vs->info : gfx.draw.ps->info;
        auto &binding = gfx.draw.bindings[slot];
        if (info.samplers[index] != DxsoSamplerType::Unknown && !binding.sampler)
            binding.sampler = CachedSampler(binding.desc);
        Sampler sampler = binding.sampler;
        if (((vertex ? vsCompare : psCompare) >> index) & 1)
        {
            SamplerDesc compare = binding.desc;
            compare.compare = true;
            sampler = CachedSampler(compare);
        }
        device.SetTexture(vertex ? ShaderStage::Vertex : ShaderStage::Pixel, index,
                          binding.texture ? binding.texture->texture : Texture{}, sampler);
    }
    for (uint32_t i = 0; i < streamCount; ++i)
        if (static_cast<int>(i) == defaultStream)
            device.SetVertexBuffer(i, gfx.defaultVertex->buffer, 0, 4 * sizeof(float));
        else if (usedStreams & (1u << i))
        {
            const auto &stream = gfx.draw.streams[i];
            device.SetVertexBuffer(i, stream.buffer->buffer, stream.offset, stream.stride);
        }
    return true;
}

GfxBufferObj *UploadUserBuffer(std::unique_ptr<GfxBufferObj> &buffer, const void *data, uint64_t size, bool index)
{
    if (!gfx.device || !data || !size || size > std::numeric_limits<uint32_t>::max())
        return nullptr;
    const auto bytes = static_cast<uint32_t>(size);
    if (!buffer || buffer->size < bytes)
    {
        const auto allocation = std::max(bytes, 64u * 1024u);
        auto *replacement = CreateBuffer(allocation, GFX_USAGE_DYNAMIC, index, false, nullptr);
        if (!replacement)
            return nullptr;
        Gfx_Release(buffer.release());
        buffer.reset(replacement);
    }
    gfx.device->UpdateBuffer(buffer->buffer, 0, data, bytes, true);
    return buffer.get();
}

} // namespace

void Gfx_Draw(PrimitiveTopology topology, uint32_t first, uint32_t primitives)
{
    const uint32_t count = Gfx_VertexCount(topology, primitives);
    if (PrepareDraw(topology, first, count, false))
        gfx.device->Draw(count, first, gfx.draw.instances);
}

void Gfx_DrawIndexed(PrimitiveTopology topology, int32_t base, uint32_t first, uint32_t primitives)
{
    const uint32_t count = Gfx_VertexCount(topology, primitives);
    if (PrepareDraw(topology, first, count, true))
    {
        gfx.device->SetIndexBuffer(gfx.draw.indices->buffer, 0, gfx.draw.indices->index32);
        gfx.device->DrawIndexed(count, first, base, gfx.draw.instances);
    }
}

void Gfx_DrawUser(PrimitiveTopology topology, uint32_t primitives, const void *vertices, uint32_t stride)
{
    if (!stride || stride > 65535)
        return;
    const uint64_t size = static_cast<uint64_t>(Gfx_VertexCount(topology, primitives)) * stride;
    if (auto *buffer = UploadUserBuffer(gfx.uploadVertices, vertices, size, false))
    {
        Gfx_SetStream(0, buffer, 0, stride);
        Gfx_Draw(topology, 0, primitives);
        Gfx_SetStream(0, nullptr, 0, 0);
    }
}

void Gfx_DrawIndexedUser(PrimitiveTopology topology, uint32_t vertices, uint32_t primitives, const uint16_t *indices,
                         const void *data, uint32_t stride)
{
    if (!stride || stride > 65535 || !indices)
        return;
    const uint32_t count = Gfx_VertexCount(topology, primitives);
    if (!count || std::any_of(indices, indices + count, [vertices](uint16_t index) { return index >= vertices; }))
        return;
    auto *vb = UploadUserBuffer(gfx.uploadVertices, data, static_cast<uint64_t>(vertices) * stride, false);
    auto *ib = UploadUserBuffer(gfx.uploadIndices, indices, static_cast<uint64_t>(count) * sizeof(*indices), true);
    if (!vb || !ib)
        return;
    Gfx_SetStream(0, vb, 0, stride);
    Gfx_SetIndices(ib);
    Gfx_DrawIndexed(topology, 0, 0, primitives);
    Gfx_SetStream(0, nullptr, 0, 0);
    Gfx_SetIndices(nullptr);
}

void Gfx_Unbind(const void *object)
{
    if (!object)
        return;
    for (uint32_t i = 0; i < gfx.draw.color.size(); ++i)
        if (gfx.draw.color[i] == object)
            Gfx_SetRenderTarget(i, nullptr);
    if (gfx.draw.depth == object)
        Gfx_SetDepthStencil(nullptr);
    for (auto &stream : gfx.draw.streams)
        if (stream.buffer == object)
            stream = {};
    for (auto &binding : gfx.draw.bindings)
        if (binding.texture == object)
            binding.texture = nullptr;
    if (gfx.draw.vs == object)
        gfx.draw.vs = nullptr;
    if (gfx.draw.ps == object)
        gfx.draw.ps = nullptr;
    if (gfx.draw.layout == object)
        gfx.draw.layout = nullptr;
    if (gfx.draw.indices == object)
        gfx.draw.indices = nullptr;
}

void Gfx_ResetState()
{
    if (!gfx.device)
        return;
    EndPass();
    gfx.draw = {};
    gfx.vertexConstantsDirty = gfx.pixelConstantsDirty = true;
    Gfx_SetRenderTarget(0, &gfx.backbuffer);
}
