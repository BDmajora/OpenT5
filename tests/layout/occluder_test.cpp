#include <gfx_d3d/r_dpvs_static.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

static void Check(bool ok, const char *context)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", context);
        std::exit(1);
    }
}

// Enumerate all eight corners to get an independent reference for the plane extrema.
static bool TestGroup(const float (&bounds)[2][3], const float (*planes)[4], bool full)
{
    for (int plane = 0; plane < 5; ++plane)
    {
        bool negligible = true;
        for (int corner = 0; corner < 8; ++corner)
        {
            const auto &p = planes[plane];
            const float distance = p[0] * bounds[corner & 1][0] + p[1] * bounds[(corner >> 1) & 1][1]
                + p[2] * bounds[corner >> 2][2] - p[3];
            if (full && distance >= 0)
                return false;
            if (distance < 0)
                negligible = false;
        }
        if (!full && negligible)
            return true;
    }
    return full;
}

bool Assert_MyHandler(const char *, int, int, const char *, ...) { return true; }

int main()
{
    uint32_t state = 71403;
    const auto sample = [&state](int width) {
        state = state * 1664525u + 1013904223u;
        return static_cast<int>((state >> 16) % static_cast<unsigned>(width));
    };
    for (int trial = 0; trial < 4096; ++trial)
    {
        alignas(16) float planes[20][4];
        for (auto &plane : planes)
        {
            for (int axis = 0; axis < 3; ++axis)
                plane[axis] = static_cast<float>(sample(9) - 4);
            plane[3] = static_cast<float>(sample(69) - 24);
        }
        float bounds[2][3];
        for (int axis = 0; axis < 3; ++axis)
        {
            bounds[0][axis] = static_cast<float>(sample(17) - 8);
            bounds[1][axis] = bounds[0][axis] + static_cast<float>(sample(8));
        }
        int count = trial % 5;
        bool fullyHidden = false;
        for (int i = 0; i < count; ++i)
            fullyHidden |= TestGroup(bounds, planes + 5 * i, true);
        Check((TestOccluders(bounds, count, planes) != 0) == fullyHidden, "full occlusion agrees with box corners");

        float expected[20][4];
        std::memcpy(expected, planes, sizeof(planes));
        int expectedCount = count;
        bool retained = true;
        for (int i = 0; i < expectedCount; ++i)
        {
            auto *group = expected + 5 * i;
            if (TestGroup(bounds, group, true))
            {
                expectedCount = 0;
                retained = false;
                break;
            }
            if (TestGroup(bounds, group, false))
            {
                --expectedCount;
                if (expectedCount != i)
                    std::swap_ranges(group, group + 5, expected + 5 * expectedCount);
            }
        }
        Check(TestOccludersPartial(bounds, &count, planes) == (retained ? planes : nullptr), "partial occlusion return value");
        Check(count == expectedCount && !std::memcmp(planes, expected, sizeof(planes)), "partial occlusion retains whole plane groups");
    }

    float bounds[2][3] = {{-2, -2, -2}, {2, 2, 2}};
    alignas(16) float planes[5][4]{};
    for (auto &plane : planes)
        plane[3] = 1;
    planes[0][0] = std::numeric_limits<float>::quiet_NaN();
    Check(!TestOccluders(bounds, 1, planes), "an invalid plane cannot hide a box");
    std::puts("PASS: occluder full and partial box tests match the corner reference");
}
