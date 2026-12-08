#include "win_shared.h"

#include <Windows.h>
#include <qcommon/common.h>
#include <universal/com_memory.h>
#include <cstring>

unsigned int __cdecl Sys_Milliseconds()
{
    static const unsigned int timeBase = timeGetTime();
    return timeGetTime() - timeBase;
}

unsigned int __cdecl Sys_MillisecondsRaw()
{
    return timeGetTime();
}

//void __cdecl Sys_SnapVector(float *v)
//{
//    float *va; // [esp+10h] [ebp+8h]
//
//    *v = (float)(int)*v;
//    va = v + 1;
//    *va = (float)(int)*va;
//    va[1] = (float)(int)va[1];
//}

// https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_shared.c
void Sys_SnapVector(float *v)
{
    int i;
    float f;

    // fld / fistp: round to nearest (even) in the FPU's default mode, like nearbyintf
    for ( int k = 0; k < 3; ++k )
    {
        f = v[k];
        i = (int)nearbyintf(f);
        v[k] = (float)i;
    }
}

char *__cdecl Sys_GetClipboardData()
{
    if (!OpenClipboard(nullptr))
        return nullptr;
    char *data = nullptr;
    if (HANDLE clipboard = GetClipboardData(CF_TEXT))
    {
        if (auto *text = static_cast<const char *>(GlobalLock(clipboard)))
        {
            const size_t bytes = GlobalSize(clipboard);
            constexpr int capacity = sizeof(field_t::buffer);
            char firstLine[capacity];
            int length = 0;
            for (size_t i = 0; i < capacity - 1 && i < bytes; ++i)
            {
                const unsigned char c = text[i];
                if (!c || c == '\n' || c == '\r' || c == '\b')
                    break;
                if (c >= ' ' && c != 127)
                    firstLine[length++] = text[i];
            }
            data = Z_TryMallocGarbage(length + 1, "Sys_GetClipboardData", 11);
            if (data)
            {
                memcpy(data, firstLine, length);
                data[length] = '\0';
            }
            GlobalUnlock(clipboard);
        }
    }
    CloseClipboard();
    return data;
}
