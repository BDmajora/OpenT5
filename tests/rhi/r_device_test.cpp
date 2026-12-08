#include <gfx_d3d/r_device.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>

#if defined(RHI_WITH_SDLGPU)
#include <SDL3/SDL.h>
#endif

using namespace rhi;

static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

// vs_3_0: dcl_position v0; dcl_position o0; mov o0, v0
constexpr uint32_t vertex[] = {
    0xFFFE0300, 0x0200001F, 0x80000000, 0x900F0000, 0x0200001F, 0x80000000, 0xE00F0000,
    0x02000001, 0xE00F0000, 0x90E40000, 0x0000FFFF,
};

// ps_3_0: mov oC0, c0
constexpr uint32_t pixel[] = {0xFFFF0300, 0x02000001, 0x800F0800, 0xA0E40000, 0x0000FFFF};

// ps_3_0: dcl_2d s3; texld oC0, c0, s3
constexpr uint32_t sampledPixel[] = {
    0xFFFF0300, 0x0200001F, 0x90000000, 0xA00F0803, 0x03000042, 0x800F0800, 0xA0E40000, 0xA0E40803, 0x0000FFFF,
};

// vs_3_0: pass position and color, ps_3_0: multiply the interpolated color by c0.
constexpr uint32_t colorVertex[] = {
    0xFFFE0300, 0x0200001F, 0x80000000, 0x900F0000, 0x0200001F, 0x8000000A, 0x900F0001,
    0x0200001F, 0x80000000, 0xE00F0000, 0x0200001F, 0x8000000A, 0xE00F0001,
    0x02000001, 0xE00F0000, 0x90E40000, 0x02000001, 0xE00F0001, 0x90E40001, 0x0000FFFF,
};
constexpr uint32_t colorPixel[] = {
    0xFFFF0300, 0x0200001F, 0x8000000A, 0x900F0000,
    0x03000005, 0x800F0800, 0x90E40000, 0xA0E40000, 0x0000FFFF,
};

static void CheckPixel(GfxSurfaceObj *readback, uint32_t x, uint32_t y, uint32_t expected)
{
    uint32_t pitch = 0, actual = 0;
    const auto *data = static_cast<const uint8_t *>(Gfx_LockSurface(readback, &pitch));
    Check(data && pitch == readback->width * 4, "lock packed readback data");
    std::memcpy(&actual, data + y * pitch + x * 4, sizeof(actual));
    Gfx_UnlockSurface(readback);
    if ((actual & 0xFFFFFFu) != expected)
        std::fprintf(stderr, "Readback at (%u,%u): %08x, expected %06x\n", x, y, actual, expected);
    Check((actual & 0xFFFFFFu) == expected, "compare rendered pixel");
}

// Compares all four channels (A8R8G8B8 word) instead of only the colour.
static void CheckPixelArgb(GfxSurfaceObj *readback, uint32_t x, uint32_t y, uint32_t expected, const char *what,
                           uint32_t mask = 0xFFFFFFFFu)
{
    uint32_t pitch = 0, actual = 0;
    const auto *data = static_cast<const uint8_t *>(Gfx_LockSurface(readback, &pitch));
    Check(data && pitch == readback->width * 4, "lock packed readback data");
    std::memcpy(&actual, data + y * pitch + x * 4, sizeof(actual));
    Gfx_UnlockSurface(readback);
    if ((actual & mask) != (expected & mask))
        std::fprintf(stderr, "%s: readback at (%u,%u): %08x, expected %08x (mask %08x)\n", what, x, y, actual, expected, mask);
    Check((actual & mask) == (expected & mask), "compare rendered pixel (all channels)");
}

// Every vertex format the D3D9 front end maps for colours, with distinct bytes in all four channels (alpha included),
// drawn on every backend through the same translated shaders. Expected pixel = A8R8G8B8 word of the source colour.
namespace packed_color
{
using Encoder = uint32_t (*)(uint8_t *out, uint8_t r, uint8_t g, uint8_t b, uint8_t a); // returns bytes written

static uint32_t Bgra8(uint8_t *o, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { o[0] = b; o[1] = g; o[2] = r; o[3] = a; return 4; }
static uint32_t Rgba8(uint8_t *o, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { o[0] = r; o[1] = g; o[2] = b; o[3] = a; return 4; }
static uint32_t Snorm16(uint8_t *o, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    const int16_t v[4]{(int16_t)std::lround(r * 32767.0 / 255), (int16_t)std::lround(g * 32767.0 / 255),
                       (int16_t)std::lround(b * 32767.0 / 255), (int16_t)std::lround(a * 32767.0 / 255)};
    std::memcpy(o, v, sizeof(v));
    return sizeof(v);
}
static uint32_t Unorm16(uint8_t *o, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    const uint16_t v[4]{(uint16_t)(r * 257), (uint16_t)(g * 257), (uint16_t)(b * 257), (uint16_t)(a * 257)};
    std::memcpy(o, v, sizeof(v));
    return sizeof(v);
}
static uint32_t Sint16(uint8_t *o, uint8_t r, uint8_t g, uint8_t b, uint8_t a) // D3D9 SHORT4: integers read as floats
{
    const int16_t v[4]{r, g, b, a};
    std::memcpy(o, v, sizeof(v));
    return sizeof(v);
}
static uint32_t Udec3(uint8_t *o, uint8_t r, uint8_t g, uint8_t b, uint8_t) // 10-bit unsigned integers read as floats
{
    const uint32_t v = uint32_t(r) | uint32_t(g) << 10 | uint32_t(b) << 20;
    std::memcpy(o, &v, sizeof(v));
    return sizeof(v);
}
static uint32_t Float32(uint8_t *o, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    const float v[4]{r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f};
    std::memcpy(o, v, sizeof(v));
    return sizeof(v);
}

struct Case { const char *name; VertexFormat format; float scale; Encoder encode; bool hasAlpha; };
constexpr Case cases[] = {
    {"UByte4N_BGRA (D3DCOLOR)", VertexFormat::UByte4N_BGRA, 1, Bgra8, true},
    {"UByte4N", VertexFormat::UByte4N, 1, Rgba8, true},
    {"UByte4 (0..255, scaled in the shader)", VertexFormat::UByte4, 1.0f / 255, Rgba8, true},
    {"Short4 (integers read as floats)", VertexFormat::Short4, 1.0f / 255, Sint16, true},
    {"Short4N", VertexFormat::Short4N, 1, Snorm16, true},
    {"UShort4N", VertexFormat::UShort4N, 1, Unorm16, true},
    {"UDec3 (10-bit integers read as floats, no alpha)", VertexFormat::UDec3, 1.0f / 255, Udec3, false},
    {"Float4", VertexFormat::Float4, 1, Float32, true},
};
struct Argb { uint8_t a, r, g, b; };
constexpr Argb colors[] = {{0x7B, 0x2E, 0xC4, 0x91}, {0xE1, 0x05, 0x9A, 0xF3}, {0x01, 0xFE, 0x80, 0x40}};
} // namespace packed_color

static void CheckPackedColorMatrix(GfxSurfaceObj *screen)
{
    auto *target = Gfx_CreateRenderTarget(64, 64, GFX_FORMAT_A8R8G8B8, 1);
    Check(target != nullptr, "allocate an alpha render target for the packed color matrix");
    auto *vs = Gfx_CreateShader(ShaderStage::Vertex, colorVertex, sizeof(colorVertex));
    auto *ps = Gfx_CreateShader(ShaderStage::Pixel, colorPixel, sizeof(colorPixel));
    Check(vs && ps, "create the packed color shader pair");
    Gfx_SetRenderTarget(0, target);
    Gfx_SetVertexShader(vs);
    Gfx_SetPixelShader(ps);
    Gfx_SetAlphaTest(false, CompareFunc::Always, 0);
    Gfx_SetBlend(false, BlendFactor::One, BlendFactor::Zero, BlendOp::Add, BlendFactor::One, BlendFactor::Zero, BlendOp::Add);
    Gfx_SetColorWriteMask(0xF);
    Gfx_SetDepth(false, false, CompareFunc::Always);
    Gfx_SetStencil(false, false, {}, {}, 0xFF, 0xFF);
    Gfx_SetCull(CullMode::None);
    for (const auto &test : packed_color::cases)
    {
        const GfxVertexElement elements[] = {
            {0, 0, VertexFormat::Float4, GFX_DECLUSAGE_POSITION, 0},
            {0, 16, test.format, GFX_DECLUSAGE_COLOR, 0},
        };
        auto *layout = Gfx_CreateVertexLayout(elements, 2);
        Check(layout != nullptr, "create a packed color vertex layout");
        Gfx_SetVertexLayout(layout);
        const float scale[]{test.scale, test.scale, test.scale, test.scale};
        Gfx_SetPixelConstants(0, scale, 1);
        for (const auto &color : packed_color::colors)
        {
            uint8_t vertices[3 * (16 + 16)]{};
            uint8_t scratch[16];
            const uint32_t colorBytes = test.encode(scratch, color.r, color.g, color.b, color.a);
            const uint32_t stride = 16 + colorBytes;
            const float positions[3][4]{{-1, 1, 0.5f, 1}, {1, 1, 0.5f, 1}, {-1, -1, 0.5f, 1}};
            for (uint32_t i = 0; i < 3; ++i)
            {
                std::memcpy(vertices + i * stride, positions[i], sizeof(positions[i]));
                std::memcpy(vertices + i * stride + 16, scratch, colorBytes);
            }
            Gfx_Clear(CLEAR_COLOR, 0xFF000000, 1, 0);
            Gfx_DrawUser(PrimitiveTopology::TriangleList, 1, vertices, stride);
            Check(Gfx_ReadSurface(target, screen), "read back the packed color matrix");
            CheckPixelArgb(screen, 8, 8, uint32_t(color.a) << 24 | uint32_t(color.r) << 16 | uint32_t(color.g) << 8 | color.b,
                           test.name, test.hasAlpha ? 0xFFFFFFFFu : 0x00FFFFFFu);
        }
        Gfx_Release(layout);
    }
    Gfx_SetRenderTarget(0, Gfx_Backbuffer());
    Gfx_Release(vs);
    Gfx_Release(ps);
    Gfx_Release(target);
}

static void CheckAttachmentClearsAndTextureSampling(GfxSurfaceObj *screen)
{
    auto *depth = Gfx_CreateDepthStencil(64, 64, GFX_FORMAT_D24S8, 1);
    Check(depth != nullptr, "allocate a depth/stencil attachment");
    Gfx_SetDepthStencil(depth);
    Gfx_SetAlphaTest(false, CompareFunc::Always, 0);
    const float red[]{1, 0, 0, 1};
    const float fan[][4]{{-1, 1, 0.5f, 1}, {1, 1, 0.5f, 1}, {1, -1, 0.5f, 1}, {-1, -1, 0.5f, 1}};
    Gfx_SetPixelConstants(0, red, 1);
    Gfx_Clear(CLEAR_COLOR | CLEAR_DEPTH | CLEAR_STENCIL, 0xFF0000FF, 0.2f, 0);
    const Rect region{32, 0, 32, 32};
    Gfx_Clear(CLEAR_DEPTH | CLEAR_STENCIL, 0, 0.8f, 7, &region, 1);
    Gfx_SetDepth(true, false, CompareFunc::Less);
    StencilFaceState stencil;
    stencil.func = CompareFunc::Equal;
    Gfx_SetStencil(true, false, stencil, stencil, 0xFF, 0xFF);
    Gfx_SetStencilRef(7);
    Gfx_SetCull(CullMode::Back);
    Gfx_DrawUser(PrimitiveTopology::TriangleFan, 2, fan, sizeof(fan[0]));
    Check(Gfx_ReadSurface(Gfx_Backbuffer(), screen), "read back a triangle fan after a rectangular depth/stencil clear");
    CheckPixel(screen, 48, 16, 0xFF0000);
    CheckPixel(screen, 16, 16, 0x0000FF);
    CheckPixel(screen, 48, 48, 0x0000FF);
    Gfx_Release(depth);

    auto *ps = Gfx_CreateShader(ShaderStage::Pixel, sampledPixel, sizeof(sampledPixel));
    auto *texture = Gfx_CreateTexture(TextureType::Tex2D, 1, 1, 1, 1, GFX_FORMAT_A8L8, 0);
    Check(ps && texture, "create a translated sampler and an A8L8 texture");
    uint32_t pitch{};
    auto *texel = static_cast<uint16_t *>(Gfx_LockTexture(texture, 0, 0, &pitch));
    Check(texel && pitch == 2, "lock the A8L8 texture");
    *texel = 0xA55Au;
    Gfx_UnlockTexture(texture, 0, 0);
    Gfx_SetPixelShader(ps);
    Gfx_SetDepth(false, false, CompareFunc::Always);
    Gfx_SetStencil(false, false, {}, {}, 0xFF, 0xFF);
    Gfx_SetAlphaTest(true, CompareFunc::Greater, 0x80);
    const float uv[]{0.5f, 0.5f, 0, 0};
    Gfx_SetPixelConstants(0, uv, 1);
    Gfx_SetTexture(3, texture);
    const uint16_t indices[]{0, 1, 2, 3};
    Gfx_DrawIndexedUser(PrimitiveTopology::TriangleFan, 4, 2, indices, fan, sizeof(fan[0]));
    Check(Gfx_ReadSurface(Gfx_Backbuffer(), screen), "read back the indexed triangle fan and sampled texel");
    CheckPixel(screen, 48, 16, 0x5A5A5A);
    CheckPixel(screen, 16, 16, 0x5A5A5A);
    CheckPixel(screen, 48, 48, 0x5A5A5A);
    Gfx_Release(texture);
    Gfx_Release(ps);
}

static void CheckFormatsAndSamplers(GfxSurfaceObj *screen)
{
    auto *target = Gfx_CreateRenderTarget(64, 64, GFX_FORMAT_A8R8G8B8, 1);
    auto *shader = Gfx_CreateShader(ShaderStage::Pixel, sampledPixel, sizeof(sampledPixel));
    Check(target && shader, "create a target and texture sampling shader");
    Gfx_SetRenderTarget(0, target);
    Gfx_SetPixelShader(shader);
    Gfx_SetAlphaTest(false, CompareFunc::Always, 0);
    Gfx_SetCull(CullMode::None);
    constexpr float quad[][4]{{-1, 1, 0.5f, 1}, {1, 1, 0.5f, 1}, {-1, -1, 0.5f, 1}, {1, -1, 0.5f, 1}};
    auto sample = [&](GfxTextureObj *texture, const SamplerDesc &sampler, float u, uint32_t expected, const char *label)
    {
        const float uv[]{u, 0.5f, 0, 0};
        Gfx_SetPixelConstants(0, uv, 1);
        Gfx_SetTexture(3, texture);
        Gfx_SetSampler(3, sampler);
        Gfx_Clear(CLEAR_COLOR, 0xFFFF00FF, 1, 0);
        Gfx_DrawUser(PrimitiveTopology::TriangleStrip, 2, quad, sizeof(quad[0]));
        Check(Gfx_ReadSurface(target, screen), "read back the sampled texture");
        CheckPixelArgb(screen, 17, 31, expected, label);
    };

    SamplerDesc sampler;
    sampler.minFilter = sampler.magFilter = Filter::Point;
    sampler.mipFilter = MipFilter::None;
    constexpr struct { GfxFormat format; uint32_t bytes; uint32_t input; uint32_t rgba; const char *name; } formats[] = {
        {GFX_FORMAT_L8, 1, 0x72, 0xFF727272, "L8 replicates luminance"},
        {GFX_FORMAT_A8, 1, 0x96, 0x96000000, "A8 writes only alpha"},
        {GFX_FORMAT_A8L8, 2, 0x965A, 0x965A5A5A, "A8L8 replicates luminance and preserves alpha"},
        {GFX_FORMAT_X8R8G8B8, 4, 0x332E9CC8, 0xFF2E9CC8, "X8R8G8B8 forces opaque alpha"},
        {GFX_FORMAT_A8B8G8R8, 4, 0x33C89C2E, 0x332E9CC8, "A8B8G8R8 preserves the channels"},
    };
    for (const auto &test : formats)
    {
        auto *texture = Gfx_CreateTexture(TextureType::Tex2D, 1, 1, 1, 1, test.format, 0);
        uint32_t pitch = 0;
        auto *data = Gfx_LockTexture(texture, 0, 0, &pitch);
        Check(data && pitch == test.bytes, test.name);
        std::memcpy(data, &test.input, test.bytes);
        Gfx_UnlockTexture(texture, 0, 0);
        sample(texture, sampler, 0.5f, test.rgba, test.name);
        Gfx_Release(texture);
    }

    auto *texture = Gfx_CreateTexture(TextureType::Tex2D, 2, 1, 1, 1, GFX_FORMAT_A8R8G8B8, 0);
    uint32_t pitch = 0;
    auto *texels = Gfx_LockTexture(texture, 0, 0, &pitch);
    constexpr uint32_t colors[]{0xFF400040, 0xFFC08040};
    Check(texels && pitch == sizeof(colors), "lock a two-texel texture");
    std::memcpy(texels, colors, sizeof(colors));
    Gfx_UnlockTexture(texture, 0, 0);
    sample(texture, sampler, 1.25f, colors[0], "point sampling wraps the U coordinate");
    sampler.addressU = AddressMode::Clamp;
    sample(texture, sampler, -0.25f, colors[0], "point sampling clamps to the first texel");
    sample(texture, sampler, 1.25f, colors[1], "point sampling clamps to the last texel");
    sampler.addressU = AddressMode::Mirror;
    sample(texture, sampler, 1.25f, colors[1], "point sampling mirrors the U coordinate");
    if (Gfx_Backend() == Backend::OpenGL)
    {
        sampler.addressU = AddressMode::Border;
        sampler.borderColor[1] = sampler.borderColor[3] = 1;
        sample(texture, sampler, -0.25f, 0xFF00FF00, "OpenGL uses the specified border color");
    }
    sampler.addressU = AddressMode::Clamp;
    sampler.minFilter = sampler.magFilter = Filter::Linear;
    sample(texture, sampler, 0.5f, 0xFF804040, "linear sampling interpolates both texels");

    Gfx_SetSampler(3, SamplerDesc{});
    Gfx_SetRenderTarget(0, Gfx_Backbuffer());
    Gfx_Release(texture);
    Gfx_Release(shader);
    Gfx_Release(target);
}

static void CheckMultisampleResolve()
{
    for (const uint32_t samples : {2u, 4u, 8u})
    {
        if (samples > Gfx_Caps().maxSampleCount)
            break;
        auto *multisample = Gfx_CreateRenderTarget(32, 32, GFX_FORMAT_A8R8G8B8, samples);
        if (!multisample)
            continue;
        auto *resolved = Gfx_CreateRenderTarget(32, 32, GFX_FORMAT_A8R8G8B8, 1);
        auto *pixels = Gfx_CreateReadbackSurface(32, 32, GFX_FORMAT_A8R8G8B8);
        Check(resolved && pixels, "allocate multisample resolve and readback surfaces");
        Gfx_SetRenderTarget(0, multisample);
        Gfx_Clear(CLEAR_COLOR, 0xFF4D12AC, 1, 0);
        Gfx_CopySurface(multisample, nullptr, resolved, nullptr, false);
        Check(Gfx_ReadSurface(resolved, pixels), "read a resolved multisample image");
        CheckPixel(pixels, 0, 0, 0x4D12AC);
        CheckPixel(pixels, 31, 31, 0x4D12AC);
        Gfx_SetRenderTarget(0, Gfx_Backbuffer());
        Gfx_Release(multisample);
        Gfx_Release(resolved);
        Gfx_Release(pixels);
        return;
    }
    Check(Gfx_Caps().maxSampleCount == 1, "allocate at least one advertised multisample count");
}

static void CheckPackedVertexInputs(GfxSurfaceObj *screen)
{
    auto *vs = Gfx_CreateShader(ShaderStage::Vertex, colorVertex, sizeof(colorVertex));
    auto *ps = Gfx_CreateShader(ShaderStage::Pixel, colorPixel, sizeof(colorPixel));
    Check(vs && ps, "create the packed color shader pair");
    Gfx_SetVertexShader(vs);
    Gfx_SetPixelShader(ps);
    Gfx_SetAlphaTest(false, CompareFunc::Always, 0);
    const struct Vertex { float position[4]; uint32_t color; } triangle[] = {
        {{-1, 1, 0.5f, 1}, 0xFF563412}, {{1, 1, 0.5f, 1}, 0xFF563412}, {{-1, -1, 0.5f, 1}, 0xFF563412},
    };
    const struct ColorCase { VertexFormat format; float scale; uint32_t rgb; } cases[] = {
        {VertexFormat::UByte4N_BGRA, 1, 0x563412}, {VertexFormat::UByte4, 1.0f / 255, 0x123456},
    };
    for (const auto &test : cases)
    {
        const GfxVertexElement elements[] = {
            {0, 0, VertexFormat::Float4, GFX_DECLUSAGE_POSITION, 0},
            {0, 16, test.format, GFX_DECLUSAGE_COLOR, 0},
        };
        auto *layout = Gfx_CreateVertexLayout(elements, 2);
        Check(layout != nullptr, "create a packed color vertex layout");
        Gfx_SetVertexLayout(layout);
        const float scale[]{test.scale, test.scale, test.scale, test.scale};
        Gfx_SetPixelConstants(0, scale, 1);
        Gfx_Clear(CLEAR_COLOR, 0xFF000000, 1, 0);
        Gfx_DrawUser(PrimitiveTopology::TriangleList, 1, triangle, sizeof(triangle[0]));
        Check(Gfx_ReadSurface(Gfx_Backbuffer(), screen), "read back the packed vertex color");
        CheckPixel(screen, 8, 8, test.rgb);
        Gfx_Release(layout);
    }
    Gfx_Release(vs);
    Gfx_Release(ps);
}

// Behaviour the renderer relies on, inherited from the original engine's graphics API. Each case failed before it was
// implemented in r_device.cpp.

// The model lighting atlas is a volume texture rewritten a few blocks at a time: a relock keeps the other texels.
static void CheckVolumeRelock()
{
    auto *volume = Gfx_CreateTexture(TextureType::Tex3D, 8, 8, 4, 1, GFX_FORMAT_A8R8G8B8, GFX_USAGE_DYNAMIC);
    Check(volume != nullptr, "create a volume texture");
    uint32_t pitch = 0;
    auto *data = static_cast<uint32_t *>(Gfx_LockTexture(volume, 0, 0, &pitch));
    Check(data && pitch == 32, "lock the volume");
    data[3 * 64 + 2 * 8 + 1] = 0x11223344;
    Gfx_UnlockTexture(volume, 0, 0);
    data = static_cast<uint32_t *>(Gfx_LockTexture(volume, 0, 0, &pitch));
    Check(data && data[3 * 64 + 2 * 8 + 1] == 0x11223344, "a volume relock keeps the texels written before");
    Gfx_UnlockTexture(volume, 0, 0);
    Gfx_Release(volume);
}

static void CheckEngineDrawSemantics(GfxSurfaceObj *screen)
{
    Gfx_ResetState();
    Gfx_SetCull(CullMode::None);
    auto *vs = Gfx_CreateShader(ShaderStage::Vertex, vertex, sizeof(vertex));
    auto *ps = Gfx_CreateShader(ShaderStage::Pixel, pixel, sizeof(pixel));
    const GfxVertexElement position{0, 0, VertexFormat::Float4, GFX_DECLUSAGE_POSITION, 0};
    auto *layout = Gfx_CreateVertexLayout(&position, 1);
    Check(vs && ps && layout, "create the position-only pipeline");
    Gfx_SetVertexShader(vs);
    Gfx_SetPixelShader(ps);
    Gfx_SetVertexLayout(layout);
    const float red[]{1, 0, 0, 1}, green[]{0, 1, 0, 1};
    const float full[][4]{{-1, 1, 0.25f, 1}, {3, 1, 0.25f, 1}, {-1, -3, 0.25f, 1}};

    // nested locks, and a discarding lock of part of a buffer keeps the rest of it
    auto *buffer = Gfx_CreateVertexBuffer(sizeof(full), GFX_USAGE_DYNAMIC);
    Check(buffer != nullptr, "create a dynamic vertex buffer");
    auto *whole = static_cast<uint8_t *>(Gfx_LockBuffer(buffer, 0, 0, GFX_LOCK_DISCARD));
    auto *nested = static_cast<uint8_t *>(Gfx_LockBuffer(buffer, 16, 16, 0));
    Check(whole && nested == whole + 16, "buffer locks nest");
    std::memcpy(whole, full, sizeof(full));
    Gfx_UnlockBuffer(buffer);
    Gfx_UnlockBuffer(buffer);
    auto *first = Gfx_LockBuffer(buffer, 16, 16, GFX_LOCK_DISCARD);
    Check(first != nullptr, "discard-lock part of a buffer");
    std::memcpy(first, full[1], 16);
    Gfx_UnlockBuffer(buffer);
    Gfx_SetStream(0, buffer, 0, sizeof(full[0]));
    Gfx_SetPixelConstants(0, red, 1);
    Gfx_Clear(CLEAR_COLOR, 0xFF0000FF, 1, 0);
    Gfx_Draw(PrimitiveTopology::TriangleList, 0, 1);
    Check(Gfx_ReadSurface(Gfx_Backbuffer(), screen), "read back the partially discarded buffer");
    CheckPixel(screen, 32, 32, 0xFF0000);

    // a buffer update between two draws stays inside the render pass, so one occlusion query counts both
    if (Gfx_Caps().supportsOcclusionQueries)
    {
        auto *one = Gfx_CreateQuery(GFX_QUERY_OCCLUSION);
        Gfx_BeginQuery(one);
        Gfx_Draw(PrimitiveTopology::TriangleList, 0, 1);
        Gfx_EndQuery(one);
        uint64_t single = 0;
        Check(Gfx_GetQueryResult(one, &single, true) && single > 4000, "count one full-screen draw");
        Gfx_Release(one);
        auto *occlusion = Gfx_CreateQuery(GFX_QUERY_OCCLUSION);
        Gfx_BeginQuery(occlusion);
        Gfx_Draw(PrimitiveTopology::TriangleList, 0, 1);
        auto *again = Gfx_LockBuffer(buffer, 0, 16, GFX_LOCK_NOOVERWRITE);
        std::memcpy(again, full[0], 16);
        Gfx_UnlockBuffer(buffer);
        Gfx_Draw(PrimitiveTopology::TriangleList, 0, 1);
        Gfx_EndQuery(occlusion);
        uint64_t samples = 0;
        Check(Gfx_GetQueryResult(occlusion, &samples, true) && samples == 2 * single, "the query spans a buffer update");
        Gfx_Release(occlusion);
    }

    // a depth buffer larger than the color target, and a depth-only pass through a null color target
    auto *color = Gfx_CreateRenderTarget(32, 32, GFX_FORMAT_A8R8G8B8, 1);
    auto *none = Gfx_CreateRenderTarget(32, 32, GFX_FORMAT_NULL, 1);
    // (the SDL GPU backend needs equal sizes, as it did under the old adapter)
    const auto language = Gfx_Caps().shaderLanguage;
    const uint32_t depthSize = language == ShaderLanguage::GLSL_SDLGPU ||
                                       language == ShaderLanguage::MSL_SDLGPU ? 32 : 64;
    auto *depth = Gfx_CreateDepthStencil(depthSize, depthSize, GFX_FORMAT_D24S8, 1);
    auto *small = Gfx_CreateReadbackSurface(32, 32, GFX_FORMAT_A8R8G8B8);
    Check(color && none && depth && small, "create the pass attachments");
    Gfx_SetRenderTarget(0, color);
    Gfx_SetDepthStencil(depth);
    Gfx_SetDepth(true, true, CompareFunc::LessEqual);
    Gfx_Clear(CLEAR_COLOR | CLEAR_DEPTH, 0xFF0000FF, 1, 0);
    Gfx_SetPixelConstants(0, green, 1);
    Gfx_Draw(PrimitiveTopology::TriangleList, 0, 1);
    Check(Gfx_ReadSurface(color, small), "read the target drawn with a larger depth buffer");
    CheckPixel(small, 16, 16, 0x00FF00);
    Gfx_SetRenderTarget(0, none);
    Gfx_Clear(CLEAR_DEPTH, 0, 1, 0);
    Gfx_Draw(PrimitiveTopology::TriangleList, 0, 1); // depth 0.25, no color
    Gfx_SetRenderTarget(0, color);
    Gfx_Clear(CLEAR_COLOR, 0xFF0000FF, 1, 0);
    const float behind[][4]{{-1, 1, 0.5f, 1}, {3, 1, 0.5f, 1}, {-1, -3, 0.5f, 1}};
    Gfx_SetPixelConstants(0, red, 1);
    Gfx_DrawUser(PrimitiveTopology::TriangleList, 1, behind, sizeof(behind[0]));
    Check(Gfx_ReadSurface(color, small), "read the target behind the depth-only pass");
    CheckPixel(small, 16, 16, 0x0000FF);
    Gfx_SetDepthStencil(nullptr);
    Gfx_SetRenderTarget(0, Gfx_Backbuffer());
    Gfx_SetDepth(false, false, CompareFunc::Always);

    // a shader input the vertex layout does not provide reads (0, 0, 0, 1); the draw still happens
    auto *cvs = Gfx_CreateShader(ShaderStage::Vertex, colorVertex, sizeof(colorVertex));
    auto *cps = Gfx_CreateShader(ShaderStage::Pixel, colorPixel, sizeof(colorPixel));
    Check(cvs && cps, "create the color pipeline");
    Gfx_SetVertexShader(cvs);
    Gfx_SetPixelShader(cps);
    const float white[]{1, 1, 1, 1};
    Gfx_SetPixelConstants(0, white, 1);
    Gfx_Clear(CLEAR_COLOR, 0xFF0000FF, 1, 0);
    Gfx_DrawUser(PrimitiveTopology::TriangleList, 1, full, sizeof(full[0]));
    Check(Gfx_ReadSurface(Gfx_Backbuffer(), screen), "read back the draw with a missing element");
    CheckPixel(screen, 32, 32, 0x000000);

    Gfx_Release(small);
    Gfx_Release(depth);
    Gfx_Release(none);
    Gfx_Release(color);
    Gfx_Release(buffer);
    Gfx_Release(layout);
    Gfx_Release(cps);
    Gfx_Release(cvs);
    Gfx_Release(ps);
    Gfx_Release(vs);
}

int main(int argc, char **argv)
{
    Check(argc == 2 || argc == 3, "expected a backend and optional preference file");
    constexpr auto max = std::numeric_limits<uint32_t>::max();
    Check(FormatRowPitch(Format::BC1_UNORM, 5) == 16 && FormatSliceSize(Format::BC1_UNORM, 5, 7) == 32,
          "partial compressed blocks use a whole block");
    Check(FormatRowPitch(Format::R8_UNORM, max) == max && FormatSliceSize(Format::R8_UNORM, max, 1) == max,
          "keep a representable size at the 32-bit boundary");
    Check(FormatRowPitch(Format::RGBA8_UNORM, max) == 0 && FormatRowPitch(Format::BC1_UNORM, 0x80000001u) == 0,
          "oversized rows fail without wrapping");
    Check(FormatSliceSize(Format::RGBA8_UNORM, 4096, 262145) == 0 && FormatSliceSize(Format::BC1_UNORM, 1, max - 3) == 0,
          "oversized slices fail without wrapping");
    GfxDeviceDesc desc;
    Check(desc.SetBackendPreference("auto\r\n") && desc.allowFallback, "parse the Automatic graphics setting");
    Check(desc.SetBackendPreference(std::strcmp(argv[1], "gl") == 0 ? "opengl" : argv[1]) && !desc.allowFallback,
          "parse an explicit graphics setting");
    const auto expected = desc.backend;
#if defined(RHI_WITH_SDLGPU)
    if (expected == Backend::Vulkan || expected == Backend::Metal)
        Check(SDL_Init(SDL_INIT_VIDEO), SDL_GetError());
    const struct SDLShutdown { ~SDLShutdown() { SDL_Quit(); } } sdlShutdown;
#endif
    if (argc == 3)
    {
        std::ifstream file(argv[2], std::ios::binary);
        Check(file.is_open(), "open graphics menu preference");
        const std::string text{std::istreambuf_iterator<char>(file), {}};
        Check(desc.SetBackendPreference(text) && desc.backend == expected, "apply the graphics menu preference to GfxDeviceDesc");
    }
    desc.width = desc.height = 64;
    desc.headless = true;
    desc.debug = true;
    Check(Gfx_CreateDevice(desc) && Gfx_Backend() == expected, "start the selected RHI directly");
    Check(Gfx_GetRenderTarget(0) == Gfx_Backbuffer(), "bind the initial backbuffer");
    auto *vs = Gfx_CreateShader(ShaderStage::Vertex, vertex, sizeof(vertex));
    auto *ps = Gfx_CreateShader(ShaderStage::Pixel, pixel, sizeof(pixel));
    const GfxVertexElement position{0, 0, VertexFormat::Float4, GFX_DECLUSAGE_POSITION, 0};
    auto *layout = Gfx_CreateVertexLayout(&position, 1);
    Check(vs && ps && layout && !Gfx_CreateShader(ShaderStage::Pixel, vertex, sizeof(vertex)), "reflect shaders and confirm the requested stage");
    Gfx_SetVertexShader(vs);
    Gfx_SetPixelShader(ps);
    Gfx_SetVertexLayout(layout);
    Gfx_SetCull(CullMode::None);
    Gfx_Clear(CLEAR_COLOR, 0xFF0000FF, 1, 0);
    const float red[]{1, 0, 0, 1};
    const float triangle[][4]{{-1, 1, 0.5f, 1}, {0, 1, 0.5f, 1}, {-1, -1, 0.5f, 1}};
    Gfx_SetPixelConstants(0, red, 1);
    Gfx_DrawUser(PrimitiveTopology::TriangleList, 1, triangle, sizeof(triangle[0]));

    const float green[]{0, 1, 0, 0.5f};
    const float other[][4]{{0, 1, 0.5f, 1}, {1, 1, 0.5f, 1}, {1, -1, 0.5f, 1}};
    const uint16_t indices[]{0, 1, 2};
    Gfx_SetPixelConstants(0, green, 1);
    Gfx_SetAlphaTest(true, CompareFunc::Greater, 200);
    Gfx_DrawIndexedUser(PrimitiveTopology::TriangleList, 3, 1, indices, other, sizeof(other[0]));

    auto *screen = Gfx_CreateReadbackSurface(64, 64, GFX_FORMAT_A8R8G8B8);
    if (expected != Backend::Null)
    {
        Check(screen && Gfx_ReadSurface(Gfx_Backbuffer(), screen), "read back the direct draw and alpha test");
        CheckPixel(screen, 8, 8, 0xFF0000);
        CheckPixel(screen, 56, 8, 0x0000FF);
        Gfx_SetAlphaTest(true, CompareFunc::Greater, 30);
        Gfx_DrawIndexedUser(PrimitiveTopology::TriangleList, 3, 1, indices, other, sizeof(other[0]));
        if (Gfx_Caps().supportsOcclusionQueries)
        {
            auto *occlusion = Gfx_CreateQuery(GFX_QUERY_OCCLUSION);
            Check(occlusion != nullptr, "create an occlusion query");
            // DrawUser uploads its buffers before starting the pass. Use a persistent buffer to measure a draw.
            auto *buffer = Gfx_CreateVertexBuffer(sizeof(triangle), 0, triangle);
            Check(buffer != nullptr, "create a query draw buffer");
            Gfx_SetStream(0, buffer, 0, sizeof(triangle[0]));
            Gfx_BeginQuery(occlusion);
            Gfx_Draw(PrimitiveTopology::TriangleList, 0, 1);
            Gfx_EndQuery(occlusion);
            uint64_t samples = 0;
            Check(Gfx_GetQueryResult(occlusion, &samples, true) && samples > 0, "count samples from a direct draw");
            Gfx_Release(buffer);
            Gfx_Release(occlusion);
        }
        Check(Gfx_ReadSurface(Gfx_Backbuffer(), screen), "read back the indexed draw");
        CheckPixel(screen, 56, 8, 0x00FF00);

        auto *scaled = Gfx_CreateRenderTarget(32, 32, GFX_FORMAT_A8R8G8B8, 1);
        auto *copy = Gfx_CreateReadbackSurface(32, 32, GFX_FORMAT_A8R8G8B8);
        Check(scaled && copy, "allocate a scaled backbuffer copy and readback surface");
        Gfx_CopySurface(Gfx_Backbuffer(), nullptr, scaled, nullptr, false);
        Check(Gfx_ReadSurface(scaled, copy), "copy the backbuffer to a texture with nearest filtering");
        CheckPixel(copy, 28, 4, 0x00FF00);
        Gfx_Release(copy);
        Gfx_Release(scaled);
        CheckFormatsAndSamplers(screen);
        Gfx_SetPixelShader(ps);
        if (Gfx_Caps().shaderLanguage == ShaderLanguage::GLSL_SDLGPU ||
            Gfx_Caps().shaderLanguage == ShaderLanguage::MSL_SDLGPU)
        {
            CheckAttachmentClearsAndTextureSampling(screen);
            CheckMultisampleResolve();
            CheckPackedVertexInputs(screen);
        }
        CheckPackedColorMatrix(screen);
        CheckEngineDrawSemantics(screen);
        Gfx_ResetState();
        Gfx_SetCull(CullMode::None);
    }
    CheckVolumeRelock();
    Gfx_Release(screen);

    auto *staging = Gfx_CreateTexture(TextureType::Tex2D, 4, 4, 1, 1, GFX_FORMAT_A8R8G8B8, GFX_USAGE_CPU);
    auto *texture = Gfx_CreateTexture(TextureType::Tex2D, 4, 4, 1, 1, GFX_FORMAT_A8R8G8B8, GFX_USAGE_RENDERTARGET);
    Check(staging && texture, "create CPU staging and GPU render-target textures");
    uint32_t pitch = 0;
    auto *data = static_cast<uint32_t *>(Gfx_LockTexture(staging, 0, 0, &pitch));
    Check(data && pitch == 16 && !Gfx_LockTexture(staging, 0, 0, nullptr), "lock staging memory once");
    for (int i = 0; i < 16; ++i)
        data[i] = 0xFF00FF00;
    Gfx_UnlockTexture(staging, 0, 0);
    Gfx_CopyTextureLevels(staging, texture);
    auto *surface = Gfx_TextureSurface(texture, 0, 0);
    Check(surface != nullptr, "create a render-target view");
    Gfx_AddRef(surface);
    Gfx_Release(texture);
    Gfx_Release(staging);
    Gfx_SetRenderTarget(0, surface);
    Gfx_SetScissorEnable(true);
    Gfx_SetScissorRect({0, 0, 2, 2});
    Gfx_Clear(CLEAR_COLOR, 0xFFFF0000, 1, 0);
    auto *readback = Gfx_CreateReadbackSurface(4, 4, GFX_FORMAT_A8R8G8B8);
    if (expected != Backend::Null)
    {
        Check(readback && Gfx_ReadSurface(surface, readback), "read the retained GPU surface");
        CheckPixel(readback, 0, 0, 0xFF0000);
        CheckPixel(readback, 3, 3, 0x00FF00);
    }
    Gfx_Release(readback);
    Gfx_Release(surface);
    Check(!Gfx_GetRenderTarget(0), "freeing a bound resource unbinds it");

    Gfx_ResetState();
    auto *query = Gfx_CreateQuery(GFX_QUERY_EVENT);
    uint64_t ready = 0;
    Check(query && !Gfx_GetQueryResult(query, &ready, false), "an unissued event has no result");
    Gfx_EndQuery(query);
    Check(Gfx_GetQueryResult(query, &ready, true) && ready == 1, "wait for an issued GPU event");
    Gfx_Release(query);
    Gfx_Present();
    Check(Gfx_FrameIndex() > 0, "present advances the frame index");
    Gfx_ResizeBackbuffer(32, 48, false);
    Check(Gfx_Backbuffer()->width == 32 && Gfx_GetViewport().height == 48, "resize updates the backbuffer and viewport");
    Gfx_Release(vs);
    Gfx_Release(ps);
    Gfx_Release(layout);

    auto *old = Gfx_CreateVertexBuffer(48, GFX_USAGE_DYNAMIC);
    Check(old != nullptr, "create a resource before device restart");
    Gfx_DestroyDevice();
    Check(Gfx_CreateDevice(desc), "restart the rendering device");
    Check(!Gfx_LockBuffer(old, 0, 0, 0), "reject old device handles after restart");
    Gfx_Release(old);
    Gfx_DestroyDevice();
    std::printf("PASS: direct rendering device on %s\n", BackendName(expected));
}
