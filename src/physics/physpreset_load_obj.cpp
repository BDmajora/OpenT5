#include "physpreset_load_obj.h"
#include <universal/assertive.h>
#include <universal/com_memory.h>
#include <universal/com_files.h>
#include <qcommon/common.h>
#include <database/db_registry.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <new>

namespace
{
struct PhysPresetConfig
{
    PhysPreset preset{};
    unsigned int isFrictionInfinity = 0;
};

constexpr int presetOffset = offsetof(PhysPresetConfig, preset);
constexpr cspField_t physPresetFields[] =
{
    {"mass", presetOffset + offsetof(PhysPreset, mass), 7},
    {"bounce", presetOffset + offsetof(PhysPreset, bounce), 7},
    {"friction", presetOffset + offsetof(PhysPreset, friction), 7},
    {"isFrictionInfinity", offsetof(PhysPresetConfig, isFrictionInfinity), 6},
    {"bulletForceScale", presetOffset + offsetof(PhysPreset, bulletForceScale), 7},
    {"explosiveForceScale", presetOffset + offsetof(PhysPreset, explosiveForceScale), 7},
    {"piecesSpreadFraction", presetOffset + offsetof(PhysPreset, piecesSpreadFraction), 7},
    {"piecesUpwardVelocity", presetOffset + offsetof(PhysPreset, piecesUpwardVelocity), 7},
    {"canFloat", presetOffset + offsetof(PhysPreset, canFloat), 4},
    {"gravityScale", presetOffset + offsetof(PhysPreset, gravityScale), 7},
    {"massOffsetX", presetOffset + offsetof(PhysPreset, centerOfMassOffset[0]), 7},
    {"massOffsetY", presetOffset + offsetof(PhysPreset, centerOfMassOffset[1]), 7},
    {"massOffsetZ", presetOffset + offsetof(PhysPreset, centerOfMassOffset[2]), 7},
    {"buoyancyMinX", presetOffset + offsetof(PhysPreset, buoyancyBoxMin[0]), 7},
    {"buoyancyMinY", presetOffset + offsetof(PhysPreset, buoyancyBoxMin[1]), 7},
    {"buoyancyMinZ", presetOffset + offsetof(PhysPreset, buoyancyBoxMin[2]), 7},
    {"buoyancyMaxX", presetOffset + offsetof(PhysPreset, buoyancyBoxMax[0]), 7},
    {"buoyancyMaxY", presetOffset + offsetof(PhysPreset, buoyancyBoxMax[1]), 7},
    {"buoyancyMaxZ", presetOffset + offsetof(PhysPreset, buoyancyBoxMax[2]), 7},
};
}

PhysPreset *__cdecl PhysPresetLoadFile(const char *name, void *(__cdecl *Alloc)(int))
{
    constexpr char magic[] = "PHYSIC";
    constexpr unsigned int magicSize = sizeof(magic) - 1;
    char filename[64];
    if (!name || !*name || !Alloc)
        return nullptr;
    if (Com_sprintf(filename, sizeof(filename), "physic/%s", name) < 0)
    {
        Com_PrintError(20, "ERROR: physics preset filename '%s' too long\n", name);
        return nullptr;
    }

    int file = 0;
    const unsigned int length = FS_FOpenFileByMode(filename, &file, FS_READ);
    if (!file)
    {
        Com_PrintError(20, "ERROR: physics preset '%s' not found\n", name);
        return nullptr;
    }

    char buffer[16384];
    const bool goodSize = length >= magicSize && length - magicSize < sizeof(buffer);
    char header[magicSize];
    const bool goodHeader = goodSize && FS_Read(reinterpret_cast<unsigned char *>(header), magicSize, file) == magicSize
                            && !memcmp(header, magic, magicSize);
    const unsigned int bodySize = goodHeader ? length - magicSize : 0;
    const bool read = goodHeader &&
                      (!bodySize || FS_Read(reinterpret_cast<unsigned char *>(buffer), bodySize, file) == bodySize);
    FS_FCloseFile(file);
    if (!read)
    {
        Com_PrintError(20, "ERROR: invalid physics preset file '%s'\n", name);
        return nullptr;
    }
    buffer[bodySize] = '\0';
    if (memchr(buffer, '\0', bodySize) || !Info_Validate(buffer))
    {
        Com_PrintError(20, "ERROR: invalid physics preset data in '%s'\n", name);
        return nullptr;
    }
    // Info_ValueForKey copies each token into a fixed 8192-byte buffer.
    unsigned int tokenLength = 0;
    for (unsigned int i = 0; i < bodySize; ++i)
    {
        tokenLength = buffer[i] == '\\' ? 0 : tokenLength + 1;
        if (tokenLength >= 8192)
        {
            Com_PrintError(20, "ERROR: oversized field in physics preset '%s'\n", name);
            return nullptr;
        }
    }

    PhysPresetConfig config;
    config.preset.gravityScale = 1.0f;
    if (!ParseConfigStringToStruct(reinterpret_cast<unsigned char *>(&config), physPresetFields,
                                   ARRAY_COUNT(physPresetFields), buffer, 0, nullptr, nullptr))
        return nullptr;

    auto &preset = config.preset;
    // fmin/fmax keep the lower-bound defaults for NaN, as in the original comparisons.
    preset.mass = static_cast<float>(std::fmin(std::fmax(preset.mass, 1.0f), 2000.0f) * 0.001);
    preset.gravityScale = std::fmin(std::fmax(preset.gravityScale, 0.01f), 10.0f);
    if (config.isFrictionInfinity)
        preset.friction = 1.0e10f;

    void *storage = Alloc(sizeof(PhysPreset));
    return storage ? new (storage) PhysPreset(preset) : nullptr;
}

PhysPreset *__cdecl PhysPresetPrecache(const char *name, void *(__cdecl *Alloc)(int))
{
    PhysPreset *physPreset; // [esp+0h] [ebp-4h]
    PhysPreset *physPreseta; // [esp+0h] [ebp-4h]

    if ( !name
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\physics\\physpreset_load_obj.cpp", 165, 0, "%s", "name") )
    {
        __debugbreak();
    }
    if ( !*name
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\physics\\physpreset_load_obj.cpp", 166, 0, "%s", "name[0]") )
    {
        __debugbreak();
    }
    physPreset = (PhysPreset *)Hunk_FindDataForFile(7, name);
    if ( physPreset )
        return physPreset;
    physPreseta = PhysPresetLoadFile(name, Alloc);
    if ( physPreseta )
    {
        physPreseta->name = Hunk_SetDataForFile(7, name, physPreseta, Alloc);
        return physPreseta;
    }
    else
    {
        Com_PrintError(20, "ERROR: Cannot find physics preset '%s'.\n", name);
        return 0;
    }
}

PhysPreset *__cdecl PhysPreset_Register(const char *name)
{
    if ( useFastFile->current.enabled )
        return PhysPreset_Register_FastFile(name);
    else
        return PhysPreset_Register_LoadObj(name);
}

PhysPreset *__cdecl PhysPreset_Register_FastFile(const char *name)
{
    if ( !I_strncmp(name, "physpreset/", 11)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\physics\\physpreset_load_obj.cpp",
                    194,
                    0,
                    "%s\n\t(name) = %s",
                    "(I_strncmp( name, \"physpreset/\", 11 ))",
                    name) )
    {
        __debugbreak();
    }
    return DB_FindXAssetHeader(ASSET_TYPE_PHYSPRESET, (char*)name, 1, -1).physPreset;
}

extern void *__cdecl Hunk_AllocPhysPresetPrecache(int size);

PhysPreset *__cdecl PhysPreset_Register_LoadObj(const char *name)
{
    return PhysPresetPrecache(name, Hunk_AllocPhysPresetPrecache);
}

