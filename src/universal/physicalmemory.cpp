#include <Windows.h>

#include "physicalmemory.h"
#include <memoryapi.h>
#include "assertive.h"
#include "q_shared.h"
#include <qcommon/common.h>
#include <qcommon/mem_track.h>
#include "../../tl/tl_system.h"
#include <win32/win_main.h>
#include <algorithm>
#include <bit>
#include <limits>

bool g_physicalMemoryInit;
PhysicalMemory g_mem;

thread_local int g_alloc_type;
static uint64_t s_totalFreedBytes;
int g_overAllocatedSize;

void __cdecl PMem_Init()
{
    unsigned __int8 *memory; // [esp+0h] [ebp-4h]

    if ( !g_physicalMemoryInit )
    {
        // mod: bo1_mod_zones on the command line adds 256 MB for the extra zones (a whole map zone such as
        // zombie_temple inflates to ~110 MB); without it the size is retail's. The first PMem alloc can come before
        // the dvars exist, so this reads the command line itself.
        // Three or four zones (mods/nightmare: temple + coast + moon is ~320 MB, L60 f1 ran out with 256) add 128 MB each.
        // 64-bit: retail's 328 MB plus 128 MB for the zones' native structs (DB_NativeBlockSize).
        uint64_t size = 0x14800000u + 0x8000000u;
        const char *modZones = I_stristr(GetCommandLineA(), "bo1_mod_zones");
        if ( modZones )
        {
            uint64_t zoneWords = 0;
            const char *p = modZones + strlen("bo1_mod_zones");
            for ( ;; )
            {
                while ( *p == ' ' || *p == '\t' || *p == '"' )
                    ++p;
                if ( !*p || *p == '+' || *p == '-' )
                    break;
                ++zoneWords;
                while ( *p && *p != ' ' && *p != '\t' && *p != '"' )
                    ++p;
            }
            size += zoneWords > 2 ? zoneWords * 0x8000000u : 0x10000000u;
        }
        if (size > (std::numeric_limits<unsigned int>::max)())
        {
            Sys_OutOfMemErrorInternal(__FILE__, __LINE__);
            return;
        }
        memory = static_cast<unsigned __int8 *>(VirtualAlloc(nullptr, static_cast<SIZE_T>(size), MEM_COMMIT, PAGE_READWRITE));
        if (!memory)
        {
            Sys_OutOfMemErrorInternal(__FILE__, __LINE__);
            return;
        }
        PMem_InitPhysicalMemory(&g_mem, "main", memory, static_cast<unsigned int>(size));
        g_physicalMemoryInit = true;
    }
}

void __cdecl PMem_InitPhysicalMemory(
                PhysicalMemory *pmem,
                const char *name,
                unsigned __int8 *memory,
                unsigned int memorySize)
{
    if ( !pmem
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\physicalmemory.cpp", 316, 0, "%s", "pmem") )
    {
        __debugbreak();
    }
    if ( !memory
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\physicalmemory.cpp", 317, 0, "%s", "memory") )
    {
        __debugbreak();
    }
    memset((unsigned __int8 *)pmem, 0, sizeof(PhysicalMemory));
    pmem->name = name;
    pmem->buf = memory;
    pmem->prim[1].pos = memorySize;
    pmem->size = memorySize;
}

void __cdecl PMem_BeginAlloc(const char *name, unsigned int allocType, EMemTrack memTrack)
{
    if (allocType >= 2)
    {
        Com_Error(ERR_FATAL, "Invalid physical allocation arena %u", allocType);
        return;
    }
    g_alloc_type = allocType;
    PMem_BeginAllocInPrim(&g_mem.prim[allocType], name, memTrack);
}

void __cdecl PMem_BeginAllocInPrim(PhysicalMemoryPrim *prim, const char *name, EMemTrack memTrack)
{
    if (prim->allocName)
    {
        Com_Error(ERR_FATAL, "Cannot begin allocation '%s' while allocating '%s'", name, prim->allocName);
        return;
    }
    if (prim->allocListCount >= ARRAY_COUNT(prim->allocList))
    {
        Com_Error(ERR_FATAL, "Physical allocation stack exhausted while beginning '%s'", name);
        return;
    }
    prim->allocName = name;
    prim->memTrack = memTrack;
    prim->allocList[prim->allocListCount++] = {name, prim->pos};
}

void __cdecl PMem_EndAlloc(const char *name, unsigned int allocType)
{
    if ( allocType >= 2
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\physicalmemory.cpp",
                    612,
                    0,
                    "allocType doesn't index PHYS_ALLOC_COUNT\n\t%i not in [0, %i)",
                    allocType,
                    2) )
    {
        __debugbreak();
    }
    PMem_EndAllocInPrim(&g_mem.prim[allocType], name);
}

void __cdecl PMem_EndAllocInPrim(PhysicalMemoryPrim *prim, const char *name)
{
    if ( I_stricmp(prim->allocName, name)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\physicalmemory.cpp",
                    601,
                    0,
                    "%s",
                    "I_stricmp( prim->allocName, name ) == 0") )
    {
        __debugbreak();
    }
    prim->allocName = 0;
}

void __cdecl PMem_Free(const char *name)
{
    int i; // [esp+4h] [ebp-4h]

    for ( i = 0; i < 2; ++i )
    {
        if ( i )
            Com_Printf(16, "PMem_Free( %s, %s )\n", name, "High");
        else
            Com_Printf(16, "PMem_Free( %s, %s )\n", name, "Low");
        PMem_FreeInPrim(&g_mem.prim[i], name, 0);
    }
}

void __cdecl PMem_FreeInPrim(PhysicalMemoryPrim *prim, const char *name, int location)
{
    unsigned int allocIndex; // [esp+0h] [ebp-8h]

    for ( allocIndex = 0; allocIndex < prim->allocListCount; ++allocIndex )
    {
        if ( prim->allocList[allocIndex].name == name )
        {
            PMem_FreeIndex(prim, allocIndex, location);
            return;
        }
    }
}

void __cdecl PMem_FreeIndex(PhysicalMemoryPrim *prim, unsigned int allocIndex, int location)
{
    PhysicalMemoryAllocation *allocEntry; // [esp+8h] [ebp-8h]
    const char *name; // [esp+Ch] [ebp-4h]

    if ( prim->allocName
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\physicalmemory.cpp",
                    636,
                    0,
                    "%s",
                    "!prim->allocName") )
    {
        __debugbreak();
    }
    if (allocIndex >= prim->allocListCount)
    {
        Com_Error(ERR_FATAL, "Invalid physical allocation index %u", allocIndex);
        return;
    }
    allocEntry = &prim->allocList[allocIndex];
    name = allocEntry->name;
    if ( !allocEntry->name
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\universal\\physicalmemory.cpp", 642, 0, "%s", "name") )
    {
        __debugbreak();
    }
    allocEntry->name = 0;
    track_flush_physical_alloc(name, prim->memTrack);
    if ( allocIndex == prim->allocListCount - 1 )
    {
        const unsigned int freed = prim->pos > allocEntry->pos ? prim->pos - allocEntry->pos : allocEntry->pos - prim->pos;
        const auto tracked = (std::min)(freed, static_cast<unsigned int>((std::numeric_limits<int>::max)()));
        track_physical_alloc(-static_cast<int>(tracked), name, prim->memTrack, location);
        s_totalFreedBytes += freed;
        tlPrintf("freed %.2f\n", static_cast<double>(s_totalFreedBytes) / 1048576.0);
        do
        {
            prim->pos = allocEntry->pos;
            if ( !prim->allocListCount
                && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\universal\\physicalmemory.cpp",
                            672,
                            0,
                            "%s",
                            "prim->allocListCount") )
            {
                __debugbreak();
            }
            if ( !--prim->allocListCount )
                break;
            allocEntry = &prim->allocList[prim->allocListCount - 1];
        }
        while ( !allocEntry->name );
    }
    else
    {
        track_PrintInfo();
        Com_Error(ERR_FATAL, "free does not match allocation");
    }
}

int __cdecl PMem_GetOverAllocatedSize()
{
    return g_overAllocatedSize;
}

unsigned __int8 *__cdecl _PMem_AllocNamed(
                unsigned int size,
                unsigned int alignment,
                signed int type,
                unsigned int allocType,
                const char *name,
                EMemTrack memTrack)
{
    PMem_Init();
    if (!g_physicalMemoryInit)
        return nullptr;
    if (!size || !std::has_single_bit(alignment) || allocType >= 2)
    {
        Com_Error(ERR_FATAL, "Invalid physical allocation: size %u, alignment %u, arena %u", size, alignment, allocType);
        return nullptr;
    }

    // Work relative to the arena using signed 64-bit offsets so an exhausted
    // high arena can produce a negative start without wrapping.
    const int64_t low = g_mem.prim[0].pos;
    const int64_t high = g_mem.prim[1].pos;
    const int64_t mask = alignment - 1;
    const int64_t baseOffset = static_cast<int64_t>(reinterpret_cast<uintptr_t>(g_mem.buf) & static_cast<uintptr_t>(mask));
    const bool fromHigh = allocType == 1;
    const int64_t unaligned = fromHigh ? high - size : low + mask;
    const int64_t start = ((unaligned + baseOffset) & ~mask) - baseOffset;
    const int64_t end = start + size;
    const int64_t shortage = fromHigh ? low - start : end - high;
    constexpr int infoLimit = (std::numeric_limits<int>::max)();
    if (shortage > 0)
    {
        g_overAllocatedSize = static_cast<int>((std::min)(shortage, int64_t{infoLimit}));
        Com_PrintError(16, "Need %lld more bytes of '%s' physical ram for alloc to succeed\n",
                       static_cast<long long>(shortage), g_mem.name);
        Sys_OutOfMemErrorInternal(__FILE__, __LINE__);
        return nullptr;
    }

    const int64_t used = fromHigh ? high - start : end - low;
    g_overAllocatedSize = 0;
    g_mem.prim[allocType].pos = static_cast<unsigned int>(fromHigh ? start : end);
    track_physical_alloc(static_cast<int>((std::min)(used, int64_t{infoLimit})), name, memTrack, type < 0);
    return g_mem.buf + start;
}

unsigned __int8 *__cdecl _PMem_Alloc(
                unsigned int size,
                unsigned int alignment,
                unsigned int type,
                unsigned int allocType,
                EMemTrack memTrack,
                const char *file,
                int lineNum)
{
    char allocIdBuf[260]; // [esp+0h] [ebp-108h] BYREF

    const char *group = allocType < 2 ? g_mem.prim[allocType].allocName : nullptr;
    snprintf(allocIdBuf, sizeof(allocIdBuf), "%s::%s %d", group ? group : "", file, lineNum);
    return _PMem_AllocNamed(size, alignment, type, allocType, allocIdBuf, memTrack);
}

