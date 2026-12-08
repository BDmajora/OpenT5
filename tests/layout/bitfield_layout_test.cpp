// Bit-field layout test (64-bit port): code written against the exe reaches several structures' packed flag words
// through raw offsets (`*((unsigned int *)cent + 201)`, `& 0x400`, `|= 8u`). Those offsets move on a 64-bit build, so the
// code now uses the named bits or the `flagBits` word of the same union. This checks that the two views agree: bit N of
// the word is the N-th named bit, exactly the numbering the masks in the source were written for.
#include <cgame_mp/cg_local_mp.h>
#include <flame/flame_system.h>
#include <gfx_d3d/r_draw_staticmodel.h>
#include <qcommon/script_mover_scale.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

static int g_failures;

static void Check(bool ok, const char *what, int detail)
{
    if (!ok)
    {
        fprintf(stderr, "FAIL: %s (%d)\n", what, detail);
        ++g_failures;
    }
}

// One named bit of centity_s: set it alone and see which word bit it lands on, then set that word bit alone and see
// that only this named bit reads back.
#define CENT_BIT(index, name)                                                                                          \
    do                                                                                                                 \
    {                                                                                                                  \
        centity_s c;                                                                                                   \
        memset(&c, 0, sizeof(c));                                                                                      \
        c.name = 1;                                                                                                    \
        Check(c.flagBits == (1u << (index)), "centity_s::" #name " is flagBits bit " #index, (int)c.flagBits);          \
        memset(&c, 0, sizeof(c));                                                                                      \
        c.flagBits = 1u << (index);                                                                                    \
        Check(c.name == 1, "centity_s flagBits bit " #index " reads as " #name, (int)c.name);                          \
        c.flagBits = ~0u;                                                                                              \
        c.name = 0;                                                                                                    \
        Check(c.flagBits == ~(1u << (index)), "clearing " #name " touches only its own bit", (int)c.flagBits);         \
    } while (0)

int main()
{
    entityState_s mover{};
    auto &scale = mover.lerp.u.scriptMover.scale;
    Check(DecodeScriptMoverScale(scale) == 1.0f, "default script mover scale", scale);
    Check(EncodeScriptMoverScale(3.0f, scale) && DecodeScriptMoverScale(scale) == 3.0f, "scaled script mover field", scale);
    Check(!EncodeScriptMoverScale(256.0f, scale) && !EncodeScriptMoverScale(0.0f, scale) &&
          !EncodeScriptMoverScale(std::numeric_limits<float>::quiet_NaN(), scale) && DecodeScriptMoverScale(scale) == 3.0f,
          "invalid scale preserves the mover field", scale);
    Check(EncodeScriptMoverScale(0.25f, scale) && DecodeScriptMoverScale(scale) == 0.25f, "fractional mover scale", scale);
    Check(EncodeScriptMoverScale(1.0f, scale) && scale == 0, "restore default mover scale", scale);

    // The exe numbers the bits in declaration order, 0 first; the first group is the one every raw `>> 1 & 1` reads.
    CENT_BIT(0, applyLeftHandIK);
    CENT_BIT(1, nextValid);
    CENT_BIT(2, bMuzzleFlash);
    CENT_BIT(3, bMuzzleFlashLeft);
    CENT_BIT(4, bTrailMade);
    CENT_BIT(5, isBurning);
    CENT_BIT(6, skipBloodImpacts);
    CENT_BIT(7, heroBloodImpact);
    CENT_BIT(8, scriptThreaded);
    CENT_BIT(9, clientRumbleLoop);
    CENT_BIT(10, didOverheatFx);
    CENT_BIT(11, leftFootstep);
    CENT_BIT(12, rightFootstep);
    CENT_BIT(13, leftRearFootstep);
    CENT_BIT(14, rightRearFootstep);
    CENT_BIT(15, bIsTrigger);
    CENT_BIT(16, bIsTriggerRadius);
    CENT_BIT(17, bIsOneShot);
    CENT_BIT(18, bIsPlaneOnRadar);
    CENT_BIT(19, bFloatLonger);
    CENT_BIT(20, bForceBuoyancy);
    CENT_BIT(21, bIgnoreRagdoll);
    CENT_BIT(22, bClientFlagsNeedProcessing);
    CENT_BIT(23, bUpdatedSinceReset);
    CENT_BIT(24, bUpdateToggle);

    // Masks that appear in the source: 0x400 (clientRumbleLoop... bit 10), 0x40000 (bit 18), 0x10000 (bit 16), 2u (bit 1).
    {
        centity_s c;
        memset(&c, 0, sizeof(c));
        c.flagBits |= 0x400u;
        Check(c.didOverheatFx == 1, "the mask 0x400 sets didOverheatFx", (int)c.flagBits);
        c.flagBits = 0;
        c.flagBits |= 0x40000u;
        Check(c.bIsPlaneOnRadar == 1, "the mask 0x40000 sets bIsPlaneOnRadar", (int)c.flagBits);
        c.flagBits = 0;
        c.flagBits |= 2u;
        Check(c.nextValid == 1 && c.applyLeftHandIK == 0, "the mask 2u sets nextValid only", (int)c.flagBits);
    }

    // flameGeneric_s: type (bits 0..2), delete_chunk (bit 3), id (bits 4..31).
    {
        flameGeneric_s g;
        memset(&g, 0, sizeof(g));
        g.type = 5;
        g.delete_chunk = 1;
        g.id = 0x0ABCDEF;
        unsigned int word;
        memcpy(&word, (const unsigned char *)&g + offsetof(flameGeneric_s, stream) + sizeof(g.stream), sizeof(word));
        Check((word & 7u) == 5u, "flameGeneric_s::type is word bits 0..2", (int)word);
        Check(((word >> 3) & 1u) == 1u, "flameGeneric_s::delete_chunk is word bit 3", (int)word);
        Check((word >> 4) == 0x0ABCDEFu, "flameGeneric_s::id is word bits 4..31", (int)word);
    }

    // GfxStaticModelDrawStream: viewInfoIndex is the low two bits of the word that follows reflectionProbeIndex.
    {
        GfxStaticModelDrawStream s;
        memset(&s, 0, sizeof(s));
        s.viewInfoIndex = 3;
        s.which_lod = 2;
        unsigned int word;
        memcpy(&word, (const unsigned char *)&s + offsetof(GfxStaticModelDrawStream, reflectionProbeIndex) + sizeof(s.reflectionProbeIndex),
               sizeof(word));
        Check((word & 3u) == 3u, "viewInfoIndex is the low two bits", (int)word);
        Check(((word >> 2) & 3u) == 2u, "which_lod is the next two bits", (int)word);
    }

    if (g_failures)
        return 1;
    printf("PASS: centity_s::flagBits, flameGeneric_s and GfxStaticModelDrawStream bit layouts match the exe's numbering\n");
    return 0;
}
