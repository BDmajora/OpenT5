// device_selection.h - which physical device and queue family the Vulkan backend uses.
// Kept free of Vulkan types so the ranking can be tested with made-up adapters.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <vector>

namespace rhi
{

enum class VulkanAdapterType : uint8_t { Other, Integrated, Discrete };

struct VulkanQueueFamily
{
    bool graphics = false;
    bool present = false;        // to the surface this device is created for; ignored without one
};

struct VulkanAdapter
{
    VulkanAdapterType type = VulkanAdapterType::Other;
    bool preferred = false;      // matches DeviceDesc::preferredAdapter
    bool api11 = false;
    bool dynamicRendering = false;
    bool swapchain = false;      // VK_KHR_swapchain, and at least one surface format and present mode
    std::vector<VulkanQueueFamily> queues;
};

struct VulkanSelection
{
    int adapter = -1;            // -1: none is usable
    uint32_t queueFamily = 0;
    int skipped = -1;            // an adapter that ranks higher and only lacks presentation to this surface, or -1
};

inline int VulkanQueueFor(const VulkanAdapter &a, bool hasSurface)
{
    for (size_t i = 0; i < a.queues.size(); ++i)
        if (a.queues[i].graphics && (!hasSurface || a.queues[i].present))
            return (int)i;
    return -1;
}

// The best ranked adapter that can do the whole job: an adapter that cannot present to the surface loses to one that
// can, whatever its rank. Ties go to the first adapter, the order in which the loader lists them.
inline VulkanSelection SelectVulkanAdapter(const std::vector<VulkanAdapter> &adapters, bool hasSurface)
{
    VulkanSelection out;
    int best = -1, bestSkipped = -1;
    for (size_t i = 0; i < adapters.size(); ++i)
    {
        const VulkanAdapter &a = adapters[i];
        if (!a.api11 || !a.dynamicRendering || VulkanQueueFor(a, false) < 0)
            continue;
        const int score = (a.preferred ? 10 : 0) + (int)a.type;
        const int queue = VulkanQueueFor(a, hasSurface);
        if (queue < 0 || (hasSurface && !a.swapchain))
        {
            if (score > bestSkipped)
            {
                bestSkipped = score;
                out.skipped = (int)i;
            }
            continue;
        }
        if (score > best)
        {
            best = score;
            out.adapter = (int)i;
            out.queueFamily = (uint32_t)queue;
        }
    }
    if (bestSkipped <= best)
        out.skipped = -1;
    return out;
}

} // namespace rhi
