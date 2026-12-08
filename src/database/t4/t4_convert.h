#pragma once
// mod (T4 maps): loads a World at War fastfile (version 0x183) into the engine. t4::Zone (t4_zone.cpp) parses the
// zone in WaW's own 32-bit layout; t4_convert.cpp turns each asset into the engine's (Black Ops) structs and links it
// with DB_AddXAsset, as Load_XAssetHeader does for a Black Ops zone. Assets a WaW zone only names (a placeholder,
// ",name": WaW's common zones) resolve to an earlier zone's asset of that name, else to
// the Black Ops asset of that name, else to the type's default.

#include <cstddef>
#include <cstdint>

// The fastfile version in the first 12 bytes of an open zone file (0 when it is not a fastfile). Leaves the file
// position at 0.
unsigned int T4_ZoneFileVersion(void *zoneFile);

// Loads an open World at War zone file as engine zone `zoneIndex` (the zone being loaded, g_zoneIndex). Errors
// drop to the menu (ERR_DROP) with the zone name.
void T4_LoadZoneFile(void *zoneFile, const char *zoneName, unsigned int zoneIndex);

// Frees what T4_LoadZoneFile kept for engine zone `zoneIndex` (called when the zone's memory is released).
void T4_UnloadZone(unsigned int zoneIndex);
bool T4_IsZone(unsigned int zoneIndex);
struct GfxWorld;
bool T4_IsImportedWorld(const GfxWorld *world);
void T4_ApplyWeaponAnimTypes(char *const *nativeNames, size_t count);

// A World at War zone is loaded: its scripts may call functions of WaW's base scripts that the engine's own versions
// lack. The script compiler then compiles T4_SCRIPT_STUB_FILE first and links such calls to its T4_SCRIPT_STUB_FUNC
// (a function that does nothing) instead of failing.
bool T4_ScriptCompatActive();
// Looks up text in the mounted legacy common zone. The text belongs to the loaded map.
const char *T4_FindBaseRawFile(const char *name, int &length);
#define T4_STAGED_DATA_DIR "waw"
#define T4_SCRIPT_STUB_FILE "t4compat/stub"
#define T4_SCRIPT_STUB_FUNC "t4_stub"

// A World at War vision file (r_glow*, r_filmContrast as one value, r_filmBrightness / r_filmDesaturation) rather than
// an engine one (r_sCurve*, r_bloom*, r_filmSaturation): the engine's vision parser leaves every field it does not
// name at 0 (a flat grey picture), so such a file is never used as it is.
bool T4_IsWorldAtWarVisionText(const char *text);
