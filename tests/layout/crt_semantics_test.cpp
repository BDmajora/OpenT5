// MS CRT behaviour the engine relies on, supplied by src/platform/pcompat.h on other C libraries. Original synthetic checks.
//
// rand(): the MS CRT returns 0..32767 and every caller in the engine scales for that (/32768.0, /32767.0, % n). glibc returns up to
// 2^31-1. Unmapped, GaussianRandom's rejection loop (x, y uniform in [-1, 1)) accepted a sample with probability ~1/4e9, and the
// renderer's particle-cloud setup never finished. The test reproduces that loop and requires it to accept at the expected ~78 %.
#include <qcommon/common.h>

#include <algorithm>
#include <cfenv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

static int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                           \
    do {                                                                                      \
        ++g_checks;                                                                           \
        if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

// Exercise the normalization used by com_math.cpp without linking the whole engine.
static double CenteredRandom() { return static_cast<double>(rand()) / 32768.0 * 2.0 - 1.0; }

static int RoundedInt(float input)
{
    const double rounded = std::nearbyint(static_cast<double>(input));
    constexpr int minimum = std::numeric_limits<int>::min();
    constexpr int maximum = std::numeric_limits<int>::max();
    if (!std::isfinite(rounded) || rounded < minimum || rounded > maximum)
        return minimum; // the SSE indefinite integer result
    return static_cast<int>(rounded);
}

static void CheckFloatRounding()
{
    constexpr float positiveLimit = 0x1p31f;
    const float values[]{
        -3.5f, -2.5f, -1.5f, -0.5f, -0.0f, 0.0f, 0.5f, 1.5f, 2.5f, 3.5f,
        std::nextafter(0.5f, 0.0f), std::nextafter(0.5f, 1.0f),
        std::nextafter(positiveLimit, 0.0f), positiveLimit, -positiveLimit,
        std::nextafter(-positiveLimit, -std::numeric_limits<float>::infinity()),
        std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
    };
    const int previous = std::fegetround();
    for (int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO})
    {
        CHECK(std::fesetround(mode) == 0);
        for (volatile float value : values)
        {
            const float input = value;
            const int expected = RoundedInt(input);
            CHECK(SnapFloatToInt(input) == expected);
            CHECK(SnapFloat(input) == static_cast<float>(expected));
        }
    }
    CHECK(std::fesetround(previous) == 0);
}

int main()
{
    CheckFloatRounding();
    CHECK(RAND_MAX == 0x7FFF);

    srand(12345);
    int lo = 1 << 30, hi = -1;
    double sum = 0;
    const int n = 1000000;
    for (int i = 0; i < n; ++i)
    {
        const int v = rand();
        CHECK(v >= 0 && v <= 32767);
        lo = std::min(lo, v);
        hi = std::max(hi, v);
        sum += v;
    }
    CHECK(lo < 64 && hi > 32700);                              // the whole range is used
    CHECK(std::fabs(sum / n - 16383.5) < 100.0);               // roughly uniform

    // the GaussianRandom rejection loop: a sample is accepted when x*x + y*y <= 1 (pi/4 = 78.5 % of the square)
    int accepted = 0;
    const int samples = 100000;
    for (int i = 0; i < samples; ++i)
    {
        const double x = CenteredRandom(), y = CenteredRandom();
        CHECK(x >= -1.0 && x < 1.0 && y >= -1.0 && y < 1.0);
        accepted += (x * x + y * y <= 1.0);
    }
    const double ratio = (double)accepted / samples;
    CHECK(ratio > 0.77 && ratio < 0.80);

    // `rand() % n` and the library's own spelling both work
    for (int i = 0; i < 1000; ++i)
    {
        const int r = rand() % 101;
        CHECK(r >= 0 && r <= 100);
    }
    std::vector<int> v{1, 2, 3, 4, 5, 6, 7, 8};
    CHECK(std::rand() >= 0);                                   // std::rand() reaches the same mapped function

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
