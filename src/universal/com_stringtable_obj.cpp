#include "com_stringtable_obj.h"
#include <server_mp/sv_bot_mp.h>
#include "com_stringtable.h"
#include "com_loadutils.h"
#include <qcommon/common.h>
#include <string.h>
#include "q_parse.h"
#include <ui/ui_utils.h>
#include <stringed/stringed_ingame.h>
#include <cstdlib>
#include "com_memory.h"

StringTable *s_sortTable;

int __cdecl StringTable_HashString(const char *string)
{
    return Com_HashString(string, 0);
}

void __cdecl StringTable_ParseFileIntoTable(const char *filename, StringTable *table)
{
    const char *v2; // eax
    int v3; // eax
    const char *v4; // eax
    int v5; // eax
    char *v6; // eax
    int columns; // [esp+10h] [ebp-28h]
    char *buffer; // [esp+14h] [ebp-24h]
    int rowCount; // [esp+18h] [ebp-20h]
    const char *parse; // [esp+1Ch] [ebp-1Ch] BYREF
    int idx; // [esp+20h] [ebp-18h]
    const char *stringRef; // [esp+24h] [ebp-14h]
    int filenameLen; // [esp+28h] [ebp-10h]
    int valueCount; // [esp+2Ch] [ebp-Ch]
    const char *token; // [esp+30h] [ebp-8h]
    int nextValue; // [esp+34h] [ebp-4h]

    if ( *filename )
    {
        table->columnCount = 0;
        table->rowCount = 0;
        buffer = Com_LoadRawTextFile(filename);
        if ( !buffer )
            Com_PrintWarning(16, "missing stringTable %s\n", filename);
        nextValue = 0;
        filenameLen = strlen(filename) + 1;
        table->name = (const char *)StringTable_Alloc(filenameLen);
        I_strncpyz((char *)table->name, filename, filenameLen);
        parse = buffer;
        Com_BeginParseSession(filename);
        Com_SetCSV(1);
        rowCount = 0;
        while ( 1 )
        {
            token = (const char *)Com_Parse(&parse);
            if ( !parse )
                break;
            if ( *token )
            {
                if ( *token != 35 )
                {
                    columns = Com_GetArgCountOnLine(&parse) + 1;
                    if ( columns > table->columnCount )
                        table->columnCount = columns;
                    ++rowCount;
                }
                Com_SkipRestOfLine(&parse);
            }
        }
        valueCount = table->columnCount * rowCount;
        if ( valueCount > 0x10000 )
        {
            Com_PrintWarning(10, "CSV file %s has too many elements: %i (max is %i)\n", filename, valueCount, 0x10000);
            rowCount = 0x10000 / table->columnCount;
            valueCount = table->columnCount * rowCount;
        }
        if ( !valueCount )
            valueCount = 1;
        Com_EndParseSession();
        if ( table->values
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_stringtable_obj.cpp",
                        117,
                        0,
                        "%s",
                        "!table->values") )
        {
            __debugbreak();
        }
        table->values = (StringTableCell *)StringTable_Alloc(sizeof(StringTableCell) * valueCount);
        table->cellIndex = (__int16 *)StringTable_Alloc(2 * valueCount);
        for ( idx = 0; idx < valueCount; ++idx )
            table->cellIndex[idx] = idx;
        parse = buffer;
        Com_BeginParseSession(filename);
        Com_SetCSV(1);
        while ( 1 )
        {
            token = (const char *)Com_Parse(&parse);
            if ( !parse )
                break;
            if ( *token )
            {
                if ( *token != 35 )
                {
                    if ( table->rowCount >= rowCount )
                        break;
                    v2 = String_Alloc(token);
                    table->values[nextValue].string = v2;
                    v3 = StringTable_HashString(token);
                    table->values[nextValue++].hash = v3;
                    while ( nextValue % table->columnCount )
                    {
                        token = (const char *)Com_ParseOnLine(&parse);
                        if ( *token == 92 )
                            ++token;
                        else if ( *token == 64 )
                        {
                            stringRef = token + 1;
                            token = (const char *)SE_GetString_LoadObj(token + 1);
                            if ( !token )
                            {
                                Com_Error(ERR_DROP, "Couldn't find localization entry for '%s' in file %s\n", stringRef, filename);
                                token = stringRef - 1;
                            }
                        }
                        v4 = String_Alloc(token);
                        table->values[nextValue].string = v4;
                        v5 = StringTable_HashString(token);
                        table->values[nextValue++].hash = v5;
                    }
                    ++table->rowCount;
                }
                Com_SkipRestOfLine(&parse);
            }
        }
        if ( table->rowCount * table->columnCount > 0x4000 )
        {
            v6 = va(
                         "CSV file %s has too many elements: %i (max is %i)",
                         filename,
                         table->rowCount * table->columnCount,
                         0x4000);
            Com_PrintWarning(10, v6);
        }
        if ( s_sortTable
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_stringtable_obj.cpp",
                        175,
                        0,
                        "%s",
                        "s_sortTable == NULL") )
        {
            __debugbreak();
        }
        s_sortTable = table;
        qsort(table->cellIndex, valueCount, sizeof(*(table->cellIndex)), (int (__cdecl *)(const void *, const void *))CellCompare);
        s_sortTable = 0;
        Com_EndParseSession();
        if ( buffer )
            Com_UnloadRawTextFile(buffer);
    }
}

unsigned __int8 *__cdecl StringTable_Alloc(unsigned int size)
{
    return Hunk_Alloc(size, "StringTable", 11);
}

int __cdecl CellCompare(__int16 *a, __int16 *b)
{
    int cellIndexB; // [esp+8h] [ebp-10h]
    int cellIndexA; // [esp+Ch] [ebp-Ch]

    cellIndexA = *reinterpret_cast<const unsigned __int16 *>(a);
    cellIndexB = *reinterpret_cast<const unsigned __int16 *>(b);
    if ( !s_sortTable
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_stringtable_obj.cpp",
                    43,
                    0,
                    "%s",
                    "s_sortTable != NULL") )
    {
        __debugbreak();
    }
    if ( !s_sortTable )
        return 0;
    if ( cellIndexA >= s_sortTable->columnCount * s_sortTable->rowCount
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_stringtable_obj.cpp",
                    44,
                    0,
                    "%s",
                    "cellIndexA < ( s_sortTable->rowCount * s_sortTable->columnCount )") )
    {
        __debugbreak();
    }
    if ( cellIndexB >= s_sortTable->columnCount * s_sortTable->rowCount
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\universal\\com_stringtable_obj.cpp",
                    45,
                    0,
                    "%s",
                    "cellIndexB < ( s_sortTable->rowCount * s_sortTable->columnCount )") )
    {
        __debugbreak();
    }
    const int hashA = s_sortTable->values[cellIndexA].hash;
    const int hashB = s_sortTable->values[cellIndexB].hash;
    if ( hashA == hashB )
        return cellIndexA % s_sortTable->columnCount - cellIndexB % s_sortTable->columnCount;
    return hashA < hashB ? -1 : 1;
}

void __cdecl StringTable_GetAsset_LoadObj(const char *filename, StringTable **tablePtr)
{
    StringTable *table; // [esp+0h] [ebp-4h]

    table = (StringTable *)Hunk_FindDataForFile(12, filename);
    if ( !table )
    {
        table = (StringTable *)StringTable_Alloc(sizeof(StringTable));
        table->name = 0;
        table->columnCount = 0;
        table->rowCount = 0;
        table->values = 0;
        table->cellIndex = 0;
        StringTable_ParseFileIntoTable(filename, table);
        Hunk_SetDataForFile(12, filename, table, (void *(__cdecl *)(int))StringTable_Alloc);
    }
    *tablePtr = table;
}

