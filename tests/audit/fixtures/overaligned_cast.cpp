// Detector fixture for tools/audit_overaligned_cast.py: lines marked EXPECT must be reported, no others.
#include <xmmintrin.h>

union alignas(16) float4
{
    float v[4];
    unsigned int u[4];
};

struct alignas(16) phys_vec3
{
    float x, y, z, w;
};

struct GfxPlacement
{
    float quat[4];
    float origin[3];
};

struct RigidSurface
{
    void *info;
    GfxPlacement placement;
    alignas(16) float aligned[4];
};

void Use(const float4 &);

struct Constraint
{
    Constraint *next;
};

struct Wheel : Constraint
{
    phys_vec3 axis;
};

struct HunkHeader
{
    int scheme;
};

struct HunkBlock
{
    HunkHeader header;
    alignas(16) unsigned char data[16];
};

void Defects(RigidSurface *surf, float *values, const GfxPlacement *placement)
{
    float4 quat = *(float4 *)surf->placement.quat;           // EXPECT: OVERALIGNED
    Use(*(const float4 *)values);                            // EXPECT: OVERALIGNED
    phys_vec3 *v = (phys_vec3 *)placement->origin;           // EXPECT: OVERALIGNED
    __m128 *m = reinterpret_cast<__m128 *>(&values[4]);      // EXPECT: OVERALIGNED
    phys_vec3 *whole = (phys_vec3 *)(placement);             // EXPECT: OVERALIGNED
    Use(reinterpret_cast<float4 &>(surf->placement));        // EXPECT: OVERALIGNED
    (void)quat;
    (void)v;
    (void)m;
    (void)whole;
}

void Correct(RigidSurface *surf, void *memory, char *cursor, phys_vec3 *vec, float4 *vectors, Constraint *constraint)
{
    Wheel *derived = static_cast<Wheel *>(constraint);
    Wheel *cStyle = (Wheel *)constraint;
    HunkBlock *block = (HunkBlock *)&reinterpret_cast<HunkBlock *>(memory)->header;
    (void)derived;
    (void)cStyle;
    (void)block;
    float4 *fromHeap = (float4 *)memory;
    float4 *fromBytes = (float4 *)(cursor + 16);
    float4 *fromAligned = (float4 *)vec;
    float *down = (float *)vectors;
    float4 copy = *(float4 *)surf->aligned; // audit:align-ok the member is declared alignas(16)
    __m128 loose = _mm_loadu_ps(surf->placement.quat);
    (void)fromHeap;
    (void)fromBytes;
    (void)fromAligned;
    (void)down;
    (void)copy;
    (void)loose;
}
