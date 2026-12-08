#pragma once
// r_device.h - the renderer's graphics device.
//
// Material state resolves to RHI pipelines and samplers. Objects hold RHI handles and belong to one device
// generation. Call this interface from the render thread.
//
// The one thing kept from the original data is what the fastfiles store: image format codes (GfxFormat values are
// the on-disk codes in GfxImageLoadDef::format) and shader programs as SM2/SM3 token streams, which the RHI's shader
// translator (src/gfx_rhi/shader/dxso) turns into GLSL / SPIR-V / MSL for the active backend.

#include <gfx_rhi/rhi.h>
#include <gfx_rhi/shader/dxso.h>

#include <stdint.h>
#include <string>
#include <string_view>
#include <map>
#include <vector>

// ---- formats ------------------------------------------------------------------------------------------------------
#define GFX_FOURCC(a, b, c, d) ((uint32_t)(uint8_t)(a) | ((uint32_t)(uint8_t)(b) << 8) | ((uint32_t)(uint8_t)(c) << 16) | ((uint32_t)(uint8_t)(d) << 24))

// Image and surface formats. The values are the codes the fastfiles and .iwi loaders use.
enum GfxFormat : uint32_t
{
    GFX_FORMAT_UNKNOWN = 0,
    GFX_FORMAT_R8G8B8 = 20,
    GFX_FORMAT_A8R8G8B8 = 21,
    GFX_FORMAT_X8R8G8B8 = 22,
    GFX_FORMAT_R5G6B5 = 23,
    GFX_FORMAT_X1R5G5B5 = 24,
    GFX_FORMAT_A1R5G5B5 = 25,
    GFX_FORMAT_A4R4G4B4 = 26,
    GFX_FORMAT_A8 = 28,
    GFX_FORMAT_X4R4G4B4 = 30,
    GFX_FORMAT_A2B10G10R10 = 31,
    GFX_FORMAT_A8B8G8R8 = 32,
    GFX_FORMAT_X8B8G8R8 = 33,
    GFX_FORMAT_G16R16 = 34,
    GFX_FORMAT_A2R10G10B10 = 35,
    GFX_FORMAT_A16B16G16R16 = 36,
    GFX_FORMAT_L8 = 50,
    GFX_FORMAT_A8L8 = 51,
    GFX_FORMAT_V8U8 = 60,
    GFX_FORMAT_Q8W8V8U8 = 63,
    GFX_FORMAT_V16U16 = 64,
    GFX_FORMAT_D16_LOCKABLE = 70,
    GFX_FORMAT_D32 = 71,
    GFX_FORMAT_D15S1 = 73,
    GFX_FORMAT_D24S8 = 75,
    GFX_FORMAT_D24X8 = 77,
    GFX_FORMAT_D24X4S4 = 79,
    GFX_FORMAT_D16 = 80,
    GFX_FORMAT_L16 = 81,
    GFX_FORMAT_D32F_LOCKABLE = 82,
    GFX_FORMAT_D24FS8 = 83,
    GFX_FORMAT_INDEX16 = 101,
    GFX_FORMAT_INDEX32 = 102,
    GFX_FORMAT_R16F = 111,
    GFX_FORMAT_G16R16F = 112,
    GFX_FORMAT_A16B16G16R16F = 113,
    GFX_FORMAT_R32F = 114,
    GFX_FORMAT_G32R32F = 115,
    GFX_FORMAT_A32B32G32R32F = 116,
    GFX_FORMAT_DXT1 = GFX_FOURCC('D', 'X', 'T', '1'),
    GFX_FORMAT_DXT2 = GFX_FOURCC('D', 'X', 'T', '2'),
    GFX_FORMAT_DXT3 = GFX_FOURCC('D', 'X', 'T', '3'),
    GFX_FORMAT_DXT4 = GFX_FOURCC('D', 'X', 'T', '4'),
    GFX_FORMAT_DXT5 = GFX_FOURCC('D', 'X', 'T', '5'),
    GFX_FORMAT_ATI1 = GFX_FOURCC('A', 'T', 'I', '1'),
    GFX_FORMAT_ATI2 = GFX_FOURCC('A', 'T', 'I', '2'),
    GFX_FORMAT_INTZ = GFX_FOURCC('I', 'N', 'T', 'Z'),  // depth that can be sampled
    GFX_FORMAT_DF24 = GFX_FOURCC('D', 'F', '2', '4'),
    GFX_FORMAT_DF16 = GFX_FOURCC('D', 'F', '1', '6'),
    GFX_FORMAT_RAWZ = GFX_FOURCC('R', 'A', 'W', 'Z'),
    GFX_FORMAT_NULL = GFX_FOURCC('N', 'U', 'L', 'L'),  // a color target that is never written (depth-only passes)
};

// Cube map faces, in the order the image files store them (and RHI texture slices use).
enum GfxCubeFace : uint32_t
{
    GFX_CUBEFACE_POSITIVE_X, GFX_CUBEFACE_NEGATIVE_X, GFX_CUBEFACE_POSITIVE_Y, GFX_CUBEFACE_NEGATIVE_Y,
    GFX_CUBEFACE_POSITIVE_Z, GFX_CUBEFACE_NEGATIVE_Z,
};

rhi::Format Gfx_ToRhiFormat(GfxFormat format);
bool Gfx_IsDepthFormat(GfxFormat format);
uint32_t Gfx_RowPitch(GfxFormat format, uint32_t width);       // bytes per row of blocks, tightly packed
uint32_t Gfx_LevelSize(GfxFormat format, uint32_t width, uint32_t height);
bool Gfx_IsFormatSupported(GfxFormat format, uint32_t usage);  // usage: GfxUsage bits

// Vertex attribute semantics, as the shader programs' dcl_* tokens name them.
enum GfxDeclUsage : uint8_t
{
    GFX_DECLUSAGE_POSITION = 0,
    GFX_DECLUSAGE_BLENDWEIGHT = 1,
    GFX_DECLUSAGE_BLENDINDICES = 2,
    GFX_DECLUSAGE_NORMAL = 3,
    GFX_DECLUSAGE_PSIZE = 4,
    GFX_DECLUSAGE_TEXCOORD = 5,
    GFX_DECLUSAGE_TANGENT = 6,
    GFX_DECLUSAGE_BINORMAL = 7,
    GFX_DECLUSAGE_TESSFACTOR = 8,
    GFX_DECLUSAGE_POSITIONT = 9,
    GFX_DECLUSAGE_COLOR = 10,
    GFX_DECLUSAGE_FOG = 11,
    GFX_DECLUSAGE_DEPTH = 12,
    GFX_DECLUSAGE_SAMPLE = 13,
};

struct GfxVertexElement
{
    uint8_t stream;
    uint16_t offset;
    rhi::VertexFormat format;
    GfxDeclUsage usage;
    uint8_t usageIndex;
};

// ---- objects ------------------------------------------------------------------------------------------------------
enum GfxUsage : uint32_t
{
    GFX_USAGE_RENDERTARGET = 1 << 0,
    GFX_USAGE_DEPTHSTENCIL = 1 << 1,
    GFX_USAGE_DYNAMIC = 1 << 2,      // rewritten often
    GFX_USAGE_AUTOGENMIPS = 1 << 3,  // level 0 uploads regenerate the other levels
    GFX_USAGE_CPU = 1 << 4,          // CPU memory only (staging / readback), never sampled
    GFX_USAGE_READBACK = 1 << 5,     // may be read back to the CPU (screenshots, video capture)
};

enum GfxLockFlags : uint32_t
{
    GFX_LOCK_READONLY = 1 << 0,
    GFX_LOCK_DISCARD = 1 << 1,       // the previous contents are not needed
    GFX_LOCK_NOOVERWRITE = 1 << 2,   // the range written is not in use by the GPU
};

struct GfxSurfaceObj;

struct GfxTextureObj
{
    rhi::TextureType type = rhi::TextureType::Tex2D;
    GfxFormat format = GFX_FORMAT_UNKNOWN;
    uint32_t width = 0, height = 0, depth = 1, levels = 1;
    uint32_t usage = 0;
    rhi::Texture texture;                     // 0 for CPU-only textures
    std::vector<std::vector<uint8_t>> shadow; // locked levels (face * levels + level); CPU textures retain the data
    std::vector<bool> locked;
    std::vector<GfxSurfaceObj *> surfaces;    // render-target views (face * levels + level), made on demand
    uint32_t refs = 1;
    uint64_t generation = 0;
};

struct GfxSurfaceObj
{
    enum Kind : uint8_t { TextureLevel, RenderTarget, DepthStencil, Backbuffer, Readback };
    Kind kind = RenderTarget;
    GfxFormat format = GFX_FORMAT_UNKNOWN;
    uint32_t width = 0, height = 0;
    uint32_t samples = 1;
    uint32_t level = 0, face = 0;
    GfxTextureObj *owner = nullptr;           // TextureLevel: the texture this is a level of (not referenced)
    rhi::Texture texture;                     // RenderTarget / DepthStencil: the surface's own texture
    std::vector<uint8_t> memory;              // Readback: CPU memory
    uint32_t refs = 1;
    uint64_t generation = 0;
};

struct GfxBufferObj
{
    rhi::Buffer buffer;
    uint32_t size = 0;
    uint32_t usage = 0;                       // GfxUsage bits
    bool index = false, index32 = false;
    std::vector<uint8_t> shadow;              // CPU copy that locks write into
    uint32_t lockOffset = 0, lockSize = 0, lockFlags = 0;
    int locks = 0;
    uint64_t generation = 0;
};

struct GfxVertexLayoutObj
{
    std::vector<GfxVertexElement> elements;
    uint64_t generation = 0;
};

struct GfxShaderObj
{
    rhi::ShaderStage stage = rhi::ShaderStage::Vertex;
    std::vector<uint32_t> program;            // SM2/SM3 tokens from the fastfile, or a DXBC container (Black Ops II)
    rhi::DxsoShaderInfo info;
    bool dxbc = false;                        // program is Direct3D 10 bytecode (rhi/shader/dxbc.h)
    uint16_t dxbcCompare = 0;                 // its comparison samplers (sample_c), always bound as shadow lookups
    rhi::Shader shader;                       // translated for the active backend, on first use
    std::map<uint16_t, rhi::Shader> compareVariants; // by the sampler registers that read shadow maps
    bool failed = false;
    uint32_t id = 0;
    uint64_t generation = 0;
};

enum GfxQueryType : uint8_t { GFX_QUERY_EVENT, GFX_QUERY_OCCLUSION, GFX_QUERY_TIMESTAMP };

struct GfxQueryObj
{
    GfxQueryType type = GFX_QUERY_EVENT;
    rhi::Query query;
    uint64_t serial = 0;
    bool issued = false;
    uint64_t generation = 0;
};

// ---- device -------------------------------------------------------------------------------------------------------
struct GfxDeviceDesc
{
    rhi::Backend backend = rhi::Backend::Vulkan;
    bool allowFallback = true;     // "auto": try the platform's other backends when this one cannot start
    void *window = nullptr;        // the platform window (SDL_Window * on SDL platforms)
    uint32_t width = 0, height = 0;
    bool vsync = true;
    bool headless = false;         // no window: an offscreen backbuffer (dedicated servers, tests)
    bool debug = false;
    const char *shaderCacheDirectory = nullptr;
    bool prebuildPipelines = true; // build the pipelines recorded in the shader cache on background threads at start
    // The platform recreates its window when a backend needs different window flags (e.g. Vulkan vs OpenGL).
    bool (*selectWindow)(rhi::Backend backend, rhi::SurfaceDesc &surface, void *context) = nullptr;
    void *windowContext = nullptr;
    bool (*setGammaRamp)(void *context, const uint16_t *red, const uint16_t *green, const uint16_t *blue) = nullptr;

    bool SetBackendPreference(std::string_view key);
};

bool Gfx_CreateDevice(const GfxDeviceDesc &desc);
void Gfx_DestroyDevice();
bool Gfx_HasDevice();
rhi::Device *Gfx_Rhi();
// Prints the device's live object counts, device memory and C heap use on the render thread: once at the end of the
// next frame (intervalMs < 0), every intervalMs from now on (> 0), or no longer (0). The rhi_stats command.
void Gfx_RequestDeviceStats(int intervalMs);
const rhi::DeviceCaps &Gfx_Caps();
rhi::Backend Gfx_Backend();
uint64_t Gfx_FrameIndex();

// Frame and swap chain. The backbuffer surface is valid for the device's lifetime.
void Gfx_BeginScene();
void Gfx_Present();
void Gfx_ResizeBackbuffer(uint32_t width, uint32_t height, bool vsync);
void Gfx_GetBackbufferSize(uint32_t *width, uint32_t *height);
void Gfx_SetPresentAspect(float aspect); // see rhi::Device::SetPresentAspect
GfxSurfaceObj *Gfx_Backbuffer();
bool Gfx_SetGammaRamp(const uint16_t red[256], const uint16_t green[256], const uint16_t blue[256]);
void Gfx_WaitIdle();
uint64_t Gfx_AvailableTextureMemory();

// Textures. Lock returns the level's memory (tightly packed rows of Gfx_RowPitch); Unlock uploads it.
GfxTextureObj *Gfx_CreateTexture(rhi::TextureType type, uint32_t width, uint32_t height, uint32_t depth, uint32_t levels,
                                 GfxFormat format, uint32_t usage, const char *debugName = nullptr);
void Gfx_AddRef(GfxTextureObj *texture);
void Gfx_Release(GfxTextureObj *texture);
void *Gfx_LockTexture(GfxTextureObj *texture, uint32_t face, uint32_t level, uint32_t *rowPitch);
void Gfx_UnlockTexture(GfxTextureObj *texture, uint32_t face, uint32_t level);
void Gfx_UploadTexture(GfxTextureObj *texture, uint32_t face, uint32_t level, const void *data, uint32_t rowPitch);
void Gfx_CopyTextureLevels(GfxTextureObj *src, GfxTextureObj *dst); // CPU-held levels of src into dst
void Gfx_GenerateMips(GfxTextureObj *texture);
uint32_t Gfx_LevelWidth(const GfxTextureObj *texture, uint32_t level);
uint32_t Gfx_LevelHeight(const GfxTextureObj *texture, uint32_t level);

// Surfaces: render targets, depth buffers, texture levels as targets, CPU readback images.
GfxSurfaceObj *Gfx_CreateRenderTarget(uint32_t width, uint32_t height, GfxFormat format, uint32_t samples);
GfxSurfaceObj *Gfx_CreateDepthStencil(uint32_t width, uint32_t height, GfxFormat format, uint32_t samples);
GfxSurfaceObj *Gfx_CreateReadbackSurface(uint32_t width, uint32_t height, GfxFormat format);
GfxSurfaceObj *Gfx_TextureSurface(GfxTextureObj *texture, uint32_t face, uint32_t level); // owned by the texture
void Gfx_AddRef(GfxSurfaceObj *surface);
void Gfx_Release(GfxSurfaceObj *surface);
void *Gfx_LockSurface(GfxSurfaceObj *surface, uint32_t *rowPitch);
void Gfx_UnlockSurface(GfxSurfaceObj *surface);
// Copies (and scales) between texture targets. A full backbuffer can also be the source.
// Null rects mean the whole surface.
void Gfx_CopySurface(GfxSurfaceObj *src, const rhi::Rect *srcRect, GfxSurfaceObj *dst, const rhi::Rect *dstRect, bool linear);
// Reads a render target (or the backbuffer) into a readback surface of the same size.
bool Gfx_ReadSurface(GfxSurfaceObj *src, GfxSurfaceObj *readback);
// Uploads a readback / CPU surface into a texture level.
void Gfx_UploadSurface(GfxSurfaceObj *src, const rhi::Rect *srcRect, GfxSurfaceObj *dst, int32_t dstX, int32_t dstY);
void Gfx_FillSurface(GfxSurfaceObj *surface, const rhi::Rect *rect, const float rgba[4]);

// Buffers. Index buffers are 16-bit unless index32.
GfxBufferObj *Gfx_CreateVertexBuffer(uint32_t bytes, uint32_t usage, const void *data = nullptr);
GfxBufferObj *Gfx_CreateIndexBuffer(uint32_t bytes, uint32_t usage, bool index32 = false, const void *data = nullptr);
void Gfx_Release(GfxBufferObj *buffer);
void *Gfx_LockBuffer(GfxBufferObj *buffer, uint32_t offset, uint32_t bytes, uint32_t lockFlags);
void Gfx_UnlockBuffer(GfxBufferObj *buffer);

// Shaders and vertex layouts.
GfxShaderObj *Gfx_CreateShader(rhi::ShaderStage stage, const uint32_t *program, uint32_t programBytes);
void Gfx_Release(GfxShaderObj *shader);
GfxVertexLayoutObj *Gfx_CreateVertexLayout(const GfxVertexElement *elements, uint32_t count);
void Gfx_Release(GfxVertexLayoutObj *layout);

// Queries: events (GPU fences), occlusion counts, timestamps. Occlusion queries end with their render pass.
GfxQueryObj *Gfx_CreateQuery(GfxQueryType type);
void Gfx_Release(GfxQueryObj *query);
void Gfx_BeginQuery(GfxQueryObj *query);
void Gfx_EndQuery(GfxQueryObj *query);  // events: marks the fence
// false while the result is pending; flush waits for it.
bool Gfx_GetQueryResult(GfxQueryObj *query, uint64_t *result, bool flush);

// ---- state --------------------------------------------------------------------------------------------------------
// Pipeline state: the renderer sets these from material state bits; the device turns the current combination into a
// cached RHI pipeline at the next draw.
void Gfx_SetBlend(bool enable, rhi::BlendFactor src, rhi::BlendFactor dst, rhi::BlendOp op, rhi::BlendFactor srcAlpha,
                  rhi::BlendFactor dstAlpha, rhi::BlendOp alphaOp);
void Gfx_SetColorWriteMask(uint8_t rgbaMask);       // bit 0 red .. bit 3 alpha
void Gfx_SetAlphaTest(bool enable, rhi::CompareFunc func, uint8_t ref);
// mod (T4 maps): the factor World at War pixel shaders' colour output is multiplied by (DxsoShaderInfo::scaledOutput)
void Gfx_SetScaledOutputFactor(float factor);
void Gfx_SetDepth(bool test, bool write, rhi::CompareFunc func);
void Gfx_SetStencil(bool enable, bool twoSided, const rhi::StencilFaceState &front, const rhi::StencilFaceState &back,
                    uint8_t readMask, uint8_t writeMask);
void Gfx_SetStencilRef(uint8_t ref);
void Gfx_SetCull(rhi::CullMode cull);
void Gfx_SetFill(rhi::FillMode fill);
void Gfx_SetDepthBias(float bias, float slopeScaledBias);
void Gfx_SetScissorEnable(bool enable);
void Gfx_SetScissorRect(const rhi::Rect &rect);
void Gfx_SetViewport(const rhi::Viewport &viewport);
const rhi::Viewport &Gfx_GetViewport();
void Gfx_SetBlendConstant(uint32_t argb);

// Render targets. Setting color target 0 resets the viewport and scissor to the target, as the engine expects.
void Gfx_SetRenderTarget(uint32_t index, GfxSurfaceObj *surface);
void Gfx_SetDepthStencil(GfxSurfaceObj *surface);
GfxSurfaceObj *Gfx_GetRenderTarget(uint32_t index);
GfxSurfaceObj *Gfx_GetDepthStencil();
// Clears the viewport (scissored when scissoring is on), or each rect inside it.
void Gfx_Clear(uint32_t clearFlags, uint32_t argb, float depth, uint8_t stencil, const rhi::Rect *rects = nullptr, uint32_t rectCount = 0);

// Sampler slots: 0-15 pixel shader samplers, 16-19 vertex shader samplers.
enum : uint32_t { GFX_PS_SAMPLERS = 16, GFX_VS_SAMPLER0 = 16, GFX_SAMPLER_SLOTS = 20 };
void Gfx_SetTexture(uint32_t slot, GfxTextureObj *texture);
GfxTextureObj *Gfx_GetTexture(uint32_t slot);
void Gfx_SetSampler(uint32_t slot, const rhi::SamplerDesc &sampler);

void Gfx_SetVertexShader(GfxShaderObj *shader);
void Gfx_SetPixelShader(GfxShaderObj *shader);
void Gfx_SetVertexLayout(GfxVertexLayoutObj *layout);
void Gfx_SetVertexConstants(uint32_t firstRegister, const float *data, uint32_t registerCount);
void Gfx_SetPixelConstants(uint32_t firstRegister, const float *data, uint32_t registerCount);
void Gfx_SetVertexBoolConstants(uint32_t firstRegister, const int *data, uint32_t count);
void Gfx_SetPixelBoolConstants(uint32_t firstRegister, const int *data, uint32_t count);

void Gfx_SetStream(uint32_t stream, GfxBufferObj *buffer, uint32_t offset, uint32_t stride);
void Gfx_SetIndices(GfxBufferObj *buffer);
// Instancing: stream 0 repeats `instances` times; the other streams flagged per-instance advance once per instance.
void Gfx_SetInstancing(uint32_t instances, uint32_t perInstanceStreamMask);

// Draws. Counts are primitives (triangles, lines, points), as the renderer counts them.
void Gfx_Draw(rhi::PrimitiveTopology topology, uint32_t firstVertex, uint32_t primitiveCount);
void Gfx_DrawIndexed(rhi::PrimitiveTopology topology, int32_t baseVertex, uint32_t firstIndex, uint32_t primitiveCount);
// Vertices (and indices) from CPU memory, drawn from stream 0; stream 0 is unset afterwards.
void Gfx_DrawUser(rhi::PrimitiveTopology topology, uint32_t primitiveCount, const void *vertices, uint32_t stride);
void Gfx_DrawIndexedUser(rhi::PrimitiveTopology topology, uint32_t vertexCount, uint32_t primitiveCount, const uint16_t *indices,
                         const void *vertices, uint32_t stride);
uint32_t Gfx_VertexCount(rhi::PrimitiveTopology topology, uint32_t primitiveCount);

// Drops every reference the state holds to an object that is being destroyed.
void Gfx_Unbind(const void *object);
// Back to the device defaults (after a reset or at the start of a frame's state).
void Gfx_ResetState();
