#include "com_shared.h"
#include <string.h>
#include "q_shared.h"
#include <ctype.h>
#include <ctime>
#include <limits>

char __cdecl Com_Filter(const char *filter, char *name, int casesensitive)
{
    int v5; // esi
    int v6; // esi
    int v7; // esi
    int v8; // esi
    char buf[1024]; // [esp+24h] [ebp-410h] BYREF
    const char *ptr; // [esp+428h] [ebp-Ch]
    int i; // [esp+42Ch] [ebp-8h]
    int found; // [esp+430h] [ebp-4h]
    const char *filtera; // [esp+43Ch] [ebp+8h]

    while ( *filter )
    {
        if ( *filter == 42 )
        {
            ++filter;
            i = 0;
            while ( *filter && *filter != 42 && *filter != 63 )
            {
                if ( i == sizeof(buf) - 1 )
                    return 0;
                buf[i++] = *filter++;
            }
            buf[i] = 0;
            if ( i )
            {
                ptr = casesensitive ? strstr(name, buf) : I_stristr(name, buf);
                if ( !ptr )
                    return 0;
                name = (char *)&ptr[strlen(buf)];
            }
        }
        else if ( *filter == 63 )
        {
            if ( !*name )
                return 0;
            ++filter;
            ++name;
        }
        else if ( *filter == 91 && filter[1] == 91 )
        {
            if ( *name != 91 )
                return 0;
            filter += 2;
            ++name;
        }
        else if ( *filter == 91 )
        {
            if ( !*name )
                return 0;
            filtera = filter + 1;
            found = 0;
            while ( *filtera && !found && (*filtera != 93 || filtera[1] == 93) )
            {
                if ( filtera[1] == 45 && filtera[2] && (filtera[2] != 93 || filtera[3] == 93) )
                {
                    if ( casesensitive )
                    {
                        if ( *name >= *filtera && *name <= filtera[2] )
                            found = 1;
                    }
                    else
                    {
                        v5 = toupper(static_cast<unsigned char>(*name));
                        if ( v5 >= toupper(static_cast<unsigned char>(*filtera)) )
                        {
                            v6 = toupper(static_cast<unsigned char>(*name));
                            if ( v6 <= toupper(static_cast<unsigned char>(filtera[2])) )
                                found = 1;
                        }
                    }
                    filtera += filtera[2] == 93 ? 4 : 3;
                }
                else
                {
                    if ( casesensitive )
                    {
                        if ( *filtera == *name )
                            found = 1;
                    }
                    else
                    {
                        v7 = toupper(static_cast<unsigned char>(*filtera));
                        if ( v7 == toupper(static_cast<unsigned char>(*name)) )
                            found = 1;
                    }
                    ++filtera;
                }
            }
            if ( !found )
                return 0;
            while ( *filtera && (*filtera != 93 || filtera[1] == 93) )
                ++filtera;
            if ( !*filtera )
                return 0;
            filter = filtera + 1;
            ++name;
        }
        else
        {
            if ( casesensitive )
            {
                if ( *filter != *name )
                    return 0;
            }
            else
            {
                v8 = toupper(static_cast<unsigned char>(*filter));
                if ( v8 != toupper(static_cast<unsigned char>(*name)) )
                    return 0;
            }
            ++filter;
            ++name;
        }
    }
    return 1;
}

char __cdecl Com_FilterPath(const char *filter, const char *name, int casesensitive)
{
    char new_filter[256];
    char new_name[256];
    int i; // [esp+84h] [ebp-4h]

    if ( strlen(filter) >= sizeof(new_filter) || strlen(name) >= sizeof(new_name) )
        return 0;
    for ( i = 0; filter[i]; ++i )
    {
        if ( filter[i] == 92 || filter[i] == 58 )
            new_filter[i] = 47;
        else
            new_filter[i] = filter[i];
    }
    new_filter[i] = 0;
    for ( i = 0; name[i]; ++i )
    {
        if ( name[i] == 92 || name[i] == 58 )
            new_name[i] = 47;
        else
            new_name[i] = name[i];
    }
    new_name[i] = 0;
    return Com_Filter(new_filter, new_name, casesensitive);
}

int __cdecl Com_HashKey(const char *string, int maxlen)
{
    int hash; // [esp+0h] [ebp-8h]
    int i; // [esp+4h] [ebp-4h]

    hash = 0;
    if ( !string )
        return 0;
    for ( i = 0; i < maxlen && string[i]; ++i )
        hash += (i + 119) * string[i];
    return (hash >> 20) ^ hash ^ (hash >> 10);
}

void __cdecl Com_GetQTime(int64_t time, qtime_s *qtime, bool useLocalTime)
{
    if (!qtime)
        return;

    const __time64_t timestamp = time;
    const tm *calendar = useLocalTime ? _localtime64(&timestamp) : _gmtime64(&timestamp);
    if (!calendar)
        return;

    qtime->tm_sec = calendar->tm_sec;
    qtime->tm_min = calendar->tm_min;
    qtime->tm_hour = calendar->tm_hour;
    qtime->tm_mday = calendar->tm_mday;
    qtime->tm_mon = calendar->tm_mon;
    qtime->tm_year = calendar->tm_year;
    qtime->tm_wday = calendar->tm_wday;
    qtime->tm_yday = calendar->tm_yday;
    qtime->tm_isdst = calendar->tm_isdst;
}

int __cdecl Com_RealTime(qtime_s *qtime, bool useLocalTime)
{
    const int64_t t = _time64(nullptr);
    if (qtime)
        Com_GetQTime(t, qtime, useLocalTime);
    // Some callers serialize the return value in a signed 32-bit timestamp.
    return t >= 0 && t <= (std::numeric_limits<int>::max)() ? static_cast<int>(t) : -1;
}

void __cdecl Com_Memcpy(void *dest_p, const void *src_p, const size_t count)
{
    char *dest = (char *)dest_p;
    const char *src = (const char *)src_p;

    iassert(src || !count);
    iassert(dest || !count);

#if 0

    int v3; // ecx
    char *v4; // edx
    const char *v5; // ebx
    signed int v6; // edi
    int v7; // esi
    int v8; // esi
    int v9; // esi
    int v10; // esi
    bool v11; // cc
    int v12; // eax

    Com_Prefetch(src, count);
    v3 = count;
    if (count)
    {
        v4 = dest;
        v5 = src;
        if (count < 32)
            goto padding_0;
        v6 = (count & 0xFFFFFFE0) - 32;
        do
        {
            v7 = *(unsigned int *)&src[v6 + 4];
            *(unsigned int *)&dest[v6] = *(unsigned int *)&src[v6];
            *(unsigned int *)&dest[v6 + 4] = v7;
            v8 = *(unsigned int *)&src[v6 + 12];
            *(unsigned int *)&dest[v6 + 8] = *(unsigned int *)&src[v6 + 8];
            *(unsigned int *)&dest[v6 + 12] = v8;
            v9 = *(unsigned int *)&src[v6 + 20];
            *(unsigned int *)&dest[v6 + 16] = *(unsigned int *)&src[v6 + 16];
            *(unsigned int *)&dest[v6 + 20] = v9;
            v10 = *(unsigned int *)&src[v6 + 28];
            *(unsigned int *)&dest[v6 + 24] = *(unsigned int *)&src[v6 + 24];
            *(unsigned int *)&dest[v6 + 28] = v10;
            v11 = v6 < 32;
            v6 -= 32;
        } while (!v11);
        v5 = &src[count & 0xFFFFFFE0];
        v4 = &dest[count & 0xFFFFFFE0];
        v3 = count & 0x1F;
        if ((count & 0x1F) != 0)
        {
        padding_0:
            if (v3 >= 16)
            {
                *(unsigned int *)v4 = *(unsigned int *)v5;
                *((unsigned int *)v4 + 1) = *((unsigned int *)v5 + 1);
                *((unsigned int *)v4 + 2) = *((unsigned int *)v5 + 2);
                *((unsigned int *)v4 + 3) = *((unsigned int *)v5 + 3);
                v3 -= 16;
                v5 += 16;
                v4 += 16;
            }
            if (v3 >= 8)
            {
                *(unsigned int *)v4 = *(unsigned int *)v5;
                v3 -= 8;
                *((unsigned int *)v4 + 1) = *((unsigned int *)v5 + 1);
                v5 += 8;
                v4 += 8;
            }
            if (v3 >= 4)
            {
                v12 = *(unsigned int *)v5;
                v5 += 4;
                v3 -= 4;
                *(unsigned int *)v4 = v12;
                v4 += 4;
            }
            if (v3 < 2)
            {
                if (v3 >= 1)
                    *v4 = *v5;
            }
            else
            {
                *(_WORD *)v4 = *(_WORD *)v5;
                if (v3 >= 3)
                    v4[2] = v5[2];
            }
        }
    }
#else
    if (count)
        memcpy(dest_p, src_p, count);
#endif
}


void __cdecl Com_Memset(void *dest, const int val, const size_t count)
{
    iassert(dest || !count);
    if (count)
        memset(dest, val, count);
}
