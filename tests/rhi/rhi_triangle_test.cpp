// rhi_triangle_test.cpp - renders through an RHI backend into a headless backbuffer and checks the pixels.
// Checks the D3D9 conventions the front end relies on: y-up clip space, clockwise front faces (the CCW triangle is
// culled), constant blocks at the fixed bindings, a texture + sampler at pixel sampler 0, depth testing, readback.
//   rhi_triangle_test [vulkan|gl|null|gl-sdl|vulkan-sdl]
#include <gfx_rhi/rhi.h>

#if defined(RHI_WITH_SDL3)
#include <SDL3/SDL.h>
#endif

#include <memory>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

using namespace rhi;

static const char *kVS = R"(#version 450
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vUV;
#ifdef SDL_GPU_TEST
layout(set = 1, binding = 0, std140) uniform VS { vec4 c[256]; } vsc;
#else
layout(set = 0, binding = 0, std140) uniform VS { vec4 c[256]; } vsc;
#endif
void main() {
#ifdef SDL_GPU_TEST
    gl_Position = vec4(inPos.xy * vsc.c[255].x, inPos.z, 1.0);
    vColor = inColor.zyxw;
#else
    gl_Position = vec4(inPos.xy * vsc.c[0].x, inPos.z, 1.0);
    vColor = inColor;
#endif
    vUV = inPos.xy * 0.5 + 0.5;
}
)";

static const char *kPS = R"(#version 450
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vUV;
layout(location = 0) out vec4 outColor;
#ifdef SDL_GPU_TEST
layout(set = 3, binding = 0, std140) uniform PS { vec4 c[224]; } psc;
layout(set = 2, binding = 0) uniform sampler2D s0;
#else
layout(set = 0, binding = 1, std140) uniform PS { vec4 c[224]; } psc;
layout(set = 0, binding = 2) uniform sampler2D s0;
#endif
void main() {
    outColor = vColor * psc.c[0] * texture(s0, vUV);
}
)";

static const char *kGLVS = R"(#version 330 core
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;
out vec4 vColor;
out vec2 vUV;
layout(std140) uniform VS { vec4 c[256]; } vsc;
void main() {
    gl_Position = vec4(inPos.xy * vsc.c[0].x, inPos.z, 1.0);
    vColor = inColor;
    vUV = inPos.xy * 0.5 + 0.5;
    // the translator's GL epilogue: D3D row order, D3D depth range
    gl_Position.y = -gl_Position.y;
#ifdef RHI_GL_DEPTH_REMAP
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
#endif
}
)";

static const char *kGLPS = R"(#version 330 core
in vec4 vColor;
in vec2 vUV;
out vec4 outColor;
layout(std140) uniform PS { vec4 c[224]; } psc;
uniform sampler2D s0;
void main() {
    outColor = vColor * psc.c[0] * texture(s0, vUV);
}
)";

int main(int argc, char **argv)
{
    DeviceDesc dd;
    const char *mode = argc > 1 ? argv[1] : "vulkan";
    const bool useSDL = !strcmp(mode, "gl-sdl") || !strcmp(mode, "vulkan-sdl");
    const bool fallback = !strcmp(mode, "gl-sdl");
    const bool preferred = fallback || !strcmp(mode, "gl") || !strcmp(mode, "null");
    const Backend expected = fallback || !strcmp(mode, "gl") ? Backend::OpenGL :
                             !strcmp(mode, "null") ? Backend::Null : Backend::Vulkan;
    dd.backend = fallback ? Backend::Vulkan : expected;
    dd.surface.headless = true;
    dd.surface.width = 64;
    dd.surface.height = 64;
    dd.debug = true;
#if defined(RHI_WITH_SDL3)
    struct SDLSession
    {
        Backend expected;
        bool active = false;
        SDL_Window *window = nullptr;
        std::vector<Backend> attempts;

        ~SDLSession()
        {
            if (window)
                SDL_DestroyWindow(window);
            if (active)
                SDL_Quit();
        }
    } sdl{expected};
    if (useSDL
#if defined(RHI_TEST_SDLGPU_VULKAN)
        || expected == Backend::Vulkan
#endif
    )
    {
        sdl.active = SDL_Init(SDL_INIT_VIDEO);
        if (!sdl.active)
        {
            printf("FAIL: SDL video: %s\n", SDL_GetError());
            return 1;
        }
    }
    if (useSDL)
    {
        dd.surface.headless = false;
        dd.surface.windowContext = &sdl;
        dd.surface.selectWindow = [](Backend backend, SurfaceDesc &surface, void *context) {
            auto &session = *static_cast<SDLSession *>(context);
            session.attempts.push_back(backend);
            if (backend != session.expected)
                return false;
            constexpr SDL_WindowFlags vulkanFlags =
#if defined(RHI_TEST_SDLGPU_VULKAN)
                0;
#else
                SDL_WINDOW_VULKAN;
#endif
            const SDL_WindowFlags api = backend == Backend::Vulkan ? vulkanFlags : SDL_WINDOW_OPENGL;
            session.window = SDL_CreateWindow("RHI triangle test", surface.width, surface.height, SDL_WINDOW_HIDDEN | api);
            surface.window = session.window;
            if (!session.window)
                printf("FAIL: SDL window: %s\n", SDL_GetError());
            return session.window != nullptr;
        };
    }
#else
    if (useSDL)
    {
        printf("FAIL: build with SDL=1 to use an SDL window\n");
        return 1;
    }
#endif
    std::unique_ptr<Device, decltype(&DestroyDevice)> dev{preferred ? CreateDefaultDevice(dd) : CreateDevice(dd), DestroyDevice};
    if (!dev)
    {
        printf("FAIL: no device\n");
        return 1;
    }
    if (dev->Caps().backend != expected)
    {
        printf("FAIL: expected %s\n", BackendName(expected));
        return 1;
    }
#if defined(RHI_WITH_SDL3)
    if (fallback && IsBackendCompiled(Backend::Vulkan) && sdl.attempts != std::vector{Backend::Vulkan, Backend::OpenGL})
    {
        printf("FAIL: expected one attempt per backend in fallback order\n");
        return 1;
    }
#endif
    printf("device: %s on %s\n", BackendName(dev->Caps().backend), dev->Caps().adapterName);
    const bool gl = dev->Caps().backend == Backend::OpenGL;

    // a clockwise (front) triangle covering the left half, a counter-clockwise (back) one covering the right half
    struct V { float x, y, z; uint32_t bgra; };
    const V verts[] = {
        { -1, 1, 0.5f, 0xFFFF0000 }, { 0, 1, 0.5f, 0xFFFF0000 }, { -1, -1, 0.5f, 0xFFFF0000 },  // red, CW on screen
        { 0, 1, 0.5f, 0xFF00FF00 }, { 0, -1, 0.5f, 0xFF00FF00 }, { 1, 1, 0.5f, 0xFF00FF00 },    // green, CCW -> culled
    };
    BufferDesc bd;
    bd.size = sizeof(verts);
    bd.usage = BUFFER_VERTEX;
    Buffer vb = dev->CreateBuffer(bd, verts);

    TextureDesc td;
    td.format = Format::RGBA8_UNORM;
    td.width = td.height = 2;
    Texture tex = dev->CreateTexture(td);
    const uint32_t white[4] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF };
    TextureRegion reg;
    dev->UpdateTexture(tex, reg, white);
    Sampler smp = dev->CreateSampler(SamplerDesc{});

    TextureDesc dtd;
    dtd.format = Format::D24_UNORM_S8_UINT;
    dtd.width = dtd.height = 64;
    dtd.usage = TEXTURE_DEPTH_STENCIL;
    Texture depth = dev->CreateTexture(dtd);

    ShaderDesc vsd, psd;
    vsd.stage = ShaderStage::Vertex;
    vsd.language = gl ? ShaderLanguage::GLSL_GL330 : ShaderLanguage::GLSL_Vulkan;
    vsd.code = gl ? kGLVS : kVS;
    psd.stage = ShaderStage::Pixel;
    psd.language = vsd.language;
    psd.code = gl ? kGLPS : kPS;
    std::string sdlVS, sdlPS;
    if (dev->Caps().shaderLanguage == ShaderLanguage::GLSL_SDLGPU)
    {
        sdlVS = kVS;
        sdlVS.insert(sdlVS.find('\n') + 1, "#define SDL_GPU_TEST\n");
        sdlPS = kPS;
        sdlPS.insert(sdlPS.find('\n') + 1, "#define SDL_GPU_TEST\n");
        vsd.language = psd.language = ShaderLanguage::GLSL_SDLGPU;
        vsd.code = sdlVS.c_str();
        psd.code = sdlPS.c_str();
        vsd.uniformBlocks = psd.uniformBlocks = 1;
        psd.samplerMask = 1;
        auto invalid = vsd;
        invalid.samplerMask = 1u << RHI_MAX_VS_SAMPLERS;
        if (const auto shader = dev->CreateShader(invalid))
        {
            dev->DestroyShader(shader);
            printf("FAIL: SDL GPU shader accepted an unbindable vertex sampler slot\n");
            return 1;
        }
    }
    PipelineDesc pd;
    pd.vertexShader = dev->CreateShader(vsd);
    pd.pixelShader = dev->CreateShader(psd);
    pd.vertexLayout.attributeCount = 2;
    pd.vertexLayout.attributes[0] = { 0, 0, VertexFormat::Float3, 0 };
    pd.vertexLayout.attributes[1] = { 1, 0, VertexFormat::UByte4N_BGRA, 12 };
    pd.vertexLayout.strides[0] = sizeof(V);
    pd.colorFormats[0] = dev->SwapchainFormat();
    pd.depthFormat = Format::D24_UNORM_S8_UINT;
    pd.raster.cull = CullMode::Back;
    Pipeline pipe = dev->CreatePipeline(pd);
    if (dev->Caps().backend != Backend::Null && (!pd.vertexShader || !pd.pixelShader || !pipe))
    {
        printf("FAIL: shader/pipeline creation\n");
        return 1;
    }

    if (!dev->BeginFrame())
    {
        printf("FAIL: BeginFrame\n");
        return 1;
    }
    RenderPassDesc rp;
    rp.colorCount = 1;
    rp.color[0].backbuffer = true;
    rp.hasDepth = true;
    rp.depth.texture = depth;
    rp.clearFlags = CLEAR_COLOR | CLEAR_DEPTH;
    rp.clearColor[2] = 1.0f; // blue
    rp.clearColor[3] = 1.0f;
    dev->BeginRenderPass(rp);
    dev->SetViewport({ 0, 0, 64, 64, 0, 1 });
    dev->SetPipeline(pipe);
    float vsc[4 * 256] = { 1.0f };
    vsc[4 * 255] = 1.0f;
    float psc[4 * 224] = { 1, 1, 1, 1 };
    dev->SetConstants(ShaderStage::Vertex, vsc, sizeof(vsc));
    if (vsd.language == ShaderLanguage::GLSL_SDLGPU)
    {
        float oversized[RHI_SDLGPU_UNIFORM_BYTES / sizeof(float) + 4]{};
        dev->SetConstants(ShaderStage::Vertex, oversized, sizeof(oversized));
    }
    dev->SetConstants(ShaderStage::Pixel, psc, sizeof(psc));
    dev->SetTexture(ShaderStage::Pixel, 0, tex, smp);
    dev->SetVertexBuffer(0, vb, 0, sizeof(V));
    dev->Draw(6, 0);
    // a mid-pass clear of the bottom-right quarter to yellow
    const float yellow[4] = { 1, 1, 0, 1 };
    Rect r = { 48, 48, 16, 16 };
    dev->ClearAttachments(CLEAR_COLOR, yellow, 1.0f, 0, &r);
    dev->EndRenderPass();
    std::vector<uint8_t> px(64 * 64 * 4);
    const bool read = dev->ReadBackbuffer(px.data(), 64 * 4);
    dev->EndFrame(useSDL);
    if (dev->Caps().backend == Backend::Null)
    {
        printf("PASS (null backend accepts the calls)\n");
        return 0;
    }
    if (!read)
    {
        printf("FAIL: readback\n");
        return 1;
    }
    auto at = [&](int x, int y) { const uint8_t *p = &px[(y * 64 + x) * 4]; return (uint32_t)p[0] << 16 | p[1] << 8 | p[2]; };
    struct Check { int x, y; uint32_t rgb; const char *what; } checks[] = {
        { 8, 8, 0xFF0000, "front-facing red triangle, top left (y up, clockwise front)" },
        { 40, 8, 0x0000FF, "back-facing triangle culled, top right shows the clear" },
        { 8, 56, 0x0000FF, "below the red triangle's diagonal: clear" },
        { 56, 56, 0xFFFF00, "ClearAttachments rect, bottom right" },
    };
    int fails = 0;
    for (const Check &c : checks)
    {
        const uint32_t got = at(c.x, c.y);
        const bool ok = got == c.rgb;
        fails += !ok;
        printf("%s (%2d,%2d) %06X want %06X: %s\n", ok ? "ok  " : "FAIL", c.x, c.y, got, c.rgb, c.what);
    }
    printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
