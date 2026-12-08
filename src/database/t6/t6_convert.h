#pragma once
// mod (T6 maps): loads a Black Ops II fastfile (version 147) into the engine, as src/database/t4 does for World at War.
// t6::Zone (t6_zone.cpp) decrypts and parses the zone in Black Ops II's own 32-bit layout; the converters turn assets
// into the engine's (Black Ops) structs and link them with DB_AddXAsset. Converters are added asset type by asset
// type; a type without one is counted and skipped (see the zone summary in the console).

#include <cstddef>
#include <cstdint>

// Version in the header of an open zone file (0 when it is not a Black Ops II zone). Leaves the file position at 0.
unsigned int T6_ZoneFileVersion(void *zoneFile);
// Opens bo2/zone/<zoneName>.t6z (staged by the build) when the engine's own zone folders do not have the zone.
// Returns the handle (INVALID_HANDLE_VALUE when there is none) and writes the path to filename.
void *T6_OpenZoneFile(const char *zoneName, char *filename, size_t size);
// Loads an open Black Ops II zone file as engine zone `zoneIndex`.
void T6_LoadZoneFile(void *zoneFile, const char *zoneName, unsigned int zoneIndex);
void T6_UnloadZone(unsigned int zoneIndex);
bool T6_IsZone(unsigned int zoneIndex);
// Console: bo2_zoneinfo <zone> parses a staged Black Ops II zone and prints what it holds.
void T6_RegisterCommands();
