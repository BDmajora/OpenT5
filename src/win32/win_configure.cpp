#include "win_configure.h"

#include <Windows.h>
#include "win_localize.h"
#include "win_main.h"
#include <gfx_d3d/r_device.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(_M_X64) && defined(_MSC_VER)
#include <intrin.h>
#elif defined(__x86_64__)
#include <cpuid.h>
#endif

int __cdecl Sys_SystemMemoryMB()
{
    HWND ActiveWindow; // eax
    HWND v2; // eax
    char *v3; // [esp-Ch] [ebp-C8h]
    char *v4; // [esp-Ch] [ebp-C8h]
    char *v5; // [esp-8h] [ebp-C4h]
    char *v6; // [esp-8h] [ebp-C4h]
    float v7; // [esp+30h] [ebp-8Ch]
    float v8; // [esp+40h] [ebp-7Ch]
    int sysMB; // [esp+50h] [ebp-6Ch]
    int sysMBa; // [esp+50h] [ebp-6Ch]
    HINSTANCE__ *hm; // [esp+54h] [ebp-68h]
    _MEMORYSTATUS status; // [esp+58h] [ebp-64h] BYREF
    int (__stdcall *MemStatEx)(_MEMORYSTATUSEX *); // [esp+78h] [ebp-44h]
    _MEMORYSTATUSEX statusEx; // [esp+7Ch] [ebp-40h] BYREF

    hm = GetModuleHandleA("kernel32.dll");
    if ( hm && (MemStatEx = (int (__stdcall *)(_MEMORYSTATUSEX *))GetProcAddress(hm, "GlobalMemoryStatusEx")) != 0 )
    {
        statusEx.dwLength = 64;
        MemStatEx(&statusEx);
        if (statusEx.ullAvailVirtual < 0x8000000 && !Sys_IsHeadless()) // zombies: headless never prompts
        {
            v5 = Win_LocalizeRef("WIN_LOW_MEMORY_TITLE");
            v3 = Win_LocalizeRef("WIN_LOW_MEMORY_BODY");
            ActiveWindow = GetActiveWindow();
            if ( MessageBoxA(ActiveWindow, v3, v5, 0x34u) != 6 )
            {
                Sys_NormalExit();
                exit(0);
            }
        }
        v8 = (double)statusEx.ullTotalPhys * 0.00000095367432;
        sysMB = (int)(v8 + 0.4999999990686774);
        if ( (double)statusEx.ullTotalPhys > (double)sysMB * 1048576.0 || sysMB > 1024 )
            return 1024;
        return sysMB;
    }
    else
    {
        status.dwLength = 32;
        GlobalMemoryStatus(&status);
        if (status.dwAvailVirtual < 0x8000000 && !Sys_IsHeadless()) // zombies: headless never prompts
        {
            v6 = Win_LocalizeRef("WIN_LOW_MEMORY_TITLE");
            v4 = Win_LocalizeRef("WIN_LOW_MEMORY_BODY");
            v2 = GetActiveWindow();
            if ( MessageBoxA(v2, v4, v6, 0x34u) != 6 )
            {
                Sys_NormalExit();
                exit(0);
            }
        }
        v7 = (double)status.dwTotalPhys * 0.00000095367432;
        sysMBa = (int)(v7 + 0.4999999990686774);
        if ( (double)status.dwTotalPhys > (double)sysMBa * 1048576.0 || sysMBa > 1024 )
            return 1024;
        return sysMBa;
    }
}

// The graphics adapter's name; unknown before the renderer has created its device.
void __cdecl Sys_DetectVideoCard(int descLimit, char *description)
{
    iassert(descLimit > 0);
    const char *name = Gfx_HasDevice() ? Gfx_Caps().adapterName : "";
    I_strncpyz(description, *name ? name : "Unknown video card", descLimit);
}

namespace
{

bool ReadCpuId(uint32_t leaf, uint32_t (&registers)[4])
{
#if defined(_M_X64) && defined(_MSC_VER)
    int values[4];
    __cpuidex(values, static_cast<int>(leaf & 0x80000000u), 0);
    if ( static_cast<uint32_t>(values[0]) < leaf )
        return false;
    __cpuidex(values, static_cast<int>(leaf), 0);
    for ( int i = 0; i < 4; ++i )
        registers[i] = static_cast<uint32_t>(values[i]);
    return true;
#elif defined(__x86_64__)
    return __get_cpuid_count(leaf, 0, &registers[0], &registers[1], &registers[2], &registers[3]) != 0;
#else
    return false;
#endif
}

} // namespace

void __cdecl Sys_DetectCpuVendorAndName(char *vendor, char *name)
{
    uint32_t registers[4];
    if ( !ReadCpuId(0, registers) )
    {
#if defined(__aarch64__) || defined(_M_ARM64)
        std::strcpy(vendor, "ARM");
        std::strcpy(name, "ARM64 CPU");
#else
        std::strcpy(vendor, "Unknown");
        std::strcpy(name, "Unknown CPU");
#endif
        return;
    }
    const uint32_t vendorWords[] = {registers[1], registers[3], registers[2]};
    Sys_CopyCpuidString(vendor, reinterpret_cast<const char *>(vendorWords), sizeof(vendorWords));

    uint32_t brandWords[12];
    for ( uint32_t i = 0; i < 3; ++i )
    {
        if ( !ReadCpuId(0x80000002u + i, registers) )
        {
            std::strcpy(name, vendor);
            return;
        }
        std::memcpy(brandWords + 4 * i, registers, sizeof(registers));
    }
    Sys_CopyCpuidString(name, reinterpret_cast<const char *>(brandWords), sizeof(brandWords));
}

void __cdecl Sys_CopyCpuidString(char *dest, const char *source, unsigned int maxLen)
{
    unsigned int from; // [esp+0h] [ebp-8h]
    unsigned int to; // [esp+4h] [ebp-4h]

    for ( from = 0; from < maxLen && source[from] == 32; ++from )
        ;
    to = 0;
    while ( from < maxLen && source[from] )
        dest[to++] = source[from++];
    dest[to] = 0;
}

bool __cdecl Sys_SupportsSSE()
{
    uint32_t registers[4];
    return ReadCpuId(1, registers) && (registers[3] & (1u << 25)) != 0;
}

void __cdecl Sys_SetAutoConfigureGHz(SysInfo *sysInfo)
{
    double multiCpuFactor; // [esp+8h] [ebp-8h]

    Sys_GetPhysicalCpuCount(sysInfo);
    if ( sysInfo->physicalCpuCount < 1
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\win32\\win_configure.cpp",
                    493,
                    0,
                    "sysInfo->physicalCpuCount >= 1\n\t%i, %i",
                    sysInfo->physicalCpuCount,
                    1) )
    {
        __debugbreak();
    }
    if ( sysInfo->physicalCpuCount == 1 )
    {
        multiCpuFactor = 1.0;
    }
    else if ( sysInfo->physicalCpuCount == 2 )
    {
        multiCpuFactor = 1.75;
    }
    else
    {
        multiCpuFactor = 2.0;
    }
    sysInfo->configureGHz = Sys_BenchmarkGHz() * multiCpuFactor;
}

void __cdecl Sys_GetPhysicalCpuCount(SysInfo *sysInfo)
{
    const int logical = (std::max)(1, sysInfo->logicalCpuCount);
    sysInfo->physicalCpuCount = logical;
#if defined(_WIN32)
    DWORD size = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &size);
    if ( !size )
        return;
    std::vector<unsigned char> topology(size);
    auto *records = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(topology.data());
    if ( !GetLogicalProcessorInformationEx(RelationProcessorCore, records, &size) )
        return;

    int cores = 0;
    for ( DWORD offset = 0; offset < size; )
    {
        const auto *record = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *>(topology.data() + offset);
        if ( !record->Size || record->Size > size - offset )
            return;
        if ( record->Relationship == RelationProcessorCore )
            ++cores;
        offset += record->Size;
    }
    sysInfo->physicalCpuCount = (std::clamp)(cores, 1, logical);
#endif
}

long double __cdecl Sys_BenchmarkGHz()
{
    return 2.4L;
}

