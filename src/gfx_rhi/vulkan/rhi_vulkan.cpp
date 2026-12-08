// rhi_vulkan.cpp - the Vulkan backend (default on every platform with a Vulkan driver, MoltenVK included).
//
// Vulkan 1.1+ with dynamic rendering (core 1.3 or VK_KHR_dynamic_rendering) and host query reset (core 1.2 or
// VK_EXT_host_query_reset). One graphics queue, kFrames frames in flight. Choices made for the D3D9 front end:
//  - D3D9 conventions: a negative-height viewport gives D3D's y-up clip space; front faces are clockwise.
//  - Render-target / depth textures live in VK_IMAGE_LAYOUT_GENERAL (they are sampled and rendered in the same
//    frame, sometimes different mips at once); a full memory barrier follows every render pass.
//  - Uploads, copies and blits are recorded in order with the draws: an open render pass is suspended around them.
//  - Dynamic buffers are host-visible and split into slices; a discard moves to a slice the GPU is done with
//    (growing the buffer when all are in flight), so D3DLOCK_DISCARD never stalls.
//  - Shader constants and descriptor sets come from per-frame rings / pools.
#include "../rhi.h"
#include "../shader/glsl_to_spirv.h"
#include "../pipeline_store.h"
#include "device_selection.h"

#include <vulkan/vulkan.h>
#if defined(RHI_WITH_SDL3)
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#endif

#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rhi
{

static const char *VkResultName(VkResult r)
{
    switch (r)
    {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    default: return "VkResult";
    }
}

static bool CheckResult(VkResult result, const char *operation)
{
    if (result < 0)
        Log(2, "%s failed: %s (%d)", operation, VkResultName(result), (int)result);
    return result >= 0;
}

#define VK_CHECK(expr) CheckResult((expr), #expr)

static const uint32_t kFrames = 2;
static constexpr uint32_t kQueriesPerPool = 4096;
static const VkDeviceSize kBlockSize = 64ull << 20;
static const VkDeviceSize kRingChunk = 8ull << 20;

// ---- format mapping -----------------------------------------------------------------------------------------------
struct VkFormatMap
{
    VkFormat format;
    VkComponentMapping swizzle;
};

static VkFormatMap MapFormat(Format f)
{
    const VkComponentMapping id = { VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY };
    const VkComponentSwizzle R = VK_COMPONENT_SWIZZLE_R, G = VK_COMPONENT_SWIZZLE_G, O = VK_COMPONENT_SWIZZLE_ONE, Z = VK_COMPONENT_SWIZZLE_ZERO;
    switch (f)
    {
    case Format::R8_UNORM: return { VK_FORMAT_R8_UNORM, id };
    case Format::RG8_UNORM: return { VK_FORMAT_R8G8_UNORM, id };
    case Format::RGBA8_UNORM: return { VK_FORMAT_R8G8B8A8_UNORM, id };
    case Format::RGBA8_SRGB: return { VK_FORMAT_R8G8B8A8_SRGB, id };
    case Format::BGRA8_UNORM: return { VK_FORMAT_B8G8R8A8_UNORM, id };
    case Format::BGRA8_SRGB: return { VK_FORMAT_B8G8R8A8_SRGB, id };
    case Format::BGRX8_UNORM: return { VK_FORMAT_B8G8R8A8_UNORM, { VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, O } };
    case Format::R16_UNORM: return { VK_FORMAT_R16_UNORM, id };
    case Format::RG16_UNORM: return { VK_FORMAT_R16G16_UNORM, id };
    case Format::RGBA16_UNORM: return { VK_FORMAT_R16G16B16A16_UNORM, id };
    case Format::B5G6R5_UNORM: return { VK_FORMAT_R5G6B5_UNORM_PACK16, id };
    case Format::B5G5R5A1_UNORM: return { VK_FORMAT_A1R5G5B5_UNORM_PACK16, id };
    case Format::B4G4R4A4_UNORM: return { VK_FORMAT_A4R4G4B4_UNORM_PACK16, id };
    case Format::RGB10A2_UNORM: return { VK_FORMAT_A2B10G10R10_UNORM_PACK32, id };
    case Format::BGR10A2_UNORM: return { VK_FORMAT_A2R10G10B10_UNORM_PACK32, id };
    case Format::RG8_SNORM: return { VK_FORMAT_R8G8_SNORM, id };
    case Format::RGBA8_SNORM: return { VK_FORMAT_R8G8B8A8_SNORM, id };
    case Format::RG16_SNORM: return { VK_FORMAT_R16G16_SNORM, id };
    case Format::R16_FLOAT: return { VK_FORMAT_R16_SFLOAT, id };
    case Format::RG16_FLOAT: return { VK_FORMAT_R16G16_SFLOAT, id };
    case Format::RGBA16_FLOAT: return { VK_FORMAT_R16G16B16A16_SFLOAT, id };
    case Format::R32_FLOAT: return { VK_FORMAT_R32_SFLOAT, id };
    case Format::RG32_FLOAT: return { VK_FORMAT_R32G32_SFLOAT, id };
    case Format::RGBA32_FLOAT: return { VK_FORMAT_R32G32B32A32_SFLOAT, id };
    case Format::R11G11B10_FLOAT: return { VK_FORMAT_B10G11R11_UFLOAT_PACK32, id };
    case Format::R8_UINT: return { VK_FORMAT_R8_UINT, id };
    case Format::R16_UINT: return { VK_FORMAT_R16_UINT, id };
    case Format::R32_UINT: return { VK_FORMAT_R32_UINT, id };
    case Format::BC1_UNORM: return { VK_FORMAT_BC1_RGBA_UNORM_BLOCK, id };
    case Format::BC1_SRGB: return { VK_FORMAT_BC1_RGBA_SRGB_BLOCK, id };
    case Format::BC2_UNORM: return { VK_FORMAT_BC2_UNORM_BLOCK, id };
    case Format::BC2_SRGB: return { VK_FORMAT_BC2_SRGB_BLOCK, id };
    case Format::BC3_UNORM: return { VK_FORMAT_BC3_UNORM_BLOCK, id };
    case Format::BC3_SRGB: return { VK_FORMAT_BC3_SRGB_BLOCK, id };
    case Format::BC4_UNORM: return { VK_FORMAT_BC4_UNORM_BLOCK, id };
    case Format::BC5_UNORM: return { VK_FORMAT_BC5_UNORM_BLOCK, id };
    case Format::D16_UNORM: return { VK_FORMAT_D16_UNORM, id };
    case Format::D24_UNORM_S8_UINT: return { VK_FORMAT_D24_UNORM_S8_UINT, id };
    case Format::D32_FLOAT: return { VK_FORMAT_D32_SFLOAT, id };
    case Format::D32_FLOAT_S8_UINT: return { VK_FORMAT_D32_SFLOAT_S8_UINT, id };
    case Format::L8_UNORM: return { VK_FORMAT_R8_UNORM, { R, R, R, O } };
    case Format::A8_UNORM: return { VK_FORMAT_R8_UNORM, { Z, Z, Z, R } };
    case Format::L8A8_UNORM: return { VK_FORMAT_R8G8_UNORM, { R, R, R, G } };
    default: return { VK_FORMAT_UNDEFINED, id };
    }
}

static VkImageAspectFlags AspectOf(Format f)
{
    const FormatInfo &fi = GetFormatInfo(f);
    if (fi.depth)
        return VK_IMAGE_ASPECT_DEPTH_BIT | (fi.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
    return VK_IMAGE_ASPECT_COLOR_BIT;
}

static VkFormat MapVertexFormat(VertexFormat f)
{
    switch (f)
    {
    case VertexFormat::Float1: return VK_FORMAT_R32_SFLOAT;
    case VertexFormat::Float2: return VK_FORMAT_R32G32_SFLOAT;
    case VertexFormat::Float3: return VK_FORMAT_R32G32B32_SFLOAT;
    case VertexFormat::Float4: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case VertexFormat::UByte4N_BGRA: return VK_FORMAT_B8G8R8A8_UNORM;
    // D3D9 UBYTE4, SHORT2, SHORT4 and UDEC3 deliver the integers as floats (0..255, ...); the translated shaders declare float
    // inputs, so an integer (UINT/SINT) attribute format would feed them reinterpreted bits. *SCALED converts without normalising.
    case VertexFormat::UByte4: return VK_FORMAT_R8G8B8A8_USCALED;
    case VertexFormat::Short2: return VK_FORMAT_R16G16_SSCALED;
    case VertexFormat::Short4: return VK_FORMAT_R16G16B16A16_SSCALED;
    case VertexFormat::UByte4N: return VK_FORMAT_R8G8B8A8_UNORM;
    case VertexFormat::Short2N: return VK_FORMAT_R16G16_SNORM;
    case VertexFormat::Short4N: return VK_FORMAT_R16G16B16A16_SNORM;
    case VertexFormat::UShort2N: return VK_FORMAT_R16G16_UNORM;
    case VertexFormat::UShort4N: return VK_FORMAT_R16G16B16A16_UNORM;
    case VertexFormat::UDec3: return VK_FORMAT_A2B10G10R10_USCALED_PACK32;
    case VertexFormat::Dec3N: return VK_FORMAT_A2B10G10R10_SNORM_PACK32;
    case VertexFormat::Half2: return VK_FORMAT_R16G16_SFLOAT;
    case VertexFormat::Half4: return VK_FORMAT_R16G16B16A16_SFLOAT;
    }
    return VK_FORMAT_UNDEFINED;
}

static VkCompareOp MapCompare(CompareFunc f) { return (VkCompareOp)(int)f; } // same order as VkCompareOp

static VkBlendFactor MapBlend(BlendFactor f)
{
    switch (f)
    {
    case BlendFactor::Zero: return VK_BLEND_FACTOR_ZERO;
    case BlendFactor::One: return VK_BLEND_FACTOR_ONE;
    case BlendFactor::SrcColor: return VK_BLEND_FACTOR_SRC_COLOR;
    case BlendFactor::InvSrcColor: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case BlendFactor::SrcAlpha: return VK_BLEND_FACTOR_SRC_ALPHA;
    case BlendFactor::InvSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DstAlpha: return VK_BLEND_FACTOR_DST_ALPHA;
    case BlendFactor::InvDstAlpha: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case BlendFactor::DstColor: return VK_BLEND_FACTOR_DST_COLOR;
    case BlendFactor::InvDstColor: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case BlendFactor::SrcAlphaSat: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    case BlendFactor::BlendFactor_: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case BlendFactor::InvBlendFactor: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    }
    return VK_BLEND_FACTOR_ONE;
}

static VkBlendOp MapBlendOp(BlendOp o)
{
    switch (o)
    {
    case BlendOp::Add: return VK_BLEND_OP_ADD;
    case BlendOp::Subtract: return VK_BLEND_OP_SUBTRACT;
    case BlendOp::RevSubtract: return VK_BLEND_OP_REVERSE_SUBTRACT;
    case BlendOp::Min: return VK_BLEND_OP_MIN;
    case BlendOp::Max: return VK_BLEND_OP_MAX;
    }
    return VK_BLEND_OP_ADD;
}

static VkStencilOp MapStencilOp(StencilOp o) { return (VkStencilOp)(int)o; } // Keep..Decr match VK_STENCIL_OP_*

static VkSamplerAddressMode MapAddress(AddressMode m)
{
    switch (m)
    {
    case AddressMode::Wrap: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case AddressMode::Mirror: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case AddressMode::Clamp: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case AddressMode::Border: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    case AddressMode::MirrorOnce: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    }
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
}

// ---- handle pools -------------------------------------------------------------------------------------------------
template <class T> struct Pool
{
    std::vector<T> items{ T{} }; // id 0 is "none"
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
    T *Get(uint32_t id) { return id && id < items.size() ? &items[id] : nullptr; }
    uint32_t Live() const { return (uint32_t)(items.size() - 1 - freeIds.size()); }
    void Remove(uint32_t id)
    {
        if (id && id < items.size())
        {
            items[id] = T{};
            freeIds.push_back(id);
        }
    }
};

// ---- memory -------------------------------------------------------------------------------------------------------
struct Allocation
{
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    VkDeviceSize size = 0;
    uint8_t *mapped = nullptr;
    int32_t block = -1; // -1: dedicated
};

class VkMemory
{
  public:
    void Init(VkPhysicalDevice phys, VkDevice dev)
    {
        m_dev = dev;
        vkGetPhysicalDeviceMemoryProperties(phys, &m_props);
    }

    void Shutdown()
    {
        for (Block &b : m_blocks)
            if (b.memory)
                vkFreeMemory(m_dev, b.memory, nullptr);
        m_blocks.clear();
    }

    bool Alloc(const VkMemoryRequirements &req, VkMemoryPropertyFlags want, Allocation *out, bool optimalImage = false)
    {
        int type = FindType(req.memoryTypeBits, want);
        if (type < 0 && (want & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            type = FindType(req.memoryTypeBits, want & ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type < 0)
        {
            Log(2, "no Vulkan memory type for 0x%x", (unsigned)want);
            return false;
        }
        const bool host = (m_props.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
        if (req.size > kBlockSize / 2)
            return Dedicated(req.size, type, host, out);
        for (size_t i = 0; i < m_blocks.size(); ++i)
        {
            // Linear buffers and optimal images must occupy separate bufferImageGranularity pages.
            if (m_blocks[i].type != type || m_blocks[i].optimalImage != optimalImage)
                continue;
            if (SubAlloc(m_blocks[i], (int32_t)i, req, out))
                return true;
        }
        Block b;
        b.type = type;
        b.optimalImage = optimalImage;
        b.size = kBlockSize;
        if (!AllocMemory(kBlockSize, type, host, &b.memory, &b.mapped))
            return false;
        b.free.push_back({ 0, kBlockSize });
        m_blocks.push_back(b);
        return SubAlloc(m_blocks.back(), (int32_t)m_blocks.size() - 1, req, out);
    }

    void Free(Allocation &a)
    {
        if (!a.memory)
            return;
        if (a.block < 0)
        {
            vkFreeMemory(m_dev, a.memory, nullptr);
            --m_dedicatedCount;
            m_dedicatedBytes -= a.size;
        }
        else
        {
            Block &b = m_blocks[a.block];
            b.free.push_back({ a.offset, a.size });
            std::sort(b.free.begin(), b.free.end(), [](const Range &x, const Range &y) { return x.offset < y.offset; });
            std::vector<Range> merged;
            for (const Range &r : b.free)
            {
                if (!merged.empty() && merged.back().offset + merged.back().size == r.offset)
                    merged.back().size += r.size;
                else
                    merged.push_back(r);
            }
            b.free.swap(merged);
        }
        a = Allocation{};
    }

    void Stats(DeviceStats &st) const
    {
        st.memoryBlocks = (uint32_t)m_blocks.size();
        for (const Block &b : m_blocks)
        {
            st.memoryBlockBytes += b.size;
            for (const Range &r : b.free)
                st.memoryBlockFreeBytes += r.size;
        }
        st.dedicatedAllocations = m_dedicatedCount;
        st.dedicatedBytes = m_dedicatedBytes;
    }

    uint64_t DeviceLocalBytes() const
    {
        uint64_t total = 0;
        for (uint32_t i = 0; i < m_props.memoryHeapCount; ++i)
            if (m_props.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                total += m_props.memoryHeaps[i].size;
        return total;
    }

  private:
    struct Range { VkDeviceSize offset, size; };
    struct Block
    {
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        uint8_t *mapped = nullptr;
        int type = -1;
        bool optimalImage = false;
        std::vector<Range> free;
    };

    int FindType(uint32_t bits, VkMemoryPropertyFlags want) const
    {
        for (uint32_t i = 0; i < m_props.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (m_props.memoryTypes[i].propertyFlags & want) == want)
                return (int)i;
        return -1;
    }

    bool AllocMemory(VkDeviceSize size, int type, bool host, VkDeviceMemory *mem, uint8_t **mapped)
    {
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = size;
        ai.memoryTypeIndex = (uint32_t)type;
        VkResult r = vkAllocateMemory(m_dev, &ai, nullptr, mem);
        if (r != VK_SUCCESS)
        {
            Log(2, "vkAllocateMemory(%llu) failed: %s", (unsigned long long)size, VkResultName(r));
            return false;
        }
        *mapped = nullptr;
        if (host)
        {
            r = vkMapMemory(m_dev, *mem, 0, VK_WHOLE_SIZE, 0, (void **)mapped);
            if (r != VK_SUCCESS)
            {
                Log(2, "vkMapMemory(%llu) failed: %s", (unsigned long long)size, VkResultName(r));
                vkFreeMemory(m_dev, *mem, nullptr);
                *mem = VK_NULL_HANDLE;
                return false;
            }
        }
        return true;
    }

    bool Dedicated(VkDeviceSize size, int type, bool host, Allocation *out)
    {
        Allocation a;
        if (!AllocMemory(size, type, host, &a.memory, &a.mapped))
            return false;
        a.size = size;
        a.block = -1;
        *out = a;
        ++m_dedicatedCount;
        m_dedicatedBytes += size;
        return true;
    }

    bool SubAlloc(Block &b, int32_t index, const VkMemoryRequirements &req, Allocation *out)
    {
        for (size_t i = 0; i < b.free.size(); ++i)
        {
            Range &r = b.free[i];
            const VkDeviceSize aligned = (r.offset + req.alignment - 1) / req.alignment * req.alignment;
            const VkDeviceSize pad = aligned - r.offset;
            if (r.size < pad + req.size)
                continue;
            out->memory = b.memory;
            out->offset = aligned;
            out->size = req.size;
            out->mapped = b.mapped ? b.mapped + aligned : nullptr;
            out->block = index;
            const Range before = { r.offset, pad };
            const Range after = { aligned + req.size, r.size - pad - req.size };
            b.free.erase(b.free.begin() + (ptrdiff_t)i);
            if (after.size)
                b.free.insert(b.free.begin() + (ptrdiff_t)i, after);
            if (before.size)
                b.free.insert(b.free.begin() + (ptrdiff_t)i, before);
            // the allocation's real extent includes the alignment padding it took from the range
            out->offset = aligned;
            return true;
        }
        return false;
    }

    VkDevice m_dev = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties m_props = {};
    std::vector<Block> m_blocks;
    uint32_t m_dedicatedCount = 0;
    uint64_t m_dedicatedBytes = 0;
};

// ---- objects ------------------------------------------------------------------------------------------------------
struct VkBufferObj
{
    VkBuffer buffer = VK_NULL_HANDLE;
    Allocation alloc;
    BufferDesc desc;
    // dynamic buffers: host-visible, `slices` copies of desc.size; `current` is the slice draws read
    uint32_t slices = 0;
    uint32_t current = 0;
    std::vector<uint64_t> sliceLastUse; // frame number that last read each slice
    VkDeviceSize sliceStride = 0;
};

struct VkTextureObj
{
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE; // sampled view (swizzled)
    Allocation alloc;
    TextureDesc desc;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    std::unordered_map<uint32_t, VkImageView> attachmentViews; // key: mip << 16 | slice
};

// Pipelines the game asked for in earlier runs are rebuilt on background threads at start (see pipeline_store.h); the
// driver's compiled code is kept beside them in driver-<vendor>-<device>.bin (VkPipelineCache data).
struct VkShaderObj
{
    VkShaderModule module = VK_NULL_HANDLE;
    ShaderStage stage = ShaderStage::Vertex;
    ModuleId id;
};

struct VkPipelineObj
{
    VkPipeline pipeline = VK_NULL_HANDLE;
};

struct VkQueryObj
{
    bool occlusion = true;
    uint32_t index = 0;
    uint64_t submittedFrame = 0;
    bool active = false;
    bool hasResult = false;
};

struct DeferredDelete
{
    uint64_t frame;
    VkBuffer buffer;
    VkImage image;
    VkImageView view;
    VkPipeline pipeline;
    VkShaderModule module;
    VkSampler sampler;
    Allocation alloc;
    uint32_t queryIndex = UINT32_MAX;
    bool occlusionQuery = false;
};

class VulkanDevice final : public Device
{
  public:
    bool Init(const DeviceDesc &desc);
    ~VulkanDevice() override;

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
    void GetSwapchainSize(uint32_t *width, uint32_t *height) const override
    {
        *width = m_extent.width;
        *height = m_extent.height;
    }
    Format SwapchainFormat() const override { return m_swapFormat; }
    void SetPresentAspect(float aspect) override { m_presentAspect = aspect; }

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

    void WaitIdle() override;
    void GetStats(DeviceStats &stats) const override
    {
        stats = DeviceStats{};
        stats.buffers = m_buffers.Live();
        stats.textures = m_textures.Live();
        stats.samplers = m_samplers.Live();
        stats.shaders = m_shaders.Live();
        stats.pipelines = m_pipelines.Live();
        const PipelineStoreStats store = m_store.Stats();
        stats.pipelinesPrebuilt = store.held;
        stats.pipelinesRecorded = store.recorded;
        stats.pipelinePrebuildHits = store.hits;
        stats.pipelinePrebuildBusy = store.busy;
        stats.queries = m_queries.Live();
        stats.deferredDeletes = (uint32_t)m_deferred.size();
        for (const Frame &f : m_frames)
        {
            stats.descriptorPools += (uint32_t)f.descPools.size();
            for (const Ring *ring : { &f.constants, &f.staging })
                for (const auto &chunk : ring->chunks)
                    stats.ringBytes += chunk.second.size;
        }
        m_mem.Stats(stats);
    }

  private:
    struct Ring
    {
        std::vector<std::pair<VkBuffer, Allocation>> chunks;
        size_t chunk = 0;
        VkDeviceSize offset = 0;
    };
    struct Frame
    {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore acquired = VK_NULL_HANDLE;
        // A frame draws from as many descriptor pools as it needs; they are reused from the first one every frame.
        std::vector<VkDescriptorPool> descPools;
        size_t descPool = 0; // the pool being allocated from
        Ring constants;
        Ring staging;
        uint64_t number = 0;
    };
    struct RingSpan
    {
        VkBuffer buffer;
        VkDeviceSize offset;
        uint8_t *ptr;
    };

    bool CreateInstance(const DeviceDesc &desc);
    void DestroyInstance();
    bool PickDevice(const DeviceDesc &desc);
    bool CreateSwapchain(uint32_t width, uint32_t height, bool vsync);
    void DestroySwapchain();
    bool CreateOffscreenBackbuffer(uint32_t width, uint32_t height);
    RingSpan RingAlloc(Ring &ring, VkDeviceSize size, VkDeviceSize align, VkBufferUsageFlags usage);
    void RingReset(Ring &ring) { ring.chunk = 0; ring.offset = 0; }
    void RingDestroy(Ring &ring);
    bool MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer *buf, Allocation *alloc);
    bool UploadTexture(Texture texture, const TextureRegion &region, const void *data, uint32_t rowPitch);
    VkImageView AttachmentView(VkTextureObj &t, uint32_t mip, uint32_t slice);
    void ClearNewAttachment(VkTextureObj &t);
    void Transition(VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to);
    void TransitionTexture(VkTextureObj &t, VkImageLayout to);
    void SuspendPass();
    void ResumePass();
    bool BindForDraw();
    VkDescriptorPool CreateDescriptorPool();
    VkDescriptorSet AllocateDescriptorSet(Frame &f);
    void Defer(const DeferredDelete &d);
    void FlushDeferred(uint64_t completedFrame);
    uint32_t TakeQueryIndex(bool occlusion);
    void ReleaseQueryIndex(const VkQueryObj &query);
    bool PrepareQuery(VkQueryObj &query);
    void ImmediateSubmitAndWait();
    VkImage BackbufferImage(VkImageLayout **layout);
    uint64_t CompletedFrame() const { return m_frameNumber >= kFrames ? m_frameNumber - kFrames : 0; }

    DeviceCaps m_caps;
    VkInstance m_instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
    VkPhysicalDevice m_phys = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties m_props = {};
    VkDevice m_dev = VK_NULL_HANDLE;
    uint32_t m_queueFamily = 0;
    VkQueue m_queue = VK_NULL_HANDLE;
    VkMemory m_mem;
    PFN_vkCmdBeginRenderingKHR m_cmdBeginRendering = nullptr;
    PFN_vkCmdEndRenderingKHR m_cmdEndRendering = nullptr;
    PFN_vkResetQueryPool m_resetQueryPool = nullptr;

    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    std::vector<VkImage> m_swapImages;
    std::vector<VkImageLayout> m_swapLayouts;
    std::vector<VkImageView> m_swapViews;
    std::vector<VkSemaphore> m_swapRendered; // by image: presentation holds it until that image is acquired again
    VkFormat m_swapVkFormat = VK_FORMAT_B8G8R8A8_UNORM;
    Format m_swapFormat = Format::BGRA8_UNORM;
    VkExtent2D m_extent = { 0, 0 };     // the back buffer's size: the one asked for, whatever the window's
    VkExtent2D m_swapExtent = { 0, 0 }; // the swap chain's size: the window's
    VkExtent2D m_windowPixels = { 0, 0 };
    bool m_drawOffscreen = false;       // render into an owned image, then blit to the window
    bool m_retainBackbuffer = false;
    void *m_window = nullptr;           // SDL_Window
    float m_presentAspect = 0;          // the picture's shape on a window of another size; 0 fills it
    bool Offscreen() const { return m_headless || m_drawOffscreen; }
    VkExtent2D WindowPixels(uint32_t width, uint32_t height) const;
    void ScaleToWindow();
    bool m_vsync = true;
    bool m_swapReadable = false;
    uint32_t m_requestedWidth = 0, m_requestedHeight = 0;
    bool m_headless = false;
    uint32_t m_imageIndex = 0;
    Texture m_offscreen;

    Frame m_frames[kFrames];
    uint32_t m_frameIndex = 0;
    uint64_t m_frameNumber = 0;
    bool m_inFrame = false;
    bool m_acquireWaited = false;
    VkCommandBuffer m_cmd = VK_NULL_HANDLE;

    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipelineCache m_pipelineCache = VK_NULL_HANDLE;
    std::string m_shaderCacheDirectory;

    PipelineStore m_store;
    std::filesystem::path m_driverCachePath;
    size_t m_driverCacheSavedBytes = 0;
    std::mutex m_driverCacheSaveMutex;
    void OpenPipelineStore(const DeviceDesc &desc);
    void ClosePipelineStore();
    void PrebuildPipelines(PipelineStore &store);
    void SaveDriverCache();
    void ReportPrebuild();
    VkPipeline BuildPipeline(const PipelineDesc &desc, VkShaderModule vs, VkShaderModule ps, bool log) const;
    VkQueryPool m_occlusionPool = VK_NULL_HANDLE;
    VkQueryPool m_timestampPool = VK_NULL_HANDLE;
    uint32_t m_nextOcclusion = 0, m_nextTimestamp = 0;
    std::vector<uint32_t> m_freeOcclusion, m_freeTimestamp;

    Pool<VkBufferObj> m_buffers;
    Pool<VkTextureObj> m_textures;
    Pool<VkSampler> m_samplers;
    std::vector<std::pair<SamplerDesc, uint32_t>> m_samplerCache;
    Pool<VkShaderObj> m_shaders;
    Pool<VkPipelineObj> m_pipelines;
    Pool<VkQueryObj> m_queries;
    std::vector<DeferredDelete> m_deferred;
    Texture m_dummyTex2D, m_dummyTexCube, m_dummyTex3D;
    VkSampler m_dummySampler = VK_NULL_HANDLE;

    // render pass state
    bool m_inPass = false;
    bool m_passSuspended = false;
    RenderPassDesc m_pass;
    VkExtent2D m_passExtent = { 0, 0 };

    // draw state
    Pipeline m_pipeline;
    VkViewport m_viewport = {};
    VkRect2D m_scissor = {};
    uint8_t m_stencilRef = 0;
    float m_blendConst[4] = {};
    struct StreamBinding { Buffer buffer; uint64_t offset; uint32_t stride; } m_streams[RHI_MAX_VERTEX_STREAMS] = {};
    Buffer m_indexBuffer;
    uint64_t m_indexOffset = 0;
    bool m_index32 = false;
    std::vector<uint8_t> m_constData[2];
    bool m_constDirty[2] = { true, true };
    VkDeviceSize m_constOffset[2] = {};
    VkBuffer m_constBuffer[2] = {};
    struct TexBinding { Texture texture; Sampler sampler; } m_psTex[RHI_MAX_PS_SAMPLERS] = {}, m_vsTex[RHI_MAX_VS_SAMPLERS] = {};
    bool m_bindingsDirty = true;
    bool m_stateDirty = true;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
};

// ---- init ---------------------------------------------------------------------------------------------------------
static VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
                                                    const VkDebugUtilsMessengerCallbackDataEXT *data, void *)
{
    Log(severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ? 2 : 1, "vulkan: %s", data->pMessage);
    return VK_FALSE;
}

bool VulkanDevice::CreateInstance(const DeviceDesc &desc)
{
    uint32_t apiVersion = VK_API_VERSION_1_0;
    if (auto enumVersion = (PFN_vkEnumerateInstanceVersion)vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"))
        enumVersion(&apiVersion);
    std::vector<const char *> exts;
#if defined(RHI_WITH_SDL3)
    if (!desc.surface.headless && desc.surface.window)
    {
        Uint32 n = 0;
        const char *const *sdlExts = SDL_Vulkan_GetInstanceExtensions(&n);
        if (!sdlExts)
        {
            Log(2, "SDL_Vulkan_GetInstanceExtensions: %s", SDL_GetError());
            return false;
        }
        for (Uint32 i = 0; i < n; ++i)
            exts.push_back(sdlExts[i]);
    }
#endif
    uint32_t availCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &availCount, nullptr);
    std::vector<VkExtensionProperties> avail(availCount);
    vkEnumerateInstanceExtensionProperties(nullptr, &availCount, avail.data());
    auto has = [&](const char *name) {
        for (auto &e : avail)
            if (!strcmp(e.extensionName, name))
                return true;
        return false;
    };
    const bool debugUtils = desc.debug && has(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (debugUtils)
        exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    VkInstanceCreateFlags flags = 0;
    if (has(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) // MoltenVK lists its devices only with this
    {
        exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    if (has(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME) && apiVersion < VK_API_VERSION_1_1)
        exts.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);

    std::vector<const char *> layers;
    if (desc.debug)
    {
        uint32_t lc = 0;
        vkEnumerateInstanceLayerProperties(&lc, nullptr);
        std::vector<VkLayerProperties> lp(lc);
        vkEnumerateInstanceLayerProperties(&lc, lp.data());
        for (auto &l : lp)
            if (!strcmp(l.layerName, "VK_LAYER_KHRONOS_validation"))
                layers.push_back("VK_LAYER_KHRONOS_validation");
    }

    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.apiVersion = apiVersion >= VK_API_VERSION_1_3 ? VK_API_VERSION_1_3 : apiVersion;
    VkInstanceCreateInfo ci = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ci.flags = flags;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = (uint32_t)exts.size();
    ci.ppEnabledExtensionNames = exts.data();
    ci.enabledLayerCount = (uint32_t)layers.size();
    ci.ppEnabledLayerNames = layers.data();
    VkResult r = vkCreateInstance(&ci, nullptr, &m_instance);
    if (r != VK_SUCCESS)
    {
        Log(2, "vkCreateInstance failed: %s", VkResultName(r));
        return false;
    }
    if (debugUtils)
    {
        auto create = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(m_instance, "vkCreateDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerCreateInfoEXT mi = { VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
        mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
        mi.pfnUserCallback = DebugCallback;
        if (create)
            create(m_instance, &mi, nullptr, &m_messenger);
    }
    return true;
}

bool VulkanDevice::PickDevice(const DeviceDesc &desc)
{
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(m_instance, &n, nullptr);
    std::vector<VkPhysicalDevice> devs(n);
    vkEnumeratePhysicalDevices(m_instance, &n, devs.data());
    auto extensions = [](VkPhysicalDevice d) {
        uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(d, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> ext(en);
        vkEnumerateDeviceExtensionProperties(d, nullptr, &en, ext.data());
        return ext;
    };
    auto contains = [](const std::vector<VkExtensionProperties> &ext, const char *name) {
        for (auto &e : ext)
            if (!strcmp(e.extensionName, name))
                return true;
        return false;
    };
    std::vector<VulkanAdapter> adapters(n);
    for (uint32_t d = 0; d < n; ++d)
    {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devs[d], &p);
        const std::vector<VkExtensionProperties> ext = extensions(devs[d]);
        VulkanAdapter &a = adapters[d];
        a.type = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? VulkanAdapterType::Discrete :
                 p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? VulkanAdapterType::Integrated : VulkanAdapterType::Other;
        a.preferred = desc.preferredAdapter && strstr(p.deviceName, desc.preferredAdapter);
        a.api11 = p.apiVersion >= VK_API_VERSION_1_1;
        a.dynamicRendering = p.apiVersion >= VK_API_VERSION_1_3 || contains(ext, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(devs[d], &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(devs[d], &qn, qf.data());
        a.queues.resize(qn);
        for (uint32_t i = 0; i < qn; ++i)
        {
            a.queues[i].graphics = (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            VkBool32 present = VK_FALSE;
            if (m_surface && vkGetPhysicalDeviceSurfaceSupportKHR(devs[d], i, m_surface, &present) == VK_SUCCESS)
                a.queues[i].present = present != VK_FALSE;
        }
        // formats and modes may only be asked of a device that supports the surface
        if (m_surface && contains(ext, VK_KHR_SWAPCHAIN_EXTENSION_NAME) && VulkanQueueFor(a, true) >= 0)
        {
            uint32_t formats = 0, modes = 0;
            a.swapchain = vkGetPhysicalDeviceSurfaceFormatsKHR(devs[d], m_surface, &formats, nullptr) == VK_SUCCESS && formats &&
                          vkGetPhysicalDeviceSurfacePresentModesKHR(devs[d], m_surface, &modes, nullptr) == VK_SUCCESS && modes;
        }
    }
    const VulkanSelection selection = SelectVulkanAdapter(adapters, m_surface != VK_NULL_HANDLE);
    if (selection.skipped >= 0)
    {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devs[(size_t)selection.skipped], &p);
        Log(1, "%s cannot present to this window", p.deviceName);
    }
    if (selection.adapter < 0)
    {
        Log(2, m_surface ? "no Vulkan 1.1 device with dynamic rendering can present to this window" :
                           "no Vulkan 1.1 device with dynamic rendering");
        return false;
    }
    m_phys = devs[(size_t)selection.adapter];
    m_queueFamily = selection.queueFamily;
    vkGetPhysicalDeviceProperties(m_phys, &m_props);
    uint32_t qn = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(m_phys, &qn, nullptr);
    std::vector<VkQueueFamilyProperties> qf(qn);
    vkGetPhysicalDeviceQueueFamilyProperties(m_phys, &qn, qf.data());
    m_caps.supportsTimestampQueries = qf[m_queueFamily].timestampValidBits > 0 && m_props.limits.timestampComputeAndGraphics;

    const std::vector<VkExtensionProperties> ext = extensions(m_phys);
    auto has = [&](const char *name) { return contains(ext, name); };
    std::vector<const char *> exts;
    if (m_surface)
        exts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    const bool core13 = m_props.apiVersion >= VK_API_VERSION_1_3;
    const bool core12 = m_props.apiVersion >= VK_API_VERSION_1_2;
    if (!core13)
    {
        exts.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
        if (has(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME))
            exts.push_back(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME);
        if (has(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME))
            exts.push_back(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME);
    }
    if (!core12 && has(VK_EXT_HOST_QUERY_RESET_EXTENSION_NAME))
        exts.push_back(VK_EXT_HOST_QUERY_RESET_EXTENSION_NAME);
    if (has("VK_KHR_portability_subset"))
        exts.push_back("VK_KHR_portability_subset");

    VkPhysicalDeviceFeatures supported;
    vkGetPhysicalDeviceFeatures(m_phys, &supported);
    VkPhysicalDeviceFeatures features = {};
    features.samplerAnisotropy = supported.samplerAnisotropy;
    features.fillModeNonSolid = supported.fillModeNonSolid;
    features.textureCompressionBC = supported.textureCompressionBC;
    features.depthBiasClamp = supported.depthBiasClamp;
    features.occlusionQueryPrecise = supported.occlusionQueryPrecise;
    features.independentBlend = supported.independentBlend;
    m_caps.supportsBC = supported.textureCompressionBC != 0;

    VkPhysicalDeviceDynamicRenderingFeaturesKHR dyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR };
    dyn.dynamicRendering = VK_TRUE;
    VkPhysicalDeviceHostQueryResetFeaturesEXT hqr = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES_EXT };
    const bool hostQueryReset = core12 || has(VK_EXT_HOST_QUERY_RESET_EXTENSION_NAME);
    if (hostQueryReset)
    {
        VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
        f2.pNext = &hqr;
        vkGetPhysicalDeviceFeatures2(m_phys, &f2);
        if (hqr.hostQueryReset)
            dyn.pNext = &hqr;
    }

    const float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    qci.queueFamilyIndex = m_queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    dci.pNext = &dyn;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = (uint32_t)exts.size();
    dci.ppEnabledExtensionNames = exts.data();
    dci.pEnabledFeatures = &features;
    VkResult r = vkCreateDevice(m_phys, &dci, nullptr, &m_dev);
    if (r != VK_SUCCESS)
    {
        Log(2, "vkCreateDevice failed: %s", VkResultName(r));
        return false;
    }
    vkGetDeviceQueue(m_dev, m_queueFamily, 0, &m_queue);
    m_cmdBeginRendering = (PFN_vkCmdBeginRenderingKHR)vkGetDeviceProcAddr(m_dev, core13 ? "vkCmdBeginRendering" : "vkCmdBeginRenderingKHR");
    m_cmdEndRendering = (PFN_vkCmdEndRenderingKHR)vkGetDeviceProcAddr(m_dev, core13 ? "vkCmdEndRendering" : "vkCmdEndRenderingKHR");
    if (hqr.hostQueryReset)
        m_resetQueryPool = (PFN_vkResetQueryPool)vkGetDeviceProcAddr(m_dev, core12 ? "vkResetQueryPool" : "vkResetQueryPoolEXT");
    m_caps.supportsOcclusionQueries = m_resetQueryPool != nullptr;
    m_caps.supportsTimestampQueries &= m_resetQueryPool != nullptr;
    if (!m_cmdBeginRendering || !m_cmdEndRendering)
    {
        Log(2, "dynamic rendering entry points missing");
        return false;
    }
    m_mem.Init(m_phys, m_dev);

    m_caps.backend = Backend::Vulkan;
    snprintf(m_caps.adapterName, sizeof(m_caps.adapterName), "%.*s", (int)sizeof(m_caps.adapterName) - 1, m_props.deviceName);
    m_caps.vendorId = m_props.vendorID;
    m_caps.deviceId = m_props.deviceID;
    m_caps.softwareRenderer = m_props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
    m_caps.videoMemoryBytes = m_mem.DeviceLocalBytes();
    m_caps.maxTextureSize = m_props.limits.maxImageDimension2D;
    m_caps.maxAnisotropy = features.samplerAnisotropy ? (uint32_t)m_props.limits.maxSamplerAnisotropy : 1;
    const VkSampleCountFlags sc = m_props.limits.framebufferColorSampleCounts & m_props.limits.framebufferDepthSampleCounts;
    m_caps.maxSampleCount = sc & VK_SAMPLE_COUNT_8_BIT ? 8 : sc & VK_SAMPLE_COUNT_4_BIT ? 4 : sc & VK_SAMPLE_COUNT_2_BIT ? 2 : 1;
    m_caps.shaderLanguage = ShaderLanguage::GLSL_Vulkan;
    for (int f = 1; f < (int)Format::Count; ++f)
    {
        VkFormatMap fm = MapFormat((Format)f);
        VkFormatProperties fp = {};
        if (fm.format != VK_FORMAT_UNDEFINED)
            vkGetPhysicalDeviceFormatProperties(m_phys, fm.format, &fp);
        const auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            (GetFormatInfo(static_cast<Format>(f)).depth ? VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT : 0);
        m_caps.formatSupported[f] = (fp.optimalTilingFeatures & required) == required;
    }
    Log(0, "vulkan: %s (api %u.%u.%u)", m_props.deviceName, VK_API_VERSION_MAJOR(m_props.apiVersion),
        VK_API_VERSION_MINOR(m_props.apiVersion), VK_API_VERSION_PATCH(m_props.apiVersion));
    return true;
}

bool VulkanDevice::Init(const DeviceDesc &desc)
{
    m_headless = desc.surface.headless || !desc.surface.window;
    m_retainBackbuffer = desc.surface.retainBackbuffer;
    m_vsync = desc.surface.vsync;
    m_window = desc.surface.window;
    if (desc.shaderCacheDirectory)
        m_shaderCacheDirectory = desc.shaderCacheDirectory;
    if (!CreateInstance(desc))
        return false;
#if defined(RHI_WITH_SDL3)
    if (!m_headless && !SDL_Vulkan_CreateSurface((SDL_Window *)desc.surface.window, m_instance, nullptr, &m_surface))
    {
        Log(2, "SDL_Vulkan_CreateSurface: %s", SDL_GetError());
        return false;
    }
#else
    if (!m_headless)
    {
        Log(2, "this build has no window system integration for Vulkan (RHI_WITH_SDL3)");
        return false;
    }
#endif
    if (!PickDevice(desc))
        return false;

    for (Frame &f : m_frames)
    {
        VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = m_queueFamily;
        if (!VK_CHECK(vkCreateCommandPool(m_dev, &pci, nullptr, &f.pool)))
            return false;
        VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cai.commandPool = f.pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        if (!VK_CHECK(vkAllocateCommandBuffers(m_dev, &cai, &f.cmd)))
            return false;
        VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (!VK_CHECK(vkCreateFence(m_dev, &fci, nullptr, &f.fence)))
            return false;
        VkSemaphoreCreateInfo sci = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        if (!VK_CHECK(vkCreateSemaphore(m_dev, &sci, nullptr, &f.acquired)))
            return false;
        const VkDescriptorPool descriptors = CreateDescriptorPool();
        if (!descriptors)
            return false;
        f.descPools.push_back(descriptors);
    }

    VkDescriptorSetLayoutBinding bindings[2 + RHI_MAX_PS_SAMPLERS + RHI_MAX_VS_SAMPLERS] = {};
    for (uint32_t i = 0; i < 2; ++i)
    {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = i == 0 ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    for (uint32_t i = 0; i < RHI_MAX_PS_SAMPLERS + RHI_MAX_VS_SAMPLERS; ++i)
    {
        VkDescriptorSetLayoutBinding &b = bindings[2 + i];
        b.binding = 2 + i;
        b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b.descriptorCount = 1;
        b.stageFlags = i < RHI_MAX_PS_SAMPLERS ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dl = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    dl.bindingCount = (uint32_t)(sizeof(bindings) / sizeof(bindings[0]));
    dl.pBindings = bindings;
    if (!VK_CHECK(vkCreateDescriptorSetLayout(m_dev, &dl, nullptr, &m_setLayout)))
        return false;
    VkPipelineLayoutCreateInfo pl = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &m_setLayout;
    if (!VK_CHECK(vkCreatePipelineLayout(m_dev, &pl, nullptr, &m_pipelineLayout)))
        return false;
    OpenPipelineStore(desc);
    if (!m_pipelineCache)
        return false;

    VkQueryPoolCreateInfo qp = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
    qp.queryType = VK_QUERY_TYPE_OCCLUSION;
    qp.queryCount = kQueriesPerPool;
    if (m_caps.supportsOcclusionQueries && !VK_CHECK(vkCreateQueryPool(m_dev, &qp, nullptr, &m_occlusionPool)))
        return false;
    if (m_caps.supportsTimestampQueries)
    {
        qp.queryType = VK_QUERY_TYPE_TIMESTAMP;
        if (!VK_CHECK(vkCreateQueryPool(m_dev, &qp, nullptr, &m_timestampPool)))
            return false;
    }

    m_constData[0].assign(RHI_VS_CONSTANT_BYTES, 0);
    m_constData[1].assign(RHI_PS_CONSTANT_BYTES, 0);

    // bound in place of missing textures, as D3D9 samples (0, 0, 0, 1) from an empty stage
    TextureDesc td;
    td.format = Format::RGBA8_UNORM;
    m_dummyTex2D = CreateTexture(td);
    td.type = TextureType::Cube;
    m_dummyTexCube = CreateTexture(td);
    td.type = TextureType::Tex3D;
    m_dummyTex3D = CreateTexture(td);
    const uint32_t black = 0xFF000000u;
    TextureRegion reg;
    reg.width = reg.height = 1;
    if (!UploadTexture(m_dummyTex2D, reg, &black, 0))
        return false;
    for (uint32_t face = 0; face < 6; ++face)
    {
        reg.slice = face;
        if (!UploadTexture(m_dummyTexCube, reg, &black, 0))
            return false;
    }
    reg.slice = 0;
    if (!UploadTexture(m_dummyTex3D, reg, &black, 0))
        return false;
    VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.maxLod = VK_LOD_CLAMP_NONE;
    if (!VK_CHECK(vkCreateSampler(m_dev, &si, nullptr, &m_dummySampler)))
        return false;

    const uint32_t w = desc.surface.width ? desc.surface.width : 1280, h = desc.surface.height ? desc.surface.height : 720;
    if (m_headless ? !CreateOffscreenBackbuffer(w, h) : !CreateSwapchain(w, h, m_vsync))
        return false;
    ImmediateSubmitAndWait(); // the dummy textures' uploads
    return true;
}

VulkanDevice::~VulkanDevice()
{
    if (!m_dev)
    {
        DestroyInstance();
        return;
    }
    ClosePipelineStore();
    vkDeviceWaitIdle(m_dev);
    FlushDeferred(UINT64_MAX);
    for (auto &t : m_textures.items)
    {
        for (auto &kv : t.attachmentViews)
            vkDestroyImageView(m_dev, kv.second, nullptr);
        if (t.view)
            vkDestroyImageView(m_dev, t.view, nullptr);
        if (t.image)
            vkDestroyImage(m_dev, t.image, nullptr);
        if (t.alloc.block < 0)
            m_mem.Free(t.alloc);
    }
    for (auto &b : m_buffers.items)
    {
        if (b.buffer)
            vkDestroyBuffer(m_dev, b.buffer, nullptr);
        if (b.alloc.block < 0)
            m_mem.Free(b.alloc);
    }
    for (auto &s : m_samplers.items)
        if (s)
            vkDestroySampler(m_dev, s, nullptr);
    for (auto &s : m_shaders.items)
        if (s.module)
            vkDestroyShaderModule(m_dev, s.module, nullptr);
    for (auto &p : m_pipelines.items)
        if (p.pipeline)
            vkDestroyPipeline(m_dev, p.pipeline, nullptr);
    if (m_dummySampler)
        vkDestroySampler(m_dev, m_dummySampler, nullptr);
    for (Frame &f : m_frames)
    {
        RingDestroy(f.constants);
        RingDestroy(f.staging);
        for (VkDescriptorPool descriptors : f.descPools)
            vkDestroyDescriptorPool(m_dev, descriptors, nullptr);
        vkDestroySemaphore(m_dev, f.acquired, nullptr);
        vkDestroyFence(m_dev, f.fence, nullptr);
        vkDestroyCommandPool(m_dev, f.pool, nullptr);
    }
    DestroySwapchain();
    if (m_occlusionPool)
        vkDestroyQueryPool(m_dev, m_occlusionPool, nullptr);
    if (m_timestampPool)
        vkDestroyQueryPool(m_dev, m_timestampPool, nullptr);
    vkDestroyPipelineCache(m_dev, m_pipelineCache, nullptr);
    vkDestroyPipelineLayout(m_dev, m_pipelineLayout, nullptr);
    vkDestroyDescriptorSetLayout(m_dev, m_setLayout, nullptr);
    m_mem.Shutdown();
    vkDestroyDevice(m_dev, nullptr);
    DestroyInstance();
}

// Also the way out of a device creation that failed before there was a VkDevice.
void VulkanDevice::DestroyInstance()
{
    if (!m_instance)
        return;
    if (m_surface)
        vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
    if (m_messenger)
    {
        auto destroy = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(m_instance, "vkDestroyDebugUtilsMessengerEXT");
        if (destroy)
            destroy(m_instance, m_messenger, nullptr);
    }
    vkDestroyInstance(m_instance, nullptr);
}

// ---- swap chain ---------------------------------------------------------------------------------------------------
bool VulkanDevice::CreateSwapchain(uint32_t width, uint32_t height, bool vsync)
{
    m_requestedWidth = width;
    m_requestedHeight = height;
    vkDeviceWaitIdle(m_dev); // the old images' views and semaphores may still be in use
    m_vsync = vsync;
    VkSurfaceCapabilitiesKHR caps = {};
    const VkResult cr = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_phys, m_surface, &caps);
    if (cr != VK_SUCCESS)
    {
        Log(2, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed: %s", VkResultName(cr));
        DestroySwapchain();
        return false;
    }
    if (caps.maxImageExtent.width == 0 || caps.maxImageExtent.height == 0 || caps.currentExtent.width == 0 || caps.currentExtent.height == 0)
    {
        DestroySwapchain(); // minimized: BeginFrame tries again
        if (!m_extent.width || !m_extent.height)
            m_extent = { std::max(width, 1u), std::max(height, 1u) };
        return true;
    }
    uint32_t fn = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_phys, m_surface, &fn, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(fn);
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_phys, m_surface, &fn, formats.data());
    VkSurfaceFormatKHR chosen = formats.empty() ? VkSurfaceFormatKHR{ VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR } : formats[0];
    int formatRank = -1;
    for (auto &f : formats)
    {
        if (f.format != VK_FORMAT_B8G8R8A8_UNORM && f.format != VK_FORMAT_R8G8B8A8_UNORM)
            continue;
        const int rank = f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; // HDR surfaces list other spaces too
        if (rank > formatRank)
        {
            formatRank = rank;
            chosen = f;
        }
    }
    if (formatRank < 0)
        Log(1, "the window has no 8-bit UNORM format, colors may be wrong (VkFormat %d)", (int)chosen.format);
    m_swapVkFormat = chosen.format;
    m_swapFormat = chosen.format == VK_FORMAT_R8G8B8A8_UNORM ? Format::RGBA8_UNORM : Format::BGRA8_UNORM;
    uint32_t pn = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_phys, m_surface, &pn, nullptr);
    std::vector<VkPresentModeKHR> modes(pn);
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_phys, m_surface, &pn, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync)
        for (VkPresentModeKHR m : modes)
            if (m == VK_PRESENT_MODE_IMMEDIATE_KHR || m == VK_PRESENT_MODE_MAILBOX_KHR)
                mode = m;
    m_windowPixels = WindowPixels(width, height);
    VkExtent2D extent = caps.currentExtent.width == UINT32_MAX ? m_windowPixels : caps.currentExtent;
    extent.width = std::max({ 1u, caps.minImageExtent.width, std::min(caps.maxImageExtent.width, extent.width) });
    extent.height = std::max({ 1u, caps.minImageExtent.height, std::min(caps.maxImageExtent.height, extent.height) });
    uint32_t count = std::max(caps.minImageCount, 2u) + 1;
    if (caps.maxImageCount) // 0: no limit
        count = std::min(count, caps.maxImageCount);
    VkSwapchainCreateInfoKHR ci = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    ci.surface = m_surface;
    ci.minImageCount = count;
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                    (caps.supportedUsageFlags & (VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
    m_swapReadable = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & ci.compositeAlpha)) // Android: the lowest bit offered
        ci.compositeAlpha = (VkCompositeAlphaFlagBitsKHR)(caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha + 1));
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = m_swapchain;
    VkSwapchainKHR sc;
    VkResult r = vkCreateSwapchainKHR(m_dev, &ci, nullptr, &sc);
    if (r != VK_SUCCESS)
    {
        Log(2, "vkCreateSwapchainKHR failed: %s", VkResultName(r));
        DestroySwapchain(); // the old one is retired either way
        return false;
    }
    DestroySwapchain();
    m_swapchain = sc;
    m_swapExtent = extent;
    const bool scale = width && height && (extent.width != width || extent.height != height);
    m_drawOffscreen = false;
    if (m_retainBackbuffer || scale)
    {
        if (ci.imageUsage & VK_IMAGE_USAGE_TRANSFER_DST_BIT)
            m_drawOffscreen = CreateOffscreenBackbuffer(width ? width : extent.width, height ? height : extent.height);
        if (!m_drawOffscreen && m_retainBackbuffer)
            Log(1, "the Vulkan surface cannot present a retained backbuffer");
    }
    if (!m_drawOffscreen)
    {
        if (m_offscreen)
            DestroyTexture(m_offscreen);
        m_offscreen = {};
        m_extent = extent;
    }
    uint32_t n = 0;
    vkGetSwapchainImagesKHR(m_dev, m_swapchain, &n, nullptr);
    m_swapImages.resize(n);
    vkGetSwapchainImagesKHR(m_dev, m_swapchain, &n, m_swapImages.data());
    m_swapLayouts.assign(n, VK_IMAGE_LAYOUT_UNDEFINED);
    m_swapViews.assign(n, VK_NULL_HANDLE);
    m_swapRendered.assign(n, VK_NULL_HANDLE);
    for (uint32_t i = 0; i < n; ++i)
    {
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = m_swapImages[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = chosen.format;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VkSemaphoreCreateInfo sci = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        if (!VK_CHECK(vkCreateImageView(m_dev, &vi, nullptr, &m_swapViews[i])) ||
            !VK_CHECK(vkCreateSemaphore(m_dev, &sci, nullptr, &m_swapRendered[i])))
        {
            DestroySwapchain();
            return false;
        }
    }
    return true;
}

void VulkanDevice::DestroySwapchain()
{
    for (VkImageView v : m_swapViews)
        vkDestroyImageView(m_dev, v, nullptr);
    for (VkSemaphore sem : m_swapRendered)
        vkDestroySemaphore(m_dev, sem, nullptr);
    m_swapViews.clear();
    m_swapRendered.clear();
    m_swapImages.clear();
    m_swapLayouts.clear();
    if (m_swapchain)
        vkDestroySwapchainKHR(m_dev, m_swapchain, nullptr);
    m_swapchain = VK_NULL_HANDLE;
}

VkExtent2D VulkanDevice::WindowPixels(uint32_t width, uint32_t height) const
{
#if defined(RHI_WITH_SDL3)
    int w = 0, h = 0;
    if (m_window && SDL_GetWindowSizeInPixels((SDL_Window *)m_window, &w, &h) && w > 0 && h > 0)
        return { (uint32_t)w, (uint32_t)h };
#endif
    return { width, height };
}

bool VulkanDevice::CreateOffscreenBackbuffer(uint32_t width, uint32_t height)
{
    const VkTextureObj *current = m_offscreen ? m_textures.Get(m_offscreen.id) : nullptr;
    if (!current || current->desc.width != width || current->desc.height != height || current->desc.format != m_swapFormat)
    {
        TextureDesc td;
        td.format = m_swapFormat;
        td.width = width;
        td.height = height;
        td.usage = TEXTURE_SAMPLED | TEXTURE_RENDER_TARGET | TEXTURE_READBACK;
        td.debugName = "offscreen backbuffer";
        const Texture next = CreateTexture(td);
        if (!next)
            return false;
        if (m_offscreen)
            DestroyTexture(m_offscreen);
        m_offscreen = next;
    }
    m_extent = { width, height };
    return true;
}

void VulkanDevice::ScaleToWindow()
{
    VkTextureObj *source = m_textures.Get(m_offscreen.id);
    if (!source)
        return;
    TransitionTexture(*source, VK_IMAGE_LAYOUT_GENERAL);
    const VkImage window = m_swapImages[m_imageIndex];
    VkImageLayout &layout = m_swapLayouts[m_imageIndex];
    Transition(window, VK_IMAGE_ASPECT_COLOR_BIT, layout, VK_IMAGE_LAYOUT_GENERAL);
    layout = VK_IMAGE_LAYOUT_GENERAL;
    const Rect area = FitAspect(m_swapExtent.width, m_swapExtent.height, m_presentAspect);
    if (area.width != (int32_t)m_swapExtent.width || area.height != (int32_t)m_swapExtent.height)
    {
        const VkClearColorValue black = { { 0, 0, 0, 1 } };
        const VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(m_cmd, window, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &range);
        Transition(window, VK_IMAGE_ASPECT_COLOR_BIT, layout, VK_IMAGE_LAYOUT_GENERAL); // the blit writes after the clear
    }
    VkImageBlit blit = {};
    blit.srcSubresource = blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.srcOffsets[1] = { (int32_t)m_extent.width, (int32_t)m_extent.height, 1 };
    blit.dstOffsets[0] = { area.x, area.y, 0 };
    blit.dstOffsets[1] = { area.x + area.width, area.y + area.height, 1 };
    vkCmdBlitImage(m_cmd, source->image, VK_IMAGE_LAYOUT_GENERAL, window, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
}

void VulkanDevice::ResizeSwapchain(uint32_t width, uint32_t height, bool vsync)
{
    vkDeviceWaitIdle(m_dev);
    if (m_headless)
        CreateOffscreenBackbuffer(std::max(width, 1u), std::max(height, 1u));
    else
        CreateSwapchain(width, height, vsync);
}

VkImage VulkanDevice::BackbufferImage(VkImageLayout **layout)
{
    if (Offscreen())
    {
        VkTextureObj *t = m_textures.Get(m_offscreen.id);
        *layout = &t->layout;
        return t->image;
    }
    *layout = &m_swapLayouts[m_imageIndex];
    return m_swapImages[m_imageIndex];
}

// ---- frames -------------------------------------------------------------------------------------------------------
bool VulkanDevice::BeginFrame()
{
#if defined(RHI_WITH_SDL3)
    if (!m_headless && m_window && (SDL_GetWindowFlags(static_cast<SDL_Window *>(m_window)) & SDL_WINDOW_MINIMIZED))
        return false;
#endif
    if (m_cmd && !m_inFrame)
        ImmediateSubmitAndWait(); // uploads / transitions recorded before the first frame
    Frame &f = m_frames[m_frameIndex];
    VK_CHECK(vkWaitForFences(m_dev, 1, &f.fence, VK_TRUE, UINT64_MAX));
    if (!m_headless)
    {
        VkResult r = VK_ERROR_OUT_OF_DATE_KHR;
        // Some compositors accept an old-sized swapchain without reporting it out of date.
        const VkExtent2D window = WindowPixels(m_requestedWidth, m_requestedHeight);
        if (!m_swapchain || window.width != m_windowPixels.width || window.height != m_windowPixels.height)
        {
            if (!CreateSwapchain(m_requestedWidth, m_requestedHeight, m_vsync) || !m_swapchain)
                return false;
        }
        for (int attempt = 0; attempt < 2 && r == VK_ERROR_OUT_OF_DATE_KHR; ++attempt)
        {
            if (attempt && (!CreateSwapchain(m_requestedWidth, m_requestedHeight, m_vsync) || !m_swapchain))
                return false;
            constexpr uint64_t acquireTimeoutNs = 50'000'000;
            r = vkAcquireNextImageKHR(m_dev, m_swapchain, acquireTimeoutNs, f.acquired, VK_NULL_HANDLE, &m_imageIndex);
        }
        if (r == VK_TIMEOUT || r == VK_NOT_READY)
            return false;
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
        {
            Log(1, "vkAcquireNextImageKHR: %s", VkResultName(r));
            return false;
        }
        if (m_cmd)
            ImmediateSubmitAndWait(); // a new swap chain above may have set up an offscreen backbuffer
    }
    // counted only once the frame is certain to be submitted: CompletedFrame() derives from it what the GPU is done with
    ++m_frameNumber;
    f.number = m_frameNumber;
    FlushDeferred(CompletedFrame());
    VK_CHECK(vkResetFences(m_dev, 1, &f.fence));
    VK_CHECK(vkResetCommandPool(m_dev, f.pool, 0));
    for (size_t i = 0; i <= f.descPool && i < f.descPools.size(); ++i)
        VK_CHECK(vkResetDescriptorPool(m_dev, f.descPools[i], 0));
    f.descPool = 0;
    m_set = VK_NULL_HANDLE;
    RingReset(f.constants);
    RingReset(f.staging);
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(f.cmd, &bi));
    m_cmd = f.cmd;
    m_inFrame = true;
    m_acquireWaited = m_headless;
    m_constDirty[0] = m_constDirty[1] = true;
    m_bindingsDirty = true;
    m_stateDirty = true;
    return true;
}

void VulkanDevice::EndFrame(bool present)
{
    ReportPrebuild();
    if (!m_inFrame)
        return;
    if (m_inPass)
        EndRenderPass();
    Frame &f = m_frames[m_frameIndex];
    if (!m_headless)
    {
        if (m_drawOffscreen)
            ScaleToWindow();
        VkImageLayout &layout = m_swapLayouts[m_imageIndex];
        Transition(m_swapImages[m_imageIndex], VK_IMAGE_ASPECT_COLOR_BIT, layout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    }
    VK_CHECK(vkEndCommandBuffer(f.cmd));
    // the acquired image is first touched by the scaling blit, else by drawing
    VkPipelineStageFlags waitStage = m_drawOffscreen ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f.cmd;
    if (!m_headless)
    {
        if (!m_acquireWaited)
        {
            si.waitSemaphoreCount = 1;
            si.pWaitSemaphores = &f.acquired;
            si.pWaitDstStageMask = &waitStage;
        }
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &m_swapRendered[m_imageIndex];
    }
    VK_CHECK(vkQueueSubmit(m_queue, 1, &si, f.fence));
    VkResult presented = VK_SUCCESS;
    if (!m_headless)
    {
        VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &m_swapRendered[m_imageIndex];
        pi.swapchainCount = 1;
        pi.pSwapchains = &m_swapchain;
        pi.pImageIndices = &m_imageIndex;
        presented = vkQueuePresentKHR(m_queue, &pi);
        (void)present;
    }
    m_inFrame = false;
    m_cmd = VK_NULL_HANDLE;
    m_frameIndex = (m_frameIndex + 1) % kFrames;
    // after the frame is closed: creating the swap chain may record the setup of an offscreen backbuffer
    if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR)
        CreateSwapchain(m_requestedWidth, m_requestedHeight, m_vsync);
}

// Outside BeginFrame/EndFrame (device creation, loading screens before the first frame): run what was recorded.
void VulkanDevice::ImmediateSubmitAndWait()
{
    if (m_inFrame)
    {
        // mid-frame: submit the work so far and continue in a fresh command buffer of the same frame
        const bool pass = m_inPass;
        if (pass)
            SuspendPass();
        Frame &f = m_frames[m_frameIndex];
        VK_CHECK(vkEndCommandBuffer(f.cmd));
        VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &f.cmd;
        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        if (!m_acquireWaited)
        {
            // this part may touch the swap chain image: it waits for the acquire, the frame's last submit no longer does
            si.waitSemaphoreCount = 1;
            si.pWaitSemaphores = &f.acquired;
            si.pWaitDstStageMask = &waitStage;
            m_acquireWaited = true;
        }
        VkFence fence;
        VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        VK_CHECK(vkCreateFence(m_dev, &fci, nullptr, &fence));
        VK_CHECK(vkQueueSubmit(m_queue, 1, &si, fence));
        VK_CHECK(vkWaitForFences(m_dev, 1, &fence, VK_TRUE, UINT64_MAX));
        vkDestroyFence(m_dev, fence, nullptr);
        vkFreeCommandBuffers(m_dev, f.pool, 1, &f.cmd); // finished; a pool reset would keep it allocated
        VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cai.commandPool = f.pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(m_dev, &cai, &f.cmd));
        VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK_CHECK(vkBeginCommandBuffer(f.cmd, &bi));
        m_cmd = f.cmd;
        m_bindingsDirty = m_stateDirty = true;
        m_constDirty[0] = m_constDirty[1] = true;
        if (pass)
            ResumePass();
        return;
    }
    if (m_cmd == VK_NULL_HANDLE)
        return;
    Frame &f = m_frames[m_frameIndex];
    VK_CHECK(vkEndCommandBuffer(m_cmd));
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &m_cmd;
    VK_CHECK(vkResetFences(m_dev, 1, &f.fence));
    VK_CHECK(vkQueueSubmit(m_queue, 1, &si, f.fence));
    VK_CHECK(vkWaitForFences(m_dev, 1, &f.fence, VK_TRUE, UINT64_MAX));
    VK_CHECK(vkResetCommandPool(m_dev, f.pool, 0));
    RingReset(f.staging);
    m_cmd = VK_NULL_HANDLE;
}

// Returns a command buffer to record transfer work into, inside or outside a frame.
#define VK_RECORDING_CMD()                                                                                             \
    do                                                                                                                 \
    {                                                                                                                  \
        if (m_cmd == VK_NULL_HANDLE)                                                                                   \
        {                                                                                                              \
            Frame &f_ = m_frames[m_frameIndex];                                                                        \
            VK_CHECK(vkWaitForFences(m_dev, 1, &f_.fence, VK_TRUE, UINT64_MAX));                                       \
            VK_CHECK(vkResetCommandPool(m_dev, f_.pool, 0));                                                           \
            VkCommandBufferBeginInfo bi_ = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };                            \
            bi_.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;                                                   \
            VK_CHECK(vkBeginCommandBuffer(f_.cmd, &bi_));                                                              \
            m_cmd = f_.cmd;                                                                                            \
        }                                                                                                              \
    } while (0)

// ---- rings / deferred deletion ------------------------------------------------------------------------------------
bool VulkanDevice::MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer *buf, Allocation *alloc)
{
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(m_dev, &bi, nullptr, buf) != VK_SUCCESS)
        return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(m_dev, *buf, &req);
    if (!m_mem.Alloc(req, props, alloc))
    {
        vkDestroyBuffer(m_dev, *buf, nullptr);
        *buf = VK_NULL_HANDLE;
        return false;
    }
    if (!VK_CHECK(vkBindBufferMemory(m_dev, *buf, alloc->memory, alloc->offset)))
    {
        vkDestroyBuffer(m_dev, *buf, nullptr);
        *buf = VK_NULL_HANDLE;
        m_mem.Free(*alloc);
        return false;
    }
    return true;
}

VulkanDevice::RingSpan VulkanDevice::RingAlloc(Ring &ring, VkDeviceSize size, VkDeviceSize align, VkBufferUsageFlags usage)
{
    for (;;)
    {
        if (ring.chunk < ring.chunks.size())
        {
            auto &c = ring.chunks[ring.chunk];
            const VkDeviceSize o = (ring.offset + align - 1) / align * align;
            if (o + size <= c.second.size)
            {
                ring.offset = o + size;
                return { c.first, o, c.second.mapped + o };
            }
            ++ring.chunk;
            ring.offset = 0;
            continue;
        }
        VkBuffer b;
        Allocation a;
        const VkDeviceSize chunkSize = std::max(kRingChunk, size + align);
        if (!MakeBuffer(chunkSize, usage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &b, &a))
        {
            Log(2, "ring allocation of %llu bytes failed", (unsigned long long)size);
            return { VK_NULL_HANDLE, 0, nullptr };
        }
        a.size = chunkSize;
        ring.chunks.push_back({ b, a });
    }
}

void VulkanDevice::RingDestroy(Ring &ring)
{
    for (auto &c : ring.chunks)
    {
        vkDestroyBuffer(m_dev, c.first, nullptr);
        m_mem.Free(c.second);
    }
    ring.chunks.clear();
}

void VulkanDevice::Defer(const DeferredDelete &d)
{
    m_deferred.push_back(d);
    m_deferred.back().frame = m_frameNumber;
}

void VulkanDevice::FlushDeferred(uint64_t completedFrame)
{
    size_t keep = 0;
    for (size_t i = 0; i < m_deferred.size(); ++i)
    {
        DeferredDelete &d = m_deferred[i];
        if (d.frame > completedFrame)
        {
            m_deferred[keep++] = d;
            continue;
        }
        if (d.view)
            vkDestroyImageView(m_dev, d.view, nullptr);
        if (d.image)
            vkDestroyImage(m_dev, d.image, nullptr);
        if (d.buffer)
            vkDestroyBuffer(m_dev, d.buffer, nullptr);
        if (d.pipeline)
            vkDestroyPipeline(m_dev, d.pipeline, nullptr);
        if (d.module)
            vkDestroyShaderModule(m_dev, d.module, nullptr);
        if (d.sampler)
            vkDestroySampler(m_dev, d.sampler, nullptr);
        if (d.queryIndex != UINT32_MAX)
            (d.occlusionQuery ? m_freeOcclusion : m_freeTimestamp).push_back(d.queryIndex);
        m_mem.Free(d.alloc);
    }
    m_deferred.resize(keep);
}

// ---- buffers ------------------------------------------------------------------------------------------------------
Buffer VulkanDevice::CreateBuffer(const BufferDesc &desc, const void *initialData)
{
    VkBufferObj b;
    b.desc = desc;
    VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (desc.usage & BUFFER_VERTEX)
        usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (desc.usage & BUFFER_INDEX)
        usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (desc.usage & BUFFER_UNIFORM)
        usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    const VkDeviceSize size = std::max<VkDeviceSize>(desc.size, 4);
    if (desc.usage & BUFFER_DYNAMIC)
    {
        b.slices = kFrames + 1;
        b.sliceStride = (size + 255) & ~(VkDeviceSize)255;
        if (!MakeBuffer(b.sliceStride * b.slices, usage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &b.buffer, &b.alloc))
            return Buffer{};
        b.sliceLastUse.assign(b.slices, 0);
        if (initialData)
            memcpy(b.alloc.mapped, initialData, desc.size);
    }
    else if (!MakeBuffer(size, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &b.buffer, &b.alloc))
    {
        return Buffer{};
    }
    Buffer h{ m_buffers.Add(b) };
    if (initialData && !(desc.usage & BUFFER_DYNAMIC))
        UpdateBuffer(h, 0, initialData, desc.size, false);
    return h;
}

void VulkanDevice::DestroyBuffer(Buffer h)
{
    VkBufferObj *b = m_buffers.Get(h.id);
    if (!b)
        return;
    DeferredDelete d = {};
    d.buffer = b->buffer;
    d.alloc = b->alloc;
    Defer(d);
    m_buffers.Remove(h.id);
}

void VulkanDevice::UpdateBuffer(Buffer h, uint64_t offset, const void *data, uint64_t size, bool discard)
{
    VkBufferObj *b = m_buffers.Get(h.id);
    if (!b || !size)
        return;
    if (b->slices)
    {
        if (discard)
        {
            // a slice no submitted frame still reads, else grow (copying the current slice's contents)
            const uint64_t done = CompletedFrame();
            uint32_t next = UINT32_MAX;
            for (uint32_t i = 1; i <= b->slices; ++i)
            {
                const uint32_t s = (b->current + i) % b->slices;
                if (b->sliceLastUse[s] <= done && (s != b->current))
                {
                    next = s;
                    break;
                }
            }
            if (next == UINT32_MAX)
            {
                const uint32_t newSlices = b->slices * 2;
                VkBuffer nb;
                Allocation na;
                VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
                if (b->desc.usage & BUFFER_VERTEX)
                    usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
                if (b->desc.usage & BUFFER_INDEX)
                    usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
                if (!MakeBuffer(b->sliceStride * newSlices, usage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &nb, &na))
                    return;
                DeferredDelete d = {};
                d.buffer = b->buffer;
                d.alloc = b->alloc;
                Defer(d);
                b->buffer = nb;
                b->alloc = na;
                b->slices = newSlices;
                b->sliceLastUse.assign(newSlices, 0);
                next = 0;
                b->current = 0;
            }
            b->current = next;
        }
        memcpy(b->alloc.mapped + b->sliceStride * b->current + offset, data, size);
        return;
    }
    // static buffer: staged copy, in order with the draws
    VK_RECORDING_CMD();
    RingSpan s = RingAlloc(m_frames[m_frameIndex].staging, size, 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    if (!s.ptr)
        return;
    memcpy(s.ptr, data, size);
    const bool pass = m_inPass && !m_passSuspended;
    if (pass)
        SuspendPass();
    VkBufferCopy c = { s.offset, offset, size };
    vkCmdCopyBuffer(m_cmd, s.buffer, b->buffer, 1, &c);
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT;
    vkCmdPipelineBarrier(m_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    if (pass)
        ResumePass();
    if (!m_inFrame)
        ImmediateSubmitAndWait();
}

// ---- textures -----------------------------------------------------------------------------------------------------
Texture VulkanDevice::CreateTexture(const TextureDesc &desc)
{
    VkTextureObj t;
    t.desc = desc;
    VkFormatMap fm = MapFormat(desc.format);
    if (fm.format == VK_FORMAT_UNDEFINED)
    {
        Log(2, "texture format %d unsupported", (int)desc.format);
        return Texture{};
    }
    t.format = fm.format;
    const FormatInfo &fi = GetFormatInfo(desc.format);
    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = desc.type == TextureType::Tex3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ii.format = fm.format;
    ii.extent = { desc.width, desc.height, desc.type == TextureType::Tex3D ? desc.depth : 1 };
    ii.mipLevels = std::max(1u, desc.mipLevels);
    ii.arrayLayers = desc.type == TextureType::Cube ? 6 : 1;
    ii.samples = (VkSampleCountFlagBits)std::max(1u, desc.sampleCount);
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (desc.usage & TEXTURE_SAMPLED)
        ii.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (desc.usage & TEXTURE_RENDER_TARGET)
        ii.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (desc.usage & TEXTURE_DEPTH_STENCIL || fi.depth)
        ii.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (desc.type == TextureType::Cube)
        ii.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    if (desc.type == TextureType::Tex3D && (desc.usage & TEXTURE_RENDER_TARGET))
        ii.flags |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
    VkResult r = vkCreateImage(m_dev, &ii, nullptr, &t.image);
    if (r != VK_SUCCESS)
    {
        Log(2, "vkCreateImage(%ux%u fmt %d) failed: %s", desc.width, desc.height, (int)desc.format, VkResultName(r));
        return Texture{};
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(m_dev, t.image, &req);
    if (!m_mem.Alloc(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &t.alloc, true))
    {
        vkDestroyImage(m_dev, t.image, nullptr);
        return Texture{};
    }
    if (!VK_CHECK(vkBindImageMemory(m_dev, t.image, t.alloc.memory, t.alloc.offset)))
    {
        vkDestroyImage(m_dev, t.image, nullptr);
        m_mem.Free(t.alloc);
        return Texture{};
    }
    if (desc.usage & TEXTURE_SAMPLED)
    {
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = t.image;
        vi.viewType = desc.type == TextureType::Cube ? VK_IMAGE_VIEW_TYPE_CUBE : desc.type == TextureType::Tex3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fm.format;
        vi.components = fm.swizzle;
        // a depth texture samples its depth (D3D9 INTZ / shadow maps)
        vi.subresourceRange = { fi.depth ? (VkImageAspectFlags)VK_IMAGE_ASPECT_DEPTH_BIT : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, 0, ii.mipLevels, 0, ii.arrayLayers };
        if (!VK_CHECK(vkCreateImageView(m_dev, &vi, nullptr, &t.view)))
        {
            vkDestroyImage(m_dev, t.image, nullptr);
            m_mem.Free(t.alloc);
            return Texture{};
        }
    }
    Texture h{ m_textures.Add(t) };
    // attachments stay in GENERAL; sampled-only images start in SHADER_READ_ONLY
    VK_RECORDING_CMD();
    VkTextureObj *tp = m_textures.Get(h.id);
    const bool pass = m_inPass && !m_passSuspended;
    if (pass)
        SuspendPass();
    const bool attachment = (desc.usage & (TEXTURE_RENDER_TARGET | TEXTURE_DEPTH_STENCIL)) || fi.depth;
    TransitionTexture(*tp, attachment ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (attachment)
        ClearNewAttachment(*tp);
    if (pass)
        ResumePass();
    return h;
}

// Vulkan leaves new images undefined. The renderer samples some targets before it first draws into them (post
// effect feedback, extra cameras), as it could on Direct3D, where drivers hand out zeroed surfaces: start every
// attachment at zero so leftover GPU memory never reaches the screen. The image must be in GENERAL layout.
void VulkanDevice::ClearNewAttachment(VkTextureObj &t)
{
    const VkImageAspectFlags aspect = AspectOf(t.desc.format);
    const VkImageSubresourceRange range = { aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS };
    if (aspect & VK_IMAGE_ASPECT_COLOR_BIT)
    {
        const VkClearColorValue zero = {};
        vkCmdClearColorImage(m_cmd, t.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
    }
    else
    {
        const VkClearDepthStencilValue farthest = { 1.0f, 0 };
        vkCmdClearDepthStencilImage(m_cmd, t.image, VK_IMAGE_LAYOUT_GENERAL, &farthest, 1, &range);
    }
    Transition(t.image, aspect, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL); // later work waits for the clear
}

void VulkanDevice::DestroyTexture(Texture h)
{
    VkTextureObj *t = m_textures.Get(h.id);
    if (!t)
        return;
    for (auto &kv : t->attachmentViews)
    {
        DeferredDelete d = {};
        d.view = kv.second;
        Defer(d);
    }
    DeferredDelete d = {};
    d.image = t->image;
    d.view = t->view;
    d.alloc = t->alloc;
    Defer(d);
    m_textures.Remove(h.id);
    // the id is handed out again: forget the bindings, or binding the successor would look like no change
    for (TexBinding &b : m_psTex)
        if (b.texture.id == h.id)
            b = {};
    for (TexBinding &b : m_vsTex)
        if (b.texture.id == h.id)
            b = {};
    m_bindingsDirty = true;
}

void VulkanDevice::Transition(VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to)
{
    if (from == to && to != VK_IMAGE_LAYOUT_GENERAL)
        return;
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = { aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS };
    vkCmdPipelineBarrier(m_cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void VulkanDevice::TransitionTexture(VkTextureObj &t, VkImageLayout to)
{
    Transition(t.image, AspectOf(t.desc.format), t.layout, to);
    t.layout = to;
}

void VulkanDevice::UpdateTexture(Texture h, const TextureRegion &region, const void *data, uint32_t rowPitch)
{
    UploadTexture(h, region, data, rowPitch);
}

bool VulkanDevice::UploadTexture(Texture h, const TextureRegion &region, const void *data, uint32_t rowPitch)
{
    VkTextureObj *t = m_textures.Get(h.id);
    if (!t)
        return false;
    const FormatInfo &fi = GetFormatInfo(t->desc.format);
    const uint32_t mipW = std::max(1u, t->desc.width >> region.mipLevel);
    const uint32_t mipH = std::max(1u, t->desc.height >> region.mipLevel);
    const uint32_t mipD = t->desc.type == TextureType::Tex3D ? std::max(1u, t->desc.depth >> region.mipLevel) : 1;
    const uint32_t w = region.width ? region.width : mipW, hgt = region.height ? region.height : mipH;
    const uint32_t d = t->desc.type == TextureType::Tex3D ? (region.width ? region.depth : mipD) : 1;
    const uint32_t tight = FormatRowPitch(t->desc.format, w);
    const uint32_t rows = (hgt + fi.blockHeight - 1) / fi.blockHeight;
    const uint32_t srcPitch = rowPitch ? rowPitch : tight;
    const VkDeviceSize bytes = (VkDeviceSize)tight * rows * d;
    VK_RECORDING_CMD();
    RingSpan s = RingAlloc(m_frames[m_frameIndex].staging, bytes, 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    if (!s.ptr)
        return false;
    for (uint32_t z = 0; z < d; ++z)
        for (uint32_t y = 0; y < rows; ++y)
            memcpy(s.ptr + ((VkDeviceSize)z * rows + y) * tight, (const uint8_t *)data + ((size_t)z * rows + y) * srcPitch, tight);
    const bool pass = m_inPass && !m_passSuspended;
    if (pass)
        SuspendPass();
    const VkImageLayout keep = t->layout;
    TransitionTexture(*t, keep == VK_IMAGE_LAYOUT_GENERAL ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy c = {};
    c.bufferOffset = s.offset;
    c.imageSubresource = { fi.depth ? (VkImageAspectFlags)VK_IMAGE_ASPECT_DEPTH_BIT : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, region.mipLevel,
                           t->desc.type == TextureType::Cube ? region.slice : 0, 1 };
    c.imageOffset = { (int32_t)region.x, (int32_t)region.y, t->desc.type == TextureType::Tex3D ? (int32_t)region.z : 0 };
    c.imageExtent = { w, hgt, d };
    vkCmdCopyBufferToImage(m_cmd, s.buffer, t->image, t->layout, 1, &c);
    TransitionTexture(*t, keep == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : keep);
    if (pass)
        ResumePass();
    if (!m_inFrame)
        ImmediateSubmitAndWait();
    return true;
}

void VulkanDevice::GenerateMips(Texture h)
{
    VkTextureObj *t = m_textures.Get(h.id);
    if (!t || t->desc.mipLevels < 2)
        return;
    VK_RECORDING_CMD();
    const bool pass = m_inPass && !m_passSuspended;
    if (pass)
        SuspendPass();
    const VkImageLayout keep = t->layout;
    TransitionTexture(*t, VK_IMAGE_LAYOUT_GENERAL);
    const uint32_t layers = t->desc.type == TextureType::Cube ? 6 : 1;
    for (uint32_t m = 1; m < t->desc.mipLevels; ++m)
    {
        VkImageBlit b = {};
        b.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, m - 1, 0, layers };
        b.srcOffsets[1] = { (int32_t)std::max(1u, t->desc.width >> (m - 1)), (int32_t)std::max(1u, t->desc.height >> (m - 1)), 1 };
        b.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, m, 0, layers };
        b.dstOffsets[1] = { (int32_t)std::max(1u, t->desc.width >> m), (int32_t)std::max(1u, t->desc.height >> m), 1 };
        vkCmdBlitImage(m_cmd, t->image, VK_IMAGE_LAYOUT_GENERAL, t->image, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
        Transition(t->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
    }
    TransitionTexture(*t, keep == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : keep);
    if (pass)
        ResumePass();
    if (!m_inFrame)
        ImmediateSubmitAndWait();
}

VkImageView VulkanDevice::AttachmentView(VkTextureObj &t, uint32_t mip, uint32_t slice)
{
    const uint32_t key = mip << 16 | slice;
    auto it = t.attachmentViews.find(key);
    if (it != t.attachmentViews.end())
        return it->second;
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = t.image;
    vi.viewType = t.desc.type == TextureType::Tex3D ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = t.format;
    vi.subresourceRange = { AspectOf(t.desc.format), mip, 1, slice, 1 };
    VkImageView v = VK_NULL_HANDLE;
    VK_CHECK(vkCreateImageView(m_dev, &vi, nullptr, &v));
    t.attachmentViews[key] = v;
    return v;
}

// ---- samplers / shaders / pipelines -------------------------------------------------------------------------------
Sampler VulkanDevice::CreateSampler(const SamplerDesc &desc)
{
    for (auto &c : m_samplerCache)
        if (c.first == desc)
            return Sampler{ c.second };
    VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = desc.magFilter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.minFilter = desc.minFilter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.mipmapMode = desc.mipFilter == MipFilter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = MapAddress(desc.addressU);
    si.addressModeV = MapAddress(desc.addressV);
    si.addressModeW = MapAddress(desc.addressW);
    si.mipLodBias = desc.mipLodBias;
    si.anisotropyEnable = desc.maxAnisotropy > 1 && m_caps.maxAnisotropy > 1;
    si.maxAnisotropy = (float)std::min(desc.maxAnisotropy, m_caps.maxAnisotropy);
    si.minLod = desc.minLod;
    si.maxLod = desc.mipFilter == MipFilter::None ? desc.minLod : VK_LOD_CLAMP_NONE;
    si.compareEnable = desc.compare; // shadow maps: a linear filter averages the comparison results
    si.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    // Vulkan has fixed border colors: pick the nearest of transparent black / opaque black / opaque white
    const float *bc = desc.borderColor;
    si.borderColor = bc[3] < 0.5f ? VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK
                     : (bc[0] + bc[1] + bc[2]) > 1.5f ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE
                                                      : VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    VkSampler s;
    if (vkCreateSampler(m_dev, &si, nullptr, &s) != VK_SUCCESS)
        return Sampler{};
    const uint32_t id = m_samplers.Add(s);
    m_samplerCache.push_back({ desc, id });
    return Sampler{ id };
}

void VulkanDevice::DestroySampler(Sampler) {} // samplers are cached for the device's lifetime

Shader VulkanDevice::CreateShader(const ShaderDesc &desc)
{
    std::vector<uint32_t> spirv;
    const uint32_t *words;
    size_t bytes;
    if (desc.language == ShaderLanguage::SPIRV)
    {
        words = (const uint32_t *)desc.code;
        bytes = desc.codeSize;
    }
    else if (desc.language == ShaderLanguage::GLSL_Vulkan)
    {
        if (!CompileGLSLToSPIRV(desc.stage, (const char *)desc.code, desc.debugName, &spirv, m_shaderCacheDirectory.c_str()))
            return Shader{};
        words = spirv.data();
        bytes = spirv.size() * 4;
    }
    else
    {
        Log(2, "vulkan backend takes GLSL_Vulkan or SPIRV shaders");
        return Shader{};
    }
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    ci.codeSize = bytes;
    ci.pCode = words;
    VkShaderObj s;
    s.stage = desc.stage;
    if (vkCreateShaderModule(m_dev, &ci, nullptr, &s.module) != VK_SUCCESS)
        return Shader{};
    ShaderDesc recorded;
    recorded.stage = desc.stage;
    recorded.language = ShaderLanguage::SPIRV;
    recorded.code = words;
    recorded.codeSize = bytes;
    s.id = m_store.RecordShader(recorded);
    return Shader{ m_shaders.Add(s) };
}

void VulkanDevice::DestroyShader(Shader h)
{
    VkShaderObj *s = m_shaders.Get(h.id);
    if (!s)
        return;
    DeferredDelete d = {};
    d.module = s->module;
    Defer(d);
    m_shaders.Remove(h.id);
}

Pipeline VulkanDevice::CreatePipeline(const PipelineDesc &desc)
{
    VkShaderObj *vs = m_shaders.Get(desc.vertexShader.id), *ps = m_shaders.Get(desc.pixelShader.id);
    if (!vs || !ps)
        return Pipeline{};
    if (!PipelineDescValid(desc, m_caps)) // the driver does not check: invalid state is undefined behaviour there
    {
        Log(2, "vulkan: invalid pipeline description (%s)", desc.debugName ? desc.debugName : "?");
        return Pipeline{};
    }
    VkPipeline pipeline = VK_NULL_HANDLE;
    std::string record;
    if (m_store.IsOpen() && !vs->id.Empty() && !ps->id.Empty())
    {
        record = SerializePipeline(desc, vs->id, ps->id);
        pipeline = static_cast<VkPipeline>(m_store.Take(record));
    }
    if (!pipeline)
        pipeline = BuildPipeline(desc, vs->module, ps->module, true);
    if (!pipeline)
        return Pipeline{};
    m_store.RecordPipeline(record); // only pipelines that build: a failing one would fail at every start
    VkPipelineObj p;
    p.pipeline = pipeline;
    return Pipeline{ m_pipelines.Add(p) };
}

// The Vulkan pipeline for desc. Only reads the device's immutable objects, so the prebuild threads call it too.
VkPipeline VulkanDevice::BuildPipeline(const PipelineDesc &desc, VkShaderModule vsModule, VkShaderModule psModule, bool log) const
{
    VkPipelineShaderStageCreateInfo stages[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vsModule;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = psModule;
    stages[1].pName = "main";

    VkVertexInputBindingDescription bindings[RHI_MAX_VERTEX_STREAMS];
    uint32_t bindingCount = 0;
    VkVertexInputAttributeDescription attrs[RHI_MAX_VERTEX_ATTRIBUTES];
    bool used[RHI_MAX_VERTEX_STREAMS] = {};
    for (uint32_t i = 0; i < desc.vertexLayout.attributeCount; ++i)
    {
        const VertexAttribute &a = desc.vertexLayout.attributes[i];
        attrs[i] = { a.location, a.stream, MapVertexFormat(a.format), a.offset };
        used[a.stream] = true;
    }
    for (uint32_t s = 0; s < RHI_MAX_VERTEX_STREAMS; ++s)
        if (used[s])
            bindings[bindingCount++] = { s, desc.vertexLayout.strides[s],
                                         desc.vertexLayout.instanced[s] ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = bindingCount;
    vi.pVertexBindingDescriptions = bindings;
    vi.vertexAttributeDescriptionCount = desc.vertexLayout.attributeCount;
    vi.pVertexAttributeDescriptions = attrs;

    static const VkPrimitiveTopology topo[] = { VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
                                                VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = topo[(int)desc.topology];
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = desc.raster.fill == FillMode::Wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rs.cullMode = desc.raster.cull == CullMode::None ? VK_CULL_MODE_NONE : desc.raster.cull == CullMode::Front ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_BACK_BIT;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE; // D3D9 convention; the viewport is y-flipped, so screen winding matches
    rs.lineWidth = 1.0f;
    const FormatInfo &dfi = GetFormatInfo(desc.depthFormat);
    if (desc.raster.depthBias != 0.0f || desc.raster.slopeScaledBias != 0.0f)
    {
        rs.depthBiasEnable = VK_TRUE;
        // D3D9 DEPTHBIAS is in depth-range units; Vulkan's constant factor counts minimum resolvable steps
        const float steps = desc.depthFormat == Format::D16_UNORM ? 65535.0f : dfi.depth && desc.depthFormat != Format::D24_UNORM_S8_UINT ? 8388608.0f : 16777215.0f;
        rs.depthBiasConstantFactor = desc.raster.depthBias * steps;
        rs.depthBiasSlopeFactor = desc.raster.slopeScaledBias;
    }
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = (VkSampleCountFlagBits)std::max(1u, desc.sampleCount);
    VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable = desc.depthStencil.depthTest;
    ds.depthWriteEnable = desc.depthStencil.depthWrite;
    ds.depthCompareOp = MapCompare(desc.depthStencil.depthFunc);
    ds.stencilTestEnable = desc.depthStencil.stencilTest;
    auto face = [&](const StencilFaceState &f) {
        VkStencilOpState s = {};
        s.failOp = MapStencilOp(f.fail);
        s.passOp = MapStencilOp(f.pass);
        s.depthFailOp = MapStencilOp(f.depthFail);
        s.compareOp = MapCompare(f.func);
        s.compareMask = desc.depthStencil.stencilReadMask;
        s.writeMask = desc.depthStencil.stencilWriteMask;
        return s;
    };
    ds.front = face(desc.depthStencil.front);
    ds.back = face(desc.depthStencil.back);
    VkPipelineColorBlendAttachmentState blends[RHI_MAX_RENDER_TARGETS] = {};
    uint32_t colorCount = 0;
    VkFormat colorFormats[RHI_MAX_RENDER_TARGETS];
    for (uint32_t i = 0; i < RHI_MAX_RENDER_TARGETS && desc.colorFormats[i] != Format::Unknown; ++i)
    {
        const BlendState &b = desc.blend[i];
        blends[i].blendEnable = b.enable;
        blends[i].srcColorBlendFactor = MapBlend(b.srcColor);
        blends[i].dstColorBlendFactor = MapBlend(b.dstColor);
        blends[i].colorBlendOp = MapBlendOp(b.colorOp);
        blends[i].srcAlphaBlendFactor = MapBlend(b.srcAlpha);
        blends[i].dstAlphaBlendFactor = MapBlend(b.dstAlpha);
        blends[i].alphaBlendOp = MapBlendOp(b.alphaOp);
        blends[i].colorWriteMask = b.writeMask;
        colorFormats[i] = MapFormat(desc.colorFormats[i]).format;
        colorCount = i + 1;
    }
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = colorCount;
    cb.pAttachments = blends;
    const VkDynamicState dyns[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_BLEND_CONSTANTS };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 4;
    dy.pDynamicStates = dyns;
    VkPipelineRenderingCreateInfoKHR ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR };
    ri.colorAttachmentCount = colorCount;
    ri.pColorAttachmentFormats = colorFormats;
    ri.depthAttachmentFormat = dfi.depth ? MapFormat(desc.depthFormat).format : VK_FORMAT_UNDEFINED;
    ri.stencilAttachmentFormat = dfi.stencil ? ri.depthAttachmentFormat : VK_FORMAT_UNDEFINED;
    VkGraphicsPipelineCreateInfo gp = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gp.pNext = &ri;
    gp.stageCount = 2;
    gp.pStages = stages;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dy;
    gp.layout = m_pipelineLayout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(m_dev, m_pipelineCache, 1, &gp, nullptr, &pipeline);
    if (r != VK_SUCCESS)
    {
        if (log)
            Log(2, "vkCreateGraphicsPipelines(%s) failed: %s", desc.debugName ? desc.debugName : "?", VkResultName(r));
        return VK_NULL_HANDLE;
    }
    return pipeline;
}

// ---- persistent pipeline cache ------------------------------------------------------------------------------------
// Creates m_pipelineCache (from this GPU's saved driver data when it matches), opens the pipeline records and starts
// the prebuild. Without a cache directory only the in-memory VkPipelineCache exists.
void VulkanDevice::OpenPipelineStore(const DeviceDesc &desc)
{
    const bool prebuild = desc.prebuildPipelines;
    namespace fs = std::filesystem;
    std::string driverData;
    const fs::path directory = m_shaderCacheDirectory.empty() ? fs::path() : fs::path(m_shaderCacheDirectory) / "vulkan";
    if (!directory.empty() &&
        !m_store.Open(directory, [this](void *pipeline) { vkDestroyPipeline(m_dev, static_cast<VkPipeline>(pipeline), nullptr); },
                      desc.maxPrebuiltPipelines))
        Log(1, "vulkan: no pipeline cache, cannot use %s", directory.string().c_str());
    if (m_store.IsOpen())
    {
        char name[64];
        snprintf(name, sizeof(name), "driver-%04x-%04x.bin", m_props.vendorID, m_props.deviceID);
        m_driverCachePath = directory / name;
        // VkPipelineCacheHeaderVersionOne: drivers check it too, but some crash on another driver's data
        if (ReadWholeFile(m_driverCachePath, driverData))
        {
            uint32_t header[4] = {};
            if (driverData.size() >= 16 + VK_UUID_SIZE)
                memcpy(header, driverData.data(), sizeof(header));
            if (driverData.size() < 16 + VK_UUID_SIZE || header[0] < 16 + VK_UUID_SIZE || header[1] != VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
                header[2] != m_props.vendorID || header[3] != m_props.deviceID ||
                memcmp(driverData.data() + 16, m_props.pipelineCacheUUID, VK_UUID_SIZE) != 0)
            {
                Log(0, "vulkan: the saved pipeline cache is from another driver; rebuilding it");
                driverData.clear();
            }
        }
        m_driverCacheSavedBytes = driverData.size();
    }
    VkPipelineCacheCreateInfo pc = { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
    pc.initialDataSize = driverData.size();
    pc.pInitialData = driverData.empty() ? nullptr : driverData.data();
    if (vkCreatePipelineCache(m_dev, &pc, nullptr, &m_pipelineCache) != VK_SUCCESS)
    {
        pc.initialDataSize = 0;
        pc.pInitialData = nullptr;
        m_driverCacheSavedBytes = 0;
        if (!VK_CHECK(vkCreatePipelineCache(m_dev, &pc, nullptr, &m_pipelineCache)))
            return;
    }
    const size_t records = m_store.LoadedRecords().size();
    if (!records)
        return;
    // A CPU rasterizer compiles slowly and into a lot of memory: it only gets what the game asks for.
    if (!prebuild || m_caps.softwareRenderer)
    {
        Log(0, "vulkan: pipeline prebuild off (%u pipelines recorded)", (unsigned)records);
        return;
    }
    Log(0, "vulkan: building %u recorded pipelines in the background", (unsigned)records);
    m_store.StartPrebuild([this](PipelineStore &store) { PrebuildPipelines(store); });
}

// Prebuild thread: loads the modules of every record, then builds the pipelines on a few threads. The render thread
// may ask for any of them meanwhile; CreatePipeline takes a finished one or claims it and builds it itself.
void VulkanDevice::PrebuildPipelines(PipelineStore &store)
{
    const auto start = std::chrono::steady_clock::now();
    struct Job
    {
        PipelineDesc desc;
        VkShaderModule vs, ps;
        const std::string *record;
    };
    // one cache per stage: a module is only used in the stage it was recorded for (a damaged record could swap them)
    std::unordered_map<ModuleId, VkShaderModule, ModuleIdHash> modules[2];
    auto loadModule = [&](const ModuleId &id, ShaderStage stage) -> VkShaderModule {
        auto &cache = modules[stage == ShaderStage::Pixel];
        if (const auto found = cache.find(id); found != cache.end())
            return found->second;
        VkShaderModule module = VK_NULL_HANDLE;
        StoredShader shader;
        if (store.LoadShader(id, shader) && shader.language == ShaderLanguage::SPIRV && shader.stage == stage)
        {
            std::vector<uint32_t> words(shader.code.size() / 4);
            memcpy(words.data(), shader.code.data(), words.size() * 4);
            VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
            ci.codeSize = words.size() * 4;
            ci.pCode = words.data();
            if (words.empty() || words[0] != 0x07230203 || vkCreateShaderModule(m_dev, &ci, nullptr, &module) != VK_SUCCESS)
                module = VK_NULL_HANDLE;
        }
        cache.emplace(id, module);
        return module;
    };
    const std::vector<std::string> &records = store.LoadedRecords();
    std::vector<Job> jobs;
    jobs.reserve(records.size());
    uint32_t skipped = 0;
    for (const std::string &record : records)
    {
        if (store.Stopping())
            break;
        Job job;
        ModuleId vs, ps;
        if (!ParsePipeline(record, job.desc, vs, ps) || !PipelineDescValid(job.desc, m_caps) ||
            !(job.vs = loadModule(vs, ShaderStage::Vertex)) ||
            !(job.ps = loadModule(ps, ShaderStage::Pixel)))
        {
            ++skipped; // its shaders were never saved, or the files were damaged: the game builds it on use
            continue;
        }
        job.record = &record;
        jobs.push_back(job);
    }

    // a few threads: the driver compiles in parallel, and the game is loading its zones at the same time
    const unsigned threadCount = PipelineStore::PrebuildThreads();
    std::atomic<uint32_t> built{0}, failed{0};
    std::atomic<bool> stop{false};
    PipelineStore::ParallelFor(jobs.size(), threadCount, stop, [&](size_t i) {
        if (store.Stopping())
        {
            stop = true;
            return;
        }
        const Job &job = jobs[i];
        if (store.Claimed(*job.record))
            return;
        VkPipeline pipeline = BuildPipeline(job.desc, job.vs, job.ps, false);
        if (!pipeline)
        {
            ++failed;
            return;
        }
        ++built;
        if (!store.Offer(*job.record, pipeline)) // the game built it first, or past the cap: the driver cache keeps the code
            vkDestroyPipeline(m_dev, pipeline, nullptr);
    });
    for (auto &cache : modules)
        for (auto &module : cache)
            if (module.second)
                vkDestroyShaderModule(m_dev, module.second, nullptr);
    if (!store.Stopping())
        SaveDriverCache();
    char summary[256];
    snprintf(summary, sizeof(summary), "vulkan: prebuilt %u of %u recorded pipelines in %.2f s on %u threads (%u without saved shaders, %u failed)",
             built.load(), (unsigned)records.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(),
             threadCount, skipped, failed.load());
    store.SetSummary(summary);
}

// Render thread: prints what the prebuild threads logged, and its result once it is done.
void VulkanDevice::ReportPrebuild()
{
    FlushDeferredLogs();
    std::string summary;
    if (m_store.TakeSummary(summary))
        Log(0, "%s", summary.c_str());
}

// Writes the driver's pipeline cache when it grew since it was loaded or last saved.
void VulkanDevice::SaveDriverCache()
{
    if (m_driverCachePath.empty() || !m_pipelineCache)
        return;
    std::lock_guard<std::mutex> lock(m_driverCacheSaveMutex);
    size_t size = 0;
    // lavapipe returns a cut-off header and no code: nothing worth saving
    if (vkGetPipelineCacheData(m_dev, m_pipelineCache, &size, nullptr) != VK_SUCCESS || size < 16 + VK_UUID_SIZE ||
        size == m_driverCacheSavedBytes)
        return;
    std::vector<uint8_t> data(size);
    if (vkGetPipelineCacheData(m_dev, m_pipelineCache, &size, data.data()) != VK_SUCCESS || size < 16 + VK_UUID_SIZE)
        return;
    if (WriteFileAtomic(m_driverCachePath, data.data(), size))
        m_driverCacheSavedBytes = size;
}

void VulkanDevice::ClosePipelineStore()
{
    m_store.Close();
    SaveDriverCache();
    FlushDeferredLogs();
}

void VulkanDevice::DestroyPipeline(Pipeline h)
{
    VkPipelineObj *p = m_pipelines.Get(h.id);
    if (!p)
        return;
    DeferredDelete d = {};
    d.pipeline = p->pipeline;
    Defer(d);
    m_pipelines.Remove(h.id);
}

// ---- render passes ------------------------------------------------------------------------------------------------
void VulkanDevice::BeginRenderPass(const RenderPassDesc &desc)
{
    if (m_inPass)
        EndRenderPass();
    m_pass = desc;
    m_inPass = true;
    m_passSuspended = true; // ResumePass starts it
    ResumePass();
    // the clear applies once, at the pass start
    m_pass.clearFlags = 0;
}

void VulkanDevice::ResumePass()
{
    VkRenderingAttachmentInfoKHR colors[RHI_MAX_RENDER_TARGETS] = {};
    VkRenderingAttachmentInfoKHR depth = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR };
    VkExtent2D extent = { 0, 0 };
    for (uint32_t i = 0; i < m_pass.colorCount; ++i)
    {
        VkRenderingAttachmentInfoKHR &a = colors[i];
        a.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR;
        const RenderTargetView &v = m_pass.color[i];
        if (v.backbuffer)
        {
            if (Offscreen())
            {
                VkTextureObj *t = m_textures.Get(m_offscreen.id);
                if (t->layout != VK_IMAGE_LAYOUT_GENERAL)
                    TransitionTexture(*t, VK_IMAGE_LAYOUT_GENERAL);
                a.imageView = AttachmentView(*t, 0, 0);
                a.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            }
            else
            {
                VkImageLayout &l = m_swapLayouts[m_imageIndex];
                Transition(m_swapImages[m_imageIndex], VK_IMAGE_ASPECT_COLOR_BIT, l, VK_IMAGE_LAYOUT_GENERAL);
                l = VK_IMAGE_LAYOUT_GENERAL;
                a.imageView = m_swapViews[m_imageIndex];
                a.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            }
            extent = m_extent;
        }
        else
        {
            VkTextureObj *t = m_textures.Get(v.texture.id);
            if (!t)
                continue;
            if (t->layout != VK_IMAGE_LAYOUT_GENERAL)
                TransitionTexture(*t, VK_IMAGE_LAYOUT_GENERAL);
            a.imageView = AttachmentView(*t, v.mipLevel, v.slice);
            a.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            extent = { std::max(1u, t->desc.width >> v.mipLevel), std::max(1u, t->desc.height >> v.mipLevel) };
        }
        a.loadOp = (m_pass.clearFlags & CLEAR_COLOR) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        memcpy(a.clearValue.color.float32, m_pass.clearColor, 16);
    }
    bool hasStencil = false;
    if (m_pass.hasDepth)
    {
        VkTextureObj *t = m_textures.Get(m_pass.depth.texture.id);
        if (t)
        {
            if (t->layout != VK_IMAGE_LAYOUT_GENERAL)
                TransitionTexture(*t, VK_IMAGE_LAYOUT_GENERAL);
            depth.imageView = AttachmentView(*t, m_pass.depth.mipLevel, m_pass.depth.slice);
            depth.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            depth.loadOp = (m_pass.clearFlags & CLEAR_DEPTH) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
            depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            depth.clearValue.depthStencil = { m_pass.clearDepth, m_pass.clearStencil };
            hasStencil = GetFormatInfo(t->desc.format).stencil;
            if (!extent.width)
                extent = { std::max(1u, t->desc.width >> m_pass.depth.mipLevel), std::max(1u, t->desc.height >> m_pass.depth.mipLevel) };
        }
    }
    VkRenderingAttachmentInfoKHR stencil = depth;
    if (hasStencil)
        stencil.loadOp = (m_pass.clearFlags & CLEAR_STENCIL) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    VkRenderingInfoKHR ri = { VK_STRUCTURE_TYPE_RENDERING_INFO_KHR };
    ri.renderArea = { { 0, 0 }, extent };
    ri.layerCount = 1;
    ri.colorAttachmentCount = m_pass.colorCount;
    ri.pColorAttachments = colors;
    ri.pDepthAttachment = m_pass.hasDepth && depth.imageView ? &depth : nullptr;
    ri.pStencilAttachment = hasStencil ? &stencil : nullptr;
    m_cmdBeginRendering(m_cmd, &ri);
    m_passExtent = extent;
    m_passSuspended = false;
    m_stateDirty = true;
}

void VulkanDevice::SuspendPass()
{
    if (!m_inPass || m_passSuspended)
        return;
    m_cmdEndRendering(m_cmd);
    m_passSuspended = true;
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(m_cmd, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
}

void VulkanDevice::EndRenderPass()
{
    if (!m_inPass)
        return;
    SuspendPass();
    m_inPass = false;
}

void VulkanDevice::ClearAttachments(uint32_t clearFlags, const float color[4], float depth, uint8_t stencil, const Rect *rect)
{
    if (!m_inPass)
        return;
    if (m_passSuspended)
        ResumePass();
    VkClearAttachment atts[RHI_MAX_RENDER_TARGETS + 1];
    uint32_t n = 0;
    if (clearFlags & CLEAR_COLOR)
        for (uint32_t i = 0; i < m_pass.colorCount; ++i)
        {
            atts[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            atts[n].colorAttachment = i;
            memcpy(atts[n].clearValue.color.float32, color, 16);
            ++n;
        }
    if ((clearFlags & (CLEAR_DEPTH | CLEAR_STENCIL)) && m_pass.hasDepth)
    {
        VkTextureObj *t = m_textures.Get(m_pass.depth.texture.id);
        VkImageAspectFlags aspect = 0;
        if (clearFlags & CLEAR_DEPTH)
            aspect |= VK_IMAGE_ASPECT_DEPTH_BIT;
        if ((clearFlags & CLEAR_STENCIL) && t && GetFormatInfo(t->desc.format).stencil)
            aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
        if (aspect)
        {
            atts[n].aspectMask = aspect;
            atts[n].colorAttachment = 0;
            atts[n].clearValue.depthStencil = { depth, stencil };
            ++n;
        }
    }
    if (!n)
        return;
    VkClearRect cr = {};
    cr.layerCount = 1;
    if (rect)
    {
        const int32_t x0 = std::max(0, rect->x), y0 = std::max(0, rect->y);
        const int32_t x1 = std::min((int32_t)m_passExtent.width, rect->x + rect->width);
        const int32_t y1 = std::min((int32_t)m_passExtent.height, rect->y + rect->height);
        if (x1 <= x0 || y1 <= y0)
            return;
        cr.rect = { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } };
    }
    else
    {
        cr.rect = { { 0, 0 }, m_passExtent };
    }
    vkCmdClearAttachments(m_cmd, n, atts, 1, &cr);
}

// ---- draw state ---------------------------------------------------------------------------------------------------
void VulkanDevice::SetPipeline(Pipeline p)
{
    if (p.id != m_pipeline.id)
    {
        m_pipeline = p;
        m_stateDirty = true;
    }
}

void VulkanDevice::SetViewport(const Viewport &v)
{
    // y flipped: D3D's y-up clip space onto Vulkan's y-down framebuffer
    m_viewport = { v.x, v.y + v.height, v.width, -v.height, v.minDepth, v.maxDepth };
    if (m_cmd && m_inPass && !m_passSuspended)
        vkCmdSetViewport(m_cmd, 0, 1, &m_viewport);
}

void VulkanDevice::SetScissor(const Rect &r)
{
    m_scissor = { { std::max(0, r.x), std::max(0, r.y) }, { (uint32_t)std::max(0, r.width), (uint32_t)std::max(0, r.height) } };
    if (m_cmd && m_inPass && !m_passSuspended)
        vkCmdSetScissor(m_cmd, 0, 1, &m_scissor);
}

void VulkanDevice::SetStencilReference(uint8_t ref)
{
    m_stencilRef = ref;
    if (m_cmd && m_inPass && !m_passSuspended)
        vkCmdSetStencilReference(m_cmd, VK_STENCIL_FACE_FRONT_AND_BACK, ref);
}

void VulkanDevice::SetBlendConstant(const float rgba[4])
{
    memcpy(m_blendConst, rgba, 16);
    if (m_cmd && m_inPass && !m_passSuspended)
        vkCmdSetBlendConstants(m_cmd, m_blendConst);
}

void VulkanDevice::SetVertexBuffer(uint32_t stream, Buffer b, uint64_t offset, uint32_t stride)
{
    if (stream < RHI_MAX_VERTEX_STREAMS)
        m_streams[stream] = { b, offset, stride };
}

void VulkanDevice::SetIndexBuffer(Buffer b, uint64_t offset, bool index32)
{
    m_indexBuffer = b;
    m_indexOffset = offset;
    m_index32 = index32;
}

void VulkanDevice::SetConstants(ShaderStage stage, const void *data, uint32_t size)
{
    const int s = stage == ShaderStage::Vertex ? 0 : 1;
    memcpy(m_constData[s].data(), data, std::min<size_t>(size, m_constData[s].size()));
    m_constDirty[s] = true;
}

void VulkanDevice::SetTexture(ShaderStage stage, uint32_t slot, Texture t, Sampler s)
{
    TexBinding *b = stage == ShaderStage::Pixel ? (slot < RHI_MAX_PS_SAMPLERS ? &m_psTex[slot] : nullptr)
                                                : (slot < RHI_MAX_VS_SAMPLERS ? &m_vsTex[slot] : nullptr);
    if (!b)
        return;
    if (b->texture.id != t.id || b->sampler.id != s.id)
    {
        b->texture = t;
        b->sampler = s;
        m_bindingsDirty = true;
    }
}

VkDescriptorPool VulkanDevice::CreateDescriptorPool()
{
    constexpr uint32_t sets = 4096;
    const VkDescriptorPoolSize sizes[] = { { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2 * sets },
                                           { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                             (RHI_MAX_PS_SAMPLERS + RHI_MAX_VS_SAMPLERS) * sets } };
    VkDescriptorPoolCreateInfo dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dpi.maxSets = sets;
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = sizes;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    return VK_CHECK(vkCreateDescriptorPool(m_dev, &dpi, nullptr, &pool)) ? pool : VK_NULL_HANDLE;
}

// A map draws far more distinct bindings than one pool holds: move on to the next pool, creating it on first need.
VkDescriptorSet VulkanDevice::AllocateDescriptorSet(Frame &f)
{
    for (bool fresh = false;; ++f.descPool)
    {
        if (f.descPool >= f.descPools.size())
        {
            const VkDescriptorPool pool = CreateDescriptorPool();
            if (!pool)
                break;
            f.descPools.push_back(pool);
            fresh = true;
        }
        VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = f.descPools[f.descPool];
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &m_setLayout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        const VkResult r = vkAllocateDescriptorSets(m_dev, &ai, &set);
        if (r == VK_SUCCESS)
            return set;
        // an empty pool that cannot hold one set will not be helped by another
        if (fresh || (r != VK_ERROR_OUT_OF_POOL_MEMORY && r != VK_ERROR_FRAGMENTED_POOL))
        {
            Log(2, "vkAllocateDescriptorSets: %s", VkResultName(r));
            break;
        }
    }
    return VK_NULL_HANDLE;
}

bool VulkanDevice::BindForDraw()
{
    if (m_passSuspended)
        ResumePass();
    Frame &f = m_frames[m_frameIndex];
    if (m_stateDirty)
    {
        if (VkPipelineObj *p = m_pipelines.Get(m_pipeline.id))
            vkCmdBindPipeline(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->pipeline);
        vkCmdSetViewport(m_cmd, 0, 1, &m_viewport);
        VkRect2D sc = m_scissor.extent.width ? m_scissor : VkRect2D{ { 0, 0 }, m_passExtent };
        vkCmdSetScissor(m_cmd, 0, 1, &sc);
        vkCmdSetStencilReference(m_cmd, VK_STENCIL_FACE_FRONT_AND_BACK, m_stencilRef);
        vkCmdSetBlendConstants(m_cmd, m_blendConst);
        m_stateDirty = false; // every pipeline shares one layout: the bound descriptor set stays valid
    }
    for (int s = 0; s < 2; ++s)
    {
        if (!m_constDirty[s])
            continue;
        RingSpan span = RingAlloc(f.constants, m_constData[s].size(), m_props.limits.minUniformBufferOffsetAlignment, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        if (!span.ptr)
            return false;
        memcpy(span.ptr, m_constData[s].data(), m_constData[s].size());
        if (span.buffer != m_constBuffer[s])
            m_bindingsDirty = true;
        m_constBuffer[s] = span.buffer;
        m_constOffset[s] = span.offset;
        m_constDirty[s] = false;
    }
    if (m_bindingsDirty || !m_set)
    {
        m_set = AllocateDescriptorSet(f);
        if (!m_set)
            return false;
        VkDescriptorBufferInfo bufs[2] = { { m_constBuffer[0], 0, RHI_VS_CONSTANT_BYTES }, { m_constBuffer[1], 0, RHI_PS_CONSTANT_BYTES } };
        VkDescriptorImageInfo imgs[RHI_MAX_PS_SAMPLERS + RHI_MAX_VS_SAMPLERS];
        VkWriteDescriptorSet writes[2 + RHI_MAX_PS_SAMPLERS + RHI_MAX_VS_SAMPLERS];
        for (uint32_t i = 0; i < 2; ++i)
        {
            writes[i] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            writes[i].dstSet = m_set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            writes[i].pBufferInfo = &bufs[i];
        }
        for (uint32_t i = 0; i < RHI_MAX_PS_SAMPLERS + RHI_MAX_VS_SAMPLERS; ++i)
        {
            const TexBinding &b = i < RHI_MAX_PS_SAMPLERS ? m_psTex[i] : m_vsTex[i - RHI_MAX_PS_SAMPLERS];
            VkTextureObj *t = m_textures.Get(b.texture.id);
            VkSampler *s = m_samplers.Get(b.sampler.id);
            // the shader declares the stage's sampler with the texture's type; an unbound stage gets a 2D dummy
            if (!t || !t->view)
                t = m_textures.Get(m_dummyTex2D.id);
            imgs[i].sampler = s ? *s : m_dummySampler;
            imgs[i].imageView = t->view;
            imgs[i].imageLayout = t->layout == VK_IMAGE_LAYOUT_GENERAL ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            writes[2 + i] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            writes[2 + i].dstSet = m_set;
            writes[2 + i].dstBinding = 2 + i;
            writes[2 + i].descriptorCount = 1;
            writes[2 + i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[2 + i].pImageInfo = &imgs[i];
        }
        vkUpdateDescriptorSets(m_dev, (uint32_t)(sizeof(writes) / sizeof(writes[0])), writes, 0, nullptr);
        m_bindingsDirty = false;
    }
    const uint32_t offsets[2] = { (uint32_t)m_constOffset[0], (uint32_t)m_constOffset[1] };
    vkCmdBindDescriptorSets(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, 1, &m_set, 2, offsets);
    for (uint32_t s = 0; s < RHI_MAX_VERTEX_STREAMS; ++s)
    {
        VkBufferObj *b = m_buffers.Get(m_streams[s].buffer.id);
        if (!b || !b->buffer) // nothing bound, or the buffer has been destroyed
            continue;
        VkDeviceSize off = m_streams[s].offset;
        if (b->slices)
        {
            off += b->sliceStride * b->current;
            b->sliceLastUse[b->current] = m_frameNumber;
        }
        vkCmdBindVertexBuffers(m_cmd, s, 1, &b->buffer, &off);
    }
    return true;
}

void VulkanDevice::Draw(uint32_t vertexCount, uint32_t firstVertex, uint32_t instanceCount)
{
    if (!m_inPass || !vertexCount)
        return;
    if (BindForDraw())
        vkCmdDraw(m_cmd, vertexCount, instanceCount, firstVertex, 0);
}

void VulkanDevice::DrawIndexed(uint32_t indexCount, uint32_t firstIndex, int32_t baseVertex, uint32_t instanceCount)
{
    if (!m_inPass || !indexCount)
        return;
    if (!BindForDraw())
        return;
    VkBufferObj *ib = m_buffers.Get(m_indexBuffer.id);
    if (!ib || !ib->buffer)
        return;
    VkDeviceSize off = m_indexOffset;
    if (ib->slices)
    {
        off += ib->sliceStride * ib->current;
        ib->sliceLastUse[ib->current] = m_frameNumber;
    }
    vkCmdBindIndexBuffer(m_cmd, ib->buffer, off, m_index32 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(m_cmd, indexCount, instanceCount, firstIndex, baseVertex, 0);
}

// ---- copies / readback --------------------------------------------------------------------------------------------
void VulkanDevice::CopyTexture(Texture srcH, const TextureRegion &sr, Texture dstH, const TextureRegion &dr, bool linearFilter)
{
    VkTextureObj *src = m_textures.Get(srcH.id), *dst = m_textures.Get(dstH.id);
    if (!src || !dst)
        return;
    VK_RECORDING_CMD();
    const bool pass = m_inPass && !m_passSuspended;
    if (pass)
        SuspendPass();
    const VkImageLayout ks = src->layout, kd = dst->layout;
    TransitionTexture(*src, VK_IMAGE_LAYOUT_GENERAL);
    TransitionTexture(*dst, VK_IMAGE_LAYOUT_GENERAL);
    const uint32_t sw = sr.width ? sr.width : std::max(1u, src->desc.width >> sr.mipLevel);
    const uint32_t sh = sr.height ? sr.height : std::max(1u, src->desc.height >> sr.mipLevel);
    const uint32_t dw = dr.width ? dr.width : std::max(1u, dst->desc.width >> dr.mipLevel);
    const uint32_t dh = dr.height ? dr.height : std::max(1u, dst->desc.height >> dr.mipLevel);
    const VkImageAspectFlags aspect = AspectOf(src->desc.format);
    if (sw == dw && sh == dh && src->format == dst->format && src->desc.sampleCount == dst->desc.sampleCount)
    {
        VkImageCopy c = {};
        c.srcSubresource = { aspect, sr.mipLevel, sr.slice, 1 };
        c.srcOffset = { (int32_t)sr.x, (int32_t)sr.y, 0 };
        c.dstSubresource = { aspect, dr.mipLevel, dr.slice, 1 };
        c.dstOffset = { (int32_t)dr.x, (int32_t)dr.y, 0 };
        c.extent = { sw, sh, 1 };
        vkCmdCopyImage(m_cmd, src->image, VK_IMAGE_LAYOUT_GENERAL, dst->image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    }
    else if (src->desc.sampleCount > 1 && sw == dw && sh == dh)
    {
        VkImageResolve r = {};
        r.srcSubresource = { aspect, sr.mipLevel, sr.slice, 1 };
        r.srcOffset = { (int32_t)sr.x, (int32_t)sr.y, 0 };
        r.dstSubresource = { aspect, dr.mipLevel, dr.slice, 1 };
        r.dstOffset = { (int32_t)dr.x, (int32_t)dr.y, 0 };
        r.extent = { sw, sh, 1 };
        vkCmdResolveImage(m_cmd, src->image, VK_IMAGE_LAYOUT_GENERAL, dst->image, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    }
    else
    {
        VkImageBlit b = {};
        b.srcSubresource = { aspect, sr.mipLevel, sr.slice, 1 };
        b.srcOffsets[0] = { (int32_t)sr.x, (int32_t)sr.y, 0 };
        b.srcOffsets[1] = { (int32_t)(sr.x + sw), (int32_t)(sr.y + sh), 1 };
        b.dstSubresource = { aspect, dr.mipLevel, dr.slice, 1 };
        b.dstOffsets[0] = { (int32_t)dr.x, (int32_t)dr.y, 0 };
        b.dstOffsets[1] = { (int32_t)(dr.x + dw), (int32_t)(dr.y + dh), 1 };
        vkCmdBlitImage(m_cmd, src->image, VK_IMAGE_LAYOUT_GENERAL, dst->image, VK_IMAGE_LAYOUT_GENERAL, 1, &b,
                       linearFilter && !GetFormatInfo(src->desc.format).depth ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    }
    TransitionTexture(*src, ks == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : ks);
    TransitionTexture(*dst, kd == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : kd);
    if (pass)
        ResumePass();
    if (!m_inFrame)
        ImmediateSubmitAndWait();
}

void VulkanDevice::CopyBackbufferToTexture(Texture dstH, const TextureRegion &dr, bool linearFilter)
{
    if (Offscreen())
    {
        TextureRegion sr;
        CopyTexture(m_offscreen, sr, dstH, dr, linearFilter);
        return;
    }
    VkTextureObj *dst = m_textures.Get(dstH.id);
    if (!dst || !m_inFrame)
        return;
    const bool pass = m_inPass && !m_passSuspended;
    if (pass)
        SuspendPass();
    VkImageLayout *layout;
    VkImage bb = BackbufferImage(&layout);
    Transition(bb, VK_IMAGE_ASPECT_COLOR_BIT, *layout, VK_IMAGE_LAYOUT_GENERAL);
    *layout = VK_IMAGE_LAYOUT_GENERAL;
    const VkImageLayout kd = dst->layout;
    TransitionTexture(*dst, VK_IMAGE_LAYOUT_GENERAL);
    VkImageBlit b = {};
    b.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    b.srcOffsets[1] = { (int32_t)m_extent.width, (int32_t)m_extent.height, 1 };
    b.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, dr.mipLevel, dr.slice, 1 };
    b.dstOffsets[0] = { (int32_t)dr.x, (int32_t)dr.y, 0 };
    b.dstOffsets[1] = { (int32_t)(dr.x + (dr.width ? dr.width : dst->desc.width)), (int32_t)(dr.y + (dr.height ? dr.height : dst->desc.height)), 1 };
    vkCmdBlitImage(m_cmd, bb, VK_IMAGE_LAYOUT_GENERAL, dst->image, VK_IMAGE_LAYOUT_GENERAL, 1, &b,
                   linearFilter ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    TransitionTexture(*dst, kd == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : kd);
    if (pass)
        ResumePass();
}

bool VulkanDevice::ReadTexture(Texture h, const TextureRegion &region, void *out, uint32_t outRowPitch)
{
    VkTextureObj *t = m_textures.Get(h.id);
    if (!t)
        return false;
    const uint32_t w = region.width ? region.width : std::max(1u, t->desc.width >> region.mipLevel);
    const uint32_t hh = region.height ? region.height : std::max(1u, t->desc.height >> region.mipLevel);
    const FormatInfo &fi = GetFormatInfo(t->desc.format);
    const uint32_t tight = FormatRowPitch(t->desc.format, w);
    const uint32_t rows = (hh + fi.blockHeight - 1) / fi.blockHeight;
    VkBuffer buf;
    Allocation a;
    if (!MakeBuffer((VkDeviceSize)tight * rows, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &buf, &a))
        return false;
    VK_RECORDING_CMD();
    const bool pass = m_inPass && !m_passSuspended;
    if (pass)
        SuspendPass();
    const VkImageLayout keep = t->layout;
    TransitionTexture(*t, VK_IMAGE_LAYOUT_GENERAL);
    VkBufferImageCopy c = {};
    c.imageSubresource = { fi.depth ? (VkImageAspectFlags)VK_IMAGE_ASPECT_DEPTH_BIT : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, region.mipLevel, region.slice, 1 };
    c.imageOffset = { (int32_t)region.x, (int32_t)region.y, 0 };
    c.imageExtent = { w, hh, 1 };
    vkCmdCopyImageToBuffer(m_cmd, t->image, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &c);
    TransitionTexture(*t, keep == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : keep);
    ImmediateSubmitAndWait();
    if (pass && m_inPass && m_passSuspended)
        ResumePass();
    for (uint32_t y = 0; y < rows; ++y)
        memcpy((uint8_t *)out + (size_t)y * (outRowPitch ? outRowPitch : tight), a.mapped + (size_t)y * tight, tight);
    vkDestroyBuffer(m_dev, buf, nullptr);
    m_mem.Free(a);
    return true;
}

bool VulkanDevice::ReadBackbuffer(void *outRGBA8, uint32_t outRowPitch)
{
    const uint32_t tight = m_extent.width * 4;
    if (!outRGBA8 || (outRowPitch && outRowPitch < tight))
        return false;
    if (Offscreen())
    {
        TextureRegion r;
        if (!ReadTexture(m_offscreen, r, outRGBA8, outRowPitch))
            return false;
    }
    else
    {
        if (!m_inFrame || !m_swapReadable)
            return false;
        VkBuffer buf;
        Allocation a;
        if (!MakeBuffer((VkDeviceSize)tight * m_extent.height, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &buf, &a))
            return false;
        const bool pass = m_inPass && !m_passSuspended;
        if (pass)
            SuspendPass();
        VkImageLayout *layout;
        VkImage bb = BackbufferImage(&layout);
        Transition(bb, VK_IMAGE_ASPECT_COLOR_BIT, *layout, VK_IMAGE_LAYOUT_GENERAL);
        *layout = VK_IMAGE_LAYOUT_GENERAL;
        VkBufferImageCopy c = {};
        c.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        c.imageExtent = { m_extent.width, m_extent.height, 1 };
        vkCmdCopyImageToBuffer(m_cmd, bb, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &c);
        ImmediateSubmitAndWait();
        if (pass)
            ResumePass();
        for (uint32_t y = 0; y < m_extent.height; ++y)
            memcpy((uint8_t *)outRGBA8 + (size_t)y * (outRowPitch ? outRowPitch : tight), a.mapped + (size_t)y * tight, tight);
        vkDestroyBuffer(m_dev, buf, nullptr);
        m_mem.Free(a);
    }
    // BGRA backbuffers come back as RGBA
    if (m_swapFormat == Format::BGRA8_UNORM)
    {
        const uint32_t pitch = outRowPitch ? outRowPitch : tight;
        for (uint32_t y = 0; y < m_extent.height; ++y)
        {
            uint8_t *p = (uint8_t *)outRGBA8 + (size_t)y * pitch;
            for (uint32_t x = 0; x < m_extent.width; ++x, p += 4)
                std::swap(p[0], p[2]);
        }
    }
    return true;
}

// ---- queries ------------------------------------------------------------------------------------------------------
uint32_t VulkanDevice::TakeQueryIndex(bool occlusion)
{
    std::vector<uint32_t> &freeList = occlusion ? m_freeOcclusion : m_freeTimestamp;
    uint32_t &next = occlusion ? m_nextOcclusion : m_nextTimestamp;
    if (!freeList.empty())
    {
        const auto index = freeList.back();
        freeList.pop_back();
        return index;
    }
    if (next < kQueriesPerPool)
        return next++;
    Log(1, "out of %s queries", occlusion ? "occlusion" : "timestamp");
    return UINT32_MAX;
}

void VulkanDevice::ReleaseQueryIndex(const VkQueryObj &query)
{
    if (query.submittedFrame > CompletedFrame())
    {
        DeferredDelete retired{};
        retired.frame = query.submittedFrame;
        retired.queryIndex = query.index;
        retired.occlusionQuery = query.occlusion;
        m_deferred.push_back(retired);
    }
    else
        (query.occlusion ? m_freeOcclusion : m_freeTimestamp).push_back(query.index);
}

bool VulkanDevice::PrepareQuery(VkQueryObj &query)
{
    query.hasResult = false;
    if (query.submittedFrame > CompletedFrame())
    {
        // A host reset cannot run while a recorded or submitted draw still uses this slot.
        const auto next = TakeQueryIndex(query.occlusion);
        if (next == UINT32_MAX)
            return false;
        ReleaseQueryIndex(query);
        query.index = next;
    }
    m_resetQueryPool(m_dev, query.occlusion ? m_occlusionPool : m_timestampPool, query.index, 1);
    query.submittedFrame = 0;
    return true;
}

Query VulkanDevice::CreateQuery(bool occlusion)
{
    if (!(occlusion ? m_occlusionPool : m_timestampPool))
        return Query{};
    VkQueryObj query;
    query.occlusion = occlusion;
    query.index = TakeQueryIndex(occlusion);
    return query.index == UINT32_MAX ? Query{} : Query{m_queries.Add(query)};
}

void VulkanDevice::DestroyQuery(Query h)
{
    VkQueryObj *q = m_queries.Get(h.id);
    if (!q)
        return;
    if (q->active)
        EndQuery(h);
    ReleaseQueryIndex(*q);
    m_queries.Remove(h.id);
}

void VulkanDevice::BeginQuery(Query h)
{
    VkQueryObj *q = m_queries.Get(h.id);
    if (!q || !q->occlusion || q->active || !m_inPass || !PrepareQuery(*q))
        return;
    if (m_passSuspended)
        ResumePass();
    vkCmdBeginQuery(m_cmd, m_occlusionPool, q->index, 0);
    q->active = true;
}

void VulkanDevice::EndQuery(Query h)
{
    VkQueryObj *q = m_queries.Get(h.id);
    if (!q || !m_cmd)
        return;
    if (q->occlusion)
    {
        if (!q->active)
            return;
        if (m_passSuspended)
            ResumePass();
        vkCmdEndQuery(m_cmd, m_occlusionPool, q->index);
        q->active = false;
    }
    else
    {
        if (!PrepareQuery(*q))
            return;
        vkCmdWriteTimestamp(m_cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_timestampPool, q->index);
    }
    q->submittedFrame = m_frameNumber;
    q->hasResult = true;
}

bool VulkanDevice::GetQueryResult(Query h, uint64_t *result, bool wait)
{
    VkQueryObj *q = m_queries.Get(h.id);
    if (!q || !q->hasResult || !result)
        return false;
    if (q->submittedFrame == m_frameNumber && m_inFrame)
    {
        if (!wait)
            return false;
        ImmediateSubmitAndWait();
    }
    VkResult r = vkGetQueryPoolResults(m_dev, q->occlusion ? m_occlusionPool : m_timestampPool, q->index, 1, sizeof(uint64_t), result,
                                       sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | (wait ? VK_QUERY_RESULT_WAIT_BIT : 0));
    if (r == VK_SUCCESS && !q->occlusion)
        *result = (uint64_t)((double)*result * m_props.limits.timestampPeriod); // nanoseconds
    return r == VK_SUCCESS;
}

void VulkanDevice::WaitIdle()
{
    if (m_cmd)
        ImmediateSubmitAndWait();
    if (VK_CHECK(vkDeviceWaitIdle(m_dev)))
        FlushDeferred(m_frameNumber);
}

Device *CreateVulkanDevice(const DeviceDesc &desc)
{
    VulkanDevice *d = new VulkanDevice();
    if (!d->Init(desc))
    {
        delete d;
        return nullptr;
    }
    return d;
}

} // namespace rhi
