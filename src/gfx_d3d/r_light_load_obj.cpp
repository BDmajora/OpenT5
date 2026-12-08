#include "r_light_load_obj.h"
#include <universal/com_files.h>
#include <universal/q_shared.h>
#include <universal/com_memory.h>
#include "r_image.h"

GfxLightDef *__cdecl R_LoadLightDef(const char *name)
{
    char *filename; // [esp+20h] [ebp-14h]
    unsigned __int8 *file; // [esp+28h] [ebp-Ch] BYREF
    int fileSize; // [esp+2Ch] [ebp-8h]

    if ( !name
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_light_load_obj.cpp", 95, 0, "%s", "name") )
    {
        __debugbreak();
    }
    filename = va("lights/%s", name);
    fileSize = FS_ReadFile(filename, (void **)&file);
    if ( fileSize < 0 )
        return 0;
    if ( fileSize )
    {
        auto *def = reinterpret_cast<GfxLightDef *>(Hunk_Alloc(sizeof(GfxLightDef), "R_RegisterLightDef", 21));
        if ( !def
            && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_light_load_obj.cpp", 110, 0, "%s", "def") )
        {
            __debugbreak();
        }
        auto *storedName = reinterpret_cast<char *>(Hunk_Alloc(strlen(name) + 1, "R_RegisterLightDef", 21));
        strcpy(storedName, name);
        I_strlwr(storedName);
        def->name = storedName;
        R_LoadLightImage(file, &def->attenuation);
        FS_FreeFile(file);
        def->lmapLookupStart = 0;
        return def;
    }
    else
    {
        FS_FreeFile(file);
        return 0;
    }
}

unsigned __int8 *__cdecl R_LoadLightImage(unsigned __int8 *readPos, GfxLightImage *lightImage)
{
    unsigned int v3; // [esp+0h] [ebp-18h]
    unsigned __int8 *readPosa; // [esp+20h] [ebp+8h]

    lightImage->samplerState = *readPos;
    readPosa = readPos + 1;
    v3 = strlen((const char *)readPosa);
    if ( v3 )
        lightImage->image = Image_Register((char *)readPosa, 1u, 5);
    else
        lightImage->image = 0;
    return &readPosa[v3 + 1];
}

