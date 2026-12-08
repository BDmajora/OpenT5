// rhi.h - the render hardware interface every graphics backend implements.
//
// Explicit resources, immutable pipelines and one graphics command stream. The direct graphics device in
// src/gfx_d3d/r_device.cpp uses this interface. Vulkan, OpenGL and null backends are implemented here.
// The shader and vertex-data conventions use clip-space z in [0, 1], y up in clip space, texture row 0 at the
// top, and pixel centers at .5. Backends whose API differs convert internally.
#pragma once

#include <algorithm>
#include <cmath>
#include <stddef.h>
#include <stdint.h>

namespace rhi
{

static_assert(sizeof(void *) == 8, "The RHI requires a 64-bit target");

enum class Backend : uint8_t { Null, Vulkan, OpenGL, Metal, Count };
const char *BackendName(Backend b);

// ---- formats ------------------------------------------------------------------------------------------------------
enum class Format : uint8_t
{
    Unknown,
    // color, normalized
    R8_UNORM, RG8_UNORM, RGBA8_UNORM, RGBA8_SRGB, BGRA8_UNORM, BGRA8_SRGB, BGRX8_UNORM,
    R16_UNORM, RG16_UNORM, RGBA16_UNORM,
    B5G6R5_UNORM, B5G5R5A1_UNORM, B4G4R4A4_UNORM, RGB10A2_UNORM, BGR10A2_UNORM,
    RG8_SNORM, RGBA8_SNORM, RG16_SNORM,
    // color, float
    R16_FLOAT, RG16_FLOAT, RGBA16_FLOAT, R32_FLOAT, RG32_FLOAT, RGBA32_FLOAT, R11G11B10_FLOAT,
    // integer
    R8_UINT, R16_UINT, R32_UINT,
    // block compressed (BC1-3 are D3D9's DXT1-5)
    BC1_UNORM, BC1_SRGB, BC2_UNORM, BC2_SRGB, BC3_UNORM, BC3_SRGB, BC4_UNORM, BC5_UNORM,
    // depth / stencil
    D16_UNORM, D24_UNORM_S8_UINT, D32_FLOAT, D32_FLOAT_S8_UINT,
    // D3D9 luminance / alpha formats, stored as R8 / RG8 and swizzled when sampled
    L8_UNORM, A8_UNORM, L8A8_UNORM,
    Count
};

struct FormatInfo
{
    uint8_t blockWidth;  // 1 for uncompressed, 4 for BC
    uint8_t blockHeight;
    uint8_t blockBytes;  // bytes per pixel (uncompressed) or per 4x4 block
    bool depth;
    bool stencil;
    bool srgb;
    bool compressed;
};
const FormatInfo &GetFormatInfo(Format f);
// Tightly packed bytes per row of blocks or per slice. Zero indicates an empty or unrepresentable layout.
uint32_t FormatRowPitch(Format f, uint32_t width);
uint32_t FormatSliceSize(Format f, uint32_t width, uint32_t height);

// ---- resources ----------------------------------------------------------------------------------------------------
// Handles are small opaque ids; 0 is "none". A backend may reuse an id after it was destroyed.
struct Buffer { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct Texture { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct Sampler { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct Shader { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct Pipeline { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct Query { uint32_t id = 0; explicit operator bool() const { return id != 0; } };

enum BufferUsage : uint32_t
{
    BUFFER_VERTEX = 1 << 0,
    BUFFER_INDEX = 1 << 1,
    BUFFER_UNIFORM = 1 << 2,
    BUFFER_DYNAMIC = 1 << 3, // rewritten often (per frame or more): backends keep it in CPU-visible memory
};

struct BufferDesc
{
    uint64_t size = 0;
    uint32_t usage = 0;
    const char *debugName = nullptr;
};

enum class TextureType : uint8_t { Tex2D, Cube, Tex3D };

enum TextureUsage : uint32_t
{
    TEXTURE_SAMPLED = 1 << 0,
    TEXTURE_RENDER_TARGET = 1 << 1,
    TEXTURE_DEPTH_STENCIL = 1 << 2,
    TEXTURE_READBACK = 1 << 3, // CopyTextureToBuffer / ReadTexture may be used on it (screenshots, occlusion probes)
};

struct TextureDesc
{
    TextureType type = TextureType::Tex2D;
    Format format = Format::RGBA8_UNORM;
    uint32_t width = 1, height = 1, depth = 1; // depth: 3D only (cube faces are implied)
    uint32_t mipLevels = 1;
    uint32_t sampleCount = 1;
    uint32_t usage = TEXTURE_SAMPLED;
    const char *debugName = nullptr;
};

enum class Filter : uint8_t { Point, Linear };
enum class MipFilter : uint8_t { None, Point, Linear };
enum class AddressMode : uint8_t { Wrap, Mirror, Clamp, Border, MirrorOnce };
enum class CompareFunc : uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };

struct SamplerDesc
{
    Filter minFilter = Filter::Linear, magFilter = Filter::Linear;
    MipFilter mipFilter = MipFilter::Linear;
    AddressMode addressU = AddressMode::Wrap, addressV = AddressMode::Wrap, addressW = AddressMode::Wrap;
    uint32_t maxAnisotropy = 1; // > 1 enables anisotropic filtering
    float mipLodBias = 0.0f;
    float minLod = 0.0f;        // D3D9 MAXMIPLEVEL is the most detailed level allowed
    float borderColor[4] = { 0, 0, 0, 0 };
    // A shadow lookup: the shader passes a reference depth and reads the (filtered) result of reference <= texel,
    // as Direct3D 9 does when it samples a depth-stencil texture.
    bool compare = false;
    bool operator==(const SamplerDesc &o) const;
};

// ---- shaders ------------------------------------------------------------------------------------------------------
enum class ShaderStage : uint8_t { Vertex, Pixel };

// Shaders arrive as portable source produced by src/gfx_rhi/shader from the zones' SM2/3 bytecode. The translator
// emits each language a backend may ask for; a backend picks the one it consumes.
enum class ShaderLanguage : uint8_t
{
    GLSL_Vulkan, GLSL_GL330, GLSL_ES300, MSL, SPIRV,
    GLSL_SDLGPU, MSL_SDLGPU,
};

struct ShaderDesc
{
    ShaderStage stage = ShaderStage::Vertex;
    ShaderLanguage language = ShaderLanguage::GLSL_Vulkan;
    const void *code = nullptr; // text (NUL-terminated) or SPIR-V words
    size_t codeSize = 0;        // bytes
    const char *entryPoint = "main";
    const char *debugName = nullptr;
    // SDL GPU packs the referenced samplers in ascending register order.
    uint16_t samplerMask = 0;
    uint8_t uniformBlocks = 0;
    uint16_t samplerCubeMask = 0;
    uint16_t samplerVolumeMask = 0;
    // The translator reserves two vec4s at the end of each block for SDL GPU format conversions.
    bool usesDxsoConstants = false;
};

// The fixed resource layout every translated shader uses (the D3D9 register model):
//   binding 0: vertex constants  uniform block { vec4 c[256]; ivec4 i[16]; uvec4 b[4]; vec4 rhi_vs[4]; }
//   binding 1: pixel constants   uniform block { vec4 c[224]; ivec4 i[16]; uvec4 b[4]; vec4 rhi_ps[4]; }
//   binding 2 + n: pixel samplers s0..s15            binding 18 + n: vertex samplers s0..s3
// rhi_vs: [0] = viewport half-pixel offset & y flip, rhi_ps: [0] = alpha test (func, ref), [1] fog (unused by SM3).
enum : uint32_t
{
    RHI_VS_CONSTANT_BYTES = 256 * 16 + 16 * 16 + 4 * 16 + 4 * 16,
    RHI_PS_CONSTANT_BYTES = 224 * 16 + 16 * 16 + 4 * 16 + 4 * 16,
    // SDL GPU's Vulkan driver binds each uniform slot as a 4 KiB window, so the SDL GPU layouts (GLSL_SDLGPU and
    // friends) keep vertex c[256] in slot 0 and move the rest of the vertex block to slot 1.
    RHI_SDLGPU_UNIFORM_BYTES = 4096,
    RHI_MAX_PS_SAMPLERS = 16,
    RHI_MAX_VS_SAMPLERS = 4,
    RHI_BINDING_VS_CONSTANTS = 0,
    RHI_BINDING_PS_CONSTANTS = 1,
    RHI_BINDING_PS_SAMPLER0 = 2,
    RHI_BINDING_VS_SAMPLER0 = 2 + RHI_MAX_PS_SAMPLERS,
    RHI_MAX_RENDER_TARGETS = 4,
    RHI_MAX_VERTEX_STREAMS = 8,
    RHI_MAX_VERTEX_ATTRIBUTES = 16,
};

// ---- pipelines ----------------------------------------------------------------------------------------------------
enum class PrimitiveTopology : uint8_t { PointList, LineList, LineStrip, TriangleList, TriangleStrip, TriangleFan };
enum class VertexFormat : uint8_t
{
    Float1, Float2, Float3, Float4, UByte4N_BGRA /* D3DCOLOR */, UByte4, Short2, Short4, UByte4N, Short2N, Short4N,
    UShort2N, UShort4N, UDec3, Dec3N, Half2, Half4,
};
enum class BlendFactor : uint8_t
{
    Zero, One, SrcColor, InvSrcColor, SrcAlpha, InvSrcAlpha, DstAlpha, InvDstAlpha, DstColor, InvDstColor, SrcAlphaSat,
    BlendFactor_, InvBlendFactor
};
enum class BlendOp : uint8_t { Add, Subtract, RevSubtract, Min, Max };
enum class StencilOp : uint8_t { Keep, Zero, Replace, IncrSat, DecrSat, Invert, Incr, Decr };
enum class CullMode : uint8_t { None, Front, Back }; // front faces are clockwise, as in D3D9
enum class FillMode : uint8_t { Solid, Wireframe };

struct VertexAttribute
{
    uint8_t location;   // shader input location
    uint8_t stream;     // vertex buffer slot
    VertexFormat format;
    uint16_t offset;
};

struct VertexLayout
{
    VertexAttribute attributes[RHI_MAX_VERTEX_ATTRIBUTES] = {}; // zero, like every other field: a default PipelineDesc holds no indeterminate values
    uint16_t strides[RHI_MAX_VERTEX_STREAMS] = {}; // filled from SetStreamSource at pipeline lookup time
    uint8_t attributeCount = 0;
    uint8_t instanced[RHI_MAX_VERTEX_STREAMS] = {}; // 1 = advances per instance
};

struct BlendState
{
    bool enable = false;
    BlendFactor srcColor = BlendFactor::One, dstColor = BlendFactor::Zero;
    BlendOp colorOp = BlendOp::Add;
    BlendFactor srcAlpha = BlendFactor::One, dstAlpha = BlendFactor::Zero;
    BlendOp alphaOp = BlendOp::Add;
    uint8_t writeMask = 0xF; // RGBA bits
};

struct StencilFaceState
{
    StencilOp fail = StencilOp::Keep, depthFail = StencilOp::Keep, pass = StencilOp::Keep;
    CompareFunc func = CompareFunc::Always;
};

struct DepthStencilState
{
    bool depthTest = true;
    bool depthWrite = true;
    CompareFunc depthFunc = CompareFunc::LessEqual;
    bool stencilTest = false;
    StencilFaceState front, back;
    uint8_t stencilReadMask = 0xFF, stencilWriteMask = 0xFF; // reference is dynamic
};

struct RasterState
{
    CullMode cull = CullMode::Back;
    FillMode fill = FillMode::Solid;
    bool scissor = false;
    float depthBias = 0.0f;      // D3D9 units: fraction of the depth range
    float slopeScaledBias = 0.0f;
};

struct PipelineDesc
{
    Shader vertexShader;
    Shader pixelShader;
    VertexLayout vertexLayout;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    BlendState blend[RHI_MAX_RENDER_TARGETS];
    DepthStencilState depthStencil;
    RasterState raster;
    Format colorFormats[RHI_MAX_RENDER_TARGETS] = {};
    Format depthFormat = Format::Unknown;
    uint32_t sampleCount = 1;
    const char *debugName = nullptr;
};

// ---- rendering ----------------------------------------------------------------------------------------------------
enum ClearFlags : uint32_t { CLEAR_COLOR = 1, CLEAR_DEPTH = 2, CLEAR_STENCIL = 4 };

struct RenderTargetView
{
    Texture texture;     // 0 with backbuffer = true: the swap chain image
    uint32_t mipLevel = 0;
    uint32_t slice = 0;  // cube face or 3D slice
    bool backbuffer = false;
};

struct RenderPassDesc
{
    RenderTargetView color[RHI_MAX_RENDER_TARGETS];
    uint32_t colorCount = 0;
    RenderTargetView depth;
    bool hasDepth = false;
    // D3D9 has no load/store ops: the front end preserves contents unless the pass starts with a full Clear
    uint32_t clearFlags = 0;
    float clearColor[4] = {};
    float clearDepth = 1.0f;
    uint8_t clearStencil = 0;
};

struct Viewport { float x, y, width, height, minDepth, maxDepth; };
struct Rect { int32_t x, y, width, height; };

// The largest centred area of a width x height surface whose width/height ratio is aspect; all of it when aspect is 0.
inline Rect FitAspect(uint32_t width, uint32_t height, float aspect)
{
    const auto maxDimension = static_cast<uint32_t>(INT32_MAX);
    Rect area{0, 0, static_cast<int32_t>((std::min)(width, maxDimension)),
                    static_cast<int32_t>((std::min)(height, maxDimension))};
    if (!std::isfinite(aspect) || aspect <= 0 || !area.width || !area.height)
        return area;
    const double fittedWidth = static_cast<float>(area.height) * aspect;
    if (fittedWidth < area.width)
    {
        const auto fitted = static_cast<int32_t>(std::clamp(fittedWidth + 0.5, 1.0, static_cast<double>(area.width)));
        area.x = (area.width - fitted) / 2;
        area.width = fitted;
    }
    else
    {
        const double fittedHeight = static_cast<float>(area.width) / aspect;
        const auto fitted = static_cast<int32_t>(std::clamp(fittedHeight + 0.5, 1.0, static_cast<double>(area.height)));
        area.y = (area.height - fitted) / 2;
        area.height = fitted;
    }
    return area;
}

struct TextureRegion
{
    uint32_t mipLevel = 0, slice = 0;     // slice: cube face or 3D z
    uint32_t x = 0, y = 0, z = 0;
    uint32_t width = 0, height = 0, depth = 1; // 0 = the whole level
};

// ---- device -------------------------------------------------------------------------------------------------------
struct DeviceCaps
{
    Backend backend = Backend::Null;
    char adapterName[128] = {};
    uint32_t vendorId = 0, deviceId = 0;
    bool softwareRenderer = false;     // a CPU rasterizer (llvmpipe/lavapipe, softpipe, SwiftShader): no GPU at all
    uint64_t videoMemoryBytes = 0;
    uint32_t maxTextureSize = 4096;
    uint32_t maxAnisotropy = 16;
    uint32_t maxSampleCount = 1;
    bool supportsBC = true;            // BC1-5; false on most phones (decompressed on upload)
    bool supportsTimestampQueries = false;
    bool supportsOcclusionQueries = true;
    ShaderLanguage shaderLanguage = ShaderLanguage::GLSL_Vulkan;
    bool formatSupported[(int)Format::Count] = {};
};

// Where the swap chain presents. The platform layer fills it from its window (SDL3 on desktops).
struct SurfaceDesc
{
    void *window = nullptr;      // SDL_Window * for SDL backends; otherwise see the backend's window contract
    void *display = nullptr;     // platform specific extra (X11 Display *, EGLDisplay, ...), may be null
    uint32_t width = 0, height = 0;
    bool vsync = true;
    bool headless = false;       // no window: render into an offscreen backbuffer (tests, screenshots, servers)
    // The platform can select a window compatible with each backend (e.g. SDL_WINDOW_VULKAN vs SDL_WINDOW_OPENGL).
    // It owns the window and must keep it alive until the device is destroyed. Return false to skip that backend.
    bool (*selectWindow)(Backend backend, SurfaceDesc &surface, void *context) = nullptr;
    void *windowContext = nullptr;
    // Keep the rendered image available to ReadBackbuffer between frames when the surface supports it.
    bool retainBackbuffer = false;
};

struct DeviceDesc
{
    Backend backend = Backend::Vulkan;
    SurfaceDesc surface;
    bool debug = false;          // validation layers / debug contexts
    const char *preferredAdapter = nullptr;
    const char *shaderCacheDirectory = nullptr; // optional directory for compiled Vulkan shaders
    // With a shader cache directory: build every pipeline recorded there on background threads at start.
    bool prebuildPipelines = true;
    // At most this many prebuilt pipelines wait for their first use; past it the driver cache still keeps their code.
    uint32_t maxPrebuiltPipelines = 8192;
};

// Live object counts and memory held by a backend: a leak shows as a number that keeps growing (rhi_stats command).
struct DeviceStats
{
    uint32_t buffers = 0, textures = 0, samplers = 0, shaders = 0, pipelines = 0, queries = 0;
    // persistent pipeline cache: pipelines built at start and not yet asked for, records on disk, prebuilt ones used
    uint32_t pipelinesPrebuilt = 0, pipelinesRecorded = 0, pipelinePrebuildHits = 0;
    bool pipelinePrebuildBusy = false;
    uint32_t deferredDeletes = 0;   // destroyed objects waiting for the GPU to finish with them
    uint32_t descriptorPools = 0;   // per-frame pools, all frames
    uint32_t memoryBlocks = 0, dedicatedAllocations = 0;
    uint64_t memoryBlockBytes = 0, memoryBlockFreeBytes = 0, dedicatedBytes = 0;
    uint64_t ringBytes = 0;         // per-frame constant and staging rings, all frames
};

class Device
{
  public:
    virtual ~Device() {}
    virtual void GetStats(DeviceStats &stats) const { stats = DeviceStats{}; }
    virtual const DeviceCaps &Caps() const = 0;

    // resources
    virtual Buffer CreateBuffer(const BufferDesc &desc, const void *initialData = nullptr) = 0;
    virtual void DestroyBuffer(Buffer b) = 0;
    // Ordered with draws. BUFFER_DYNAMIC buffers: discard = the old contents may still be in flight and are not
    // needed (D3DLOCK_DISCARD): the backend renames the buffer; otherwise the caller promises not to touch ranges
    // in use (D3DLOCK_NOOVERWRITE) and the write lands in place. Static buffers ignore discard.
    virtual void UpdateBuffer(Buffer b, uint64_t offset, const void *data, uint64_t size, bool discard = false) = 0;
    virtual Texture CreateTexture(const TextureDesc &desc) = 0;
    virtual void DestroyTexture(Texture t) = 0;
    // data is tightly packed (FormatRowPitch rows), or rowPitch bytes per row of blocks when nonzero
    virtual void UpdateTexture(Texture t, const TextureRegion &region, const void *data, uint32_t rowPitch = 0) = 0;
    virtual void GenerateMips(Texture t) = 0;
    virtual Sampler CreateSampler(const SamplerDesc &desc) = 0;
    virtual void DestroySampler(Sampler s) = 0;
    virtual Shader CreateShader(const ShaderDesc &desc) = 0; // returns 0 and logs on a compile error
    virtual void DestroyShader(Shader s) = 0;
    virtual Pipeline CreatePipeline(const PipelineDesc &desc) = 0;
    virtual void DestroyPipeline(Pipeline p) = 0;

    // frame
    virtual bool BeginFrame() = 0;               // false: the swap chain is gone (window minimized / lost)
    virtual void EndFrame(bool present = true) = 0;
    virtual void ResizeSwapchain(uint32_t width, uint32_t height, bool vsync) = 0;
    virtual void GetSwapchainSize(uint32_t *width, uint32_t *height) const = 0;
    // The backbuffer's width/height ratio on screen. When the window differs from the backbuffer, presentation scales
    // it to the largest centred area of that shape, with black around it; 0 (the default) fills the window.
    virtual void SetPresentAspect(float aspect) = 0;
    virtual Format SwapchainFormat() const = 0;

    // commands (between BeginFrame and EndFrame; all inside a render pass except copies)
    virtual void BeginRenderPass(const RenderPassDesc &desc) = 0;
    virtual void EndRenderPass() = 0;
    // D3D9 Clear inside a pass: the given rect (or the whole render area when null) of the bound attachments
    virtual void ClearAttachments(uint32_t clearFlags, const float color[4], float depth, uint8_t stencil, const Rect *rect) = 0;
    virtual void SetPipeline(Pipeline p) = 0;
    virtual void SetViewport(const Viewport &v) = 0;
    virtual void SetScissor(const Rect &r) = 0;
    virtual void SetStencilReference(uint8_t ref) = 0;
    virtual void SetBlendConstant(const float rgba[4]) = 0;
    virtual void SetVertexBuffer(uint32_t stream, Buffer b, uint64_t offset, uint32_t stride) = 0;
    virtual void SetIndexBuffer(Buffer b, uint64_t offset, bool index32) = 0;
    // constant data for this draw onwards, copied immediately (backends ring-allocate it)
    virtual void SetConstants(ShaderStage stage, const void *data, uint32_t size) = 0;
    virtual void SetTexture(ShaderStage stage, uint32_t slot, Texture t, Sampler s) = 0;
    virtual void Draw(uint32_t vertexCount, uint32_t firstVertex, uint32_t instanceCount = 1) = 0;
    virtual void DrawIndexed(uint32_t indexCount, uint32_t firstIndex, int32_t baseVertex, uint32_t instanceCount = 1) = 0;

    // copies (outside render passes)
    virtual void CopyTexture(Texture src, const TextureRegion &srcRegion, Texture dst, const TextureRegion &dstRegion, bool linearFilter) = 0;
    virtual void CopyBackbufferToTexture(Texture dst, const TextureRegion &dstRegion, bool linearFilter = true) = 0;
    // synchronous readback (stalls the GPU): screenshots and debug only
    virtual bool ReadTexture(Texture t, const TextureRegion &region, void *out, uint32_t outRowPitch) = 0;
    virtual bool ReadBackbuffer(void *outRGBA8, uint32_t outRowPitch) = 0;

    // Queries are optional. Inspect DeviceCaps before allocating them.
    virtual Query CreateQuery(bool occlusion) = 0;
    virtual void DestroyQuery(Query q) = 0;
    virtual void BeginQuery(Query q) = 0;
    virtual void EndQuery(Query q) = 0;   // occlusion end; timestamp write for timestamp queries
    virtual bool GetQueryResult(Query q, uint64_t *result, bool wait) = 0;

    virtual void WaitIdle() = 0;
};

// Creates the requested backend, or returns null (and logs why) when it is not compiled in or not available.
Device *CreateDevice(const DeviceDesc &desc);
// Tries desc.backend first. Then tries Vulkan, compiled platform backends, and OpenGL.
Device *CreateDefaultDevice(const DeviceDesc &desc);
void DestroyDevice(Device *device);
bool IsBackendCompiled(Backend b);

// Backend logging (the engine routes it to Com_Printf; tests to stderr)
typedef void (*LogFn)(int level, const char *message); // level 0 info, 1 warning, 2 error
void SetLogCallback(LogFn fn);
void Log(int level, const char *fmt, ...);

} // namespace rhi
