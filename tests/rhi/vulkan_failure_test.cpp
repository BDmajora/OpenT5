#include <gfx_rhi/rhi.h>
#include <gfx_d3d/r_device.h>

#include <vulkan/vulkan.h>
#include <dlfcn.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(RHI_WITH_SDL3)
#include <gfx_rhi/sdl/rhi_sdl.h>
#include <SDL3/SDL_init.h>
#endif

namespace
{
enum class Failure { None, DescriptorPool, Memory, BindImage, ImageView, BindBuffer, AcquireTimeout };
Failure pending = Failure::None;
bool disableD24 = false;
unsigned allocations = 0;
unsigned substituteImages = 0;
unsigned acquireAttempts = 0;

bool FailOnce(Failure failure)
{
    if (pending != failure)
        return false;
    pending = Failure::None;
    return true;
}

void Check(bool passed, const char *message)
{
    if (!passed)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkAcquireNextImageKHR(
    VkDevice device, VkSwapchainKHR swapchain, uint64_t timeout, VkSemaphore semaphore, VkFence fence, uint32_t *index)
{
    ++acquireAttempts;
    if (FailOnce(Failure::AcquireTimeout))
    {
        Check(timeout != UINT64_MAX, "swapchain acquisition has a finite wait");
        return VK_TIMEOUT;
    }
    static const auto acquire = reinterpret_cast<PFN_vkAcquireNextImageKHR>(dlsym(RTLD_NEXT, "vkAcquireNextImageKHR"));
    return acquire(device, swapchain, timeout, semaphore, fence, index);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateDescriptorPool(
    VkDevice device, const VkDescriptorPoolCreateInfo *info, const VkAllocationCallbacks *callbacks, VkDescriptorPool *pool)
{
    if (FailOnce(Failure::DescriptorPool))
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    static const auto create = reinterpret_cast<PFN_vkCreateDescriptorPool>(dlsym(RTLD_NEXT, "vkCreateDescriptorPool"));
    return create(device, info, callbacks, pool);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkAllocateMemory(
    VkDevice device, const VkMemoryAllocateInfo *info, const VkAllocationCallbacks *callbacks, VkDeviceMemory *memory)
{
    if (FailOnce(Failure::Memory))
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    static const auto allocate = reinterpret_cast<PFN_vkAllocateMemory>(dlsym(RTLD_NEXT, "vkAllocateMemory"));
    const auto result = allocate(device, info, callbacks, memory);
    if (result == VK_SUCCESS)
        ++allocations;
    return result;
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkFreeMemory(
    VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks *callbacks)
{
    static const auto release = reinterpret_cast<PFN_vkFreeMemory>(dlsym(RTLD_NEXT, "vkFreeMemory"));
    if (memory)
        --allocations;
    release(device, memory, callbacks);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkBindImageMemory(
    VkDevice device, VkImage image, VkDeviceMemory memory, VkDeviceSize offset)
{
    if (FailOnce(Failure::BindImage))
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    static const auto bind = reinterpret_cast<PFN_vkBindImageMemory>(dlsym(RTLD_NEXT, "vkBindImageMemory"));
    return bind(device, image, memory, offset);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateImageView(
    VkDevice device, const VkImageViewCreateInfo *info, const VkAllocationCallbacks *callbacks, VkImageView *view)
{
    if (FailOnce(Failure::ImageView))
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    static const auto create = reinterpret_cast<PFN_vkCreateImageView>(dlsym(RTLD_NEXT, "vkCreateImageView"));
    return create(device, info, callbacks, view);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkBindBufferMemory(
    VkDevice device, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize offset)
{
    if (FailOnce(Failure::BindBuffer))
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    static const auto bind = reinterpret_cast<PFN_vkBindBufferMemory>(dlsym(RTLD_NEXT, "vkBindBufferMemory"));
    return bind(device, buffer, memory, offset);
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFormatProperties(
    VkPhysicalDevice device, VkFormat format, VkFormatProperties *properties)
{
    static const auto get = reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties>(
        dlsym(RTLD_NEXT, "vkGetPhysicalDeviceFormatProperties"));
    get(device, format, properties);
    if (disableD24 && format == VK_FORMAT_D24_UNORM_S8_UINT)
        *properties = {};
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateImage(
    VkDevice device, const VkImageCreateInfo *info, const VkAllocationCallbacks *callbacks, VkImage *image)
{
    static const auto create = reinterpret_cast<PFN_vkCreateImage>(dlsym(RTLD_NEXT, "vkCreateImage"));
    Check(!disableD24 || info->format != VK_FORMAT_D24_UNORM_S8_UINT, "requested unavailable D24S8");
    const auto result = create(device, info, callbacks, image);
    if (disableD24 && result == VK_SUCCESS && info->format == VK_FORMAT_D32_SFLOAT_S8_UINT)
        ++substituteImages;
    return result;
}

#if defined(RHI_WITH_SDL3)
static void TestAcquireTimeout()
{
    Check(SDL_Init(SDL_INIT_VIDEO), "initialize the SDL window system");
    {
        rhi::SDLWindow window("swapchain timeout fixture", SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
        GfxDeviceDesc options;
        options.backend = rhi::Backend::Vulkan;
        options.width = options.height = 32;
        options.selectWindow = rhi::SDLWindow::Select;
        options.windowContext = &window;
        Check(Gfx_CreateDevice(options), "create a Vulkan window device");
        const auto firstFrame = Gfx_FrameIndex();
        const auto firstAttempt = acquireAttempts;
        pending = Failure::AcquireTimeout;
        Gfx_BeginScene();
        for (int draw = 0; draw < 8; ++draw)
            Gfx_Clear(rhi::CLEAR_COLOR, 0xFF00FF00, 1.0f, 0);
        Gfx_Present();
        Check(pending == Failure::None && acquireAttempts == firstAttempt + 1, "one acquire attempt for the skipped frame");
        Check(Gfx_FrameIndex() == firstFrame, "skip presentation when no image is available");
        Gfx_Clear(rhi::CLEAR_COLOR, 0xFF00FF00, 1.0f, 0);
        Gfx_Present();
        Check(Gfx_FrameIndex() == firstFrame + 1, "recover when the next frame can acquire an image");
        Gfx_DestroyDevice();
    }
    SDL_Quit();
    Check(allocations == 0, "timeout recovery did not leak Vulkan allocations");
    std::puts("PASS: Vulkan swapchain acquire timeout and recovery");
}
#endif

int main(int argc, char **argv)
{
#if defined(RHI_WITH_SDL3)
    if (argc == 2 && std::strcmp(argv[1], "--window") == 0)
    {
        TestAcquireTimeout();
        return 0;
    }
#endif
    using namespace rhi;
    DeviceDesc desc;
    desc.surface.headless = true;
    desc.surface.width = desc.surface.height = 32;
    for (Failure failure : {Failure::DescriptorPool, Failure::Memory, Failure::BindImage, Failure::ImageView, Failure::BindBuffer})
    {
        pending = failure;
        Check(!CreateDevice(desc), "partially initialized Vulkan device was returned");
        Check(pending == Failure::None, "fault was not injected");
        Check(allocations == 0, "allocation leaked during initialization");
    }

    auto *device = CreateDevice(desc);
    Check(device != nullptr, "create a device after failures");
    const auto initialAllocations = allocations;
    TextureDesc largeTexture;
    largeTexture.width = largeTexture.height = 4096;
    BufferDesc largeBuffer;
    largeBuffer.size = 48ull << 20;
    largeBuffer.usage = BUFFER_VERTEX;
    pending = Failure::BindImage;
    Check(!device->CreateTexture(largeTexture) && allocations == initialAllocations, "clean up a failed image bind");
    pending = Failure::ImageView;
    Check(!device->CreateTexture(largeTexture) && allocations == initialAllocations, "clean up a failed image view");
    pending = Failure::BindBuffer;
    Check(!device->CreateBuffer(largeBuffer) && allocations == initialAllocations, "clean up a failed buffer bind");
    Check(device->CreateTexture(largeTexture) && device->CreateBuffer(largeBuffer), "retry large allocations");
    Check(allocations >= initialAllocations + 2, "resources used dedicated allocations");

    if (device->Caps().supportsTimestampQueries)
    {
        Check(device->BeginFrame(), "start the query-lifetime frame");
        auto query = device->CreateQuery(false);
        Check(static_cast<bool>(query), "allocate timestamp");
        device->EndQuery(query);
        device->DestroyQuery(query);
        query = device->CreateQuery(false);
        Check(static_cast<bool>(query), "allocate another timestamp while the first is in flight");
        device->EndQuery(query);
        device->EndQuery(query);
        uint64_t timestamp = 0;
        Check(device->GetQueryResult(query, &timestamp, true) && timestamp, "read the most recent timestamp result");
        device->DestroyQuery(query);
        device->EndFrame();
        device->WaitIdle();

        std::vector<Query> queries;
        for (unsigned i = 0; i < 4096; ++i)
        {
            query = device->CreateQuery(false);
            Check(static_cast<bool>(query), "allocate all available query slots");
            queries.push_back(query);
        }
        Check(!device->CreateQuery(false), "report exhaustion at the end of the query pool");
        device->DestroyQuery(queries.back());
        queries.back() = device->CreateQuery(false);
        Check(static_cast<bool>(queries.back()), "reuse a released query slot");
        for (Query handle : queries)
            device->DestroyQuery(handle);
    }

    const bool d32s8 = device->Caps().formatSupported[static_cast<unsigned>(Format::D32_FLOAT_S8_UINT)];
    DestroyDevice(device);
    Check(allocations == 0, "live dedicated allocations leaked on device destruction");

    if (d32s8)
    {
        disableD24 = true;
        GfxDeviceDesc options;
        options.backend = Backend::Vulkan;
        options.headless = true;
        options.width = options.height = 32;
        Check(Gfx_CreateDevice(options), "create engine graphics device without D24S8");
        auto *depth = Gfx_CreateDepthStencil(32, 32, GFX_FORMAT_D24S8, 1);
        auto *sampled = Gfx_CreateTexture(TextureType::Tex2D, 32, 32, 1, 1, GFX_FORMAT_INTZ, GFX_USAGE_DEPTHSTENCIL);
        Check(depth && sampled && substituteImages == 2, "substitute D32S8 for both depth attachment types");
        Gfx_SetDepthStencil(depth);
        Gfx_Clear(CLEAR_DEPTH | CLEAR_STENCIL, 0, 0.5f, 9);
        Gfx_Present();
        Gfx_Release(sampled);
        Gfx_Release(depth);
        Gfx_DestroyDevice();
        Check(allocations == 0, "depth fallback allocations leaked");
    }
    else
        std::puts("SKIP: adapter cannot sample from D32S8");
    std::puts("PASS: Vulkan initialization, allocation recovery and depth/stencil format selection");
}
