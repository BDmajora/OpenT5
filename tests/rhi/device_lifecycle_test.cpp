// device_lifecycle_test.cpp - swap chain and device lifetime, checked with clears and synthetic data only.
//   device_lifecycle_test <vulkan|gl|metal|null>  headless backbuffer
//   device_lifecycle_test <backend>-sdl                     hidden SDL window
// Add --stress after the backend to run 6,000 frames on each of three successive devices.
// Every error the backend logs is a failure, so running it under VK_LAYER_KHRONOS_validation also checks handle
// lifetime and synchronization. Set RHI_REQUIRE_ADAPTER to fail unless the adapter name contains that string.
#include <gfx_rhi/rhi.h>

#if defined(RHI_WITH_SDL3)
#include <SDL3/SDL.h>
#endif

#include <chrono>
#include <memory>
#include <limits>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

using namespace rhi;

static std::vector<std::string> s_errors;

static void OnLog(int level, const char *msg)
{
    fprintf(stderr, "rhi[%d]: %s\n", level, msg);
    if (level == 2)
        s_errors.push_back(msg);
}

using DevicePtr = std::unique_ptr<Device, decltype(&DestroyDevice)>;

static bool Fail(const char *what)
{
    printf("FAIL: %s\n", what);
    return false;
}

static bool Clear(Device &dev, const float (&rgba)[4], std::vector<uint8_t> *pixels, uint32_t *width, uint32_t *height)
{
    RenderPassDesc rp;
    rp.colorCount = 1;
    rp.color[0].backbuffer = true;
    rp.clearFlags = CLEAR_COLOR;
    memcpy(rp.clearColor, rgba, sizeof(rgba));
    if (!dev.BeginFrame())
        return false;
    dev.BeginRenderPass(rp);
    dev.EndRenderPass();
    bool ok = true;
    if (pixels)
    {
        dev.GetSwapchainSize(width, height);
        pixels->assign((size_t)*width * *height * 4, 0x55);
        ok = dev.ReadBackbuffer(pixels->data(), *width * 4);
    }
    dev.EndFrame();
    return ok;
}

static bool AllPixels(const std::vector<uint8_t> &px, uint8_t r, uint8_t g, uint8_t b)
{
    for (size_t i = 0; i + 3 < px.size(); i += 4)
        if (px[i] != r || px[i + 1] != g || px[i + 2] != b)
            return false;
    return !px.empty();
}

// Rendering follows the backbuffer across size changes: what was cleared after a resize is what is read back.
static bool TestResize(Device &dev, bool retainBackbuffer)
{
    const uint32_t sizes[][2] = { { 64, 64 }, { 96, 48 }, { 32, 80 }, { 64, 64 } };
    const bool null = dev.Caps().backend == Backend::Null;
    for (int round = 0; round < 6; ++round)
        for (size_t i = 0; i < 4; ++i)
        {
            dev.ResizeSwapchain(sizes[i][0], sizes[i][1], (round & 1) == 0);
            const int c = (round * 4 + (int)i) % 3;
            const float rgba[4] = { c == 0 ? 1.0f : 0, c == 1 ? 1.0f : 0, c == 2 ? 1.0f : 0, 1 };
            std::vector<uint8_t> px;
            uint32_t w = 0, h = 0;
            if (!Clear(dev, rgba, null ? nullptr : &px, &w, &h))
                return Fail("frame after a resize");
            if (retainBackbuffer && !null)
            {
                // A screenshot requests pixels between frames, after the window owns the presented image.
                px.assign(px.size(), 0x55);
                if (!dev.ReadBackbuffer(px.data(), w * 4))
                    return Fail("readback after presenting the frame");
            }
            if (!null && !AllPixels(px, c == 0 ? 255 : 0, c == 1 ? 255 : 0, c == 2 ? 255 : 0))
                return Fail("pixels after a resize are not the clear color");
            // the back buffer has the size asked for even when the window does not: presentation scales it
            if (!null && (w != sizes[i][0] || h != sizes[i][1]))
                return Fail("the backbuffer did not take the requested size");
        }
    return true;
}

// A window can report no area (minimized). The device must survive it and work once the area returns.
static bool TestZeroSize(Device &dev)
{
    const float green[4] = { 0, 1, 0, 1 };
    dev.ResizeSwapchain(0, 0, true);
    for (int i = 0; i < 4; ++i)
        Clear(dev, green, nullptr, nullptr, nullptr); // either outcome is allowed
    dev.ResizeSwapchain(64, 64, true);
    if (dev.Caps().backend == Backend::Null)
        return true;
    std::vector<uint8_t> px;
    uint32_t w = 0, h = 0;
    if (!Clear(dev, green, &px, &w, &h) || !AllPixels(px, 0, 255, 0))
        return Fail("rendering after the window area returned");
    return true;
}

static bool TestReadbackPitch(Device &dev)
{
    if (dev.Caps().backend == Backend::Null)
        return true;
    const float rgba[4] = {1, 0, 1, 1};
    if (!Clear(dev, rgba, nullptr, nullptr, nullptr))
        return Fail("clear the image for pitch testing");
    uint32_t width = 0, height = 0;
    dev.GetSwapchainSize(&width, &height);
    const uint32_t tight = width * 4, pitch = tight + 3;
    std::vector<uint8_t> pixels(static_cast<size_t>(pitch) * height, 0x5A);
    if (dev.ReadBackbuffer(pixels.data(), tight - 1) || dev.ReadBackbuffer(nullptr, tight))
        return Fail("accepting a null or undersized readback buffer");
    if (!dev.ReadBackbuffer(pixels.data(), pitch))
        return Fail("readback to a byte pitch with padding");
    for (uint32_t y = 0; y < height; ++y)
    {
        const auto *row = pixels.data() + static_cast<size_t>(pitch) * y;
        for (uint32_t x = 0; x < width; ++x)
            if (row[x * 4] != 255 || row[x * 4 + 1] != 0 || row[x * 4 + 2] != 255)
                return Fail("wrong pixels in a padded readback");
        for (uint32_t i = tight; i < pitch; ++i)
            if (row[i] != 0x5A)
                return Fail("readback overwrote row padding");
    }
    return true;
}

// Resources are destroyed while the frames that used them are in flight; readbacks submit in the middle of a frame.
static bool TestInFlight(Device &dev, int frameCount)
{
    const bool null = dev.Caps().backend == Backend::Null;
    std::vector<uint8_t> data(4096, 0x11);
    const auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < frameCount; ++frame)
    {
        if (!dev.BeginFrame())
            return Fail("BeginFrame while churning resources");
        BufferDesc bd;
        bd.size = data.size();
        bd.usage = BUFFER_VERTEX;
        Buffer fixed = dev.CreateBuffer(bd, data.data());
        bd.usage = BUFFER_VERTEX | BUFFER_DYNAMIC;
        Buffer dynamic = dev.CreateBuffer(bd, data.data());
        for (int i = 0; i < 5; ++i)
            dev.UpdateBuffer(dynamic, 0, data.data(), data.size(), true);
        TextureDesc td;
        td.format = Format::RGBA8_UNORM;
        td.width = td.height = 16;
        td.usage = TEXTURE_SAMPLED | TEXTURE_RENDER_TARGET;
        Texture tex = dev.CreateTexture(td);
        if (!fixed || !dynamic || !tex)
            return Fail("create resources while churning");
        TextureRegion reg;
        dev.UpdateTexture(tex, reg, data.data());
        RenderPassDesc rp;
        rp.colorCount = 1;
        rp.color[0].texture = tex;
        rp.clearFlags = CLEAR_COLOR;
        dev.BeginRenderPass(rp);
        dev.EndRenderPass();
        rp.color[0] = RenderTargetView{};
        rp.color[0].backbuffer = true;
        const bool even = (frame & 8) == 0;
        rp.clearColor[0] = even ? 1.0f : 0.0f;
        rp.clearColor[2] = even ? 0.0f : 1.0f;
        dev.BeginRenderPass(rp);
        dev.EndRenderPass();
        if (frame % 8 == 0 && !null)
        {
            uint32_t w = 0, h = 0;
            dev.GetSwapchainSize(&w, &h);
            std::vector<uint8_t> px((size_t)w * h * 4);
            for (int i = 0; i < 3; ++i)
                if (!dev.ReadBackbuffer(px.data(), w * 4) || !AllPixels(px, even ? 255 : 0, 0, even ? 0 : 255))
                    return Fail("readback in the middle of a frame");
        }
        dev.DestroyTexture(tex);
        dev.DestroyBuffer(dynamic);
        dev.DestroyBuffer(fixed);
        dev.EndFrame();
    }
    dev.WaitIdle();
    if (frameCount > 120)
    {
        const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
        printf("%s: %d frames on %s, %.3f ms/frame\n", BackendName(dev.Caps().backend), frameCount,
               dev.Caps().adapterName, elapsed.count() / frameCount);
    }
    return true;
}

static bool CheckErrors(const char *phase)
{
    if (s_errors.empty())
        return true;
    printf("FAIL: %s logged %zu error(s), first: %s\n", phase, s_errors.size(), s_errors.front().c_str());
    return false;
}

// Where presentation puts a picture of a given shape on a window of another one.
static bool TestFitAspect()
{
    const auto is = [](Rect r, int x, int y, int w, int h) { return r.x == x && r.y == y && r.width == w && r.height == h; };
    if (!is(FitAspect(1920, 1080, 4.0f / 3.0f), 240, 0, 1440, 1080) || // wider window: bars at the sides
        !is(FitAspect(1000, 1000, 16.0f / 9.0f), 0, 218, 1000, 563) || // taller window: bars above and below
        !is(FitAspect(800, 600, 4.0f / 3.0f), 0, 0, 800, 600) || !is(FitAspect(2560, 1440, 0), 0, 0, 2560, 1440) ||
        !is(FitAspect(0, 0, 1.5f), 0, 0, 0, 0) ||
        !is(FitAspect(1, 1, 16.0f / 9.0f), 0, 0, 1, 1) ||
        !is(FitAspect(1, 5, 16.0f / 9.0f), 0, 2, 1, 1) ||
        !is(FitAspect(5, 1, 1.0f / 4.0f), 2, 0, 1, 1) ||
        !is(FitAspect(80, 48, std::numeric_limits<float>::quiet_NaN()), 0, 0, 80, 48) ||
        !is(FitAspect(80, 48, std::numeric_limits<float>::infinity()), 0, 0, 80, 48))
        return Fail("a picture is not placed in the largest centred area of its shape");
    return true;
}

#if defined(RHI_WITH_SDL3)
static bool TestWindowResize(Device &dev, SDL_Window *window)
{
    if (!window)
        return true;
    // Keep a fixed render resolution while resizing the presentation surface in both directions.
    const int sizes[][2] = {{80, 48}, {48, 80}, {64, 64}};
    const float color[4]{0, 1, 0, 1};
    for (const auto &size : sizes)
    {
        if (!SDL_SetWindowSize(window, size[0], size[1]) || !SDL_SyncWindow(window))
            return Fail("resize the hidden SDL window");
        SDL_PumpEvents();
        if (!Clear(dev, color, nullptr, nullptr, nullptr))
            return Fail("present to the resized SDL window");
        uint32_t width = 0, height = 0;
        dev.GetSwapchainSize(&width, &height);
        std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
        if (width != 64 || height != 64 || !dev.ReadBackbuffer(pixels.data(), width * 4) || !AllPixels(pixels, 0, 255, 0))
            return Fail("preserve the render resolution and pixels after resizing the SDL window");
    }
    return true;
}
#endif

static bool RunDevice(const DeviceDesc &desc, int frameCount)
{
    DevicePtr dev{ CreateDevice(desc), DestroyDevice };
    if (!dev)
        return Fail("no device");
    if (const char *want = getenv("RHI_REQUIRE_ADAPTER"))
        if (!strstr(dev->Caps().adapterName, want))
        {
            printf("FAIL: adapter '%s' is not '%s'\n", dev->Caps().adapterName, want);
            return false;
        }
    dev->SetPresentAspect(16.0f / 9.0f); // frames presented to a window of another shape get black borders
    bool ok = TestFitAspect() && TestResize(*dev, desc.surface.retainBackbuffer) && TestZeroSize(*dev) &&
                    TestReadbackPitch(*dev) && TestInFlight(*dev, frameCount);
#if defined(RHI_WITH_SDL3)
    ok = ok && TestWindowResize(*dev, static_cast<SDL_Window *>(desc.surface.window));
#endif
    dev.reset();
    return CheckErrors("device") && ok;
}

int main(int argc, char **argv)
{
    if (argc > 3 || (argc == 3 && strcmp(argv[2], "--stress") != 0))
    {
        fprintf(stderr, "usage: device_lifecycle_test [backend[-sdl] [--stress]]\n");
        return 1;
    }
    const int frameCount = argc == 3 ? 6000 : 120;
    const std::string mode = argc > 1 ? argv[1] : "vulkan";
    const bool sdl = mode.size() > 4 && mode.compare(mode.size() - 4, 4, "-sdl") == 0;
    SetLogCallback(OnLog);
    DeviceDesc desc;
    const auto backend = mode.substr(0, mode.size() - (sdl ? 4 : 0));
    if (backend == "gl")
        desc.backend = Backend::OpenGL;
    else if (backend == "null")
        desc.backend = Backend::Null;
    else if (backend == "metal")
        desc.backend = Backend::Metal;
    else if (backend == "vulkan")
        desc.backend = Backend::Vulkan;
    else
    {
        Fail("unrecognized backend");
        return 1;
    }
    desc.debug = true;
    desc.surface.width = desc.surface.height = 64;
    desc.surface.headless = !sdl;
    desc.surface.retainBackbuffer = true;
    bool ok = true;
    if (!sdl)
    {
#if defined(RHI_TEST_SDLGPU_VULKAN)
        const bool needsVideo = desc.backend == Backend::Vulkan;
#elif defined(RHI_WITH_SDLGPU)
        const bool needsVideo = desc.backend == Backend::Metal;
#endif
#if defined(RHI_WITH_SDLGPU)
        if (needsVideo && !SDL_Init(SDL_INIT_VIDEO))
        {
            printf("FAIL: SDL video: %s\n", SDL_GetError());
            return 1;
        }
#endif
        for (int i = 0; ok && i < 3; ++i) // devices can be created again after being destroyed
            ok = RunDevice(desc, frameCount);
#if defined(RHI_WITH_SDLGPU)
        if (needsVideo)
            SDL_Quit();
#endif
        printf(ok ? "PASS: device lifecycle on %s\n" : "FAIL: device lifecycle on %s\n", mode.c_str());
        return ok ? 0 : 1;
    }
#if defined(RHI_WITH_SDL3)
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        printf("FAIL: SDL video: %s\n", SDL_GetError());
        return 1;
    }
    SDL_WindowFlags api = desc.backend == Backend::OpenGL ? SDL_WINDOW_OPENGL :
                          desc.backend == Backend::Vulkan ? SDL_WINDOW_VULKAN : 0;
#if defined(RHI_TEST_SDLGPU_VULKAN)
    if (desc.backend == Backend::Vulkan)
        api = 0;
#endif
    for (int i = 0; ok && i < 3; ++i)
    {
        // Device creation that fails part way must release what it made before the window goes away.
        SDL_Window *plain = api ? SDL_CreateWindow("no graphics API", 64, 64, SDL_WINDOW_HIDDEN) : nullptr;
        if (plain)
        {
            desc.surface.window = plain;
            DevicePtr dev{ CreateDevice(desc), DestroyDevice };
            if (dev)
                dev.reset(); // some drivers accept it
            for (auto it = s_errors.begin(); it != s_errors.end();)
                it = it->find("Validation") == std::string::npos ? s_errors.erase(it) : it + 1; // the refusal itself
            SDL_DestroyWindow(plain);
            ok = CheckErrors("failed device creation");
        }
        SDL_Window *window = SDL_CreateWindow("RHI lifecycle test", 64, 64, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | api);
        if (!window)
        {
            printf("FAIL: SDL window: %s\n", SDL_GetError());
            ok = false;
            break;
        }
        desc.surface.window = window;
        ok = ok && RunDevice(desc, frameCount);
        SDL_DestroyWindow(window);
    }
    SDL_Quit();
#else
    ok = Fail("build with SDL=1 to use an SDL window");
#endif
    printf(ok ? "PASS: device lifecycle on %s\n" : "FAIL: device lifecycle on %s\n", mode.c_str());
    return ok ? 0 : 1;
}
