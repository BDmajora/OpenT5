// rhi_gl.cpp - the OpenGL backend: OpenGL 3.3 core (desktop), using 4.x features when present.
//
// For drivers without (good) Vulkan: old GPUs, some VMs, remote desktops. D3D conventions are kept by:
//  - shaders flip clip-space y (the translator's GLSL_GL330 epilogue), so GL texture / framebuffer row order is
//    D3D's everywhere; frames render into an offscreen backbuffer that EndFrame blits, flipped, to the window;
//  - the flip turns D3D's clockwise front faces into GL counter-clockwise ones (glFrontFace(GL_CCW));
//  - depth 0..1: glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE) when available (GL 4.5 / ARB_clip_control), else the
//    shaders remap z (RHI_GL_DEPTH_REMAP, defined by this backend at compile time).
// Contexts: EGL (headless, or any EGL platform), SDL3 (windows).
#include "../rhi.h"
#include "../pipeline_store.h"

#define GL_GLEXT_PROTOTYPES 0
#include <GL/glcorearb.h>
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT 0x8C4D
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT 0x8C4E
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT 0x8C4F
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY
#define GL_TEXTURE_MAX_ANISOTROPY 0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY 0x84FF
#endif

#if defined(RHI_GL_EGL)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif
#if defined(RHI_WITH_SDL3)
#include <SDL3/SDL.h>
#endif

#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <unordered_map>
#include <optional>
#include <string>
#include <vector>

namespace rhi
{

// ---- function loading ---------------------------------------------------------------------------------------------
#define RHI_GL_FUNCS(X)                                                                                                \
    X(PFNGLGETERRORPROC, glGetError) X(PFNGLGETINTEGERVPROC, glGetIntegerv) X(PFNGLGETFLOATVPROC, glGetFloatv)          \
    X(PFNGLGETSTRINGPROC, glGetString) X(PFNGLGETSTRINGIPROC, glGetStringi) X(PFNGLENABLEPROC, glEnable)                \
    X(PFNGLDISABLEPROC, glDisable) X(PFNGLVIEWPORTPROC, glViewport) X(PFNGLSCISSORPROC, glScissor)                      \
    X(PFNGLDEPTHRANGEPROC, glDepthRange) X(PFNGLCLEARCOLORPROC, glClearColor) X(PFNGLCLEARDEPTHPROC, glClearDepth)      \
    X(PFNGLCLEARSTENCILPROC, glClearStencil) X(PFNGLCLEARPROC, glClear) X(PFNGLCOLORMASKIPROC, glColorMaski)            \
    X(PFNGLCOLORMASKPROC, glColorMask) X(PFNGLDEPTHMASKPROC, glDepthMask) X(PFNGLDEPTHFUNCPROC, glDepthFunc)            \
    X(PFNGLSTENCILFUNCSEPARATEPROC, glStencilFuncSeparate) X(PFNGLSTENCILOPSEPARATEPROC, glStencilOpSeparate)           \
    X(PFNGLSTENCILMASKPROC, glStencilMask) X(PFNGLBLENDFUNCSEPARATEIPROC, glBlendFuncSeparatei)                         \
    X(PFNGLBLENDFUNCSEPARATEPROC, glBlendFuncSeparate) X(PFNGLBLENDEQUATIONSEPARATEPROC, glBlendEquationSeparate)        \
    X(PFNGLBLENDEQUATIONSEPARATEIPROC, glBlendEquationSeparatei) X(PFNGLENABLEIPROC, glEnablei)                         \
    X(PFNGLDISABLEIPROC, glDisablei) X(PFNGLBLENDCOLORPROC, glBlendColor) X(PFNGLCULLFACEPROC, glCullFace)              \
    X(PFNGLFRONTFACEPROC, glFrontFace) X(PFNGLPOLYGONMODEPROC, glPolygonMode) X(PFNGLPOLYGONOFFSETPROC, glPolygonOffset) \
    X(PFNGLGENBUFFERSPROC, glGenBuffers) X(PFNGLDELETEBUFFERSPROC, glDeleteBuffers) X(PFNGLBINDBUFFERPROC, glBindBuffer) \
    X(PFNGLBUFFERDATAPROC, glBufferData) X(PFNGLBUFFERSUBDATAPROC, glBufferSubData)                                     \
    X(PFNGLBINDBUFFERRANGEPROC, glBindBufferRange) X(PFNGLGENTEXTURESPROC, glGenTextures)                               \
    X(PFNGLDELETETEXTURESPROC, glDeleteTextures) X(PFNGLBINDTEXTUREPROC, glBindTexture)                                 \
    X(PFNGLACTIVETEXTUREPROC, glActiveTexture) X(PFNGLTEXIMAGE2DPROC, glTexImage2D) X(PFNGLTEXIMAGE3DPROC, glTexImage3D) \
    X(PFNGLTEXSUBIMAGE2DPROC, glTexSubImage2D) X(PFNGLTEXSUBIMAGE3DPROC, glTexSubImage3D)                               \
    X(PFNGLCOMPRESSEDTEXIMAGE2DPROC, glCompressedTexImage2D) X(PFNGLCOMPRESSEDTEXIMAGE3DPROC, glCompressedTexImage3D)   \
    X(PFNGLCOMPRESSEDTEXSUBIMAGE2DPROC, glCompressedTexSubImage2D)                                                      \
    X(PFNGLCOMPRESSEDTEXSUBIMAGE3DPROC, glCompressedTexSubImage3D) X(PFNGLTEXPARAMETERIPROC, glTexParameteri)           \
    X(PFNGLTEXPARAMETERFPROC, glTexParameterf) X(PFNGLTEXPARAMETERIVPROC, glTexParameteriv)                             \
    X(PFNGLGENERATEMIPMAPPROC, glGenerateMipmap) X(PFNGLPIXELSTOREIPROC, glPixelStorei)                                 \
    X(PFNGLTEXIMAGE2DMULTISAMPLEPROC, glTexImage2DMultisample) X(PFNGLGENSAMPLERSPROC, glGenSamplers)                   \
    X(PFNGLDELETESAMPLERSPROC, glDeleteSamplers) X(PFNGLBINDSAMPLERPROC, glBindSampler)                                 \
    X(PFNGLSAMPLERPARAMETERIPROC, glSamplerParameteri) X(PFNGLSAMPLERPARAMETERFPROC, glSamplerParameterf)               \
    X(PFNGLSAMPLERPARAMETERFVPROC, glSamplerParameterfv) X(PFNGLCREATESHADERPROC, glCreateShader)                       \
    X(PFNGLDELETESHADERPROC, glDeleteShader) X(PFNGLSHADERSOURCEPROC, glShaderSource)                                   \
    X(PFNGLCOMPILESHADERPROC, glCompileShader) X(PFNGLGETSHADERIVPROC, glGetShaderiv)                                   \
    X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) X(PFNGLCREATEPROGRAMPROC, glCreateProgram)                         \
    X(PFNGLDELETEPROGRAMPROC, glDeleteProgram) X(PFNGLATTACHSHADERPROC, glAttachShader) X(PFNGLDETACHSHADERPROC, glDetachShader) \
    X(PFNGLLINKPROGRAMPROC, glLinkProgram) X(PFNGLGETPROGRAMIVPROC, glGetProgramiv)                                     \
    X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) X(PFNGLUSEPROGRAMPROC, glUseProgram)                             \
    X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) X(PFNGLUNIFORM1IPROC, glUniform1i)                             \
    X(PFNGLGETUNIFORMBLOCKINDEXPROC, glGetUniformBlockIndex) X(PFNGLUNIFORMBLOCKBINDINGPROC, glUniformBlockBinding)     \
    X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray)                       \
    X(PFNGLDELETEVERTEXARRAYSPROC, glDeleteVertexArrays) X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
    X(PFNGLDISABLEVERTEXATTRIBARRAYPROC, glDisableVertexAttribArray)                                                    \
    X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) X(PFNGLVERTEXATTRIBIPOINTERPROC, glVertexAttribIPointer)     \
    X(PFNGLVERTEXATTRIBDIVISORPROC, glVertexAttribDivisor) X(PFNGLDRAWARRAYSINSTANCEDPROC, glDrawArraysInstanced)       \
    X(PFNGLDRAWELEMENTSINSTANCEDBASEVERTEXPROC, glDrawElementsInstancedBaseVertex)                                      \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers)                 \
    X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D)             \
    X(PFNGLFRAMEBUFFERTEXTURELAYERPROC, glFramebufferTextureLayer)                                                      \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) X(PFNGLDRAWBUFFERSPROC, glDrawBuffers)                 \
    X(PFNGLREADBUFFERPROC, glReadBuffer) X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer)                                 \
    X(PFNGLREADPIXELSPROC, glReadPixels) X(PFNGLCLEARBUFFERFVPROC, glClearBufferfv) X(PFNGLCLEARBUFFERFIPROC, glClearBufferfi) X(PFNGLCLEARBUFFERIVPROC, glClearBufferiv) \
    X(PFNGLGENQUERIESPROC, glGenQueries) X(PFNGLDELETEQUERIESPROC, glDeleteQueries) X(PFNGLBEGINQUERYPROC, glBeginQuery)  \
    X(PFNGLENDQUERYPROC, glEndQuery) X(PFNGLQUERYCOUNTERPROC, glQueryCounter)                                           \
    X(PFNGLGETQUERYOBJECTIVPROC, glGetQueryObjectiv) X(PFNGLGETQUERYOBJECTUI64VPROC, glGetQueryObjectui64v)             \
    X(PFNGLFINISHPROC, glFinish) X(PFNGLFLUSHPROC, glFlush)

#define RHI_GL_DECLARE(type, name) static type p_##name;
RHI_GL_FUNCS(RHI_GL_DECLARE)
static PFNGLCLIPCONTROLPROC p_glClipControl;
// GL 4.1 / ARB_get_program_binary: optional, used to keep linked programs between runs
static PFNGLGETPROGRAMBINARYPROC p_glGetProgramBinary;
static PFNGLPROGRAMBINARYPROC p_glProgramBinary;
static PFNGLPROGRAMPARAMETERIPROC p_glProgramParameteri;
#undef RHI_GL_DECLARE

typedef void *(*GLGetProc)(const char *);

static bool LoadGL(GLGetProc get)
{
    bool ok = true;
#define RHI_GL_LOAD(type, name)                                                                                        \
    p_##name = (type)get(#name);                                                                                       \
    if (!p_##name)                                                                                                     \
    {                                                                                                                  \
        Log(2, "OpenGL function %s missing", #name);                                                                   \
        ok = false;                                                                                                    \
    }
    RHI_GL_FUNCS(RHI_GL_LOAD)
#undef RHI_GL_LOAD
    p_glClipControl = (PFNGLCLIPCONTROLPROC)get("glClipControl");
    p_glGetProgramBinary = (PFNGLGETPROGRAMBINARYPROC)get("glGetProgramBinary");
    p_glProgramBinary = (PFNGLPROGRAMBINARYPROC)get("glProgramBinary");
    p_glProgramParameteri = (PFNGLPROGRAMPARAMETERIPROC)get("glProgramParameteri");
    return ok;
}

// ---- format mapping -----------------------------------------------------------------------------------------------
struct GLFormat
{
    GLenum internal, format, type;
    bool compressed;
    GLint swizzle[4];
};

static GLFormat MapFormat(Format f)
{
#define SW GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA
    switch (f)
    {
    case Format::R8_UNORM: return { GL_R8, GL_RED, GL_UNSIGNED_BYTE, false, { SW } };
    case Format::RG8_UNORM: return { GL_RG8, GL_RG, GL_UNSIGNED_BYTE, false, { SW } };
    case Format::RGBA8_UNORM: return { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, false, { SW } };
    case Format::RGBA8_SRGB: return { GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, false, { SW } };
    case Format::BGRA8_UNORM: return { GL_RGBA8, GL_BGRA, GL_UNSIGNED_BYTE, false, { SW } };
    case Format::BGRA8_SRGB: return { GL_SRGB8_ALPHA8, GL_BGRA, GL_UNSIGNED_BYTE, false, { SW } };
    case Format::BGRX8_UNORM: return { GL_RGBA8, GL_BGRA, GL_UNSIGNED_BYTE, false, { GL_RED, GL_GREEN, GL_BLUE, GL_ONE } };
    case Format::R16_UNORM: return { GL_R16, GL_RED, GL_UNSIGNED_SHORT, false, { SW } };
    case Format::RG16_UNORM: return { GL_RG16, GL_RG, GL_UNSIGNED_SHORT, false, { SW } };
    case Format::RGBA16_UNORM: return { GL_RGBA16, GL_RGBA, GL_UNSIGNED_SHORT, false, { SW } };
    case Format::B5G6R5_UNORM: return { GL_RGB565, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, false, { SW } };
    case Format::B5G5R5A1_UNORM: return { GL_RGB5_A1, GL_BGRA, GL_UNSIGNED_SHORT_1_5_5_5_REV, false, { SW } };
    case Format::B4G4R4A4_UNORM: return { GL_RGBA4, GL_BGRA, GL_UNSIGNED_SHORT_4_4_4_4_REV, false, { SW } };
    case Format::RGB10A2_UNORM: return { GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, false, { SW } };
    case Format::BGR10A2_UNORM: return { GL_RGB10_A2, GL_BGRA, GL_UNSIGNED_INT_2_10_10_10_REV, false, { SW } };
    case Format::RG8_SNORM: return { GL_RG8_SNORM, GL_RG, GL_BYTE, false, { SW } };
    case Format::RGBA8_SNORM: return { GL_RGBA8_SNORM, GL_RGBA, GL_BYTE, false, { SW } };
    case Format::RG16_SNORM: return { GL_RG16_SNORM, GL_RG, GL_SHORT, false, { SW } };
    case Format::R16_FLOAT: return { GL_R16F, GL_RED, GL_HALF_FLOAT, false, { SW } };
    case Format::RG16_FLOAT: return { GL_RG16F, GL_RG, GL_HALF_FLOAT, false, { SW } };
    case Format::RGBA16_FLOAT: return { GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, false, { SW } };
    case Format::R32_FLOAT: return { GL_R32F, GL_RED, GL_FLOAT, false, { SW } };
    case Format::RG32_FLOAT: return { GL_RG32F, GL_RG, GL_FLOAT, false, { SW } };
    case Format::RGBA32_FLOAT: return { GL_RGBA32F, GL_RGBA, GL_FLOAT, false, { SW } };
    case Format::R11G11B10_FLOAT: return { GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV, false, { SW } };
    case Format::R8_UINT: return { GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, false, { SW } };
    case Format::R16_UINT: return { GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, false, { SW } };
    case Format::R32_UINT: return { GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, false, { SW } };
    case Format::BC1_UNORM: return { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 0, 0, true, { SW } };
    case Format::BC1_SRGB: return { GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT, 0, 0, true, { SW } };
    case Format::BC2_UNORM: return { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 0, 0, true, { SW } };
    case Format::BC2_SRGB: return { GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT, 0, 0, true, { SW } };
    case Format::BC3_UNORM: return { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 0, true, { SW } };
    case Format::BC3_SRGB: return { GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT, 0, 0, true, { SW } };
    case Format::BC4_UNORM: return { GL_COMPRESSED_RED_RGTC1, 0, 0, true, { SW } };
    case Format::BC5_UNORM: return { GL_COMPRESSED_RG_RGTC2, 0, 0, true, { SW } };
    case Format::D16_UNORM: return { GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, false, { SW } };
    case Format::D24_UNORM_S8_UINT: return { GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, false, { SW } };
    case Format::D32_FLOAT: return { GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, false, { SW } };
    case Format::D32_FLOAT_S8_UINT: return { GL_DEPTH32F_STENCIL8, GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV, false, { SW } };
    case Format::L8_UNORM: return { GL_R8, GL_RED, GL_UNSIGNED_BYTE, false, { GL_RED, GL_RED, GL_RED, GL_ONE } };
    case Format::A8_UNORM: return { GL_R8, GL_RED, GL_UNSIGNED_BYTE, false, { GL_ZERO, GL_ZERO, GL_ZERO, GL_RED } };
    case Format::L8A8_UNORM: return { GL_RG8, GL_RG, GL_UNSIGNED_BYTE, false, { GL_RED, GL_RED, GL_RED, GL_GREEN } };
    default: return { 0, 0, 0, false, { SW } };
    }
#undef SW
}

static GLenum MapCompare(CompareFunc f)
{
    static const GLenum m[] = { GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS };
    return m[(int)f];
}
static GLenum MapBlend(BlendFactor f)
{
    static const GLenum m[] = { GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA,
                                GL_ONE_MINUS_DST_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA_SATURATE, GL_CONSTANT_COLOR,
                                GL_ONE_MINUS_CONSTANT_COLOR };
    return m[(int)f];
}
static GLenum MapBlendOp(BlendOp o)
{
    static const GLenum m[] = { GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX };
    return m[(int)o];
}
static GLenum MapStencilOp(StencilOp o)
{
    static const GLenum m[] = { GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP };
    return m[(int)o];
}
static GLenum MapAddress(AddressMode a)
{
    switch (a)
    {
    case AddressMode::Wrap: return GL_REPEAT;
    case AddressMode::Mirror: return GL_MIRRORED_REPEAT;
    case AddressMode::Clamp: return GL_CLAMP_TO_EDGE;
    case AddressMode::Border: return GL_CLAMP_TO_BORDER;
    case AddressMode::MirrorOnce: return GL_MIRROR_CLAMP_TO_EDGE;
    }
    return GL_REPEAT;
}

struct GLVertexFormat { GLint size; GLenum type; GLboolean normalized; bool integer; };
static GLVertexFormat MapVertexFormat(VertexFormat f)
{
    switch (f)
    {
    case VertexFormat::Float1: return { 1, GL_FLOAT, GL_FALSE, false };
    case VertexFormat::Float2: return { 2, GL_FLOAT, GL_FALSE, false };
    case VertexFormat::Float3: return { 3, GL_FLOAT, GL_FALSE, false };
    case VertexFormat::Float4: return { 4, GL_FLOAT, GL_FALSE, false };
    case VertexFormat::UByte4N_BGRA: return { GL_BGRA, GL_UNSIGNED_BYTE, GL_TRUE, false };
    case VertexFormat::UByte4: return { 4, GL_UNSIGNED_BYTE, GL_FALSE, false }; // D3D9 UBYTE4 reads as floats 0..255
    case VertexFormat::Short2: return { 2, GL_SHORT, GL_FALSE, false };
    case VertexFormat::Short4: return { 4, GL_SHORT, GL_FALSE, false };
    case VertexFormat::UByte4N: return { 4, GL_UNSIGNED_BYTE, GL_TRUE, false };
    case VertexFormat::Short2N: return { 2, GL_SHORT, GL_TRUE, false };
    case VertexFormat::Short4N: return { 4, GL_SHORT, GL_TRUE, false };
    case VertexFormat::UShort2N: return { 2, GL_UNSIGNED_SHORT, GL_TRUE, false };
    case VertexFormat::UShort4N: return { 4, GL_UNSIGNED_SHORT, GL_TRUE, false };
    case VertexFormat::UDec3: return { 4, GL_UNSIGNED_INT_2_10_10_10_REV, GL_FALSE, false };
    case VertexFormat::Dec3N: return { 4, GL_INT_2_10_10_10_REV, GL_TRUE, false };
    case VertexFormat::Half2: return { 2, GL_HALF_FLOAT, GL_FALSE, false };
    case VertexFormat::Half4: return { 4, GL_HALF_FLOAT, GL_FALSE, false };
    }
    return { 4, GL_FLOAT, GL_FALSE, false };
}

// ---- objects ------------------------------------------------------------------------------------------------------
struct GLBufferObj { GLuint name = 0; BufferDesc desc; };
struct GLTextureObj { GLuint name = 0; GLenum target = 0; TextureDesc desc; GLFormat fmt = {}; };
struct GLShaderObj { GLuint name = 0; ShaderStage stage = ShaderStage::Vertex; ModuleId id; };
struct GLPipelineObj { GLuint program = 0; PipelineDesc desc; };
struct GLQueryObj { GLuint name = 0; bool occlusion = true; };

template <class T> struct Pool
{
    std::vector<std::optional<T>> items{std::nullopt};
    std::vector<uint32_t> freeIds;
    uint32_t Add(const T &t)
    {
        if (!freeIds.empty())
        {
            uint32_t id = freeIds.back();
            freeIds.pop_back();
            items[id] = t;
            return id;
        }
        items.push_back(t);
        return (uint32_t)items.size() - 1;
    }
    T *Get(uint32_t id) { return id < items.size() && items[id] ? &*items[id] : nullptr; }
    void Remove(uint32_t id)
    {
        if (Get(id))
        {
            items[id].reset();
            freeIds.push_back(id);
        }
    }
    uint32_t Live() const { return (uint32_t)(items.size() - 1 - freeIds.size()); }
};

class GLDevice final : public Device
{
  public:
    bool Init(const DeviceDesc &desc);
    ~GLDevice() override;
    const DeviceCaps &Caps() const override { return m_caps; }

    Buffer CreateBuffer(const BufferDesc &desc, const void *initialData) override;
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
    void SetPresentAspect(float aspect) override { m_presentAspect = aspect; }
    void GetSwapchainSize(uint32_t *width, uint32_t *height) const override
    {
        *width = m_width;
        *height = m_height;
    }
    Format SwapchainFormat() const override { return Format::RGBA8_UNORM; }

    void BeginRenderPass(const RenderPassDesc &desc) override;
    void EndRenderPass() override;
    void ClearAttachments(uint32_t clearFlags, const float color[4], float depth, uint8_t stencil, const Rect *rect) override;
    void SetPipeline(Pipeline p) override;
    void SetViewport(const Viewport &v) override;
    void SetScissor(const Rect &r) override;
    void SetStencilReference(uint8_t ref) override;
    void SetBlendConstant(const float rgba[4]) override;
    void SetVertexBuffer(uint32_t stream, Buffer b, uint64_t offset, uint32_t stride) override;
    void SetIndexBuffer(Buffer b, uint64_t offset, bool index32) override;
    void SetConstants(ShaderStage stage, const void *data, uint32_t size) override;
    void SetTexture(ShaderStage stage, uint32_t slot, Texture t, Sampler s) override;
    void Draw(uint32_t vertexCount, uint32_t firstVertex, uint32_t instanceCount) override;
    void DrawIndexed(uint32_t indexCount, uint32_t firstIndex, int32_t baseVertex, uint32_t instanceCount) override;

    void CopyTexture(Texture src, const TextureRegion &srcRegion, Texture dst, const TextureRegion &dstRegion, bool linearFilter) override;
    void CopyBackbufferToTexture(Texture dst, const TextureRegion &dstRegion, bool linearFilter) override;
    bool ReadTexture(Texture t, const TextureRegion &region, void *out, uint32_t outRowPitch) override;
    bool ReadBackbuffer(void *outRGBA8, uint32_t outRowPitch) override;

    Query CreateQuery(bool occlusion) override;
    void DestroyQuery(Query q) override;
    void BeginQuery(Query q) override;
    void EndQuery(Query q) override;
    bool GetQueryResult(Query q, uint64_t *result, bool wait) override;
    void WaitIdle() override { p_glFinish(); }
    void GetStats(DeviceStats &stats) const override
    {
        stats = DeviceStats{};
        stats.buffers = m_buffers.Live();
        stats.textures = m_textures.Live();
        stats.samplers = m_samplers.Live();
        stats.shaders = m_shaders.Live();
        stats.pipelines = m_pipelines.Live();
        stats.queries = m_queries.Live();
        const PipelineStoreStats store = m_store.Stats();
        stats.pipelinesPrebuilt = store.held;
        stats.pipelinesRecorded = store.recorded;
        stats.pipelinePrebuildHits = store.hits;
        stats.pipelinePrebuildBusy = store.busy;
    }

  private:
    bool CreateContext(const DeviceDesc &desc);
    void CreateBackbuffer();
    GLuint FramebufferFor(const RenderPassDesc &desc);
    void ClearNewAttachment(const GLTextureObj &t);
    void ApplyPipeline();
    void ApplyVertexInput(int32_t baseVertex);
    void ApplyBindings();
    void BindAttachment(GLenum attachment, const RenderTargetView &v);
    // shaders and programs, shared by CreateShader/CreatePipeline and the prebuild
    std::string ShaderSource(const char *code) const;
    GLuint CompileShader(ShaderStage stage, const char *code, const char *debugName, bool log);
    GLuint LinkProgram(GLuint vs, GLuint ps, const ModuleId &vsId, const ModuleId &psId, const char *debugName, bool log);
    void OpenPipelineStore(const DeviceDesc &desc);
    void PrebuildPipelines(PipelineStore &store);
    void ReportPrebuild();
    PipelineStore m_store;
    BlobPack m_programBinaries;  // linked programs of this driver, by shader pair
    bool m_programBinary = false;

    DeviceCaps m_caps;
    bool m_headless = true;
    bool m_clipControl = false;
    uint32_t m_width = 0, m_height = 0;
    float m_presentAspect = 0;
#if defined(RHI_GL_EGL)
    EGLDisplay m_eglDisplay = EGL_NO_DISPLAY;
    EGLContext m_eglContext = EGL_NO_CONTEXT;
#endif
#if defined(RHI_WITH_SDL3)
    SDL_Window *m_window = nullptr;
    SDL_GLContext m_sdlContext = nullptr;
#endif
    GLuint m_vao = 0;
    GLuint m_constUBO[2] = {};
    GLuint m_backbufferTex = 0, m_backbufferFBO = 0, m_scratchFBO[2] = {};
    std::map<std::string, GLuint> m_fboCache;

    Pool<GLBufferObj> m_buffers;
    Pool<GLTextureObj> m_textures;
    Pool<GLuint> m_samplers;
    std::vector<std::pair<SamplerDesc, uint32_t>> m_samplerCache;
    Pool<GLShaderObj> m_shaders;
    Pool<GLPipelineObj> m_pipelines;
    Pool<GLQueryObj> m_queries;

    bool m_inPass = false;
    RenderPassDesc m_pass;
    uint32_t m_passW = 0, m_passH = 0;
    Pipeline m_pipeline;
    bool m_pipelineDirty = true;
    bool m_vertexDirty = true;
    int32_t m_lastBaseVertex = 0;
    uint8_t m_stencilRef = 0;
    struct StreamBinding { Buffer buffer; uint64_t offset; uint32_t stride; } m_streams[RHI_MAX_VERTEX_STREAMS] = {};
    Buffer m_indexBuffer;
    uint64_t m_indexOffset = 0;
    bool m_index32 = false;
    std::vector<uint8_t> m_constData[2];
    bool m_constDirty[2] = { true, true };
    struct TexBinding { Texture texture; Sampler sampler; } m_psTex[RHI_MAX_PS_SAMPLERS] = {}, m_vsTex[RHI_MAX_VS_SAMPLERS] = {};
    bool m_bindingsDirty = true;
};

// ---- context ------------------------------------------------------------------------------------------------------
bool GLDevice::CreateContext(const DeviceDesc &desc)
{
#if defined(RHI_WITH_SDL3)
    if (!desc.surface.headless && desc.surface.window)
    {
        m_window = (SDL_Window *)desc.surface.window;
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        int flags = desc.debug ? SDL_GL_CONTEXT_DEBUG_FLAG : 0;
#if defined(__APPLE__)
        flags |= SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG;
#endif
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, flags);
        m_sdlContext = SDL_GL_CreateContext(m_window);
        if (!m_sdlContext)
        {
            Log(2, "SDL_GL_CreateContext: %s", SDL_GetError());
            return false;
        }
        SDL_GL_SetSwapInterval(desc.surface.vsync ? 1 : 0);
        m_headless = false;
        return LoadGL([](const char *n) { return (void *)SDL_GL_GetProcAddress(n); });
    }
#else
    if (!desc.surface.headless && desc.surface.window)
    {
        Log(2, "this build has no window system integration for OpenGL (RHI_WITH_SDL3)");
        return false;
    }
#endif
#if defined(RHI_GL_EGL)
    auto getPlatformDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (getPlatformDisplay)
        m_eglDisplay = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (m_eglDisplay == EGL_NO_DISPLAY)
        m_eglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major, minor;
    if (m_eglDisplay == EGL_NO_DISPLAY || !eglInitialize(m_eglDisplay, &major, &minor))
    {
        Log(2, "EGL: no display");
        return false;
    }
    if (!eglBindAPI(EGL_OPENGL_API))
    {
        Log(2, "EGL: no desktop OpenGL");
        return false;
    }
    const EGLint cfgAttrs[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
    EGLConfig cfg = nullptr;
    EGLint n = 0;
    eglChooseConfig(m_eglDisplay, cfgAttrs, &cfg, 1, &n);
    const EGLint ctxAttrs[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK,
                                EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
    m_eglContext = eglCreateContext(m_eglDisplay, n ? cfg : EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ctxAttrs);
    if (m_eglContext == EGL_NO_CONTEXT)
    {
        Log(2, "EGL: no OpenGL 3.3 core context (0x%x)", eglGetError());
        return false;
    }
    if (!eglMakeCurrent(m_eglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, m_eglContext))
    {
        Log(2, "EGL: eglMakeCurrent failed (0x%x)", eglGetError());
        return false;
    }
    m_headless = true;
    return LoadGL([](const char *n) { return (void *)eglGetProcAddress(n); });
#else
    Log(2, "this build has no OpenGL context provider (RHI_GL_EGL / RHI_WITH_SDL3)");
    return false;
#endif
}

bool GLDevice::Init(const DeviceDesc &desc)
{
    if (!CreateContext(desc))
        return false;
    GLint major = 0, minor = 0;
    p_glGetIntegerv(GL_MAJOR_VERSION, &major);
    p_glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major * 10 + minor < 33)
    {
        Log(2, "OpenGL %d.%d is too old (3.3 needed)", major, minor);
        return false;
    }
    m_clipControl = p_glClipControl != nullptr && (major * 10 + minor >= 45);
    GLint ext = 0;
    p_glGetIntegerv(GL_NUM_EXTENSIONS, &ext);
    bool s3tc = false, aniso = false;
    for (GLint i = 0; i < ext; ++i)
    {
        const char *e = (const char *)p_glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (!strcmp(e, "GL_EXT_texture_compression_s3tc"))
            s3tc = true;
        if (!strcmp(e, "GL_ARB_clip_control"))
            m_clipControl = p_glClipControl != nullptr;
        if (!strcmp(e, "GL_EXT_texture_filter_anisotropic") || !strcmp(e, "GL_ARB_texture_filter_anisotropic"))
            aniso = true;
    }
    m_caps.backend = Backend::OpenGL;
    snprintf(m_caps.adapterName, sizeof(m_caps.adapterName), "%s (GL %d.%d)", (const char *)p_glGetString(GL_RENDERER), major, minor);
    m_caps.softwareRenderer = strstr(m_caps.adapterName, "llvmpipe") || strstr(m_caps.adapterName, "softpipe") ||
                              strstr(m_caps.adapterName, "SwiftShader");
    GLint maxTex = 0;
    p_glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    m_caps.maxTextureSize = (uint32_t)maxTex;
    GLint samples = 1;
    p_glGetIntegerv(GL_MAX_SAMPLES, &samples);
    m_caps.maxSampleCount = (uint32_t)std::min(samples, 8);
    float maxAniso = 1.0f;
    if (aniso)
        p_glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &maxAniso);
    m_caps.maxAnisotropy = (uint32_t)maxAniso;
    m_caps.supportsBC = s3tc;
    m_caps.supportsTimestampQueries = true;
    m_caps.shaderLanguage = ShaderLanguage::GLSL_GL330;
    for (int f = 1; f < (int)Format::Count; ++f)
        m_caps.formatSupported[f] = MapFormat((Format)f).internal != 0 && (s3tc || !GetFormatInfo((Format)f).compressed ||
                                                                          (Format)f == Format::BC4_UNORM || (Format)f == Format::BC5_UNORM);
    if (m_clipControl)
        p_glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    p_glGenVertexArrays(1, &m_vao);
    p_glBindVertexArray(m_vao);
    p_glGenBuffers(2, m_constUBO);
    m_constData[0].assign(RHI_VS_CONSTANT_BYTES, 0);
    m_constData[1].assign(RHI_PS_CONSTANT_BYTES, 0);
    p_glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS); // D3D9 cube sampling is seamless on D3D10+ hardware
    p_glFrontFace(GL_CCW);
    p_glGenFramebuffers(2, m_scratchFBO);
    m_width = desc.surface.width ? desc.surface.width : 1280;
    m_height = desc.surface.height ? desc.surface.height : 720;
    CreateBackbuffer();
    Log(0, "opengl: %s", m_caps.adapterName);
    GLint binaryFormats = 0;
    if (p_glGetProgramBinary && p_glProgramBinary && p_glProgramParameteri)
        p_glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &binaryFormats);
    m_programBinary = binaryFormats > 0;
    OpenPipelineStore(desc);
    return true;
}

void GLDevice::CreateBackbuffer()
{
    if (m_backbufferFBO)
    {
        // cached framebuffers of passes on the backbuffer still hold the old texture
        for (auto it = m_fboCache.begin(); it != m_fboCache.end();)
        {
            if (it->first.find('b') == std::string::npos)
            {
                ++it;
                continue;
            }
            p_glDeleteFramebuffers(1, &it->second);
            it = m_fboCache.erase(it);
        }
        p_glDeleteFramebuffers(1, &m_backbufferFBO);
        p_glDeleteTextures(1, &m_backbufferTex);
    }
    p_glGenTextures(1, &m_backbufferTex);
    p_glBindTexture(GL_TEXTURE_2D, m_backbufferTex);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)m_width, (GLsizei)m_height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    p_glGenFramebuffers(1, &m_backbufferFBO);
    p_glBindFramebuffer(GL_FRAMEBUFFER, m_backbufferFBO);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_backbufferTex, 0);
    p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

GLDevice::~GLDevice()
{
    m_store.Close(); // held programs need the context
    m_programBinaries.Close();
    FlushDeferredLogs();
    for (auto &kv : m_fboCache)
        p_glDeleteFramebuffers(1, &kv.second);
#if defined(RHI_WITH_SDL3)
    if (m_sdlContext)
        SDL_GL_DestroyContext(m_sdlContext);
#endif
#if defined(RHI_GL_EGL)
    if (m_eglDisplay != EGL_NO_DISPLAY)
    {
        eglMakeCurrent(m_eglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (m_eglContext != EGL_NO_CONTEXT)
            eglDestroyContext(m_eglDisplay, m_eglContext);
        eglTerminate(m_eglDisplay);
    }
#endif
}

// ---- resources ----------------------------------------------------------------------------------------------------
Buffer GLDevice::CreateBuffer(const BufferDesc &desc, const void *initialData)
{
    GLBufferObj b;
    b.desc = desc;
    p_glGenBuffers(1, &b.name);
    if (!b.name)
    {
        Log(2, "could not allocate OpenGL buffer (size %llu)", (unsigned long long)desc.size);
        return {};
    }
    p_glBindBuffer(GL_ARRAY_BUFFER, b.name);
    p_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)desc.size, initialData, (desc.usage & BUFFER_DYNAMIC) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
    m_vertexDirty = true;
    return Buffer{ m_buffers.Add(b) };
}

void GLDevice::DestroyBuffer(Buffer h)
{
    if (GLBufferObj *b = m_buffers.Get(h.id))
    {
        p_glDeleteBuffers(1, &b->name);
        m_buffers.Remove(h.id);
        for (auto &stream : m_streams)
        {
            if (stream.buffer.id == h.id)
            {
                stream = {};
                m_vertexDirty = true;
            }
        }
        if (m_indexBuffer.id == h.id)
            m_indexBuffer = {};
    }
}

void GLDevice::UpdateBuffer(Buffer h, uint64_t offset, const void *data, uint64_t size, bool discard)
{
    GLBufferObj *b = m_buffers.Get(h.id);
    if (!b)
        return;
    p_glBindBuffer(GL_ARRAY_BUFFER, b->name);
    if (discard && (b->desc.usage & BUFFER_DYNAMIC))
        p_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)b->desc.size, nullptr, GL_DYNAMIC_DRAW); // orphan: the driver renames
    p_glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)offset, (GLsizeiptr)size, data);
    m_vertexDirty = true;
}

Texture GLDevice::CreateTexture(const TextureDesc &desc)
{
    GLTextureObj t;
    t.desc = desc;
    t.fmt = MapFormat(desc.format);
    if (!t.fmt.internal)
    {
        Log(2, "texture format %d unsupported by the OpenGL backend", (int)desc.format);
        return Texture{};
    }
    t.target = desc.sampleCount > 1 ? GL_TEXTURE_2D_MULTISAMPLE : desc.type == TextureType::Cube ? GL_TEXTURE_CUBE_MAP : desc.type == TextureType::Tex3D ? GL_TEXTURE_3D : GL_TEXTURE_2D;
    p_glGenTextures(1, &t.name);
    p_glBindTexture(t.target, t.name);
    const uint32_t mips = std::max(1u, desc.mipLevels);
    if (t.target == GL_TEXTURE_2D_MULTISAMPLE)
    {
        p_glTexImage2DMultisample(t.target, (GLsizei)desc.sampleCount, t.fmt.internal, (GLsizei)desc.width, (GLsizei)desc.height, GL_TRUE);
    }
    else
    {
        p_glTexParameteri(t.target, GL_TEXTURE_MAX_LEVEL, (GLint)mips - 1);
        p_glTexParameteriv(t.target, GL_TEXTURE_SWIZZLE_RGBA, t.fmt.swizzle);
        const int faces = desc.type == TextureType::Cube ? 6 : 1;
        for (uint32_t m = 0; m < mips; ++m)
        {
            const GLsizei w = (GLsizei)std::max(1u, desc.width >> m), hgt = (GLsizei)std::max(1u, desc.height >> m), d = (GLsizei)std::max(1u, desc.depth >> m);
            for (int f = 0; f < faces; ++f)
            {
                const GLenum target = desc.type == TextureType::Cube ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + f : t.target;
                if (t.fmt.compressed)
                {
                    const GLsizei bytes = (GLsizei)FormatSliceSize(desc.format, (uint32_t)w, (uint32_t)hgt);
                    if (desc.type == TextureType::Tex3D)
                        p_glCompressedTexImage3D(target, (GLint)m, t.fmt.internal, w, hgt, d, 0, bytes * d, nullptr);
                    else
                        p_glCompressedTexImage2D(target, (GLint)m, t.fmt.internal, w, hgt, 0, bytes, nullptr);
                }
                else if (desc.type == TextureType::Tex3D)
                {
                    p_glTexImage3D(target, (GLint)m, (GLint)t.fmt.internal, w, hgt, d, 0, t.fmt.format, t.fmt.type, nullptr);
                }
                else
                {
                    p_glTexImage2D(target, (GLint)m, (GLint)t.fmt.internal, w, hgt, 0, t.fmt.format, t.fmt.type, nullptr);
                }
            }
        }
    }
    m_bindingsDirty = true;
    const Texture handle{ m_textures.Add(t) };
    if ((desc.usage & (TEXTURE_RENDER_TARGET | TEXTURE_DEPTH_STENCIL)) || GetFormatInfo(desc.format).depth)
        ClearNewAttachment(*m_textures.Get(handle.id));
    return handle;
}

// Fresh GL storage is undefined. The renderer samples some targets before it first draws into them, as it could on
// Direct3D, where drivers hand out zeroed surfaces: start every attachment at zero (depth at the far plane).
void GLDevice::ClearNewAttachment(const GLTextureObj &t)
{
    const FormatInfo &fi = GetFormatInfo(t.desc.format);
    const uint32_t mips = t.target == GL_TEXTURE_2D_MULTISAMPLE ? 1 : std::max(1u, t.desc.mipLevels);
    GLuint fbo = 0;
    p_glGenFramebuffers(1, &fbo);
    p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    const GLenum attachment = fi.stencil ? GL_DEPTH_STENCIL_ATTACHMENT : fi.depth ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0;
    const GLenum draw = fi.depth ? GL_NONE : GL_COLOR_ATTACHMENT0;
    p_glDrawBuffers(1, &draw);
    p_glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    p_glDepthMask(GL_TRUE);
    p_glStencilMask(0xFF);
    p_glDisable(GL_SCISSOR_TEST);
    for (uint32_t m = 0; m < mips; ++m)
    {
        const uint32_t slices = t.desc.type == TextureType::Cube ? 6
                              : t.desc.type == TextureType::Tex3D ? std::max(1u, t.desc.depth >> m) : 1;
        for (uint32_t slice = 0; slice < slices; ++slice)
        {
            if (t.desc.type == TextureType::Cube)
                p_glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_CUBE_MAP_POSITIVE_X + slice, t.name, (GLint)m);
            else if (t.desc.type == TextureType::Tex3D)
                p_glFramebufferTextureLayer(GL_FRAMEBUFFER, attachment, t.name, (GLint)m, (GLint)slice);
            else
                p_glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, t.target, t.name, (GLint)m);
            if (fi.stencil)
                p_glClearBufferfi(GL_DEPTH_STENCIL, 0, 1.0f, 0);
            else if (fi.depth)
            {
                const GLfloat farthest = 1.0f;
                p_glClearBufferfv(GL_DEPTH, 0, &farthest);
            }
            else
            {
                const GLfloat zero[4] = {};
                p_glClearBufferfv(GL_COLOR, 0, zero);
            }
        }
    }
    p_glDeleteFramebuffers(1, &fbo);
    if (m_inPass)
        p_glBindFramebuffer(GL_FRAMEBUFFER, FramebufferFor(m_pass));
    m_pipelineDirty = true;
}

void GLDevice::DestroyTexture(Texture h)
{
    if (GLTextureObj *t = m_textures.Get(h.id))
    {
        p_glDeleteTextures(1, &t->name);
        // framebuffers that used it are rebuilt on demand
        for (auto it = m_fboCache.begin(); it != m_fboCache.end();)
        {
            if (it->first.find("|" + std::to_string(t->name) + ":") != std::string::npos)
            {
                p_glDeleteFramebuffers(1, &it->second);
                it = m_fboCache.erase(it);
            }
            else
                ++it;
        }
        m_textures.Remove(h.id);
        for (auto &binding : m_psTex)
            if (binding.texture.id == h.id)
                binding = {};
        for (auto &binding : m_vsTex)
            if (binding.texture.id == h.id)
                binding = {};
        m_bindingsDirty = true;
    }
}

void GLDevice::UpdateTexture(Texture h, const TextureRegion &region, const void *data, uint32_t rowPitch)
{
    GLTextureObj *t = m_textures.Get(h.id);
    if (!t)
        return;
    const FormatInfo &fi = GetFormatInfo(t->desc.format);
    const uint32_t mipW = std::max(1u, t->desc.width >> region.mipLevel), mipH = std::max(1u, t->desc.height >> region.mipLevel);
    const uint32_t w = region.width ? region.width : mipW, hgt = region.height ? region.height : mipH;
    const uint32_t d = t->desc.type == TextureType::Tex3D ? (region.width ? region.depth : std::max(1u, t->desc.depth >> region.mipLevel)) : 1;
    p_glBindTexture(t->target, t->name);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    const GLenum target = t->desc.type == TextureType::Cube ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + region.slice : t->target;
    if (fi.compressed)
    {
        // compressed uploads take tightly packed blocks
        std::vector<uint8_t> packed;
        const uint32_t tight = FormatRowPitch(t->desc.format, w);
        const uint32_t rows = (hgt + 3) / 4;
        const uint8_t *src = (const uint8_t *)data;
        if (rowPitch && rowPitch != tight)
        {
            packed.resize((size_t)tight * rows * d);
            for (uint32_t y = 0; y < rows * d; ++y)
                memcpy(&packed[(size_t)y * tight], src + (size_t)y * rowPitch, tight);
            src = packed.data();
        }
        const GLsizei bytes = (GLsizei)(tight * rows);
        if (t->desc.type == TextureType::Tex3D)
            p_glCompressedTexSubImage3D(target, (GLint)region.mipLevel, (GLint)region.x, (GLint)region.y, (GLint)region.z, (GLsizei)w, (GLsizei)hgt,
                                        (GLsizei)d, t->fmt.internal, bytes * (GLsizei)d, src);
        else
            p_glCompressedTexSubImage2D(target, (GLint)region.mipLevel, (GLint)region.x, (GLint)region.y, (GLsizei)w, (GLsizei)hgt, t->fmt.internal, bytes, src);
    }
    else
    {
        if (rowPitch)
            p_glPixelStorei(GL_UNPACK_ROW_LENGTH, (GLint)(rowPitch / fi.blockBytes));
        if (t->desc.type == TextureType::Tex3D)
            p_glTexSubImage3D(target, (GLint)region.mipLevel, (GLint)region.x, (GLint)region.y, (GLint)region.z, (GLsizei)w, (GLsizei)hgt,
                              (GLsizei)d, t->fmt.format, t->fmt.type, data);
        else
            p_glTexSubImage2D(target, (GLint)region.mipLevel, (GLint)region.x, (GLint)region.y, (GLsizei)w, (GLsizei)hgt, t->fmt.format, t->fmt.type, data);
        p_glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    }
    m_bindingsDirty = true;
}

void GLDevice::GenerateMips(Texture h)
{
    if (GLTextureObj *t = m_textures.Get(h.id))
    {
        p_glBindTexture(t->target, t->name);
        p_glGenerateMipmap(t->target);
        m_bindingsDirty = true;
    }
}

Sampler GLDevice::CreateSampler(const SamplerDesc &desc)
{
    for (auto &c : m_samplerCache)
        if (c.first == desc)
            return Sampler{ c.second };
    GLuint s;
    p_glGenSamplers(1, &s);
    const bool lin = desc.minFilter == Filter::Linear;
    GLenum minF = desc.mipFilter == MipFilter::None ? (lin ? GL_LINEAR : GL_NEAREST)
                  : desc.mipFilter == MipFilter::Point ? (lin ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST)
                                                       : (lin ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR);
    p_glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, (GLint)minF);
    p_glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, desc.magFilter == Filter::Linear ? GL_LINEAR : GL_NEAREST);
    p_glSamplerParameteri(s, GL_TEXTURE_WRAP_S, (GLint)MapAddress(desc.addressU));
    p_glSamplerParameteri(s, GL_TEXTURE_WRAP_T, (GLint)MapAddress(desc.addressV));
    p_glSamplerParameteri(s, GL_TEXTURE_WRAP_R, (GLint)MapAddress(desc.addressW));
    p_glSamplerParameterf(s, GL_TEXTURE_LOD_BIAS, desc.mipLodBias);
    p_glSamplerParameteri(s, GL_TEXTURE_COMPARE_MODE, desc.compare ? GL_COMPARE_REF_TO_TEXTURE : GL_NONE);
    p_glSamplerParameteri(s, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    p_glSamplerParameterf(s, GL_TEXTURE_MIN_LOD, desc.minLod);
    p_glSamplerParameterfv(s, GL_TEXTURE_BORDER_COLOR, desc.borderColor);
    if (desc.maxAnisotropy > 1 && m_caps.maxAnisotropy > 1)
        p_glSamplerParameterf(s, GL_TEXTURE_MAX_ANISOTROPY, (float)std::min(desc.maxAnisotropy, m_caps.maxAnisotropy));
    const uint32_t id = m_samplers.Add(s);
    m_samplerCache.push_back({ desc, id });
    return Sampler{ id };
}

void GLDevice::DestroySampler(Sampler) {}

// the translator's source starts with its #version line; the backend's defines go after it
std::string GLDevice::ShaderSource(const char *code) const
{
    std::string src = code;
    const std::string defines = m_clipControl ? "" : "#define RHI_GL_DEPTH_REMAP 1\n";
    const size_t nl = src.find('\n');
    if (src.compare(0, 8, "#version") == 0 && nl != std::string::npos)
        src.insert(nl + 1, defines);
    else
        src = defines + src;
    return src;
}

GLuint GLDevice::CompileShader(ShaderStage stage, const char *code, const char *debugName, bool log)
{
    const std::string src = ShaderSource(code);
    const GLuint name = p_glCreateShader(stage == ShaderStage::Vertex ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
    const char *text = src.c_str();
    p_glShaderSource(name, 1, &text, nullptr);
    p_glCompileShader(name);
    GLint ok = 0;
    p_glGetShaderiv(name, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        if (log)
        {
            char info[4096];
            p_glGetShaderInfoLog(name, sizeof(info), nullptr, info);
            Log(2, "GLSL compile (%s): %s", debugName ? debugName : "?", info);
        }
        p_glDeleteShader(name);
        return 0;
    }
    return name;
}

Shader GLDevice::CreateShader(const ShaderDesc &desc)
{
    if (desc.language != ShaderLanguage::GLSL_GL330 || !desc.code)
    {
        Log(2, "opengl backend takes GLSL_GL330 shaders");
        return Shader{};
    }
    GLShaderObj s;
    s.stage = desc.stage;
    s.name = CompileShader(desc.stage, (const char *)desc.code, desc.debugName, true);
    if (!s.name)
        return Shader{};
    s.id = m_store.RecordShader(desc);
    return Shader{ m_shaders.Add(s) };
}

void GLDevice::DestroyShader(Shader h)
{
    if (GLShaderObj *s = m_shaders.Get(h.id))
    {
        p_glDeleteShader(s->name);
        m_shaders.Remove(h.id);
    }
}

// A linked program with the translator's bindings applied: from this driver's saved binary of the same shader pair
// when there is one, else linked from vs and ps (the binary is saved then). 0 when it does not link.
GLuint GLDevice::LinkProgram(GLuint vs, GLuint ps, const ModuleId &vsId, const ModuleId &psId, const char *debugName, bool log)
{
    ModuleId pair;
    std::string binary;
    const bool keyed = m_programBinary && !vsId.Empty() && !psId.Empty();
    if (keyed)
    {
        const ModuleId ids[2] = { vsId, psId };
        pair = HashContent(ids, sizeof(ids));
    }
    GLuint program = 0;
    GLint ok = 0;
    // binary layout: GLenum format, then the driver's bytes
    if (keyed && m_programBinaries.Find(pair, binary) && binary.size() > sizeof(GLenum))
    {
        GLenum format;
        memcpy(&format, binary.data(), sizeof(format));
        program = p_glCreateProgram();
        p_glProgramBinary(program, format, binary.data() + sizeof(format), (GLsizei)(binary.size() - sizeof(format)));
        p_glGetProgramiv(program, GL_LINK_STATUS, &ok);
        // a rejected binary (unknown format) raises GL_INVALID_ENUM: clear it, or the next call that checks
        // glGetError (ReadBackbuffer) reports this as its own failure
        while (p_glGetError() != GL_NO_ERROR)
        {
        }
        if (!ok) // another driver build, or a damaged entry: link from source
        {
            p_glDeleteProgram(program);
            program = 0;
        }
    }
    if (!program)
    {
        if (!vs || !ps)
            return 0;
        program = p_glCreateProgram();
        if (keyed)
            p_glProgramParameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        p_glAttachShader(program, vs);
        p_glAttachShader(program, ps);
        p_glLinkProgram(program);
        p_glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            if (log)
            {
                char info[4096];
                p_glGetProgramInfoLog(program, sizeof(info), nullptr, info);
                Log(2, "GLSL link (%s): %s", debugName ? debugName : "?", info);
            }
            p_glDeleteProgram(program);
            return 0;
        }
        p_glDetachShader(program, vs);
        p_glDetachShader(program, ps);
        GLint length = 0;
        if (keyed)
            p_glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &length);
        if (length > 0)
        {
            std::string saved(sizeof(GLenum) + (size_t)length, '\0');
            GLenum format = 0;
            GLsizei written = 0;
            p_glGetProgramBinary(program, length, &written, &format, &saved[sizeof(GLenum)]);
            if (written > 0)
            {
                memcpy(&saved[0], &format, sizeof(format));
                saved.resize(sizeof(GLenum) + (size_t)written);
                m_programBinaries.Replace(pair, saved.data(), saved.size()); // over a binary the driver rejected
            }
        }
    }
    // GL 3.3 has no layout(binding): bind the blocks and samplers by the translator's names
    GLuint vsBlock = p_glGetUniformBlockIndex(program, "VS"), psBlock = p_glGetUniformBlockIndex(program, "PS");
    if (vsBlock != GL_INVALID_INDEX)
        p_glUniformBlockBinding(program, vsBlock, RHI_BINDING_VS_CONSTANTS);
    if (psBlock != GL_INVALID_INDEX)
        p_glUniformBlockBinding(program, psBlock, RHI_BINDING_PS_CONSTANTS);
    p_glUseProgram(program);
    char name[16];
    for (int i = 0; i < RHI_MAX_PS_SAMPLERS; ++i)
    {
        snprintf(name, sizeof(name), "s%d", i);
        GLint loc = p_glGetUniformLocation(program, name);
        if (loc >= 0)
            p_glUniform1i(loc, i);
    }
    for (int i = 0; i < RHI_MAX_VS_SAMPLERS; ++i)
    {
        snprintf(name, sizeof(name), "vs_s%d", i);
        GLint loc = p_glGetUniformLocation(program, name);
        if (loc >= 0)
            p_glUniform1i(loc, RHI_MAX_PS_SAMPLERS + i);
    }
    m_pipelineDirty = true; // the bound program changed
    return program;
}

Pipeline GLDevice::CreatePipeline(const PipelineDesc &desc)
{
    GLShaderObj *vs = m_shaders.Get(desc.vertexShader.id), *ps = m_shaders.Get(desc.pixelShader.id);
    if (!vs || !ps)
        return Pipeline{};
    if (!PipelineDescValid(desc, m_caps))
    {
        Log(2, "opengl: invalid pipeline description (%s)", desc.debugName ? desc.debugName : "?");
        return Pipeline{};
    }
    GLPipelineObj p;
    p.desc = desc;
    std::string record;
    if (m_store.IsOpen() && !vs->id.Empty() && !ps->id.Empty())
    {
        record = SerializePipeline(desc, vs->id, ps->id);
        p.program = (GLuint)(uintptr_t)m_store.Take(record);
    }
    if (!p.program)
        p.program = LinkProgram(vs->name, ps->name, vs->id, ps->id, desc.debugName, true);
    if (!p.program)
        return Pipeline{};
    m_store.RecordPipeline(record); // only pipelines that link
    m_pipelineDirty = true;
    return Pipeline{ m_pipelines.Add(p) };
}

// ---- persistent pipeline cache ------------------------------------------------------------------------------------
// GL objects belong to the render thread's context, so the prebuild thread only reads the records and shaders; the
// compiles and links run on the render thread in short slices at the end of each frame (PrebuildPipelines).
void GLDevice::OpenPipelineStore(const DeviceDesc &desc)
{
    if (!desc.shaderCacheDirectory || !*desc.shaderCacheDirectory)
        return;
    const std::filesystem::path directory = std::filesystem::path(desc.shaderCacheDirectory) / "opengl";
    if (!m_store.Open(directory, [](void *program) { p_glDeleteProgram((GLuint)(uintptr_t)program); }, desc.maxPrebuiltPipelines))
    {
        Log(1, "opengl: no pipeline cache, cannot use %s", directory.string().c_str());
        return;
    }
    if (m_programBinary)
    {
        const char *vendor = (const char *)p_glGetString(GL_VENDOR), *renderer = (const char *)p_glGetString(GL_RENDERER),
                   *version = (const char *)p_glGetString(GL_VERSION);
        const std::string identity = std::string("gl-program-1|") + (vendor ? vendor : "") + "|" + (renderer ? renderer : "") +
                                     "|" + (version ? version : "") + "|" + ShaderSource("");
        m_programBinaries.Open(directory / "programs.pack", identity);
    }
    const size_t records = m_store.LoadedRecords().size();
    if (!records)
        return;
    if (!desc.prebuildPipelines || m_caps.softwareRenderer)
    {
        Log(0, "opengl: pipeline prebuild off (%u pipelines recorded)", (unsigned)records);
        return;
    }
    Log(0, "opengl: building %u recorded pipelines over the next frames", (unsigned)records);
    m_store.StartPrebuild([this](PipelineStore &store) { PrebuildPipelines(store); });
}

// Prebuild thread: reads the shaders of every record and queues one render-thread step per pipeline. Shader objects
// compiled by the steps are shared by the pipelines that use them and deleted by the last step.
void GLDevice::PrebuildPipelines(PipelineStore &store)
{
    struct Shared
    {
        std::unordered_map<ModuleId, std::shared_ptr<StoredShader>, ModuleIdHash> sources;
        std::unordered_map<ModuleId, GLuint, ModuleIdHash> compiled;
        uint32_t built = 0, failed = 0, skipped = 0, records = 0;
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    };
    auto shared = std::make_shared<Shared>();
    auto source = [&](const ModuleId &id) -> std::shared_ptr<StoredShader> {
        if (const auto found = shared->sources.find(id); found != shared->sources.end())
            return found->second;
        auto shader = std::make_shared<StoredShader>();
        if (!store.LoadShader(id, *shader) || shader->language != ShaderLanguage::GLSL_GL330)
            shader.reset();
        shared->sources.emplace(id, shader);
        return shader;
    };
    const std::vector<std::string> &records = store.LoadedRecords();
    shared->records = (uint32_t)records.size();
    for (const std::string &record : records)
    {
        if (store.Stopping())
            return;
        PipelineDesc desc;
        ModuleId vsId, psId;
        std::shared_ptr<StoredShader> vs, ps;
        if (!ParsePipeline(record, desc, vsId, psId) || !PipelineDescValid(desc, m_caps) || !(vs = source(vsId)) || !(ps = source(psId)) ||
            vs->stage != ShaderStage::Vertex || ps->stage != ShaderStage::Pixel)
        {
            ++shared->skipped;
            continue;
        }
        store.QueueRenderStep([this, &store, shared, record, vsId, psId, vs, ps]() {
            if (store.Claimed(record))
                return;
            auto compiled = [&](const ModuleId &id, const StoredShader &shader) -> GLuint {
                auto found = shared->compiled.find(id);
                if (found == shared->compiled.end())
                    found = shared->compiled.emplace(id, CompileShader(shader.stage, shader.code.c_str(), nullptr, false)).first;
                return found->second;
            };
            // the saved binary needs no shader objects: compile them only when it is missing or stale
            GLuint program = LinkProgram(0, 0, vsId, psId, nullptr, false);
            if (!program)
                program = LinkProgram(compiled(vsId, *vs), compiled(psId, *ps), vsId, psId, nullptr, false);
            if (!program)
            {
                ++shared->failed;
                return;
            }
            ++shared->built;
            if (!store.Offer(record, (void *)(uintptr_t)program))
                p_glDeleteProgram(program);
        });
    }
    store.QueueRenderStep([&store, shared]() {
        for (auto &compiled : shared->compiled)
            if (compiled.second)
                p_glDeleteShader(compiled.second);
        shared->compiled.clear();
        char summary[256];
        snprintf(summary, sizeof(summary), "opengl: prebuilt %u of %u recorded pipelines in %.2f s (%u without saved shaders, %u failed)",
                 shared->built, shared->records,
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - shared->start).count(), shared->skipped, shared->failed);
        store.SetSummary(summary);
    });
}

void GLDevice::ReportPrebuild()
{
    FlushDeferredLogs();
    std::string summary;
    if (m_store.TakeSummary(summary))
        Log(0, "%s", summary.c_str());
}

void GLDevice::DestroyPipeline(Pipeline h)
{
    if (GLPipelineObj *p = m_pipelines.Get(h.id))
    {
        p_glDeleteProgram(p->program);
        m_pipelines.Remove(h.id);
    }
}

// ---- frames / passes ----------------------------------------------------------------------------------------------
bool GLDevice::BeginFrame()
{
    m_pipelineDirty = m_vertexDirty = m_bindingsDirty = true;
    m_constDirty[0] = m_constDirty[1] = true;
    return true;
}

void GLDevice::EndFrame(bool present)
{
    if (m_inPass)
        EndRenderPass();
    // a slice of the pipeline prebuild per frame: about 2 ms of compiles and links
    if (m_store.RunRenderSteps(0.002))
        m_pipelineDirty = true;
    ReportPrebuild();
#if defined(RHI_WITH_SDL3)
    if (!m_headless && present)
    {
        // the backbuffer holds D3D row order (row 0 = top): flip it onto the window
        int ww = 0, wh = 0;
        if ((SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED) ||
            !SDL_GetWindowSizeInPixels(m_window, &ww, &wh) || ww <= 0 || wh <= 0)
            return;
        p_glBindFramebuffer(GL_READ_FRAMEBUFFER, m_backbufferFBO);
        p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        p_glDisable(GL_SCISSOR_TEST);
        const Rect area = FitAspect((uint32_t)ww, (uint32_t)wh, m_presentAspect);
        if (area.width != ww || area.height != wh)
        {
            const GLfloat black[4] = { 0, 0, 0, 1 };
            p_glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            p_glClearBufferfv(GL_COLOR, 0, black);
        }
        // the area is centred, so its distance from the bottom edge equals the one from the top
        p_glBlitFramebuffer(0, 0, (GLint)m_width, (GLint)m_height, area.x, wh - area.y, area.x + area.width,
                            wh - area.y - area.height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        SDL_GL_SwapWindow(m_window);
        m_pipelineDirty = true;
    }
#endif
    (void)present;
}

void GLDevice::ResizeSwapchain(uint32_t width, uint32_t height, bool vsync)
{
    m_width = std::max(width, 1u); // a minimized window has no area
    m_height = std::max(height, 1u);
    CreateBackbuffer();
#if defined(RHI_WITH_SDL3)
    if (m_sdlContext)
        SDL_GL_SetSwapInterval(vsync ? 1 : 0);
#endif
    (void)vsync;
}

void GLDevice::BindAttachment(GLenum attachment, const RenderTargetView &v)
{
    if (v.backbuffer)
    {
        p_glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_2D, m_backbufferTex, 0);
        return;
    }
    GLTextureObj *t = m_textures.Get(v.texture.id);
    if (!t)
        return;
    if (t->desc.type == TextureType::Cube)
        p_glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_CUBE_MAP_POSITIVE_X + v.slice, t->name, (GLint)v.mipLevel);
    else if (t->desc.type == TextureType::Tex3D)
        p_glFramebufferTextureLayer(GL_FRAMEBUFFER, attachment, t->name, (GLint)v.mipLevel, (GLint)v.slice);
    else
        p_glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, t->target, t->name, (GLint)v.mipLevel);
}

GLuint GLDevice::FramebufferFor(const RenderPassDesc &desc)
{
    std::string key;
    auto add = [&](const RenderTargetView &v) {
        GLTextureObj *t = m_textures.Get(v.texture.id);
        key += "|" + std::to_string(v.backbuffer ? 0 : (t ? t->name : 0)) + ":" + std::to_string(v.mipLevel) + ":" + std::to_string(v.slice) + (v.backbuffer ? "b" : "");
    };
    for (uint32_t i = 0; i < desc.colorCount; ++i)
        add(desc.color[i]);
    key += "#";
    if (desc.hasDepth)
        add(desc.depth);
    auto it = m_fboCache.find(key);
    if (it != m_fboCache.end())
        return it->second;
    GLuint fbo;
    p_glGenFramebuffers(1, &fbo);
    p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    GLenum draws[RHI_MAX_RENDER_TARGETS];
    for (uint32_t i = 0; i < desc.colorCount; ++i)
    {
        BindAttachment(GL_COLOR_ATTACHMENT0 + i, desc.color[i]);
        draws[i] = GL_COLOR_ATTACHMENT0 + i;
    }
    if (desc.hasDepth)
    {
        GLTextureObj *t = m_textures.Get(desc.depth.texture.id);
        const bool stencil = t && GetFormatInfo(t->desc.format).stencil;
        BindAttachment(stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, desc.depth);
    }
    p_glDrawBuffers((GLsizei)desc.colorCount, draws);
    const GLenum status = p_glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE)
        Log(2, "framebuffer incomplete (0x%x)", status);
    m_fboCache[key] = fbo;
    return fbo;
}

void GLDevice::BeginRenderPass(const RenderPassDesc &desc)
{
    if (m_inPass)
        EndRenderPass();
    m_pass = desc;
    m_inPass = true;
    p_glBindFramebuffer(GL_FRAMEBUFFER, FramebufferFor(desc));
    m_passW = m_width;
    m_passH = m_height;
    const RenderTargetView *first = desc.colorCount ? &desc.color[0] : desc.hasDepth ? &desc.depth : nullptr;
    if (first && !first->backbuffer)
        if (GLTextureObj *t = m_textures.Get(first->texture.id))
        {
            m_passW = std::max(1u, t->desc.width >> first->mipLevel);
            m_passH = std::max(1u, t->desc.height >> first->mipLevel);
        }
    if (desc.clearFlags)
        ClearAttachments(desc.clearFlags, desc.clearColor, desc.clearDepth, desc.clearStencil, nullptr);
    m_pipelineDirty = true;
}

void GLDevice::EndRenderPass()
{
    m_inPass = false;
}

void GLDevice::ClearAttachments(uint32_t clearFlags, const float color[4], float depth, uint8_t stencil, const Rect *rect)
{
    // clears ignore no state but the masks and the scissor: open them up, restore through the pipeline
    p_glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    p_glDepthMask(GL_TRUE);
    p_glStencilMask(0xFF);
    if (rect)
    {
        p_glEnable(GL_SCISSOR_TEST);
        p_glScissor(rect->x, rect->y, rect->width, rect->height);
    }
    else
    {
        p_glDisable(GL_SCISSOR_TEST);
    }
    if (clearFlags & CLEAR_COLOR)
        for (uint32_t i = 0; i < m_pass.colorCount; ++i)
            p_glClearBufferfv(GL_COLOR, (GLint)i, color);
    if ((clearFlags & (CLEAR_DEPTH | CLEAR_STENCIL)) == (CLEAR_DEPTH | CLEAR_STENCIL))
        p_glClearBufferfi(GL_DEPTH_STENCIL, 0, depth, stencil);
    else if (clearFlags & CLEAR_DEPTH)
        p_glClearBufferfv(GL_DEPTH, 0, &depth);
    else if (clearFlags & CLEAR_STENCIL)
    {
        const GLint s = stencil;
        p_glClearBufferiv(GL_STENCIL, 0, &s);
    }
    m_pipelineDirty = true;
}

// ---- state --------------------------------------------------------------------------------------------------------
void GLDevice::SetPipeline(Pipeline p)
{
    if (p.id != m_pipeline.id)
    {
        m_pipeline = p;
        m_pipelineDirty = true;
        m_vertexDirty = true;
    }
}

void GLDevice::SetViewport(const Viewport &v)
{
    // rows are in D3D order (row 0 = top) in every framebuffer: the viewport passes straight through
    p_glViewport((GLint)v.x, (GLint)v.y, (GLsizei)v.width, (GLsizei)v.height);
    p_glDepthRange(v.minDepth, v.maxDepth);
}

void GLDevice::SetScissor(const Rect &r)
{
    p_glScissor(r.x, r.y, r.width, r.height);
}

void GLDevice::SetStencilReference(uint8_t ref)
{
    m_stencilRef = ref;
    m_pipelineDirty = true;
}

void GLDevice::SetBlendConstant(const float rgba[4])
{
    p_glBlendColor(rgba[0], rgba[1], rgba[2], rgba[3]);
}

void GLDevice::SetVertexBuffer(uint32_t stream, Buffer b, uint64_t offset, uint32_t stride)
{
    if (stream < RHI_MAX_VERTEX_STREAMS)
    {
        m_streams[stream] = { b, offset, stride };
        m_vertexDirty = true;
    }
}

void GLDevice::SetIndexBuffer(Buffer b, uint64_t offset, bool index32)
{
    m_indexBuffer = b;
    m_indexOffset = offset;
    m_index32 = index32;
}

void GLDevice::SetConstants(ShaderStage stage, const void *data, uint32_t size)
{
    const int s = stage == ShaderStage::Vertex ? 0 : 1;
    memcpy(m_constData[s].data(), data, std::min<size_t>(size, m_constData[s].size()));
    m_constDirty[s] = true;
}

void GLDevice::SetTexture(ShaderStage stage, uint32_t slot, Texture t, Sampler s)
{
    TexBinding *b = stage == ShaderStage::Pixel ? (slot < RHI_MAX_PS_SAMPLERS ? &m_psTex[slot] : nullptr)
                                                : (slot < RHI_MAX_VS_SAMPLERS ? &m_vsTex[slot] : nullptr);
    if (b)
    {
        b->texture = t;
        b->sampler = s;
        m_bindingsDirty = true;
    }
}

void GLDevice::ApplyPipeline()
{
    GLPipelineObj *p = m_pipelines.Get(m_pipeline.id);
    if (!p)
        return;
    const PipelineDesc &d = p->desc;
    p_glUseProgram(p->program);
    for (uint32_t i = 0; i < RHI_MAX_RENDER_TARGETS; ++i)
    {
        const BlendState &b = d.blend[i];
        if (b.enable)
        {
            p_glEnablei(GL_BLEND, i);
            p_glBlendFuncSeparatei(i, MapBlend(b.srcColor), MapBlend(b.dstColor), MapBlend(b.srcAlpha), MapBlend(b.dstAlpha));
            p_glBlendEquationSeparatei(i, MapBlendOp(b.colorOp), MapBlendOp(b.alphaOp));
        }
        else
        {
            p_glDisablei(GL_BLEND, i);
        }
        p_glColorMaski(i, (b.writeMask & 1) != 0, (b.writeMask & 2) != 0, (b.writeMask & 4) != 0, (b.writeMask & 8) != 0);
    }
    if (d.depthStencil.depthTest || d.depthStencil.depthWrite)
    {
        p_glEnable(GL_DEPTH_TEST);
        p_glDepthFunc(d.depthStencil.depthTest ? MapCompare(d.depthStencil.depthFunc) : GL_ALWAYS);
    }
    else
    {
        p_glDisable(GL_DEPTH_TEST);
    }
    p_glDepthMask(d.depthStencil.depthWrite ? GL_TRUE : GL_FALSE);
    if (d.depthStencil.stencilTest)
    {
        p_glEnable(GL_STENCIL_TEST);
        // GL_FRONT is GL's CCW face, which is D3D's clockwise front after the y flip
        p_glStencilFuncSeparate(GL_FRONT, MapCompare(d.depthStencil.front.func), m_stencilRef, d.depthStencil.stencilReadMask);
        p_glStencilOpSeparate(GL_FRONT, MapStencilOp(d.depthStencil.front.fail), MapStencilOp(d.depthStencil.front.depthFail), MapStencilOp(d.depthStencil.front.pass));
        p_glStencilFuncSeparate(GL_BACK, MapCompare(d.depthStencil.back.func), m_stencilRef, d.depthStencil.stencilReadMask);
        p_glStencilOpSeparate(GL_BACK, MapStencilOp(d.depthStencil.back.fail), MapStencilOp(d.depthStencil.back.depthFail), MapStencilOp(d.depthStencil.back.pass));
        p_glStencilMask(d.depthStencil.stencilWriteMask);
    }
    else
    {
        p_glDisable(GL_STENCIL_TEST);
    }
    if (d.raster.cull == CullMode::None)
        p_glDisable(GL_CULL_FACE);
    else
    {
        p_glEnable(GL_CULL_FACE);
        p_glCullFace(d.raster.cull == CullMode::Front ? GL_FRONT : GL_BACK);
    }
    p_glPolygonMode(GL_FRONT_AND_BACK, d.raster.fill == FillMode::Wireframe ? GL_LINE : GL_FILL);
    if (d.raster.scissor)
        p_glEnable(GL_SCISSOR_TEST);
    else
        p_glDisable(GL_SCISSOR_TEST);
    if (d.raster.depthBias != 0.0f || d.raster.slopeScaledBias != 0.0f)
    {
        p_glEnable(GL_POLYGON_OFFSET_FILL);
        const float steps = d.depthFormat == Format::D16_UNORM ? 65535.0f : 16777215.0f;
        p_glPolygonOffset(d.raster.slopeScaledBias, d.raster.depthBias * steps);
    }
    else
    {
        p_glDisable(GL_POLYGON_OFFSET_FILL);
    }
    m_pipelineDirty = false;
}

void GLDevice::ApplyVertexInput(int32_t baseVertex)
{
    GLPipelineObj *p = m_pipelines.Get(m_pipeline.id);
    if (!p)
        return;
    const VertexLayout &l = p->desc.vertexLayout;
    for (GLuint i = 0; i < RHI_MAX_VERTEX_ATTRIBUTES; ++i)
        p_glDisableVertexAttribArray(i);
    for (uint32_t i = 0; i < l.attributeCount; ++i)
    {
        const VertexAttribute &a = l.attributes[i];
        GLBufferObj *b = m_buffers.Get(m_streams[a.stream].buffer.id);
        if (!b || !b->name)
            continue;
        const uint32_t stride = m_streams[a.stream].stride ? m_streams[a.stream].stride : l.strides[a.stream];
        const GLVertexFormat vf = MapVertexFormat(a.format);
        p_glBindBuffer(GL_ARRAY_BUFFER, b->name);
        p_glEnableVertexAttribArray(a.location);
        const uintptr_t off = (uintptr_t)(m_streams[a.stream].offset + a.offset);
        if (vf.integer)
            p_glVertexAttribIPointer(a.location, vf.size, vf.type, (GLsizei)stride, (const void *)off);
        else
            p_glVertexAttribPointer(a.location, vf.size, vf.type, vf.normalized, (GLsizei)stride, (const void *)off);
        p_glVertexAttribDivisor(a.location, l.instanced[a.stream] ? 1 : 0);
    }
    m_vertexDirty = false;
    m_lastBaseVertex = baseVertex;
}

void GLDevice::ApplyBindings()
{
    for (int s = 0; s < 2; ++s)
    {
        if (!m_constDirty[s])
            continue;
        p_glBindBuffer(GL_UNIFORM_BUFFER, m_constUBO[s]);
        p_glBufferData(GL_UNIFORM_BUFFER, (GLsizeiptr)m_constData[s].size(), m_constData[s].data(), GL_STREAM_DRAW);
        p_glBindBufferRange(GL_UNIFORM_BUFFER, s == 0 ? RHI_BINDING_VS_CONSTANTS : RHI_BINDING_PS_CONSTANTS, m_constUBO[s], 0,
                            (GLsizeiptr)m_constData[s].size());
        m_constDirty[s] = false;
    }
    if (!m_bindingsDirty)
        return;
    for (uint32_t i = 0; i < RHI_MAX_PS_SAMPLERS + RHI_MAX_VS_SAMPLERS; ++i)
    {
        const TexBinding &b = i < RHI_MAX_PS_SAMPLERS ? m_psTex[i] : m_vsTex[i - RHI_MAX_PS_SAMPLERS];
        GLTextureObj *t = m_textures.Get(b.texture.id);
        GLuint *s = m_samplers.Get(b.sampler.id);
        p_glActiveTexture(GL_TEXTURE0 + i);
        if (t)
            p_glBindTexture(t->target, t->name);
        p_glBindSampler(i, s ? *s : 0);
    }
    m_bindingsDirty = false;
}

void GLDevice::Draw(uint32_t vertexCount, uint32_t firstVertex, uint32_t instanceCount)
{
    if (!m_inPass || !vertexCount)
        return;
    if (m_pipelineDirty)
        ApplyPipeline();
    if (m_vertexDirty)
        ApplyVertexInput(0);
    ApplyBindings();
    GLPipelineObj *p = m_pipelines.Get(m_pipeline.id);
    static const GLenum topo[] = { GL_POINTS, GL_LINES, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN };
    p_glDrawArraysInstanced(topo[p ? (int)p->desc.topology : 3], (GLint)firstVertex, (GLsizei)vertexCount, (GLsizei)instanceCount);
}

void GLDevice::DrawIndexed(uint32_t indexCount, uint32_t firstIndex, int32_t baseVertex, uint32_t instanceCount)
{
    if (!m_inPass || !indexCount)
        return;
    GLBufferObj *ib = m_buffers.Get(m_indexBuffer.id);
    if (!ib || !ib->name)
        return;
    if (m_pipelineDirty)
        ApplyPipeline();
    if (m_vertexDirty)
        ApplyVertexInput(0);
    ApplyBindings();
    p_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib->name);
    GLPipelineObj *p = m_pipelines.Get(m_pipeline.id);
    static const GLenum topo[] = { GL_POINTS, GL_LINES, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN };
    const uintptr_t off = (uintptr_t)(m_indexOffset + (uint64_t)firstIndex * (m_index32 ? 4 : 2));
    p_glDrawElementsInstancedBaseVertex(topo[p ? (int)p->desc.topology : 3], (GLsizei)indexCount, m_index32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
                                        (const void *)off, (GLsizei)instanceCount, baseVertex);
}

// ---- copies -------------------------------------------------------------------------------------------------------
void GLDevice::CopyTexture(Texture srcH, const TextureRegion &sr, Texture dstH, const TextureRegion &dr, bool linearFilter)
{
    GLTextureObj *src = m_textures.Get(srcH.id), *dst = m_textures.Get(dstH.id);
    if (!src || !dst)
        return;
    const bool depth = GetFormatInfo(src->desc.format).depth;
    const GLenum att = depth ? (GetFormatInfo(src->desc.format).stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT) : GL_COLOR_ATTACHMENT0;
    p_glBindFramebuffer(GL_FRAMEBUFFER, m_scratchFBO[0]);
    RenderTargetView sv;
    sv.texture = srcH;
    sv.mipLevel = sr.mipLevel;
    sv.slice = sr.slice;
    BindAttachment(att, sv);
    p_glBindFramebuffer(GL_FRAMEBUFFER, m_scratchFBO[1]);
    RenderTargetView dv;
    dv.texture = dstH;
    dv.mipLevel = dr.mipLevel;
    dv.slice = dr.slice;
    BindAttachment(att, dv);
    const GLint sw = (GLint)(sr.width ? sr.width : std::max(1u, src->desc.width >> sr.mipLevel));
    const GLint sh = (GLint)(sr.height ? sr.height : std::max(1u, src->desc.height >> sr.mipLevel));
    const GLint dw = (GLint)(dr.width ? dr.width : std::max(1u, dst->desc.width >> dr.mipLevel));
    const GLint dh = (GLint)(dr.height ? dr.height : std::max(1u, dst->desc.height >> dr.mipLevel));
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, m_scratchFBO[0]);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_scratchFBO[1]);
    p_glDisable(GL_SCISSOR_TEST);
    p_glBlitFramebuffer((GLint)sr.x, (GLint)sr.y, (GLint)sr.x + sw, (GLint)sr.y + sh, (GLint)dr.x, (GLint)dr.y, (GLint)dr.x + dw, (GLint)dr.y + dh,
                        depth ? GL_DEPTH_BUFFER_BIT : GL_COLOR_BUFFER_BIT, linearFilter && !depth && (sw != dw || sh != dh) ? GL_LINEAR : GL_NEAREST);
    if (m_inPass)
        p_glBindFramebuffer(GL_FRAMEBUFFER, FramebufferFor(m_pass));
    m_pipelineDirty = true;
}

void GLDevice::CopyBackbufferToTexture(Texture dstH, const TextureRegion &dr, bool linearFilter)
{
    GLTextureObj *dst = m_textures.Get(dstH.id);
    if (!dst)
        return;
    p_glBindFramebuffer(GL_FRAMEBUFFER, m_scratchFBO[1]);
    RenderTargetView dv;
    dv.texture = dstH;
    dv.mipLevel = dr.mipLevel;
    dv.slice = dr.slice;
    BindAttachment(GL_COLOR_ATTACHMENT0, dv);
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, m_backbufferFBO);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_scratchFBO[1]);
    p_glDisable(GL_SCISSOR_TEST);
    const GLint dw = (GLint)(dr.width ? dr.width : dst->desc.width), dh = (GLint)(dr.height ? dr.height : dst->desc.height);
    p_glBlitFramebuffer(0, 0, (GLint)m_width, (GLint)m_height, (GLint)dr.x, (GLint)dr.y, (GLint)dr.x + dw, (GLint)dr.y + dh,
                        GL_COLOR_BUFFER_BIT, linearFilter ? GL_LINEAR : GL_NEAREST);
    if (m_inPass)
        p_glBindFramebuffer(GL_FRAMEBUFFER, FramebufferFor(m_pass));
    m_pipelineDirty = true;
}

bool GLDevice::ReadTexture(Texture h, const TextureRegion &region, void *out, uint32_t outRowPitch)
{
    GLTextureObj *t = m_textures.Get(h.id);
    if (!t || t->fmt.compressed)
        return false;
    const FormatInfo &fi = GetFormatInfo(t->desc.format);
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, m_scratchFBO[0]);
    p_glBindFramebuffer(GL_FRAMEBUFFER, m_scratchFBO[0]);
    RenderTargetView v;
    v.texture = h;
    v.mipLevel = region.mipLevel;
    v.slice = region.slice;
    BindAttachment(fi.depth ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0, v);
    const GLsizei w = (GLsizei)(region.width ? region.width : std::max(1u, t->desc.width >> region.mipLevel));
    const GLsizei hh = (GLsizei)(region.height ? region.height : std::max(1u, t->desc.height >> region.mipLevel));
    p_glPixelStorei(GL_PACK_ALIGNMENT, 1);
    if (outRowPitch)
        p_glPixelStorei(GL_PACK_ROW_LENGTH, (GLint)(outRowPitch / fi.blockBytes));
    p_glReadPixels((GLint)region.x, (GLint)region.y, w, hh, t->fmt.format, t->fmt.type, out);
    p_glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    if (m_inPass)
        p_glBindFramebuffer(GL_FRAMEBUFFER, FramebufferFor(m_pass));
    return true;
}

bool GLDevice::ReadBackbuffer(void *outRGBA8, uint32_t outRowPitch)
{
    const uint32_t tight = m_width * 4;
    if (!outRGBA8 || (outRowPitch && outRowPitch < tight))
        return false;
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, m_backbufferFBO);
    p_glReadBuffer(GL_COLOR_ATTACHMENT0);
    p_glPixelStorei(GL_PACK_ALIGNMENT, 1);
    // backbuffer rows are D3D order already: row 0 read first is the image's top row
    if (outRowPitch % 4)
    {
        p_glPixelStorei(GL_PACK_ROW_LENGTH, 0);
        auto *bytes = static_cast<uint8_t *>(outRGBA8);
        for (uint32_t y = 0; y < m_height; ++y)
            p_glReadPixels(0, (GLint)y, (GLsizei)m_width, 1, GL_RGBA, GL_UNSIGNED_BYTE, bytes + size_t(y) * outRowPitch);
    }
    else
    {
        p_glPixelStorei(GL_PACK_ROW_LENGTH, (GLint)(outRowPitch / 4));
        p_glReadPixels(0, 0, (GLsizei)m_width, (GLsizei)m_height, GL_RGBA, GL_UNSIGNED_BYTE, outRGBA8);
    }
    p_glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    if (m_inPass)
        p_glBindFramebuffer(GL_FRAMEBUFFER, FramebufferFor(m_pass));
    return p_glGetError() == GL_NO_ERROR;
}

// ---- queries ------------------------------------------------------------------------------------------------------
Query GLDevice::CreateQuery(bool occlusion)
{
    GLQueryObj q;
    q.occlusion = occlusion;
    p_glGenQueries(1, &q.name);
    return Query{ m_queries.Add(q) };
}

void GLDevice::DestroyQuery(Query h)
{
    if (GLQueryObj *q = m_queries.Get(h.id))
    {
        p_glDeleteQueries(1, &q->name);
        m_queries.Remove(h.id);
    }
}

void GLDevice::BeginQuery(Query h)
{
    if (GLQueryObj *q = m_queries.Get(h.id))
        if (q->occlusion)
            p_glBeginQuery(GL_SAMPLES_PASSED, q->name);
}

void GLDevice::EndQuery(Query h)
{
    if (GLQueryObj *q = m_queries.Get(h.id))
    {
        if (q->occlusion)
            p_glEndQuery(GL_SAMPLES_PASSED);
        else
            p_glQueryCounter(q->name, GL_TIMESTAMP);
    }
}

bool GLDevice::GetQueryResult(Query h, uint64_t *result, bool wait)
{
    GLQueryObj *q = m_queries.Get(h.id);
    if (!q)
        return false;
    if (!wait)
    {
        GLint avail = 0;
        p_glGetQueryObjectiv(q->name, GL_QUERY_RESULT_AVAILABLE, &avail);
        if (!avail)
            return false;
    }
    GLuint64 v = 0;
    p_glGetQueryObjectui64v(q->name, GL_QUERY_RESULT, &v);
    *result = v;
    return true;
}

Device *CreateGLDevice(const DeviceDesc &desc)
{
    GLDevice *d = new GLDevice();
    if (!d->Init(desc))
    {
        delete d;
        return nullptr;
    }
    return d;
}

} // namespace rhi
