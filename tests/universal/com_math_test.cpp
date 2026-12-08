// Edge case and identity tests for the vector, matrix, quaternion, bounds and colour helpers of com_math.cpp.
#include <universal/com_math.h>
#include <universal/com_math_anglevectors.h>
#include <universal/q_shared.h>
#include <qcommon/common.h>

#include <climits>
#include <cmath>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

// Number of failed checks.
static int g_failures;
// Number of checks run.
static int g_checks;

#define CHECK(cond)                                                                                  \
    do                                                                                               \
    {                                                                                                \
        ++g_checks;                                                                                  \
        if (!(cond))                                                                                 \
        {                                                                                            \
            ++g_failures;                                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                     \
        }                                                                                            \
    } while (0)

// Number of assertion handler calls.
static int g_asserts;
// Value the assertion handler returns.
static bool g_assertResult = true;
// Number of debug traps raised after refused assertions.
static volatile sig_atomic_t g_traps;
// Whether the stub level is a single player level.
static bool g_spLevel;

// Counts the assertion and returns the configured result.
bool Assert_MyHandler(const char *, int, int, const char *, ...)
{
    ++g_asserts;
    return g_assertResult;
}

// Counts a debug trap and resumes after it.
static void CountTrap(int)
{
    ++g_traps;
}

// Formats into a static buffer.
char *va(const char *format, ...)
{
    static char buffer[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    return buffer;
}

// Returns the stub level kind.
bool Com_IsSPLevel()
{
    return g_spLevel;
}

// Returns whether a and b differ by at most epsilon.
static bool Near(double a, double b, double epsilon = 1e-4)
{
    return std::fabs(a - b) <= epsilon;
}

// Returns whether two three element vectors are near each other.
static bool Near3(const float *a, const float *b, double epsilon = 1e-4)
{
    return Near(a[0], b[0], epsilon) && Near(a[1], b[1], epsilon) && Near(a[2], b[2], epsilon);
}

// Returns whether two axes are near each other.
static bool NearAxis(const float (*a)[3], const float (*b)[3], double epsilon = 1e-4)
{
    return Near3(a[0], b[0], epsilon) && Near3(a[1], b[1], epsilon) && Near3(a[2], b[2], epsilon);
}

// Returns whether two quaternions describe the same rotation.
static bool SameRotation(const float *a, const float *b, double epsilon = 1e-4)
{
    return std::fabs(std::fabs(Vec4Dot(a, b)) - 1.0f) <= epsilon;
}

// Returns whether two angles are equal modulo 360.
static bool SameAngle(double a, double b, double epsilon = 1e-3)
{
    return std::fabs(AngleNormalize180(static_cast<float>(a - b))) <= epsilon;
}

// Checks the random helpers for ranges and determinism.
static void TestRandom()
{
    std::srand(7);
    for (int i = 0; i < 2000; ++i)
    {
        const double unit = Com_Random01();
        CHECK(unit >= 0.0 && unit < 1.0);
        const double signedUnit = crandom();
        CHECK(signedUnit >= -1.0 && signedUnit < 1.0);
    }
    float a = 0.0f;
    float b = 0.0f;
    double sum = 0.0;
    double sumSq = 0.0;
    for (int i = 0; i < 4000; ++i)
    {
        GaussianRandom(&a, &b);
        CHECK(std::isfinite(a) && std::isfinite(b));
        sum += a + b;
        sumSq += a * a + b * b;
    }
    CHECK(Near(sum / 8000.0, 0.0, 0.1) && Near(sumSq / 8000.0, 1.0, 0.15));

    int seed = 0;
    CHECK(RandWithSeed(&seed) == ((12345 / 0x10000) % 0x8000u) && seed == 12345);
    int seedA = 99;
    int seedB = 99;
    CHECK(RandWithSeed(&seedA) == RandWithSeed(&seedB) && seedA == seedB);
    int negative = -5;
    CHECK(RandWithSeed(&negative) < 0x8000u);
    for (int value : { 0, 1, -1, INT_MAX, INT_MIN })
    {
        const double hash = randomhash(value);
        CHECK(hash >= 0.0 && hash < 1.0 && hash == randomhash(value));
    }

    float point[2];
    PointInCircleFromUniformDeviates(0.0f, 0.3f, point);
    CHECK(point[0] == 0.0f && point[1] == 0.0f);
    PointInCircleFromUniformDeviates(1.0f, 0.0f, point);
    CHECK(Near(point[0], 1.0) && Near(point[1], 0.0));
    PointInCircleFromUniformDeviates(0.25f, 0.25f, point);
    CHECK(Near(point[0], 0.0) && Near(point[1], 0.5));

    Rand_Init(0);
    const double first = flrand(0.0f, 1.0f);
    Rand_Init(0);
    CHECK(flrand(0.0f, 1.0f) == first);
    Rand_Init(123);
    for (int i = 0; i < 1000; ++i)
    {
        const double f = flrand(-2.0f, 3.0f);
        CHECK(f >= -2.0 && f < 3.0);
        const int n = irand(-5, 5);
        CHECK(n >= -5 && n < 5);
    }
    CHECK(flrand(4.0f, 4.0f) == 4.0 && irand(9, 9) == 9);
    Rand_Init(1);
    const int wide = irand(INT_MIN, INT_MAX);
    CHECK(wide >= INT_MIN && wide <= INT_MAX);
}

// Checks the tracking helpers at the target, past it and across the angle seam.
static void TestTracking()
{
    CHECK(LinearTrack(10.0f, 0.0f, 5.0f, 1.0f) == 5.0);
    CHECK(LinearTrack(10.0f, 8.0f, 5.0f, 1.0f) == 10.0);
    CHECK(LinearTrack(-10.0f, 0.0f, 5.0f, 1.0f) == -5.0);
    CHECK(LinearTrack(1.0f, 1.0005f, 5.0f, 1.0f) == 1.0);
    CHECK(LinearTrack(3.0f, 3.0f, 0.0f, 0.0f) == 3.0);
    CHECK(LinearTrack(10.0f, 0.0f, 0.0f, 1.0f) == 0.0);
    CHECK(Near(LinearTrackAngle(170.0f, -170.0f, 5.0f, 1.0f), -175.0));
    CHECK(Near(LinearTrackAngle(-170.0f, 170.0f, 5.0f, 1.0f), 175.0));
    CHECK(Near(LinearTrackAngle(720.0f, 0.0f, 5.0f, 1.0f), 0.0));
    CHECK(Near(LinearTrackAngle(10.0f, 0.0f, 100.0f, 1.0f), 10.0));
    CHECK(DiffTrack(10.0f, 0.0f, 0.5f, 1.0f) == 5.0);
    CHECK(DiffTrack(10.0f, 0.0f, 2.0f, 1.0f) == 10.0);
    CHECK(DiffTrack(10.0f, 9.9995f, 0.5f, 1.0f) == 10.0);
    CHECK(Near(DiffTrackAngle(170.0f, -170.0f, 0.5f, 1.0f), 180.0) || Near(DiffTrackAngle(170.0f, -170.0f, 0.5f, 1.0f), -180.0));
    CHECK(Near(DiffTrackAngle(-170.0f, 170.0f, 0.25f, 1.0f), 175.0));
    CHECK(Near(DiffTrackAngle(-700.0f, 0.0f, 0.5f, 1.0f), 10.0));
}

// Checks graph sampling at knots and between them.
static void TestGraph()
{
    const float knots[3][2] = { { 0.0f, 0.0f }, { 0.5f, 1.0f }, { 1.0f, 0.5f } };
    CHECK(GraphGetValueFromFraction(3, knots, 0.0f) == 0.0);
    CHECK(Near(GraphGetValueFromFraction(3, knots, 0.25f), 0.5));
    CHECK(GraphGetValueFromFraction(3, knots, 0.5f) == 1.0);
    CHECK(Near(GraphGetValueFromFraction(3, knots, 0.75f), 0.75));
    CHECK(GraphGetValueFromFraction(3, knots, 1.0f) == 0.5);
    const float line[2][2] = { { 0.0f, 1.0f }, { 1.0f, 0.0f } };
    CHECK(Near(GraphGetValueFromFraction(2, line, 0.1f), 0.9));
    const int asserts = g_asserts;
    CHECK(GraphGetValueFromFraction(2, line, 1.5f) == -1.0);
    CHECK(g_asserts > asserts);
    const float bad[2][2] = { { 0.0f, 2.0f }, { 0.5f, 3.0f } };
    GraphGetValueFromFraction(2, bad, 0.25f);
    CHECK(g_asserts > asserts + 2);
}

// Checks clamps, inverse cosine and byte directions.
static void TestScalars()
{
    CHECK(Q_acos(1.0f) == 0.0 && Near(Q_acos(-1.0f), 3.14159265));
    CHECK(Q_acos(1.0000001f) == 0.0 && Q_acos(2.0f) == 0.0);
    CHECK(Near(Q_acos(-1.0000001f), 3.14159265) && Near(Q_acos(-5.0f), 3.14159265));
    CHECK(Near(Q_acos(0.0f), 1.5707963) && Near(Q_acos(0.5f), 1.0471976));
    CHECK(Q_acos(NAN) == 3.1415927f);
    CHECK(ClampChar(0) == 0 && ClampChar(127) == 127 && ClampChar(128) == 127 && ClampChar(-128) == -128);
    CHECK(ClampChar(-129) == -128 && ClampChar(INT_MAX) == 127 && ClampChar(INT_MIN) == -128);
    CHECK(ClampShort(32767) == 32767 && ClampShort(32768) == 32767 && ClampShort(-32768) == -32768);
    CHECK(ClampShort(-32769) == -32768 && ClampShort(INT_MAX) == 32767 && ClampShort(INT_MIN) == -32768);
    CHECK(Q_rint(0.5f) == 1.0 && Q_rint(0.49f) == 0.0 && Q_rint(-0.5f) == 0.0 && Q_rint(-0.51f) == -1.0);
    CHECK(Q_fabs(-2.5f) == 2.5f && Q_fabs(0.0f) == 0.0f && Q_fabs(3.0f) == 3.0f);

    CHECK(DirToByte(nullptr) == 0);
    for (unsigned int b = 0; b < 162; ++b)
    {
        float dir[3];
        ByteToDir(b, dir);
        CHECK(Vec3IsNormalized(dir));
        CHECK(DirToByte(dir) == b);
    }
    float zero[3] = { 0.0f, 0.0f, 0.0f };
    CHECK(DirToByte(zero) == 0);
    float dir[3] = { 9.0f, 9.0f, 9.0f };
    ByteToDir(162, dir);
    CHECK(dir[0] == 0.0f && dir[1] == 0.0f && dir[2] == 0.0f);
    ByteToDir(UINT_MAX, dir);
    CHECK(dir[0] == 0.0f);

    const float a[4] = { 1.0f, 2.0f, 3.0f, 4.0f };
    const float b[4] = { 1.05f, 2.0f, 3.0f, 9.0f };
    CHECK(VecNCompareCustomEpsilon(a, b, 0.1f, 3) && !VecNCompareCustomEpsilon(a, b, 0.01f, 3));
    CHECK(!VecNCompareCustomEpsilon(a, b, 0.1f, 4) && VecNCompareCustomEpsilon(a, b, 0.0f, 0));
    CHECK(VecNCompareCustomEpsilon(a, a, 0.0f, 4));
}

// Checks projection axis selection for every dominant axis and sign.
static void TestProjectionCoords()
{
    struct Case
    {
        // Direction.
        float dir[3];
        // Expected first coordinate.
        int x;
        // Expected second coordinate.
        int y;
    };
    const Case cases[] = {
        { { 0.0f, 0.0f, 1.0f }, 0, 1 },
        { { 0.0f, 0.0f, -1.0f }, 1, 0 },
        { { 1.0f, 0.0f, 0.0f }, 1, 2 },
        { { -1.0f, 0.0f, 0.0f }, 2, 1 },
        { { 0.0f, 1.0f, 0.0f }, 2, 0 },
        { { 0.0f, -1.0f, 0.0f }, 0, 2 },
        { { 0.0f, 0.0f, 0.0f }, 1, 0 },
        { { 1.0f, 1.0f, 1.0f }, 0, 1 },
        { { 1.0f, 1.0f, 0.0f }, 2, 0 },
    };
    for (const Case &c : cases)
    {
        int x = -1;
        int y = -1;
        Vec3ProjectionCoords(c.dir, &x, &y);
        CHECK(x == c.x && y == c.y);
    }
}

// Checks angle and axis conversions and their round trips.
static void TestAngles()
{
    const float zero[3] = { 0.0f, 0.0f, 0.0f };
    float forward[3];
    float right[3];
    float up[3];
    AngleVectors(zero, forward, right, up);
    const float fx[3] = { 1.0f, 0.0f, 0.0f };
    const float ry[3] = { 0.0f, -1.0f, 0.0f };
    const float uz[3] = { 0.0f, 0.0f, 1.0f };
    CHECK(Near3(forward, fx) && Near3(right, ry) && Near3(up, uz));
    AngleVectors(zero, nullptr, nullptr, nullptr);
    AngleVectors(zero, forward, nullptr, nullptr);
    AngleVectors(zero, nullptr, right, nullptr);
    CHECK(Near3(right, ry));
    AngleVectors(zero, nullptr, nullptr, up);
    CHECK(Near3(up, uz));
    const float yaw90[3] = { 0.0f, 90.0f, 0.0f };
    AngleVectors(yaw90, forward, right, up);
    const float fy[3] = { 0.0f, 1.0f, 0.0f };
    const float rx[3] = { 1.0f, 0.0f, 0.0f };
    CHECK(Near3(forward, fy) && Near3(right, rx) && Near3(up, uz));
    const float pitchDown[3] = { 90.0f, 0.0f, 0.0f };
    AngleVectors(pitchDown, forward, nullptr, nullptr);
    const float down[3] = { 0.0f, 0.0f, -1.0f };
    CHECK(Near3(forward, down));

    const float samples[][3] = {
        { 0.0f, 0.0f, 0.0f }, { 10.0f, 20.0f, 30.0f }, { -45.0f, 135.0f, -60.0f }, { 80.0f, -170.0f, 170.0f },
        { -89.0f, 1.0f, 0.0f }, { 30.0f, 180.0f, 90.0f }, { 5.0f, -90.0f, -179.0f }, { 0.0f, 359.0f, 0.0f },
    };
    for (const float *angles : samples)
    {
        float axis[3][3];
        AnglesToAxis(angles, axis);
        AngleVectors(angles, forward, right, up);
        CHECK(Near3(axis[0], forward) && Near3(axis[2], up));
        CHECK(Near(axis[1][0], -right[0]) && Near(axis[1][1], -right[1]) && Near(axis[1][2], -right[2]));
        float cross[3];
        Vec3Cross(axis[0], axis[1], cross);
        CHECK(Near3(cross, axis[2]));
        float back[3];
        AxisToAngles(axis, back);
        float rebuilt[3][3];
        AnglesToAxis(back, rebuilt);
        CHECK(NearAxis(axis, rebuilt, 1e-3));
        AxisToSignedAngles(axis, back);
        CHECK(back[0] >= -90.0f && back[0] <= 90.0f && back[1] > -180.01f && back[1] <= 180.0f);
        AnglesToAxis(back, rebuilt);
        CHECK(NearAxis(axis, rebuilt, 1e-3));
        float quat[4];
        AnglesToQuat(angles, quat);
        CHECK(Vec4IsNormalized(quat));
        QuatToAxis(quat, rebuilt);
        CHECK(NearAxis(axis, rebuilt, 1e-3));
        UnitQuatToAxis(quat, rebuilt);
        CHECK(NearAxis(axis, rebuilt, 1e-3));
        float quatForward[3];
        UnitQuatToForward(quat, quatForward);
        CHECK(Near3(quatForward, axis[0], 1e-3));
        float quatAngles[3];
        UnitQuatToAngles(quat, quatAngles);
        AnglesToAxis(quatAngles, rebuilt);
        CHECK(NearAxis(axis, rebuilt, 1e-3));
        float axis4[3][4] = {};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                axis4[r][c] = axis[r][c];
        float angles4[3];
        Axis4ToAngles(axis4, angles4);
        AxisToAngles(axis, back);
        CHECK(Near3(angles4, back, 1e-3));
    }

    float quat[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float axis[3][3];
    QuatToAxis(quat, axis);
    float identity[3][3];
    AxisClear(identity);
    CHECK(NearAxis(axis, identity));
    float scaled[4] = { 0.0f, 0.0f, 0.0f, 3.0f };
    QuatToAxis(scaled, axis);
    CHECK(NearAxis(axis, identity));

    float angles[3];
    const float east[3] = { 1.0f, 0.0f, 0.0f };
    const float west[3] = { -1.0f, 0.0f, 0.0f };
    const float south[3] = { 0.0f, -1.0f, 0.0f };
    const float skyward[3] = { 0.0f, 0.0f, 1.0f };
    const float ground[3] = { 0.0f, 0.0f, -1.0f };
    const float none[3] = { 0.0f, 0.0f, 0.0f };
    CHECK(vectoyaw(east) == 0.0f && Near(vectoyaw(west), 180.0) && Near(vectoyaw(south), 270.0) && vectoyaw(skyward) == 0.0f);
    CHECK(vectosignedyaw(east) == 0.0f && Near(vectosignedyaw(south), -90.0) && vectosignedyaw(none) == 0.0f);
    CHECK(vectopitch(east) == 0.0f && vectopitch(skyward) == 270.0f && vectopitch(ground) == 90.0f && vectopitch(none) == 90.0f);
    const float up45[3] = { 1.0f, 0.0f, 1.0f };
    CHECK(Near(vectopitch(up45), 315.0) && Near(vectosignedpitch(up45), -45.0));
    CHECK(vectosignedpitch(skyward) == -90.0 && vectosignedpitch(ground) == 90.0 && vectosignedpitch(none) == 90.0);
    vectoangles(skyward, angles);
    CHECK(angles[0] == 270.0f && angles[1] == 0.0f && angles[2] == 0.0f);
    vectoangles(ground, angles);
    CHECK(angles[0] == 90.0f);
    vectoangles(south, angles);
    CHECK(Near(angles[0], 0.0) && Near(angles[1], 270.0));
    vectosignedangles(skyward, angles);
    CHECK(angles[0] == -90.0f && angles[1] == 0.0f);
    vectosignedangles(ground, angles);
    CHECK(angles[0] == 90.0f);
    vectosignedangles(south, angles);
    CHECK(Near(angles[1], -90.0));

    float yawForward[3];
    float yawRight[3];
    YawVectors(90.0f, yawForward, yawRight);
    CHECK(Near3(yawForward, fy) && Near3(yawRight, rx));
    YawVectors(0.0f, nullptr, nullptr);
    YawVectors(0.0f, nullptr, yawRight);
    CHECK(Near3(yawRight, ry));
    float f2[2];
    float r2[2];
    YawVectors2D(180.0f, f2, r2);
    CHECK(Near(f2[0], -1.0) && Near(f2[1], 0.0) && Near(r2[0], 0.0) && Near(r2[1], 1.0));
    YawVectors2D(0.0f, nullptr, nullptr);
    YawVectors2D(0.0f, nullptr, r2);
    CHECK(Near(r2[1], -1.0));
    YawToAxis(90.0f, axis);
    const float yawAngles[3] = { 0.0f, 90.0f, 0.0f };
    float expected[3][3];
    AnglesToAxis(yawAngles, expected);
    CHECK(NearAxis(axis, expected));

    float subtracted[3];
    const float lhs[3] = { 10.0f, 350.0f, -170.0f };
    const float rhs[3] = { 350.0f, 10.0f, 170.0f };
    AnglesSubtract(lhs, rhs, subtracted);
    CHECK(Near(subtracted[0], 20.0) && Near(subtracted[1], -20.0) && Near(subtracted[2], 20.0));
    CHECK(Near(AngleDelta(10.0f, 350.0f), 20.0) && Near(AngleDelta(0.0f, 180.0f), -180.0));
    CHECK(AngleNormalize360(0.0f) == 0.0 && Near(AngleNormalize360(-90.0f), 270.0) && Near(AngleNormalize360(720.5f), 0.5));
    CHECK(AngleNormalize360(360.0f) == 0.0 && Near(AngleNormalize360(-0.0001f), 359.9999, 1e-3));
    const double tiny = AngleNormalize360(-1e-9f);
    CHECK(tiny >= 0.0 && tiny < 360.0);
    CHECK(AngleNormalize180(180.0f) == -180.0f && AngleNormalize180(-180.0f) == -180.0f && AngleNormalize180(540.0f) == -180.0f);
    CHECK(Near(AngleNormalize180(190.0f), -170.0) && Near(AngleNormalize180(-190.0f), 170.0) && AngleNormalize180(0.0f) == 0.0f);
    CHECK(std::isnan(AngleNormalize180(NAN)));
}

// Checks quaternion products, interpolation and matrix conversion.
static void TestQuaternions()
{
    const float identity[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const float yawAngles[3] = { 0.0f, 90.0f, 0.0f };
    float yaw[4];
    AnglesToQuat(yawAngles, yaw);
    float out[4];
    QuatMultiplyInverse(yaw, yaw, out);
    CHECK(SameRotation(out, identity));
    QuatMultiplyInverse(identity, identity, out);
    CHECK(SameRotation(out, identity));

    const float bigAngles[3] = { 0.0f, 120.0f, 0.0f };
    float big[4];
    AnglesToQuat(bigAngles, big);
    for (float frac : { 0.0f, 0.25f, 0.5f, 1.0f })
    {
        QuatSlerp(identity, big, frac, out);
        CHECK(Vec4IsNormalized(out));
        float axis[3][3];
        UnitQuatToAxis(out, axis);
        float angles[3];
        AxisToAngles(axis, angles);
        CHECK(SameAngle(angles[1], 120.0f * frac));
    }
    const float smallAngles[3] = { 0.0f, 10.0f, 0.0f };
    float small[4];
    AnglesToQuat(smallAngles, small);
    QuatSlerp(identity, small, 0.5f, out);
    float axis[3][3];
    QuatToAxis(out, axis);
    float angles[3];
    AxisToAngles(axis, angles);
    CHECK(SameAngle(angles[1], 5.0f, 0.05));
    float negated[4] = { -big[0], -big[1], -big[2], -big[3] };
    QuatSlerp(identity, negated, 0.5f, out);
    UnitQuatToAxis(out, axis);
    AxisToAngles(axis, angles);
    CHECK(SameAngle(angles[1], 60.0f));
    float negSmall[4] = { -small[0], -small[1], -small[2], -small[3] };
    QuatSlerp(identity, negSmall, 1.0f, out);
    CHECK(SameRotation(out, small));

    QuatLerp(identity, small, 0.0f, out);
    CHECK(SameRotation(out, identity));
    QuatLerp(identity, negSmall, 1.0f, out);
    CHECK(SameRotation(out, small));
    QuatLerp(identity, small, 1.0f, out);
    CHECK(SameRotation(out, small));

    const float axes[][3] = {
        { 0.0f, 0.0f, 0.0f }, { 0.0f, 180.0f, 0.0f }, { 180.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 180.0f },
        { 90.0f, 0.0f, 0.0f }, { 0.0f, 90.0f, 179.0f }, { 45.0f, 45.0f, 45.0f }, { -60.0f, 10.0f, 170.0f },
        { 10.0f, 170.0f, 0.0f }, { 170.0f, 10.0f, 0.0f }, { 0.0f, 10.0f, 175.0f },
    };
    for (const float *a : axes)
    {
        float matrix[3][3];
        AnglesToAxis(a, matrix);
        float quat[4];
        AxisToQuat(matrix, quat);
        CHECK(Vec4IsNormalized(quat));
        float rebuilt[3][3];
        UnitQuatToAxis(quat, rebuilt);
        CHECK(NearAxis(matrix, rebuilt, 1e-3));
    }

    const float rot[2] = { 0.0f, 1.0f };
    CHECK(RotationToYaw(rot) == 0.0);
    const float rot90[2] = { 0.70710677f, 0.70710677f };
    CHECK(Near(RotationToYaw(rot90), 90.0, 1e-3));
}

// Checks three by three and four by four matrix operations.
static void TestMatrices()
{
    float identity3[3][3];
    MatrixIdentity33(identity3);
    float clear[3][3];
    AxisClear(clear);
    CHECK(!std::memcmp(identity3, clear, sizeof(clear)));
    float identity4[4][4];
    MatrixIdentity44(identity4);
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            CHECK(identity4[r][c] == (r == c ? 1.0f : 0.0f));

    const float a[3][3] = { { 1.0f, 2.0f, 3.0f }, { 0.0f, 1.0f, 4.0f }, { 5.0f, 6.0f, 0.0f } };
    float product[3][3];
    MatrixMultiply(a, identity3, product);
    CHECK(NearAxis(product, a));
    float inverse[3][3];
    MatrixInverse(a, inverse);
    const float expectedInverse[3][3] = { { -24.0f, 18.0f, 5.0f }, { 20.0f, -15.0f, -4.0f }, { -5.0f, 4.0f, 1.0f } };
    CHECK(NearAxis(inverse, expectedInverse, 1e-3));
    MatrixMultiply(a, inverse, product);
    CHECK(NearAxis(product, identity3, 1e-4));
    float equals[3][3];
    std::memcpy(equals, inverse, sizeof(equals));
    MatrixMultiplyEquals(a, equals);
    CHECK(NearAxis(equals, identity3, 1e-4));
    float transposed[3][3];
    MatrixTranspose(a, transposed);
    CHECK(transposed[0][2] == 5.0f && transposed[2][0] == 3.0f && transposed[1][1] == 1.0f);
    AxisTranspose(a, transposed);
    CHECK(transposed[0][1] == 0.0f && transposed[1][0] == 2.0f);
    float copy[3][3];
    AxisCopy(a, copy);
    CHECK(!std::memcmp(copy, a, sizeof(copy)));

    const float v[3] = { 1.0f, 1.0f, 1.0f };
    float result[3];
    MatrixVecMultiply(a, v, result);
    CHECK(result[0] == 6.0f && result[1] == 5.0f && result[2] == 11.0f);
    AxisTransformVec3(a, v, result);
    CHECK(result[0] == 6.0f && result[1] == 9.0f && result[2] == 7.0f);
    Vec3Rotate(v, a, result);
    CHECK(result[0] == 6.0f && result[1] == 5.0f && result[2] == 11.0f);
    MatrixTransformVector(v, a, result);
    CHECK(result[0] == 6.0f && result[1] == 9.0f && result[2] == 7.0f);
    MatrixTransposeTransformVector(v, a, result);
    CHECK(result[0] == 6.0f && result[1] == 5.0f && result[2] == 11.0f);

    const float rot[4][3] = { { 0.0f, 1.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 10.0f, 20.0f, 30.0f } };
    const float point[3] = { 1.0f, 2.0f, 3.0f };
    float moved[3];
    MatrixTransformVector43(point, rot, moved);
    const float expectedMoved[3] = { 8.0f, 21.0f, 33.0f };
    CHECK(Near3(moved, expectedMoved));
    float back[3];
    MatrixTransposeTransformVector43(moved, rot, back);
    CHECK(Near3(back, point));
    float equalsPoint[3] = { 1.0f, 2.0f, 3.0f };
    MatrixTransformVector43Equals(equalsPoint, &rot[0][0]);
    CHECK(Near3(equalsPoint, expectedMoved));
    float inv43[4][3];
    MatrixInverseOrthogonal43(rot, inv43);
    MatrixTransformVector43(moved, inv43, back);
    CHECK(Near3(back, point));
    float composed[4][3];
    MatrixMultiply43(rot, inv43, composed);
    const float zero3[3] = { 0.0f, 0.0f, 0.0f };
    CHECK(NearAxis(composed, identity3) && Near3(composed[3], zero3));

    float m4[4][4] = { { 2.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 3.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 4.0f, 0.0f }, { 5.0f, 6.0f, 7.0f, 1.0f } };
    float inv4[4][4];
    MatrixInverse44(m4, inv4);
    float product4[4][4];
    MatrixMultiply44(m4, inv4, product4);
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            CHECK(Near(product4[r][c], r == c ? 1.0 : 0.0));
    float t4[4][4];
    MatrixTranspose44(m4, t4);
    CHECK(t4[0][2] == 1.0f && t4[3][0] == 0.0f && t4[0][3] == 5.0f && t4[1][3] == 6.0f);
    const float vec4[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float out4[4];
    MatrixTransformVector44(vec4, m4, out4);
    CHECK(out4[0] == 8.0f && out4[1] == 9.0f && out4[2] == 11.0f && out4[3] == 1.0f);
    MatrixVecMultiply(m4, vec4, out4);
    CHECK(out4[0] == 2.0f && out4[1] == 3.0f && out4[2] == 5.0f && out4[3] == 19.0f);
    float projected[3];
    MatrixVecMultiplyProject(m4, vec4, projected);
    CHECK(Near(projected[0], 2.0 / 19.0) && Near(projected[2], 5.0 / 19.0));

    float rotZ[3][3];
    MatrixRotationZ(rotZ, 90.0f);
    CHECK(Near(rotZ[0][0], 0.0) && Near(rotZ[0][1], -1.0) && Near(rotZ[1][0], 1.0) && rotZ[2][2] == 1.0f);
    float turned[2] = { 1.0f, 0.0f };
    VectorAngleMultiply(turned, 90.0f);
    CHECK(Near(turned[0], 0.0) && Near(turned[1], 1.0));
    VectorAngleMultiply(turned, -450.0f);
    CHECK(Near(turned[0], 1.0) && Near(turned[1], 0.0));
}

// Checks projection, viewer and spot light matrices.
static void TestProjection()
{
    float mtx[4][4];
    FinitePerspectiveMatrix(1.0f, 0.5f, 1.0f, 100.0f, mtx);
    CHECK(mtx[0][0] == 1.0f && mtx[1][1] == 2.0f && mtx[2][3] == 1.0f && mtx[3][3] == 0.0f);
    const float nearPoint[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    const float farPoint[4] = { 0.0f, 0.0f, 100.0f, 1.0f };
    float clip[4];
    MatrixTransformVector44(nearPoint, mtx, clip);
    CHECK(Near(clip[2] / clip[3], 0.0));
    MatrixTransformVector44(farPoint, mtx, clip);
    CHECK(Near(clip[2] / clip[3], 1.0));
    InfinitePerspectiveMatrix(1.0f, 1.0f, 4.0f, mtx);
    MatrixTransformVector44(farPoint, mtx, clip);
    CHECK(clip[3] == 100.0f && clip[2] > 0.0f);
    SpotLightProjectionMatrix(0.5f, 0.0f, 10.0f, mtx);
    CHECK(Near(mtx[0][0], 0.5 / std::sqrt(0.75)) && mtx[2][3] == 1.0f && Near(mtx[3][2], -mtx[2][2] * 0.001));
    SpotLightProjectionMatrix(0.5f, 2.0f, 10.0f, mtx);
    CHECK(Near(mtx[2][2], 10.0 / 8.0) && Near(mtx[3][2], -2.5));

    const float origin[3] = { 10.0f, 20.0f, 30.0f };
    float axis[3][3];
    AxisClear(axis);
    MatrixForViewer(origin, axis, mtx);
    const float world[4] = { 15.0f, 20.0f, 30.0f, 1.0f };
    float view[4];
    MatrixTransformVector44(world, mtx, view);
    CHECK(Near(view[0], 0.0) && Near(view[1], 0.0) && Near(view[2], 5.0) && view[3] == 1.0f);
    const float leftWorld[4] = { 10.0f, 21.0f, 30.0f, 1.0f };
    MatrixTransformVector44(leftWorld, mtx, view);
    CHECK(Near(view[0], -1.0) && Near(view[2], 0.0));

    const float directions[][3] = { { 0.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.70710677f, 0.70710677f } };
    for (const float *direction : directions)
    {
        SpotLightViewMatrix(direction, 0.0f, mtx);
        float column[3] = { mtx[0][2], mtx[1][2], mtx[2][2] };
        const float negated[3] = { -direction[0], -direction[1], -direction[2] };
        CHECK(Near3(column, negated));
        float right[3] = { mtx[0][0], mtx[1][0], mtx[2][0] };
        float upColumn[3] = { mtx[0][1], mtx[1][1], mtx[2][1] };
        CHECK(Near(Vec3Dot(right, column), 0.0) && Near(Vec3Dot(upColumn, column), 0.0) && Near(Vec3Dot(right, upColumn), 0.0));
        CHECK(Vec3IsNormalized(right) && Vec3IsNormalized(upColumn) && mtx[3][3] == 1.0f);
        float rolled[4][4];
        SpotLightViewMatrix(direction, 1.0f, rolled);
        float rolledColumn[3] = { rolled[0][2], rolled[1][2], rolled[2][2] };
        CHECK(Near3(rolledColumn, column));
    }
    const float dx[3] = { 2.0f, 0.0f, 0.0f };
    const float dy[3] = { 0.0f, 3.0f, 0.0f };
    const float dz[3] = { 0.0f, 0.0f, 4.0f };
    SpotLightViewMatrixDir3(dx, dy, dz, mtx);
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            CHECK(mtx[r][c] == (r == c ? 1.0f : 0.0f));
}

// Checks rotation around vectors and perpendicular construction.
static void TestRotation()
{
    const float zAxis[3] = { 0.0f, 0.0f, 1.0f };
    const float point[3] = { 1.0f, 0.0f, 5.0f };
    float rotated[3];
    RotatePointAroundVector(rotated, zAxis, point, 90.0f);
    const float expected[3] = { 0.0f, 1.0f, 5.0f };
    CHECK(Near3(rotated, expected));
    RotatePointAroundVector(rotated, zAxis, point, 0.0f);
    CHECK(Near3(rotated, point));
    RotatePointAroundVector(rotated, zAxis, point, 360.0f);
    CHECK(Near3(rotated, point));
    const float xAxis[3] = { 1.0f, 0.0f, 0.0f };
    RotatePointAroundVector(rotated, xAxis, point, 90.0f);
    const float aroundX[3] = { 1.0f, -5.0f, 0.0f };
    CHECK(Near3(rotated, aroundX));

    const float inputs[][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 0.57735f, 0.57735f, 0.57735f },
                                { 0.6f, 0.8f, 0.0f }, { 0.0f, 0.6f, 0.8f } };
    for (const float *src : inputs)
    {
        float perp[3];
        PerpendicularVector(src, perp);
        CHECK(Vec3IsNormalized(perp) && Near(Vec3Dot(perp, src), 0.0));
        float left[3];
        float up[3];
        Vec3Basis_RightHanded(src, left, up);
        CHECK(Near(Vec3Dot(left, src), 0.0) && Near(Vec3Dot(up, src), 0.0) && Near(Vec3Dot(left, up), 0.0));
        float cross[3];
        Vec3Cross(src, left, cross);
        CHECK(Near3(cross, up));
    }
}

// Checks point to segment distances including degenerate segments.
static void TestDistances()
{
    const float start[3] = { 0.0f, 0.0f, 0.0f };
    const float end[3] = { 10.0f, 0.0f, 0.0f };
    const float above[3] = { 5.0f, 3.0f, 4.0f };
    CHECK(Near(PointToLineDistSq(above, start, end), 25.0));
    const float beyond[3] = { 20.0f, 1.0f, 0.0f };
    CHECK(Near(PointToLineDistSq(beyond, start, end), 1.0));
    CHECK(PointToLineDistSq(above, start, start) == 50.0);
    CHECK(Near(PointToLineDistSq2D(above, start, end), 9.0));
    CHECK(PointToLineDistSq2D(above, start, start) == 0.0f);
    CHECK(PointToLineDistSq(start, start, end) == 0.0);
}

// Checks plane containment of boxes and spheres.
static void TestPlanes()
{
    const float xPlane[1][4] = { { 1.0f, 0.0f, 0.0f, 0.0f } };
    const float behindMins[3] = { -3.0f, 0.0f, 0.0f };
    const float behindMaxs[3] = { -1.0f, 1.0f, 1.0f };
    const float aheadMins[3] = { 1.0f, 0.0f, 0.0f };
    const float aheadMaxs[3] = { 2.0f, 1.0f, 1.0f };
    const float straddleMins[3] = { -1.0f, 0.0f, 0.0f };
    CHECK(BoxInPlanes(xPlane, 1, behindMins, behindMaxs) == 1);
    CHECK(BoxInPlanes(xPlane, 1, aheadMins, aheadMaxs) == 0);
    CHECK(BoxInPlanes(xPlane, 1, straddleMins, aheadMaxs) == 1);
    const float twoPlanes[2][4] = { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 5.0f } };
    CHECK(BoxInPlanes(twoPlanes, 2, behindMins, behindMaxs) == 0);
    const float front[1][4] = { { -1.0f, 0.0f, 0.0f, 0.0f } };
    CHECK(BoxInPlanes(front, 1, aheadMins, aheadMaxs) == 1);
    const float back[1][4] = { { 1.0f, 0.0f, 0.0f, -10.0f } };
    CHECK(BoxInPlanes(back, 1, aheadMins, aheadMaxs) == 1);
    const float clearPlane[1][4] = { { 1.0f, 0.0f, 0.0f, 10.0f } };
    CHECK(BoxInPlanes(clearPlane, 1, aheadMins, aheadMaxs) == 0);
    CHECK(BoxInPlanes(xPlane, 0, aheadMins, aheadMaxs) == 1);
    for (int corner = 0; corner < 8; ++corner)
    {
        const float pmins[3] = { 0.0f, 0.0f, 0.0f };
        const float pmaxs[3] = { 1.0f, 1.0f, 1.0f };
        const float c[3] = { corner & 1 ? 1.0f : 0.0f, corner & 2 ? 1.0f : 0.0f, corner & 4 ? 1.0f : 0.0f };
        const float n[3] = { c[0] == 0.0f ? 1.0f : -1.0f, c[1] == 0.0f ? 1.0f : -1.0f, c[2] == 0.0f ? 1.0f : -1.0f };
        const float atCorner = n[0] * c[0] + n[1] * c[1] + n[2] * c[2];
        const float only[1][4] = { { n[0], n[1], n[2], -atCorner - 0.5f } };
        CHECK(BoxInPlanes(only, 1, pmins, pmaxs) == 1);
        const float none[1][4] = { { n[0], n[1], n[2], -atCorner + 0.5f } };
        CHECK(BoxInPlanes(none, 1, pmins, pmaxs) == 0);
    }

    const float sphereCenter[3] = { 0.0f, 0.0f, 0.0f };
    const float sp[1][4] = { { 1.0f, 0.0f, 0.0f, 1.0f } };
    CHECK(SphereInPlanes(sp, 1, sphereCenter, 2.0f) == 1 && SphereInPlanes(sp, 1, sphereCenter, 0.5f) == 0);
    CHECK(SphereInPlanes(sp, 1, sphereCenter, 1.0f) == 1 && SphereInPlanes(sp, 0, sphereCenter, 0.0f) == 1);

    float plane[4];
    const float p0[3] = { 0.0f, 0.0f, 5.0f };
    const float p1[3] = { 1.0f, 0.0f, 5.0f };
    const float p2[3] = { 0.0f, 1.0f, 5.0f };
    CHECK(PlaneFromPoints(plane, p0, p1, p2) == 1);
    CHECK(Near(plane[0], 0.0) && Near(plane[1], 0.0) && Near(plane[2], -1.0) && Near(plane[3], -5.0));
    CHECK(PlaneFromPoints(plane, p0, p0, p2) == 0);
    const float collinear[3] = { 2.0f, 0.0f, 5.0f };
    CHECK(PlaneFromPoints(plane, p0, p1, collinear) == 0);
    const float tiny0[3] = { 0.0f, 0.0f, 0.0f };
    const float tiny1[3] = { 0.5f, 0.0f, 0.0f };
    const float tiny2[3] = { 0.0f, 0.5f, 0.0f };
    CHECK(PlaneFromPoints(plane, tiny0, tiny1, tiny2) == 1 && Near(plane[2], -1.0));
    const float sliver0[3] = { 0.0f, 0.0f, 0.0f };
    const float sliver1[3] = { 1000.0f, 0.0f, 0.0f };
    const float sliver2[3] = { 500.0f, 0.0001f, 0.0f };
    PlaneFromPoints(plane, sliver0, sliver1, sliver2);
    const float sliverB[3] = { 1000.0f, 0.001f, 0.0f };
    const float sliverC[3] = { 0.0f, 1.0f, 0.0f };
    CHECK(PlaneFromPoints(plane, sliver0, sliverB, sliverC) == 1);

    const float normal[3] = { 0.0f, 0.0f, 1.0f };
    const float pt[3] = { 1.0f, 2.0f, 3.0f };
    float projected[3];
    ProjectPointOnPlane(pt, normal, projected);
    CHECK(projected[0] == 1.0f && projected[1] == 2.0f && projected[2] == 0.0f);

    cplane_s cp = {};
    cp.normal[0] = -1.0f;
    cp.normal[2] = -0.0f;
    SetPlaneSignbits(&cp);
    CHECK(cp.signbits == 1);
    for (int bits = 0; bits < 8; ++bits)
    {
        cplane_s p = {};
        p.normal[0] = bits & 1 ? -0.57735f : 0.57735f;
        p.normal[1] = bits & 2 ? -0.57735f : 0.57735f;
        p.normal[2] = bits & 4 ? -0.57735f : 0.57735f;
        SetPlaneSignbits(&p);
        CHECK(p.signbits == bits);
        cplane_s generic = p;
        generic.signbits = 9;
        const float gmins[3] = { -1.0f, -1.0f, -1.0f };
        const float gmaxs[3] = { 1.0f, 1.0f, 1.0f };
        generic.dist = 0.0f;
        CHECK(BoxOnPlaneSide(gmins, gmaxs, &generic) == 3);
        generic.dist = 10.0f;
        CHECK(BoxOnPlaneSide(gmins, gmaxs, &generic) == 2);
        generic.dist = -10.0f;
        CHECK(BoxOnPlaneSide(gmins, gmaxs, &generic) == 1);
        const float bmins[3] = { -1.0f, -1.0f, -1.0f };
        const float bmaxs[3] = { 1.0f, 1.0f, 1.0f };
        p.dist = 0.0f;
        CHECK(BoxOnPlaneSide(bmins, bmaxs, &p) == 3);
        p.dist = 10.0f;
        CHECK(BoxOnPlaneSide(bmins, bmaxs, &p) == 2);
        p.dist = -10.0f;
        CHECK(BoxOnPlaneSide(bmins, bmaxs, &p) == 1);
    }

    const float pa[4] = { 1.0f, 0.0f, 0.0f, 3.0f };
    const float pb[4] = { 0.0f, 1.0f, 0.0f, 4.0f };
    const float pc[4] = { 0.0f, 0.0f, 1.0f, 5.0f };
    const float *three[3] = { pa, pb, pc };
    float xyz[3];
    CHECK(IntersectPlanes(three, xyz) == 1 && xyz[0] == 3.0f && xyz[1] == 4.0f && xyz[2] == 5.0f);
    const float *parallel[3] = { pa, pa, pc };
    CHECK(IntersectPlanes(parallel, xyz) == 0);
    const float qa[4] = { 0.70710677f, 0.70710677f, 0.0f, 7.0710678f };
    const float *tilted[3] = { qa, pb, pc };
    CHECK(IntersectPlanes(tilted, xyz) == 1 && Near(xyz[0], 6.0, 1e-3) && Near(xyz[1], 4.0) && Near(xyz[2], 5.0));

    float snap[3] = { 3.0001f, 4.0f, 5.0f };
    SnapPointToIntersectingPlanes(three, snap, 1.0f, 0.01f);
    CHECK(snap[0] == 3.0f && snap[1] == 4.0f && snap[2] == 5.0f);
    float noSnap[3] = { 3.4f, 4.0f, 5.0f };
    SnapPointToIntersectingPlanes(three, noSnap, 1.0f, 0.01f);
    CHECK(noSnap[0] == 3.4f);
    float partial[3] = { 3.5f, 4.001f, 5.0f };
    SnapPointToIntersectingPlanes(three, partial, 1.0f, 0.01f);
    CHECK(partial[0] == 3.5f && partial[1] == 4.001f);
    float exact[3] = { 3.0f, 4.0f, 5.0f };
    SnapPointToIntersectingPlanes(three, exact, 1.0f, 0.01f);
    CHECK(exact[0] == 3.0f);
    const float offPlane[4] = { 1.0f, 0.0f, 0.0f, 3.004f };
    const float *offPlanes[3] = { offPlane, pb, pc };
    float closer[3] = { 3.004f, 4.0f, 5.0f };
    SnapPointToIntersectingPlanes(offPlanes, closer, 1.0f, 0.01f);
    CHECK(closer[0] == 3.0f);
    const float steepPlane[4] = { 100.0f, 0.0f, 0.0f, 300.4f };
    const float *steepPlanes[3] = { steepPlane, pb, pc };
    float worse[3] = { 3.004f, 4.0f, 5.0f };
    SnapPointToIntersectingPlanes(steepPlanes, worse, 1.0f, 0.01f);
    CHECK(worse[0] == 3.004f);

    const float square[4][3] = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } };
    const float inside[3] = { 0.5f, 0.5f, 0.0f };
    const float outside[3] = { 1.5f, 0.5f, 0.0f };
    const float edge[3] = { 1.0f, 0.5f, 0.0f };
    CHECK(ProjectedWindingContainsCoplanarPoint(square, 4, 1, 0, inside) == 1);
    CHECK(ProjectedWindingContainsCoplanarPoint(square, 4, 1, 0, outside) == 0);
    CHECK(ProjectedWindingContainsCoplanarPoint(square, 4, 1, 0, edge) == 1);
    CHECK(ProjectedWindingContainsCoplanarPoint(square, 4, 0, 1, inside) == 0);
    CHECK(ProjectedWindingContainsCoplanarPoint(square, 0, 0, 1, outside) == 1);
}

// Checks bounds construction, growth, overlap and rotation.
static void TestBounds()
{
    float mins[3];
    float maxs[3];
    ClearBounds(mins, maxs);
    CHECK(IsClearedBounds(mins, maxs));
    const float p[3] = { 1.0f, -2.0f, 3.0f };
    AddPointToBounds(p, mins, maxs);
    CHECK(!IsClearedBounds(mins, maxs) && Near3(mins, p) && Near3(maxs, p));
    const float q[3] = { -1.0f, 5.0f, 0.0f };
    AddPointToBounds(q, mins, maxs);
    CHECK(mins[0] == -1.0f && mins[1] == -2.0f && mins[2] == 0.0f && maxs[0] == 1.0f && maxs[1] == 5.0f && maxs[2] == 3.0f);
    maxs[0] = 0.0f;
    CHECK(!IsClearedBounds(mins, maxs));
    float cleared[3];
    float clearedMax[3];
    ClearBounds(cleared, clearedMax);
    clearedMax[2] = 0.0f;
    CHECK(!IsClearedBounds(cleared, clearedMax));
    cleared[1] = 0.0f;
    CHECK(!IsClearedBounds(cleared, clearedMax));
    float mins2[2];
    float maxs2[2];
    ClearBounds2D(mins2, maxs2);
    AddPointToBounds2D(p, mins2, maxs2);
    AddPointToBounds2D(q, mins2, maxs2);
    CHECK(mins2[0] == -1.0f && mins2[1] == -2.0f && maxs2[0] == 1.0f && maxs2[1] == 5.0f);

    const float bmins[3] = { 0.0f, 0.0f, 0.0f };
    const float bmaxs[3] = { 1.0f, 1.0f, 1.0f };
    const float corner[3] = { 1.0f, 1.0f, 1.0f };
    const float out[3] = { 1.0f, 1.0f, 1.01f };
    const float outY[3] = { 0.5f, -0.1f, 0.5f };
    const float outX[3] = { 1.1f, 0.5f, 0.5f };
    CHECK(PointInBounds(corner, bmins, bmaxs) && !PointInBounds(out, bmins, bmaxs) && !PointInBounds(outY, bmins, bmaxs));
    CHECK(!PointInBounds(outX, bmins, bmaxs));
    CHECK(PointInBounds2D(out, bmins, bmaxs) && !PointInBounds2D(outY, bmins, bmaxs) && !PointInBounds2D(outX, bmins, bmaxs));
    const float omins[3] = { 1.0f, 1.0f, 1.0f };
    const float omaxs[3] = { 2.0f, 2.0f, 2.0f };
    const float farMins[3] = { 0.0f, 0.0f, 1.5f };
    const float farY[3] = { 0.0f, 1.5f, 0.0f };
    CHECK(BoundsOverlap(bmins, bmaxs, omins, omaxs) && !BoundsOverlap(bmins, bmaxs, farMins, omaxs));
    CHECK(!BoundsOverlap(omins, omaxs, bmins, bmaxs) == false);
    CHECK(!BoundsOverlap(bmins, bmaxs, farY, omaxs));
    const float farX[3] = { 1.5f, 0.0f, 0.0f };
    CHECK(!BoundsOverlap(bmins, bmaxs, farX, omaxs) && !BoundsOverlap(farX, omaxs, bmins, bmaxs));

    float emins[3] = { 0.0f, 0.0f, 0.0f };
    float emaxs[3] = { 1.0f, 1.0f, 1.0f };
    const float offset[3] = { -2.0f, 3.0f, 0.0f };
    ExtendBounds(emins, emaxs, offset);
    CHECK(emins[0] == -2.0f && emaxs[0] == 1.0f && emaxs[1] == 4.0f && emins[1] == 0.0f && emins[2] == 0.0f && emaxs[2] == 1.0f);
    const float offsetZ[3] = { 1.0f, -1.0f, 2.0f };
    ExtendBounds(emins, emaxs, offsetZ);
    CHECK(emaxs[0] == 2.0f && emins[1] == -1.0f && emaxs[2] == 3.0f);
    ExpandBounds(omins, omaxs, emins, emaxs);
    CHECK(emins[0] == -2.0f && emaxs[2] == 3.0f);
    const float lowMins[3] = { -9.0f, -9.0f, -9.0f };
    const float highMaxs[3] = { 9.0f, 9.0f, 9.0f };
    ExpandBounds(lowMins, highMaxs, emins, emaxs);
    CHECK(Near3(emins, lowMins) && Near3(emaxs, highMaxs));
    float e2mins[2] = { 0.0f, 0.0f };
    float e2maxs[2] = { 1.0f, 1.0f };
    ExpandBounds2D(lowMins, highMaxs, e2mins, e2maxs);
    CHECK(e2mins[0] == -9.0f && e2maxs[1] == 9.0f);
    ExpandBounds2D(bmins, bmaxs, e2mins, e2maxs);
    CHECK(e2mins[0] == -9.0f && e2maxs[1] == 9.0f);

    float wmins[3] = { 0.0f, 0.0f, 0.0f };
    float wmaxs[3] = { 10.0f, 4.0f, 2.0f };
    ExpandBoundsToWidth(wmins, wmaxs);
    CHECK(wmins[2] == -4.0f && wmaxs[2] == 6.0f);
    float tmins[3] = { 0.0f, 0.0f, 0.0f };
    float tmaxs[3] = { 2.0f, 6.0f, 20.0f };
    ExpandBoundsToWidth(tmins, tmaxs);
    CHECK(tmins[2] == 0.0f && tmaxs[2] == 20.0f);
    float ymins[3] = { 0.0f, 0.0f, 0.0f };
    float ymaxs[3] = { 2.0f, 6.0f, 2.0f };
    ExpandBoundsToWidth(ymins, ymaxs);
    CHECK(ymins[2] == -2.0f && ymaxs[2] == 4.0f);
    const int asserts = g_asserts;
    float inverted[3] = { 1.0f, 1.0f, 1.0f };
    float invertedMax[3] = { 0.0f, 0.0f, 0.0f };
    ExpandBoundsToWidth(inverted, invertedMax);
    CHECK(g_asserts == asserts + 3);
    g_spLevel = true;
    ExpandBoundsToWidth(inverted, invertedMax);
    CHECK(g_asserts == asserts + 3);
    g_spLevel = false;

    const float rmins[3] = { -1.0f, -2.0f, -3.0f };
    const float rmaxs[3] = { 4.0f, 1.0f, 2.0f };
    CHECK(RadiusFromBoundsSq(rmins, rmaxs) == 16.0f + 4.0f + 9.0f);
    CHECK(Near(RadiusFromBounds(rmins, rmaxs), std::sqrt(29.0)));
    CHECK(RadiusFromBounds2DSq(rmins, rmaxs) == 20.0f && Near(RadiusFromBounds2D(rmins, rmaxs), std::sqrt(20.0)));

    const float base[2][3] = { { -1.0f, -2.0f, -3.0f }, { 1.0f, 2.0f, 3.0f } };
    const float org[3] = { 10.0f, 0.0f, 0.0f };
    float identity[3][3];
    AxisClear(identity);
    float rotated[2][3];
    GetRotatedBounds(base, org, identity, rotated);
    CHECK(rotated[0][0] == 9.0f && rotated[1][0] == 11.0f && rotated[0][1] == -2.0f && rotated[1][2] == 3.0f);
    const float yaw90[3][3] = { { 0.0f, 1.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f } };
    GetRotatedBounds(base, org, yaw90, rotated);
    CHECK(rotated[0][0] == 8.0f && rotated[1][0] == 12.0f && rotated[0][1] == -1.0f && rotated[1][1] == 1.0f);
    CHECK(rotated[0][2] == -3.0f && rotated[1][2] == 3.0f);
}

// Checks the cone, sphere and box culling tests on both sides of each boundary.
static void TestCulling()
{
    const float org[3] = { 0.0f, 0.0f, 0.0f };
    const float dir[3] = { -1.0f, 0.0f, 0.0f };
    const float half[3] = { 1.0f, 1.0f, 1.0f };
    const float ahead[3] = { 10.0f, 0.0f, 0.0f };
    const float behind[3] = { -10.0f, 0.0f, 0.0f };
    const float side[3] = { 2.0f, 50.0f, 0.0f };
    const float edge[3] = { 10.0f, 10.5f, 0.0f };
    const float outsideEdge[3] = { 10.0f, 12.5f, 0.0f };
    const float cos45 = 0.70710677f;
    CHECK(!CullBoxFromCone(org, dir, cos45, ahead, half));
    CHECK(CullBoxFromCone(org, dir, cos45, behind, half));
    CHECK(CullBoxFromCone(org, dir, cos45, side, half));
    CHECK(!CullBoxFromCone(org, dir, cos45, edge, half));
    CHECK(CullBoxFromCone(org, dir, cos45, outsideEdge, half));
    const float posDir[3] = { 1.0f, 0.0f, 0.0f };
    CHECK(!CullBoxFromCone(org, posDir, cos45, behind, half) && CullBoxFromCone(org, posDir, cos45, ahead, half));
    const float diagDir[3] = { 0.0f, 0.70710677f, 0.70710677f };
    const float diagBox[3] = { 0.0f, -10.0f, -10.0f };
    CHECK(!CullBoxFromCone(org, diagDir, 0.9f, diagBox, half));
    CHECK(!CullBoxFromCone(org, dir, 0.0f, side, half));
    const float negYZ[3] = { 0.0f, -0.70710677f, -0.70710677f };
    const float posBox[3] = { 0.0f, 10.0f, 10.0f };
    CHECK(!CullBoxFromCone(org, negYZ, 0.9f, posBox, half) && CullBoxFromCone(org, negYZ, 0.9f, diagBox, half));
    CHECK(!CullBoxFromConicSectionOfSphere(org, negYZ, 0.9f, 30.0f, posBox, half));
    CHECK(CullBoxFromConicSectionOfSphere(org, negYZ, 0.9f, 30.0f, diagBox, half));
    const float straddle[3] = { 0.5f, 0.0f, 0.0f };
    CHECK(!CullBoxFromCone(org, dir, cos45, straddle, half));

    const float sphere[3] = { 0.0f, 0.0f, 0.0f };
    const float near1[3] = { 3.0f, 0.0f, 0.0f };
    CHECK(!CullBoxFromSphere(sphere, 2.5f, near1, half) && CullBoxFromSphere(sphere, 1.5f, near1, half));
    const float diag[3] = { 3.0f, 3.0f, 3.0f };
    CHECK(CullBoxFromSphere(sphere, 3.4f, diag, half) && !CullBoxFromSphere(sphere, 3.5f, diag, half));
    CHECK(!CullBoxFromSphere(sphere, 0.0f, sphere, half));

    CHECK(!CullBoxFromConicSectionOfSphere(org, dir, cos45, 20.0f, ahead, half));
    CHECK(CullBoxFromConicSectionOfSphere(org, dir, cos45, 5.0f, ahead, half));
    CHECK(CullBoxFromConicSectionOfSphere(org, dir, cos45, 100.0f, behind, half));
    CHECK(CullBoxFromConicSectionOfSphere(org, dir, cos45, 100.0f, side, half));
    CHECK(!CullBoxFromConicSectionOfSphere(org, dir, cos45, 100.0f, edge, half));
    CHECK(CullBoxFromConicSectionOfSphere(org, dir, cos45, 100.0f, outsideEdge, half));
    CHECK(!CullBoxFromConicSectionOfSphere(org, posDir, cos45, 20.0f, behind, half));
    CHECK(!CullBoxFromConicSectionOfSphere(org, diagDir, 0.9f, 30.0f, diagBox, half));

    CHECK(!CullSphereFromCone(org, dir, cos45, ahead, 1.0f));
    CHECK(CullSphereFromCone(org, dir, cos45, behind, 1.0f));
    CHECK(CullSphereFromCone(org, dir, cos45, side, 1.0f));
    CHECK(!CullSphereFromCone(org, dir, cos45, side, 60.0f));
    const float tip[3] = { -0.5f, 0.0f, 0.0f };
    CHECK(!CullSphereFromCone(org, dir, cos45, tip, 1.0f));
    const float rim[3] = { 10.0f, 10.0f, 0.0f };
    CHECK(!CullSphereFromCone(org, dir, cos45, rim, 0.1f));
    const float pastRim[3] = { 10.0f, 12.0f, 0.0f };
    CHECK(CullSphereFromCone(org, dir, cos45, pastRim, 0.5f) && !CullSphereFromCone(org, dir, cos45, pastRim, 2.0f));

    const float boxMin[3] = { 10.0f, 10.0f, 10.0f };
    const float boxMax[3] = { 20.0f, 20.0f, 20.0f };
    const float viewer[3] = { 0.0f, 0.0f, 0.0f };
    CHECK(BoxDistSqrdExceeds(boxMin, boxMax, viewer, 299.0f) && !BoxDistSqrdExceeds(boxMin, boxMax, viewer, 300.0f));
    const float insideViewer[3] = { 15.0f, 15.0f, 15.0f };
    CHECK(!BoxDistSqrdExceeds(boxMin, boxMax, insideViewer, 0.0f));
    const float farViewer[3] = { 30.0f, 15.0f, 15.0f };
    CHECK(BoxDistSqrdExceeds(boxMin, boxMax, farViewer, 99.0f) && !BoxDistSqrdExceeds(boxMin, boxMax, farViewer, 100.0f));

    const float arcOrigin[3] = { 0.0f, 0.0f, 0.0f };
    const float pos[3] = { 5.0f, 0.0f, 0.0f };
    CHECK(IsPosInsideArc(pos, 0.0f, arcOrigin, 10.0f, 350.0f, 10.0f, 5.0f) == 1);
    CHECK(IsPosInsideArc(pos, 0.0f, arcOrigin, 10.0f, 10.0f, 350.0f, 5.0f) == 0);
    CHECK(IsPosInsideArc(pos, 0.0f, arcOrigin, 4.0f, 350.0f, 10.0f, 5.0f) == 0);
    CHECK(IsPosInsideArc(pos, 2.0f, arcOrigin, 4.0f, 350.0f, 10.0f, 5.0f) == 1);
    const float high[3] = { 5.0f, 0.0f, 6.0f };
    const float low[3] = { 5.0f, 0.0f, -6.0f };
    CHECK(IsPosInsideArc(high, 0.0f, arcOrigin, 10.0f, 350.0f, 10.0f, 5.0f) == 0);
    CHECK(IsPosInsideArc(low, 0.0f, arcOrigin, 10.0f, 350.0f, 10.0f, 5.0f) == 0);
    const float north[3] = { 0.0f, 5.0f, 0.0f };
    CHECK(IsPosInsideArc(north, 0.0f, arcOrigin, 10.0f, 45.0f, 135.0f, 5.0f) == 1);
    CHECK(IsPosInsideArc(north, 0.0f, arcOrigin, 10.0f, 100.0f, 135.0f, 5.0f) == 0);
}

// Checks colour normalisation, transfer and grading matrices.
static void TestColor()
{
    const float rgb[3] = { 2.0f, 1.0f, 0.5f };
    float out[3];
    CHECK(ColorNormalize(rgb, out) == 2.0 && out[0] == 1.0f && out[1] == 0.5f && out[2] == 0.25f);
    const float blue[3] = { 0.1f, 0.2f, 0.8f };
    CHECK(Near(ColorNormalize(blue, out), 0.8) && Near(out[2], 1.0));
    const float green[3] = { 0.1f, 0.9f, 0.2f };
    CHECK(Near(ColorNormalize(green, out), 0.9));
    const float black[3] = { 0.0f, 0.0f, 0.0f };
    CHECK(ColorNormalize(black, out) == 0.0 && out[0] == 1.0f && out[1] == 1.0f && out[2] == 1.0f);
    const float srgb[3] = { 0.0f, 0.04045f, 1.0f };
    ColorSRGBtoLinear(srgb, out);
    CHECK(out[0] == 0.0f && Near(out[1], 0.04045 / 12.92) && Near(out[2], 1.0));
    const float mid[3] = { 0.5f, 0.5f, 0.5f };
    ColorSRGBtoLinear(mid, out);
    CHECK(Near(out[0], 0.21404, 1e-4));

    float matrix[4][4];
    std::memset(matrix, 0x7F, sizeof(matrix));
    colorSaturationMatrix(matrix, 1.0f);
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            CHECK(matrix[r][c] == (r == c ? 1.0f : 0.0f));
    colorSaturationMatrix(matrix, 0.0f);
    CHECK(matrix[0][0] == 0.25f && matrix[1][1] == 0.5f && matrix[2][2] == 0.25f && matrix[2][3] == 0.0f);
    colorHueMatrix(matrix, 0.0f);
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            CHECK(Near(matrix[r][c], r == c ? 1.0 : 0.0, 2e-3));
    colorHueMatrix(matrix, 120.0f);
    CHECK(std::isfinite(matrix[0][0]));
    colorTempMatrix(matrix, 6500.0f);
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            CHECK(Near(matrix[r][c], r == c ? 1.0 : 0.0, 2e-3));
    colorTempMatrix(matrix, 3000.0f);
    CHECK(matrix[0][0] > matrix[2][2]);
    float xyz[4];
    for (float temp : { 0.0f, 1000.0f, 1650.0f, 2000.0f, 3000.0f, 5000.0f, 6500.0f, 8000.0f, 25000.0f, 90000.0f })
    {
        colorTempToXYZ(temp, xyz);
        CHECK(xyz[0] > 0.2f && xyz[0] < 0.6f && xyz[1] > 0.2f && xyz[1] < 0.5f && Near(xyz[0] + xyz[1] + xyz[2], 1.0) && xyz[3] == 1.0f);
    }
    float clampedLow[4];
    float clampedHigh[4];
    colorTempToXYZ(0.0f, xyz);
    colorTempToXYZ(1650.0f, clampedLow);
    CHECK(Near3(xyz, clampedLow));
    colorTempToXYZ(90000.0f, xyz);
    colorTempToXYZ(25000.0f, clampedHigh);
    CHECK(Near3(xyz, clampedHigh));
    colorTempToXYZ(3000.0f, xyz);
    CHECK(xyz[0] > 0.4f);
}

// Checks pitch helpers on sloped planes.
static void TestSlopes()
{
    const float flat[3] = { 0.0f, 0.0f, 1.0f };
    CHECK(PitchForYawOnNormal(0.0f, flat) == 0.0);
    const float wall[3] = { 1.0f, 0.0f, 0.0f };
    CHECK(PitchForYawOnNormal(0.0f, wall) == 270.0);
    const float slope[3] = { 0.70710677f, 0.0f, 0.70710677f };
    CHECK(Near(PitchForYawOnNormal(0.0f, slope), 45.0, 1e-3) && Near(PitchForYawOnNormal(180.0f, slope), -45.0, 1e-3));
    const float angles[3] = { 30.0f, 45.0f, 0.0f };
    float result[3];
    NearestPitchAndYawOnPlane(angles, flat, result);
    CHECK(Near(result[1], 45.0, 1e-3) && Near(result[0], 0.0, 1e-3) && result[2] == 0.0f);
}

// Checks the small vector helpers including zero vectors and aliasing.
static void TestVectors()
{
    const float a[3] = { 3.0f, 4.0f, 12.0f };
    const float b[3] = { 1.0f, -2.0f, 0.5f };
    float r[3];
    CHECK(Vec3Length(a) == 13.0f && Vec3LengthSq(a) == 169.0f && Vec2Length(a) == 5.0f && Vec2LengthSq(a) == 25.0f);
    CHECK(Vec3Dot(a, b) == 3.0f - 8.0f + 6.0f);
    CHECK(Near(Vec3Distance(a, b), std::sqrt(4.0 + 36.0 + 132.25)) && Vec3DistanceSq(a, b) == 4.0f + 36.0f + 132.25f);
    float n[3] = { 3.0f, 4.0f, 12.0f };
    CHECK(Vec3Normalize(n) == 13.0f && Vec3IsNormalized(n));
    float zero[3] = { 0.0f, 0.0f, 0.0f };
    CHECK(Vec3Normalize(zero) == 0.0f && zero[0] == 0.0f);
    CHECK(Vec3NormalizeTo(a, r) == 13.0f && Vec3IsNormalized(r));
    CHECK(Vec3NormalizeTo(zero, r) == 0.0f && r[0] == 0.0f && r[1] == 0.0f);
    float fast[3] = { 0.0f, 3.0f, 4.0f };
    Vec3NormalizeFast(fast);
    CHECK(Near(Vec3Length(fast), 1.0, 2e-3));
    float v2[2] = { 3.0f, 4.0f };
    CHECK(Vec2Normalize(v2) == 5.0f && Near(v2[0], 0.6));
    float z2[2] = { 0.0f, 0.0f };
    CHECK(Vec2Normalize(z2) == 0.0f && z2[1] == 0.0f);
    float f2[2] = { 0.0f, 2.0f };
    Vec2NormalizeFast(f2);
    CHECK(Near(f2[1], 1.0, 2e-3));
    float q[4] = { 0.0f, 0.0f, 3.0f, 4.0f };
    CHECK(Vec4Normalize(q) == 5.0f && Vec4IsNormalized(q) && Vec4LengthSq(q) == 1.0f);
    float q0[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    CHECK(Vec4Normalize(q0) == 0.0f && !Vec4IsNormalized(q0));
    CHECK(!Vec3IsNormalized(a) && !Vec3IsNormalized(zero));

    Vec3Cross(a, b, r);
    CHECK(Near(Vec3Dot(r, a), 0.0, 1e-3) && Near(Vec3Dot(r, b), 0.0, 1e-3));
    Vec3Scale(a, -2.0f, r);
    CHECK(r[0] == -6.0f && r[2] == -24.0f);
    Vec3Avg(a, b, r);
    CHECK(r[0] == 2.0f && r[1] == 1.0f && r[2] == 6.25f);
    Vec3Mul(a, b, r);
    CHECK(r[0] == 3.0f && r[1] == -8.0f && r[2] == 6.0f);
    Vec3Mad(a, 2.0f, b, r);
    CHECK(r[0] == 5.0f && r[1] == 0.0f && r[2] == 13.0f);
    Vec3ScaleMad(2.0f, a, -1.0f, b, r);
    CHECK(r[0] == 5.0f && r[1] == 10.0f && r[2] == 23.5f);
    Vec3AddScalar(a, 1.0f, r);
    CHECK(r[0] == 4.0f && r[2] == 13.0f);
    Vec3Add(a, b, r);
    CHECK(r[0] == 4.0f && r[1] == 2.0f);
    Vec3Sub(a, b, r);
    CHECK(r[0] == 2.0f && r[1] == 6.0f && r[2] == 11.5f);
    Vec3Min(a, b, r);
    CHECK(r[0] == 1.0f && r[1] == -2.0f && r[2] == 0.5f);
    Vec3Min(b, a, r);
    CHECK(r[0] == 1.0f && r[1] == -2.0f && r[2] == 0.5f);
    Vec3Max(a, b, r);
    CHECK(r[0] == 3.0f && r[1] == 4.0f && r[2] == 12.0f);
    Vec3Max(b, a, r);
    CHECK(r[0] == 3.0f && r[1] == 4.0f && r[2] == 12.0f);
    const float neg[3] = { -1.0f, 0.0f, -0.0f };
    Vec3Abs(neg, r);
    CHECK(r[0] == 1.0f && r[1] == 0.0f && !std::signbit(r[2]));
    Vec3Lerp(a, b, 0.5f, r);
    CHECK(r[0] == 2.0f && r[1] == 1.0f);
    Vec3Lerp(a, b, 0.0f, r);
    CHECK(Near3(r, a));
    CHECK(Vec3Compare(a, a) && !Vec3Compare(a, b));
    const float a2[3] = { 3.0f, 4.0f, 0.0f };
    const float a3[3] = { 3.0f, 0.0f, 12.0f };
    CHECK(!Vec3Compare(a, a2) && !Vec3Compare(a, a3));
    float c2[2];
    Vec2Copy(a, c2);
    CHECK(c2[0] == 3.0f && c2[1] == 4.0f);
    Vec3Copy(a, r);
    CHECK(Vec3Compare(a, r));
    float v4[4];
    Vec4Set(v4, 1.0f, 2.0f, 3.0f, 4.0f);
    float w4[4];
    Vec4Copy(v4, w4);
    CHECK(w4[3] == 4.0f && Vec4Dot(v4, w4) == 30.0f);
    float s4[4];
    Vec4Add(v4, w4, s4);
    CHECK(s4[0] == 2.0f && s4[3] == 8.0f);
    Vec4Lerp(v4, s4, 0.5f, w4);
    CHECK(w4[0] == 1.5f && w4[3] == 6.0f);
}

// Checks that refused assertions raise debug traps and that the code continues.
static void TestRefusedAsserts()
{
    std::signal(SIGTRAP, CountTrap);
    g_assertResult = false;
    int traps = g_traps;
    const float knots[2][2] = { { 0.0f, 2.0f }, { 0.5f, 3.0f } };
    CHECK(GraphGetValueFromFraction(1, knots, 2.0f) == -1.0);
    CHECK(g_traps == traps + 1);
    float identity[3][3];
    float identity4[4][4];
    traps = g_traps;
    MatrixIdentity33(identity);
    MatrixIdentity44(identity4);
    CHECK(g_traps == traps);
    const float a[4][3] = {};
    float out[4][3];
    traps = g_traps;
    MatrixMultiply43(out, a, out);
    MatrixMultiply43(a, out, out);
    CHECK(g_traps == traps + 2);
    float m44[4][4] = {};
    traps = g_traps;
    MatrixMultiply44(m44, identity4, m44);
    MatrixMultiply44(identity4, m44, m44);
    CHECK(g_traps == traps + 2);
    traps = g_traps;
    MatrixTranspose(identity, identity);
    AxisTranspose(identity, identity);
    CHECK(g_traps == traps + 2);
    float v[4] = { 1.0f, 2.0f, 3.0f, 1.0f };
    traps = g_traps;
    MatrixTransformVector44(v, identity4, v);
    MatrixTransformVector43(v, a, v);
    MatrixTransposeTransformVector43(v, a, v);
    MatrixTransposeTransformVector(v, identity, v);
    Vec3Rotate(v, identity, v);
    CHECK(g_traps == traps + 5);
    const float unnormal[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float axis[3][3];
    float forward[3];
    traps = g_traps;
    UnitQuatToAxis(unnormal, axis);
    UnitQuatToForward(unnormal, forward);
    CHECK(g_traps == traps + 2);
    const float bmins[3] = { 0.0f, 0.0f, 0.0f };
    const float bmaxs[3] = { 1.0f, 1.0f, 1.0f };
    traps = g_traps;
    float wmins[3] = { 1.0f, 1.0f, 1.0f };
    float wmaxs[3] = { 0.0f, 0.0f, 0.0f };
    ExpandBoundsToWidth(wmins, wmaxs);
    CHECK(g_traps == traps + 3);
    traps = g_traps;
    const float org[3] = { 0.0f, 0.0f, 0.0f };
    const float dir[3] = { -1.0f, 0.0f, 0.0f };
    const float half[3] = { 1.0f, 1.0f, 1.0f };
    const float behind[3] = { -5.0f, 0.0f, 0.0f };
    CullBoxFromCone(org, dir, -0.5f, behind, half);
    CullBoxFromConicSectionOfSphere(org, dir, -0.5f, 100.0f, behind, half);
    CullSphereFromCone(org, dir, -0.5f, behind, 1.0f);
    CHECK(g_traps == traps + 3);
    const float none[3] = { 0.0f, 0.0f, 0.0f };
    const float angles[3] = { 0.0f, 0.0f, 0.0f };
    float result[3];
    traps = g_traps;
    PitchForYawOnNormal(0.0f, none);
    CHECK(g_traps == traps + 1);
    const float slanted[3] = { 1.0f, 0.0f, 0.0f };
    NearestPitchAndYawOnPlane(angles, slanted, result);
    CHECK(PointInBounds(bmins, bmins, bmaxs));
    float singular[3][3] = {};
    float anything[4];
    traps = g_traps;
    AxisToQuat(singular, anything);
    CHECK(std::isfinite(anything[3]));
    const float flat[3] = { 1.0f, 0.0f, 0.0f };
    const float zx[3] = { 0.0f, 0.0f, 0.0f };
    const float *nulls[3] = { flat, flat, flat };
    float xyz[3];
    CHECK(IntersectPlanes(nulls, xyz) == 0);
    (void)zx;
    const float edgeZero[3] = { 0.0f, 0.0f, 0.0f };
    traps = g_traps;
    CHECK(!PointInBounds2D(edgeZero, bmaxs, bmaxs) && !PointInBounds(edgeZero, bmaxs, bmaxs));
    traps = g_traps;
    CHECK(GraphGetValueFromFraction(2, nullptr, 0.5f) == -1.0 && g_traps == traps + 1);
    CHECK(GraphGetValueFromFraction(0, knots, 0.5f) == -1.0);
    const float unitLine[2][2] = { { 0.0f, 0.0f }, { 1.0f, 1.0f } };
    traps = g_traps;
    CHECK(GraphGetValueFromFraction(2, unitLine, 1.5f) == -1.0 && g_traps == traps + 2);
    const float early[2][2] = { { 0.2f, 0.0f }, { 1.0f, 1.0f } };
    traps = g_traps;
    GraphGetValueFromFraction(2, early, 0.1f);
    CHECK(g_traps >= traps + 2);
    traps = g_traps;
    GraphGetValueFromFraction(2, knots, 0.25f);
    CHECK(g_traps >= traps + 4);
    traps = g_traps;
    MatrixIdentity33(nullptr);
    MatrixIdentity44(nullptr);
    CHECK(g_traps == traps + 2);
    traps = g_traps;
    CHECK(!PointInBounds(nullptr, nullptr, nullptr) && !PointInBounds2D(nullptr, nullptr, nullptr) && g_traps == traps + 6);
    traps = g_traps;
    CHECK(IsPosInsideArc(nullptr, 0.0f, nullptr, 1.0f, 0.0f, 1.0f, 1.0f) == 0 && g_traps == traps + 2);
    traps = g_traps;
    NearestPitchAndYawOnPlane(angles, none, result);
    CHECK(g_traps == traps + 1);
    cplane_s badPlane = {};
    badPlane.normal[2] = 1.0f;
    badPlane.signbits = 8;
    CHECK(BoxOnPlaneSide(bmins, bmaxs, &badPlane) == 1);
    g_assertResult = true;
    std::signal(SIGTRAP, SIG_DFL);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestRandom();
    TestTracking();
    TestGraph();
    TestScalars();
    TestProjectionCoords();
    TestAngles();
    TestQuaternions();
    TestMatrices();
    TestProjection();
    TestRotation();
    TestDistances();
    TestPlanes();
    TestBounds();
    TestCulling();
    TestColor();
    TestSlopes();
    TestVectors();
    TestRefusedAsserts();
    if (g_failures)
    {
        std::fprintf(stderr, "com_math_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: com_math (%d checks)\n", g_checks);
    return 0;
}
