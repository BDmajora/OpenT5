#include "com_memory.h"
#include "assertive.h"
#include <algorithm>
#include <climits>
#include <cstddef>
#include <new>

#include <Windows.h> // VirtualAlloc
#include <win32/win_main.h>
#include <qcommon/threads.h>
#include <win32/win_shared.h>
#include "com_files.h"
#include <qcommon/common.h>
#include <qcommon/mem_track.h>
#include <gfx_d3d/r_reflection_probe.h>
#include <qcommon/cmd.h>
#include <database/db_registry.h>
#include <gfx_d3d/r_image.h>
#include <xanim/xmodel.h>
#include <clientscript/cscr_stringlist.h>
#include <gfx_d3d/r_dvars.h>

hunkUsed_t hunk_low;
unsigned __int8 *s_hunkData;
int s_hunkTotal;
hunkUsed_t hunk_high;
unsigned __int8 *s_origHunkData;
fileData_s *com_fileDataHashTable[1024];
fileData_s *com_hunkData;


struct AssetList // sizeof=0xC
{                                       // XREF: DB_GetAllXAssetOfType_LoadObj/r
    int assetCount;                     // XREF: DB_GetAllXAssetOfType_LoadObj+C/w
    int maxCount;                       // XREF: DB_GetAllXAssetOfType_LoadObj+16/w
    XAssetHeader *assets;               // XREF: DB_GetAllXAssetOfType_LoadObj+9/w
};



void *__cdecl Z_VirtualReserve(int size)
{
    void *buf; // [esp+0h] [ebp-4h]

    if ( size <= 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    177,
                    0,
                    "%s\n\t(size) = %i",
                    "(size > 0)",
                    size) )
    {
        __debugbreak();
    }
    buf = VirtualAlloc(0, size, (size > 0x20000 ? 0 : 0x100000) | 0x2000, 4u);
    if ( !buf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 309, 0, "%s", "buf") )
        __debugbreak();
    return buf;
}

void __cdecl Z_VirtualDecommitInternal(void *ptr, int size)
{
    if ( size < 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    340,
                    0,
                    "%s\n\t(size) = %i",
                    "(size >= 0)",
                    size) )
    {
        __debugbreak();
    }
    VirtualFree(ptr, size, 0x4000u);
}

void __cdecl Z_VirtualFreeInternal(void *ptr)
{
    VirtualFree(ptr, 0, 0x8000u);
}

void *__cdecl Z_TryVirtualAllocInternal(int size)
{
    void *ptr; // [esp+0h] [ebp-4h]

    ptr = Z_VirtualReserve(size);
    if ( ptr )
    {
        if ( Z_TryVirtualCommitInternal(ptr, size) )
            return ptr;
        Z_VirtualFree(ptr, 0);
    }
    return 0;
}

bool __cdecl Z_TryVirtualCommitInternal(void *ptr, int size)
{
    if ( size < 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    318,
                    0,
                    "%s\n\t(size) = %i",
                    "(size >= 0)",
                    size) )
    {
        __debugbreak();
    }
    return VirtualAlloc(ptr, size, (size > 0x20000 ? 0 : 0x100000) | 0x1000, 4u) != 0;
}

void __cdecl Z_VirtualCommitInternal(void *ptr, int size)
{
    if ( !Z_TryVirtualCommitInternal(ptr, size) )
        Sys_OutOfMemErrorInternal("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 420);
}

void Com_TouchMemory()
{
    if (!Sys_IsMainThread() && !Sys_IsRenderThread() &&
        !Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "Sys_IsMainThread() || Sys_IsRenderThread()"))
        __debugbreak();

    const unsigned int start = Sys_Milliseconds();
    unsigned int sum = 0;
    const auto touch = [&](int begin, int end) {
        constexpr int stride = 256;
        for (int offset = begin; offset <= end - static_cast<int>(sizeof(unsigned int)); offset += stride)
        {
            unsigned int value;
            memcpy(&value, s_hunkData + offset, sizeof(value));
            sum += value;
        }
    };
    touch(0, hunk_low.permanent);
    touch(s_hunkTotal - hunk_high.permanent, s_hunkTotal);
    Com_Printf(16, "Com_TouchMemory: %u msec. Using sum: %u\n", Sys_Milliseconds() - start, sum);
}

cmd_function_s Com_AllMemInfo_f_VAR;
cmd_function_s Com_TempMeminfo_f_VAR;
void Com_InitHunkMemory()
{
    if (!Sys_IsMainThread()
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
            548,
            0,
            "%s",
            "Sys_IsMainThread()"))
    {
        __debugbreak();
    }
    if (s_hunkData
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 549, 0, "%s", "!s_hunkData"))
    {
        __debugbreak();
    }
    if (FS_LoadStack())
        Com_Error(ERR_FATAL, "Hunk initialization failed. File system load stack not zero");
    //if (!useFastFile->current.enabled)
    //    s_hunkTotal = 0xA000000;
    //if (useFastFile->current.enabled)
    //    s_hunkTotal = 0xF00000;

    if (IsFastFileLoad())
    {
        //s_hunkTotal = IsDedicatedServer() ? 0xF00000 : 0x500000;
        s_hunkTotal = 0xF00000; // im just gonna give it the higher cap
    }
    else
    {
        s_hunkTotal = 0xA000000;
    }

    R_ReflectionProbeRegisterDvars();
    if (r_reflectionProbeGenerate->current.enabled)
        s_hunkTotal = 0x12C00000;
    s_hunkData = (unsigned __int8 *)Z_VirtualReserve(s_hunkTotal);
    if (!s_hunkData)
        Sys_OutOfMemErrorInternal("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 596);
    s_origHunkData = s_hunkData;
    track_set_hunk_size(s_hunkTotal);
    track_physical_alloc(s_hunkTotal, "hunk", 1, 0);
    Hunk_Clear();
    Cmd_AddCommandInternal("meminfo", Com_AllMemInfo_f, &Com_AllMemInfo_f_VAR);
    Cmd_AddCommandInternal("tempmeminfo", Com_TempMeminfo_f, &Com_TempMeminfo_f_VAR);
}

void __cdecl Com_AllMemInfo_f()
{
    track_PrintAllInfo();
}

char Hunk_CheckTempMemoryClear()
{
    char result; // al

    if ( !Sys_IsMainThread()
        && !Sys_IsRenderThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    797,
                    0,
                    "%s",
                    "Sys_IsMainThread() || Sys_IsRenderThread()") )
    {
        __debugbreak();
    }
    if ( !s_hunkData
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 801, 0, "%s", "s_hunkData") )
    {
        __debugbreak();
    }
    result = hunk_low.temp;
    if ( hunk_low.temp != hunk_low.permanent )
    {
        result = Assert_MyHandler(
                             "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                             802,
                             0,
                             "%s",
                             "hunk_low.temp == hunk_low.permanent");
        if ( !result )
            __debugbreak();
    }
    return result;
}

char Hunk_CheckTempMemoryHighClear()
{
    char result; // al

    if ( !Sys_IsMainThread()
        && !Sys_IsRenderThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    807,
                    0,
                    "%s",
                    "Sys_IsMainThread() || Sys_IsRenderThread()") )
    {
        __debugbreak();
    }
    if ( !s_hunkData
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 811, 0, "%s", "s_hunkData") )
    {
        __debugbreak();
    }
    result = hunk_high.temp;
    if ( hunk_high.temp != hunk_high.permanent )
    {
        result = Assert_MyHandler(
                             "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                             812,
                             0,
                             "%s",
                             "hunk_high.temp == hunk_high.permanent");
        if ( !result )
            __debugbreak();
    }
    return result;
}

void *__cdecl Hunk_FindDataForFile(int type, const char *name)
{
    int hash; // [esp+0h] [ebp-4h]

    hash = FS_HashFileName(name, 1024);
    return Hunk_FindDataForFileInternal(type, name, hash);
}

void *__cdecl Hunk_FindDataForFileInternal(int type, const char *name, int hash)
{
    fileData_s *searchFileData; // [esp+0h] [ebp-4h]

    for ( searchFileData = com_fileDataHashTable[hash]; searchFileData; searchFileData = searchFileData->next )
    {
        if ( searchFileData->type == type && !I_stricmp(searchFileData->name, name) )
            return searchFileData->data;
    }
    return 0;
}

bool __cdecl Hunk_DataOnHunk(unsigned __int8 *data)
{
    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    841,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    if ( !s_hunkData
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 842, 0, "%s", "s_hunkData") )
    {
        __debugbreak();
    }
    return data >= s_hunkData && data < &s_hunkData[s_hunkTotal];
}

char *__cdecl Hunk_SetDataForFile(int type, const char *name, void *data, void *(__cdecl *alloc)(int))
{
    char v5; // [esp+3h] [ebp-25h]
    char *v6; // [esp+8h] [ebp-20h]
    const char *v7; // [esp+Ch] [ebp-1Ch]
    int hash; // [esp+20h] [ebp-8h]
    fileData_s *fileData; // [esp+24h] [ebp-4h]

    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    856,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    hash = FS_HashFileName(name, 1024);
    if ( Hunk_FindDataForFileInternal(type, name, hash)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    859,
                    0,
                    "%s",
                    "!Hunk_FindDataForFileInternal( type, name, hash )") )
    {
        __debugbreak();
    }
    constexpr size_t nameOverhead = offsetof(fileData_s, name) + 1;
    const size_t nameLength = strlen(name);
    if (nameLength > INT_MAX - nameOverhead)
    {
        Com_Error(ERR_DROP, "Hunk_SetDataForFile: name exceeds the allocation limit");
        return nullptr;
    }
    fileData = static_cast<fileData_s *>(alloc(static_cast<int>(nameLength + nameOverhead)));
    if ( !fileData )
        return nullptr;
    if ( !Hunk_DataOnHunk((unsigned __int8 *)fileData)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    864,
                    0,
                    "%s",
                    "Hunk_DataOnHunk( fileData )") )
    {
        __debugbreak();
    }
    fileData->data = data;
    fileData->type = type;
    if ( type != fileData->type
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    869,
                    0,
                    "%s",
                    "type == fileData->type") )
    {
        __debugbreak();
    }
    v7 = name;
    v6 = fileData->name;
    do
    {
        v5 = *v7;
        *v6++ = *v7++;
    }
    while ( v5 );
    fileData->next = com_fileDataHashTable[hash];
    com_fileDataHashTable[hash] = fileData;
    return fileData->name;
}

void __cdecl Hunk_AddData(int type, void *data, void *(__cdecl *alloc)(int))
{
    fileData_s *fileData; // [esp+0h] [ebp-4h]

    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    880,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    fileData = (fileData_s *)alloc(offsetof(fileData_s, name)); // header only (9 bytes in the 32-bit build)
    if ( !Hunk_DataOnHunk((unsigned __int8 *)fileData)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    885,
                    0,
                    "%s",
                    "Hunk_DataOnHunk( fileData )") )
    {
        __debugbreak();
    }
    fileData->data = data;
    fileData->type = type;
    if ( type != fileData->type
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    890,
                    0,
                    "%s",
                    "type == fileData->type") )
    {
        __debugbreak();
    }
    fileData->next = com_hunkData;
    com_hunkData = fileData;
}

void __cdecl Hunk_OverrideDataForFile(int type, const char *name, void *data)
{
    fileData_s *searchFileData; // [esp+4h] [ebp-4h]

    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    969,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    for ( searchFileData = com_fileDataHashTable[FS_HashFileName(name, 1024)];
                searchFileData;
                searchFileData = searchFileData->next )
    {
        if ( searchFileData->type == type && !I_stricmp(searchFileData->name, name) )
        {
            searchFileData->data = data;
            return;
        }
    }
    if ( !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    984,
                    0,
                    "Hunk_OverrideDataForFile: could not find data") )
        __debugbreak();
}

int __cdecl DB_GetAllXAssetOfType(XAssetType type, XAssetHeader *assets, int maxCount)
{
    if ( useFastFile->current.enabled )
        return DB_GetAllXAssetOfType_FastFile(type, assets, maxCount);
    else
        return DB_GetAllXAssetOfType_LoadObj(type, assets, maxCount);
}

int __cdecl DB_GetAllXAssetOfType_LoadObj(XAssetType type, XAssetHeader *assets, int maxCount)
{
    AssetList assetList; // [esp+0h] [ebp-Ch] BYREF

    assetList.assets = assets;
    assetList.assetCount = 0;
    assetList.maxCount = maxCount;
    DB_EnumXAssets(type, Hunk_AddAsset, &assetList, 0);
    return assetList.assetCount;
}

void __cdecl Hunk_AddAsset(XAssetHeader header, void *data)
{
    auto *list = static_cast<AssetList *>(data);
    if ( !data && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 1071, 0, "%s", "data") )
        __debugbreak();
    if ( !list )
        return;
    if ( list->assetCount >= list->maxCount
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    1075,
                    0,
                    "%s",
                    "assetList->assetCount < assetList->maxCount") )
    {
        __debugbreak();
    }
    if (list->assetCount < list->maxCount)
        list->assets[list->assetCount++] = header;
}

void __cdecl DB_EnumXAssets(
                XAssetType type,
                void (__cdecl *func)(XAssetHeader, void *),
                void *inData,
                bool includeOverride)
{
    if ( useFastFile->current.enabled )
        DB_EnumXAssets_FastFile(type, func, inData, includeOverride);
    else
        ((void (__cdecl *)(XAssetType, void (__cdecl *)(XAssetHeader, void *), void *, bool))DB_EnumXAssets_LoadObj)(
            type,
            func,
            inData,
            includeOverride);
}

void __cdecl DB_EnumXAssets_LoadObj(XAssetType type, void (__cdecl *func)(void *, void *), void *inData)
{
    unsigned int hash; // [esp+4h] [ebp-Ch]

    switch ( type )
    {
        case ASSET_TYPE_XMODEL:
            for ( hash = 0; hash < 0x400; ++hash )
                DB_EnumXAssetsFor(com_fileDataHashTable[hash], 5, func, inData);
            break;
        case ASSET_TYPE_MATERIAL:
            R_EnumMaterials((void (__cdecl *)(Material *, void *))func, inData);
            break;
        case ASSET_TYPE_TECHNIQUE_SET:
            R_EnumTechniqueSets((void (__cdecl *)(MaterialTechniqueSet *, void *))func, inData);
            break;
        case ASSET_TYPE_IMAGE:
            R_EnumImages((void (__cdecl *)(GfxImage *, void *))func, inData);
            break;
        default:
            return;
    }
}

void __cdecl DB_EnumXAssetsFor(
                fileData_s *fileData,
                int fileDataType,
                void (__cdecl *func)(void *, void *),
                void *inData)
{
    while ( fileData )
    {
        if ( fileData->type == fileDataType && fileData->type == 5 )
            func(fileData->data, inData);
        fileData = fileData->next;
    }
}

int __cdecl Hunk_SetMark()
{
    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    1106,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    Hunk_CheckTempMemoryHighClear();
    return hunk_high.permanent;
}

namespace
{
constexpr int hunkPageSize = 4096;
constexpr int tempHunkAlignment = 16;
constexpr int tempHunkHeaderSize = 16;
static_assert(sizeof(hunkHeader_t) <= tempHunkHeaderSize);

uint64_t AlignHunkOffset(uint64_t offset, unsigned alignment)
{
    return (offset + alignment - 1) & ~(uint64_t{alignment} - 1);
}

bool CheckHunkAlignment(int alignment)
{
    if (alignment > 0 && alignment <= hunkPageSize && (alignment & (alignment - 1)) == 0)
        return true;
    Com_Error(ERR_DROP, "Invalid hunk allocation alignment: %i", alignment);
    return false;
}

bool CheckHunkAllocation(uint64_t end, int otherArena, uint64_t size, const char *operation)
{
    if (end + otherArena <= static_cast<uint64_t>(s_hunkTotal))
        return true;
    track_PrintAllInfo();
    Com_Error(ERR_DROP, "%s failed on %llu bytes (total %i MB, low %i MB, high %i MB)",
              operation, static_cast<unsigned long long>(size), s_hunkTotal / 0x100000,
              hunk_low.temp / 0x100000, hunk_high.temp / 0x100000);
    return false;
}

void CommitHunkPages(int begin, int end)
{
    if (begin < end)
        Z_VirtualCommit(reinterpret_cast<char *>(s_hunkData + begin), end - begin, 11);
}

int HunkLowPage(int offset)
{
    return static_cast<int>(AlignHunkOffset(offset, hunkPageSize));
}

int HunkHighPage(int offset)
{
    return (s_hunkTotal - offset) & ~(hunkPageSize - 1);
}

void DecommitHunkLowPages(int begin, int end)
{
    end = (std::min)(end, HunkHighPage(hunk_high.temp));
    if (begin < end)
        Z_VirtualDecommit(reinterpret_cast<char *>(s_hunkData + begin), end - begin, 11);
}

void DecommitHunkHighPages(int begin, int end)
{
    begin = (std::max)(begin, HunkLowPage(hunk_low.temp));
    if (begin < end)
        Z_VirtualDecommit(reinterpret_cast<char *>(s_hunkData + begin), end - begin, 11);
}
}

void __cdecl Hunk_ClearToMark(int mark)
{
    if (!Sys_IsMainThread() && !Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "Sys_IsMainThread()"))
        __debugbreak();
    Hunk_CheckTempMemoryHighClear();
    if (mark < 0 || mark > hunk_high.permanent)
    {
        Com_Error(ERR_DROP, "Hunk_ClearToMark: invalid mark %i", mark);
        return;
    }
    const int begin = HunkHighPage(hunk_high.permanent);
    const int end = HunkHighPage(mark);
    hunk_high.permanent = hunk_high.temp = mark;
    Hunk_ClearData();
    DecommitHunkHighPages(begin, end);
    track_hunk_ClearToMarkHigh(mark);
}

void Hunk_ClearData()
{
    unsigned __int8 *low; // [esp+0h] [ebp-10h]
    unsigned int hash; // [esp+4h] [ebp-Ch]
    unsigned __int8 *high; // [esp+Ch] [ebp-4h]

    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    941,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    low = &s_hunkData[hunk_low.permanent];
    high = &s_hunkData[s_hunkTotal - hunk_high.permanent];
    for ( hash = 0; hash < 0x400; ++hash )
        Hunk_ClearDataFor(&com_fileDataHashTable[hash], low, high);
    Hunk_ClearDataFor(&com_hunkData, low, high);
}

void __cdecl Hunk_ClearDataFor(fileData_s **pFileData, unsigned __int8 *low, unsigned __int8 *high)
{
    unsigned __int8 type; // [esp+0h] [ebp-Ch]
    XAnim_s *data; // [esp+4h] [ebp-8h]
    fileData_s *fileData; // [esp+8h] [ebp-4h]

    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    900,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    while ( *pFileData )
    {
        fileData = *pFileData;
        if ( *pFileData >= (fileData_s *)low && fileData < (fileData_s *)high )
        {
            *pFileData = fileData->next;
            data = (XAnim_s *)fileData->data;
            type = fileData->type;
            switch ( type )
            {
                case 2u:
                    XAnimFreeList(data);
                    break;
                case 4u:
                    XModelPartsFree((XModelPartsLoad *)data);
                    break;
                case 6u:
                    XAnimFree((XAnimParts *)data, SCRIPTINSTANCE_SERVER);
                    break;
            }
        }
        else
        {
            pFileData = &fileData->next;
        }
    }
}

void __cdecl Hunk_ClearToMarkLow(int mark)
{
    if (!Sys_IsMainThread() && !Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "Sys_IsMainThread()"))
        __debugbreak();
    Hunk_CheckTempMemoryClear();
    if (mark < 0 || mark > hunk_low.permanent)
    {
        Com_Error(ERR_DROP, "Hunk_ClearToMarkLow: invalid mark %i", mark);
        return;
    }
    const int end = HunkLowPage(hunk_low.permanent);
    const int begin = HunkLowPage(mark);
    hunk_low.permanent = hunk_low.temp = mark;
    Hunk_ClearData();
    DecommitHunkLowPages(begin, end);
    track_hunk_ClearToMarkLow(mark);
}

void Hunk_Clear()
{
    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    1188,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    hunk_low.permanent = 0;
    hunk_low.temp = 0;
    hunk_high.permanent = 0;
    hunk_high.temp = 0;
    Hunk_ClearData();
    Z_VirtualDecommit((char *)s_hunkData, s_hunkTotal, 11);
    track_hunk_ClearToMarkLow(0);
    track_hunk_ClearToMarkHigh(0);
    track_hunk_ClearToStart();
}

int __cdecl Hunk_Used()
{
    if ( !Sys_IsMainThread()
        && !Sys_IsRenderThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    1213,
                    0,
                    "%s",
                    "Sys_IsMainThread() || Sys_IsRenderThread()") )
    {
        __debugbreak();
    }
    return hunk_high.permanent + hunk_low.permanent;
}

unsigned __int8 *__cdecl Hunk_Alloc(unsigned int size, const char *name, int type)
{
    if ( !Sys_IsMainThread()
        && !Sys_IsRenderThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    1222,
                    0,
                    "%s",
                    "Sys_IsMainThread() || Sys_IsRenderThread()") )
    {
        __debugbreak();
    }
    return Hunk_AllocAlign(size, 32, name, type);
}

unsigned __int8 *__cdecl Hunk_AllocAlign(unsigned int size, int alignment, const char *name, int type)
{
    Hunk_CheckTempMemoryHighClear();
    if (!CheckHunkAlignment(alignment))
        return nullptr;
    const int old = hunk_high.permanent;
    const uint64_t end = AlignHunkOffset(uint64_t{size} + old, alignment);
    if (!CheckHunkAllocation(end, hunk_low.temp, size, "Hunk_AllocAlign"))
        return nullptr;
    const int next = static_cast<int>(end);
    CommitHunkPages(HunkHighPage(next), HunkHighPage(old));
    hunk_high.permanent = hunk_high.temp = next;
    auto *buf = s_hunkData + s_hunkTotal - next;
    track_hunk_alloc(next - old, next, name, type);
    memset(buf, 0, size);
    return buf;
}

void *__cdecl Hunk_AllocateTempMemoryHigh(int size, const char *name)
{
    if ((!Sys_IsMainThread() || !s_hunkData) &&
        !Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "Sys_IsMainThread() && s_hunkData"))
        __debugbreak();
    if (size < 0)
    {
        Com_Error(ERR_DROP, "Hunk_AllocateTempMemoryHigh: invalid size %i", size);
        return nullptr;
    }
    const int old = hunk_high.temp;
    const uint64_t end = AlignHunkOffset(static_cast<uint64_t>(old) + size, tempHunkAlignment);
    if (!CheckHunkAllocation(end, hunk_low.temp, size, "Hunk_AllocateTempMemoryHigh"))
        return nullptr;
    const int next = static_cast<int>(end);
    CommitHunkPages(HunkHighPage(next), HunkHighPage(old));
    hunk_high.temp = next;
    track_temp_high_alloc(size, next + hunk_low.temp, hunk_high.permanent, name);
    return s_hunkData + s_hunkTotal - next;
}

void Hunk_ClearTempMemoryHigh()
{
    if (!Sys_IsMainThread() && !Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "Sys_IsMainThread()"))
        __debugbreak();
    const int begin = HunkHighPage(hunk_high.temp);
    const int end = HunkHighPage(hunk_high.permanent);
    hunk_high.temp = hunk_high.permanent;
    DecommitHunkHighPages(begin, end);
    track_temp_high_clear(hunk_high.permanent);
}

unsigned __int8 *__cdecl Hunk_AllocLow(unsigned int size, const char *name, int type)
{
    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    1403,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    return Hunk_AllocLowAlign(size, 32, name, type);
}

unsigned __int8 *__cdecl Hunk_AllocLowAlign(unsigned int size, int alignment, const char *name, int type)
{
    if (!Sys_IsMainThread() && !Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "Sys_IsMainThread()"))
        __debugbreak();
    Hunk_CheckTempMemoryClear();
    if (!CheckHunkAlignment(alignment))
        return nullptr;
    const int old = hunk_low.permanent;
    const uint64_t start = AlignHunkOffset(old, alignment);
    const uint64_t end = start + size;
    if (!CheckHunkAllocation(end, hunk_high.temp, size, "Hunk_AllocLowAlign"))
        return nullptr;
    const int next = static_cast<int>(end);
    CommitHunkPages(HunkLowPage(old), HunkLowPage(next));
    hunk_low.permanent = hunk_low.temp = next;
    auto *buf = s_hunkData + start;
    track_hunk_allocLow(next - old, next, name, type);
    memset(buf, 0, size);
    return buf;
}

unsigned int *__cdecl Hunk_AllocateTempMemory(int size, const char *name)
{
    if (!Sys_IsMainThread() && !Sys_IsRenderThread() &&
        !Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "Sys_IsMainThread() || Sys_IsRenderThread()"))
        __debugbreak();
    if (size < 0)
    {
        Com_Error(ERR_DROP, "Hunk_AllocateTempMemory: invalid size %i", size);
        return nullptr;
    }
    if (!s_hunkData)
        return Z_Malloc(size, name, 11);

    const int old = hunk_low.temp;
    const uint64_t start = AlignHunkOffset(old, tempHunkAlignment);
    const uint64_t end = start + tempHunkHeaderSize + size;
    if (!CheckHunkAllocation(end, hunk_high.temp, size, "Hunk_AllocateTempMemory"))
        return nullptr;
    const int next = static_cast<int>(end);
    CommitHunkPages(HunkLowPage(old), HunkLowPage(next));
    hunk_low.temp = next;
    auto *hdr = new (s_hunkData + start) hunkHeader_t{0x89537892, next - old, name};
    track_temp_alloc(hdr->size, hunk_high.temp + next, hunk_low.permanent, name);
    return reinterpret_cast<unsigned int *>(s_hunkData + start + tempHunkHeaderSize);
}

void __cdecl Hunk_FreeTempMemory(char *buf)
{
    if (!Sys_IsMainThread() && !Sys_IsRenderThread() &&
        !Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "Sys_IsMainThread() || Sys_IsRenderThread()"))
        __debugbreak();
    if (!s_hunkData)
    {
        Z_Free(buf, 11);
        return;
    }

    const uintptr_t offset = reinterpret_cast<uintptr_t>(buf) - reinterpret_cast<uintptr_t>(s_hunkData);
    if (offset < tempHunkHeaderSize || offset > static_cast<uintptr_t>(hunk_low.temp) ||
        (offset & (tempHunkAlignment - 1)) != 0)
    {
        Com_Error(ERR_FATAL, "Hunk_FreeTempMemory: invalid block");
        return;
    }
    auto *hdr = reinterpret_cast<hunkHeader_t *>(buf - tempHunkHeaderSize);
    if (hdr->magic != 0x89537892)
    {
        Com_Error(ERR_FATAL, "Hunk_FreeTempMemory: bad magic");
        return;
    }
    if (hdr->size < tempHunkHeaderSize || hdr->size > hunk_low.temp - hunk_low.permanent ||
        offset - tempHunkHeaderSize != AlignHunkOffset(hunk_low.temp - hdr->size, tempHunkAlignment))
    {
        Com_Error(ERR_FATAL, "Hunk_FreeTempMemory: block is not the most recent allocation");
        return;
    }
    hdr->magic = 0x89537893;
    const int end = HunkLowPage(hunk_low.temp);
    hunk_low.temp -= hdr->size;
    track_temp_free(hdr->size, hunk_low.permanent, hdr->name);
    const int begin = HunkLowPage(hunk_low.temp);
    DecommitHunkLowPages(begin, end);
}

void Hunk_ClearTempMemory()
{
    if ((!Sys_IsMainThread() || !s_hunkData) &&
        !Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "Sys_IsMainThread() && s_hunkData"))
        __debugbreak();
    const int end = HunkLowPage(hunk_low.temp);
    const int begin = HunkLowPage(hunk_low.permanent);
    hunk_low.temp = hunk_low.permanent;
    DecommitHunkLowPages(begin, end);
    track_temp_clear(hunk_low.permanent);
}

void __cdecl Com_TempMeminfo_f()
{
    if ( !Sys_IsMainThread()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp",
                    1714,
                    0,
                    "%s",
                    "Sys_IsMainThread()") )
    {
        __debugbreak();
    }
    //BLOPS_NULLSUB();
    Com_Printf(0, "Related commands: meminfo, imagelist, gfx_world, gfx_model, cg_drawfps, com_statmon, tempmeminfo\n");
}

char *__cdecl Z_TryVirtualAlloc(int size, const char *name, int type)
{
    constexpr int pageMask = 4095;
    if ( size <= 0 || size > INT_MAX - pageMask )
        return nullptr;

    char *buf; // [esp+0h] [ebp-4h]

    buf = (char *)Z_TryVirtualAllocInternal(size);
    if ( buf )
        track_z_commit((size + pageMask) & ~pageMask, type);
    return buf;
}

char *__cdecl Z_VirtualAlloc(int size, const char *name, int type)
{
    char *buf; // [esp+0h] [ebp-4h]

    buf = Z_TryVirtualAlloc(size, name, type);
    if ( !buf )
        Sys_OutOfMemErrorInternal("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 1745);
    return buf;
}

namespace
{
// VirtualQuery reports regions with a shared state. Count their intersection
// with the requested page range and stop at the reservation boundary.
size_t CountVirtualPages(const void *ptr, size_t length, DWORD state, bool entireReservation = false)
{
    constexpr uintptr_t pageMask = hunkPageSize - 1;
    const auto address = reinterpret_cast<uintptr_t>(ptr);
    uintptr_t cursor = address & ~pageMask;
    if (!entireReservation)
        length = (length + (address & pageMask) + pageMask) & ~pageMask;

    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<void *>(cursor), &info, sizeof(info)) || !info.AllocationBase ||
        (entireReservation && info.AllocationBase != ptr))
        return 0;
    const void *allocation = info.AllocationBase;
    size_t bytes = 0;
    do
    {
        const auto regionBase = reinterpret_cast<uintptr_t>(info.BaseAddress);
        const size_t offset = cursor - regionBase;
        if (regionBase > cursor || offset >= info.RegionSize)
            break;
        size_t span = info.RegionSize - offset;
        if (!entireReservation)
        {
            span = (std::min)(span, length);
            length -= span;
        }
        if (info.State == state)
            bytes += span;
        cursor += span;
    }
    while ((entireReservation || length) && VirtualQuery(reinterpret_cast<void *>(cursor), &info, sizeof(info)) &&
           info.AllocationBase == allocation);
    return bytes;
}

void TrackVirtualPages(size_t bytes, int type, void (*track)(int, int))
{
    constexpr int maxTracked = INT_MAX & ~(hunkPageSize - 1);
    while (bytes)
    {
        const int count = static_cast<int>((std::min)(bytes, static_cast<size_t>(maxTracked)));
        track(count, type);
        bytes -= count;
    }
}
}

void __cdecl Z_VirtualCommit(char *ptr, int size, int type)
{
    if (!ptr || size <= 0)
    {
        if (!Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "ptr && size > 0"))
            __debugbreak();
        return;
    }
    const size_t bytes = CountVirtualPages(ptr, size, MEM_RESERVE);
    if (!Z_TryVirtualCommitInternal(ptr, size))
    {
        Sys_OutOfMemErrorInternal(__FILE__, __LINE__);
        return;
    }
    TrackVirtualPages(bytes, type, track_z_commit);
}

void __cdecl Z_VirtualFree(void *ptr, int type)
{
    if (!ptr)
        return;
    const size_t bytes = CountVirtualPages(ptr, 0, MEM_COMMIT, true);
    if (VirtualFree(ptr, 0, MEM_RELEASE))
        TrackVirtualPages(bytes, type, track_z_decommit);
}

void __cdecl Z_VirtualDecommit(char *ptr, int size, int type)
{
    if (!ptr || size <= 0)
    {
        if (!Assert_MyHandler(__FILE__, __LINE__, 0, "%s", "ptr && size > 0"))
            __debugbreak();
        return;
    }
    const size_t bytes = CountVirtualPages(ptr, size, MEM_COMMIT);
    if (VirtualFree(ptr, size, MEM_DECOMMIT))
        TrackVirtualPages(bytes, type, track_z_decommit);
}

// The bytes in front of every Z_Malloc block. The exe used 164; that left each block 4-byte aligned, below what
// pointers (8) and SIMD members (16) need in a 64-bit build. A multiple of 16 keeps malloc's own alignment.
static constexpr int Z_MALLOC_HEADER = 176;
static_assert(Z_MALLOC_HEADER % alignof(std::max_align_t) == 0);

void __cdecl Z_Free(char *ptr, int type)
{
    if ( ptr )
    {
        track_z_free(type, ptr, Z_MALLOC_HEADER);
        free(ptr - Z_MALLOC_HEADER);
    }
}

unsigned int *__cdecl Z_TryMalloc(int size, const char *name, int type)
{
    unsigned int *buf; // [esp+0h] [ebp-4h]

    buf = (unsigned int *)Z_TryMallocGarbage(size, name, type);
    if ( buf )
        Com_Memset(buf, 0, size);
    return buf;
}

char *__cdecl Z_TryMallocGarbage(int size, const char *name, int type)
{
    char *buf; // [esp+0h] [ebp-4h]

    if (size < 0 || size > INT_MAX - Z_MALLOC_HEADER)
        return nullptr;
    buf = static_cast<char *>(malloc(static_cast<size_t>(size) + Z_MALLOC_HEADER));
    if ( buf )
    {
        buf += Z_MALLOC_HEADER;
        track_z_alloc(size + 72, name, type, buf, 0, Z_MALLOC_HEADER);
    }
    return buf;
}

unsigned int *__cdecl Z_Malloc(int size, const char *name, int type)
{
    unsigned int *buf; // [esp+0h] [ebp-4h]

    buf = Z_TryMalloc(size, name, type);
    if ( !buf )
        Z_MallocFailed(size > INT_MAX - Z_MALLOC_HEADER ? INT_MAX : size + Z_MALLOC_HEADER);
    return buf;
}

void __cdecl    Z_MallocFailed(int size)
{
    Com_PrintError(16, "Failed to Z_Malloc %i bytes\n", size);
    Sys_OutOfMemErrorInternal("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 436);
}

char *__cdecl Z_MallocGarbage(int size, const char *name, int type)
{
    char *buf; // [esp+0h] [ebp-4h]

    buf = Z_TryMallocGarbage(size, name, type);
    if ( !buf )
        Z_MallocFailed(size > INT_MAX - Z_MALLOC_HEADER ? INT_MAX : size + Z_MALLOC_HEADER);
    return buf;
}

char *__cdecl CopyString(char *in, const char *name, int type, scriptInstance_t inst)
{
    unsigned int out; // [esp+0h] [ebp-4h]

    if ( !in && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 2100, 0, "%s", "in") )
        __debugbreak();
    if ( !in )
        in = const_cast<char *>("");
    out = SL_GetString_(inst, in, 0, 22);
    return SL_ConvertToString(out, inst);
}

void __cdecl ReplaceString(const char **str, char *in, const char *name, int type, scriptInstance_t inst)
{
    char *newStr; // [esp+0h] [ebp-4h]

    if ( !str && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 2109, 0, "%s", "str") )
        __debugbreak();
    if ( !in && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 2110, 0, "%s", "in") )
        __debugbreak();
    if ( !str )
        return;
    newStr = CopyString(in, name, type, inst);
    if ( *str )
        FreeString(*str, type, inst);
    *str = newStr;
}

void __cdecl FreeString(const char *str, int type, scriptInstance_t inst)
{
    unsigned int out; // [esp+0h] [ebp-4h]

    if ( !str && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 2121, 0, "%s", "str") )
        __debugbreak();
    if ( !str )
        return;
    out = SL_FindString(str, inst);
    if ( !out && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_memory.cpp", 2123, 0, "%s", "out") )
        __debugbreak();
    if ( !out )
        return;
    SL_RemoveRefToString(inst, out);
}

