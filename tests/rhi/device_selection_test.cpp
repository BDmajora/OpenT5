// device_selection_test.cpp - the Vulkan adapter and queue ranking, on made-up adapters (no driver needed).
#include <gfx_rhi/vulkan/device_selection.h>

#include <stdio.h>

using namespace rhi;

static int s_fails;

static void Expect(const char *what, const std::vector<VulkanAdapter> &adapters, bool surface, int adapter, uint32_t queue, int skipped)
{
    const VulkanSelection s = SelectVulkanAdapter(adapters, surface);
    if (s.adapter == adapter && (adapter < 0 || s.queueFamily == queue) && s.skipped == skipped)
        return;
    printf("FAIL: %s: adapter %d queue %u skipped %d, want %d %u %d\n", what, s.adapter, s.queueFamily, s.skipped, adapter, queue, skipped);
    ++s_fails;
}

static VulkanAdapter Make(VulkanAdapterType type, std::vector<VulkanQueueFamily> queues)
{
    VulkanAdapter a;
    a.type = type;
    a.api11 = a.dynamicRendering = a.swapchain = true;
    a.queues = std::move(queues);
    return a;
}

int main()
{
    const VulkanQueueFamily both{ true, true }, render{ true, false }, present{ false, true };
    const VulkanAdapter discrete = Make(VulkanAdapterType::Discrete, { both });
    const VulkanAdapter discreteNoPresent = Make(VulkanAdapterType::Discrete, { render });
    const VulkanAdapter integrated = Make(VulkanAdapterType::Integrated, { both });
    const VulkanAdapter cpu = Make(VulkanAdapterType::Other, { both });

    Expect("no adapters", {}, true, -1, 0, -1);
    Expect("discrete wins", { cpu, integrated, discrete }, true, 2, 0, -1);
    Expect("ties keep the loader's order", { discrete, discrete }, true, 0, 0, -1);
    // NVIDIA with SDL's offscreen driver: only the software device can present to the surface
    Expect("present support beats rank", { discreteNoPresent, cpu }, true, 1, 0, 0);
    Expect("rank decides without a surface", { discreteNoPresent, cpu }, false, 0, 0, -1);
    Expect("nothing can present", { discreteNoPresent }, true, -1, 0, 0);
    Expect("skips queues that cannot present", { Make(VulkanAdapterType::Discrete, { present, render, both }) }, true, 0, 2, -1);
    Expect("separate graphics and present queues", { Make(VulkanAdapterType::Discrete, { render, present }), cpu }, true, 1, 0, 0);
    Expect("compute and present only", { Make(VulkanAdapterType::Discrete, { present }) }, false, -1, 0, -1);

    VulkanAdapter a = cpu;
    a.preferred = true;
    Expect("preferred adapter", { discrete, a }, true, 1, 0, -1);
    a = discreteNoPresent;
    a.preferred = true;
    Expect("preferred adapter that cannot present", { integrated, a }, true, 0, 0, 1);
    a = discrete;
    a.swapchain = false;
    Expect("no swapchain support", { a, cpu }, true, 1, 0, 0);
    Expect("swapchain not needed headless", { a, cpu }, false, 0, 0, -1);
    a = discrete;
    a.api11 = false;
    Expect("Vulkan 1.0", { a, cpu }, true, 1, 0, -1);
    a = discrete;
    a.dynamicRendering = false;
    Expect("no dynamic rendering", { a, cpu }, false, 1, 0, -1);
    Expect("unusable only", { a }, true, -1, 0, -1);

    printf(s_fails ? "FAIL: Vulkan device selection\n" : "PASS: Vulkan device selection\n");
    return s_fails ? 1 : 0;
}
