#include "cscr_parser.h"
#include "cscr_compression.h"
#include "cscr_variable.h"
#include <universal/assertive.h>
#include <algorithm>
#include <cstring>
#include "cscr_compiler.h"
#include <win32/win_net.h>
#include <universal/com_memory.h>
#include <universal/com_shared.h>
#include <universal/com_files.h>
#include <universal/q_shared.h>
#include <qcommon/common.h>
#include <database/t4/t4_convert.h>
#include <monkey/monkey.h>
#include "cscr_parsetree.h"
#include "cscr_stringlist.h"
#include "cscr_instance.h"
#include "cscr_vm.h"

scrParserPub_t gScrParserPub[2];
scrParserGlob_t gScrParserGlob[2];

char g_EndPos;

thread_local bool g_loadedImpureScript = false;

void __cdecl Scr_InitOpcodeLookup(scriptInstance_t inst)
{
    if (gScrParserGlob[inst].opcodeLookup
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            94,
            0,
            "%s",
            "!gScrParserGlob[inst].opcodeLookup"))
    {
        __debugbreak();
    }
    if (gScrParserGlob[inst].sourcePosLookup
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            95,
            0,
            "%s",
            "!gScrParserGlob[inst].sourcePosLookup"))
    {
        __debugbreak();
    }
    if (gScrParserPub[inst].sourceBufferLookup
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            96,
            0,
            "%s",
            "!gScrParserPub[inst].sourceBufferLookup"))
    {
        __debugbreak();
    }
    if (gScrVarPub[inst].developer)
    {
        gScrParserGlob[inst].delayedSourceIndex = -1;
        gScrParserGlob[inst].opcodeLookupMaxLen = inst != SCRIPTINSTANCE_CLIENT ? 0x40000 : 0x4000;
        gScrParserGlob[inst].opcodeLookupLen = 0;
        gScrParserGlob[inst].opcodeLookup = (OpcodeLookup *)Hunk_UserAlloc(
            g_DebugHunkUser,
            sizeof(OpcodeLookup) * gScrParserGlob[inst].opcodeLookupMaxLen,
            alignof(OpcodeLookup),
            "Scr_InitOpcodeLookup");
        memset((unsigned __int8 *)gScrParserGlob[inst].opcodeLookup, 0, sizeof(OpcodeLookup) * gScrParserGlob[inst].opcodeLookupMaxLen);
        gScrParserGlob[inst].sourcePosLookupMaxLen = inst != SCRIPTINSTANCE_CLIENT ? 393216 : 16;
        gScrParserGlob[inst].sourcePosLookupLen = 0;
        gScrParserGlob[inst].sourcePosLookup = (SourceLookup *)Hunk_UserAlloc(
            g_DebugHunkUser,
            sizeof(SourceLookup) * gScrParserGlob[inst].sourcePosLookupMaxLen,
            4,
            "Scr_InitOpcodeLookup");
        memset((unsigned __int8 *)gScrParserGlob[inst].sourcePosLookup, 0, sizeof(SourceLookup) * gScrParserGlob[inst].sourcePosLookupMaxLen);
        gScrParserGlob[inst].currentCodePos = 0;
        gScrParserGlob[inst].currentSourcePosCount = 0;
        gScrParserGlob[inst].sourceBufferLookupMaxLen = inst != SCRIPTINSTANCE_CLIENT ? 256 : 16;
        gScrParserPub[inst].sourceBufferLookupLen = 0;
        gScrParserPub[inst].sourceBufferLookup = (SourceBufferInfo *)Hunk_UserAlloc(
            g_DebugHunkUser,
            sizeof(SourceBufferInfo) * gScrParserGlob[inst].sourceBufferLookupMaxLen,
            alignof(SourceBufferInfo),
            "Scr_InitOpcodeLookup");
        memset(
            (unsigned __int8 *)gScrParserPub[inst].sourceBufferLookup,
            0,
            sizeof(SourceBufferInfo) * gScrParserGlob[inst].sourceBufferLookupMaxLen);
    }
}

void __cdecl Scr_ShutdownOpcodeLookup(scriptInstance_t inst)
{
    unsigned int i; // [esp+0h] [ebp-4h]
    unsigned int ia; // [esp+0h] [ebp-4h]

    if (gScrParserGlob[inst].opcodeLookup)
    {
        Hunk_UserFree(g_DebugHunkUser, gScrParserGlob[inst].opcodeLookup);
        gScrParserGlob[inst].opcodeLookup = 0;
    }
    if (gScrParserGlob[inst].sourcePosLookup)
    {
        Hunk_UserFree(g_DebugHunkUser, gScrParserGlob[inst].sourcePosLookup);
        gScrParserGlob[inst].sourcePosLookup = 0;
    }
    if (gScrParserPub[inst].sourceBufferLookup)
    {
        for (i = 0; i < gScrParserPub[inst].sourceBufferLookupLen; ++i)
            Hunk_UserFree(g_DebugHunkUser, gScrParserPub[inst].sourceBufferLookup[i].buf);
        Hunk_UserFree(g_DebugHunkUser, gScrParserPub[inst].sourceBufferLookup);
        gScrParserPub[inst].sourceBufferLookup = 0;
    }
    if (gScrParserGlob[inst].saveSourceBufferLookup)
    {
        for (ia = 0; ia < gScrParserGlob[inst].saveSourceBufferLookupLen; ++ia)
        {
            if (gScrParserGlob[inst].saveSourceBufferLookup[ia].sourceBuf)
                Hunk_UserFree(g_DebugHunkUser, gScrParserGlob[inst].saveSourceBufferLookup[ia].sourceBuf);
        }
        Hunk_UserFree(g_DebugHunkUser, gScrParserGlob[inst].saveSourceBufferLookup);
        gScrParserGlob[inst].saveSourceBufferLookup = 0;
    }
}

void __cdecl AddOpcodePos(scriptInstance_t inst, unsigned int sourcePos, int type)
{
    unsigned int sourcePosLookupIndex; // [esp+0h] [ebp-14h]
    OpcodeLookup *opcodeLookup; // [esp+4h] [ebp-10h]
    SourceLookup *sourcePosLookup; // [esp+8h] [ebp-Ch]
    unsigned __int8 *newSourcePosLookup; // [esp+Ch] [ebp-8h]
    unsigned __int8 *newOpcodeLookup; // [esp+10h] [ebp-4h]

    if (gScrVarPub[inst].developer)
    {
        if (gScrCompilePub[inst].developer_statement == 2)
        {
            if (gScrVarPub[inst].developer_script
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    177,
                    0,
                    "%s",
                    "!gScrVarPub[inst].developer_script"))
            {
                __debugbreak();
            }
        }
        else if (gScrCompilePub[inst].developer_statement != 3)
        {
            if (!gScrCompilePub[inst].allowedBreakpoint)
                type &= ~1u;
            if (!gScrParserGlob[inst].opcodeLookup
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    189,
                    0,
                    "%s",
                    "gScrParserGlob[inst].opcodeLookup"))
            {
                __debugbreak();
            }
            if (!gScrParserGlob[inst].opcodeLookupMaxLen
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    190,
                    0,
                    "%s",
                    "gScrParserGlob[inst].opcodeLookupMaxLen"))
            {
                __debugbreak();
            }
            if (!gScrParserGlob[inst].sourcePosLookup
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    191,
                    0,
                    "%s",
                    "gScrParserGlob[inst].sourcePosLookup"))
            {
                __debugbreak();
            }
            if (!gScrCompilePub[inst].opcodePos
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    192,
                    0,
                    "%s",
                    "gScrCompilePub[inst].opcodePos"))
            {
                __debugbreak();
            }
            if (gScrParserGlob[inst].opcodeLookupLen >= gScrParserGlob[inst].opcodeLookupMaxLen)
            {
                gScrParserGlob[inst].opcodeLookupMaxLen += 0x10000;
                if (gScrParserGlob[inst].opcodeLookupLen >= gScrParserGlob[inst].opcodeLookupMaxLen
                    && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                        197,
                        0,
                        "%s",
                        "gScrParserGlob[inst].opcodeLookupLen < gScrParserGlob[inst].opcodeLookupMaxLen"))
                {
                    __debugbreak();
                }
                newOpcodeLookup = (unsigned __int8 *)Hunk_UserAlloc(
                    g_DebugHunkUser,
                    sizeof(OpcodeLookup) * gScrParserGlob[inst].opcodeLookupMaxLen,
                    4,
                    "AddOpcodePos");
                memset(newOpcodeLookup, 0, sizeof(OpcodeLookup) * gScrParserGlob[inst].opcodeLookupMaxLen);
                memcpy(
                    newOpcodeLookup,
                    (unsigned __int8 *)gScrParserGlob[inst].opcodeLookup,
                    sizeof(OpcodeLookup) * gScrParserGlob[inst].opcodeLookupLen);
                Hunk_UserFree(g_DebugHunkUser, gScrParserGlob[inst].opcodeLookup);
                gScrParserGlob[inst].opcodeLookup = (OpcodeLookup *)newOpcodeLookup;
            }
            if (gScrParserGlob[inst].sourcePosLookupLen >= gScrParserGlob[inst].sourcePosLookupMaxLen)
            {
                gScrParserGlob[inst].sourcePosLookupMaxLen += 0x10000;
                if (gScrParserGlob[inst].sourcePosLookupLen >= gScrParserGlob[inst].sourcePosLookupMaxLen
                    && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                        208,
                        0,
                        "%s",
                        "gScrParserGlob[inst].sourcePosLookupLen < gScrParserGlob[inst].sourcePosLookupMaxLen"))
                {
                    __debugbreak();
                }
                newSourcePosLookup = (unsigned __int8 *)Hunk_UserAlloc(
                    g_DebugHunkUser,
                    sizeof(SourceLookup) * gScrParserGlob[inst].sourcePosLookupMaxLen,
                    4,
                    "AddOpcodePos");
                memset(newSourcePosLookup, 0, sizeof(SourceLookup) * gScrParserGlob[inst].sourcePosLookupMaxLen);
                memcpy(
                    newSourcePosLookup,
                    (unsigned __int8 *)gScrParserGlob[inst].sourcePosLookup,
                    sizeof(SourceLookup) * gScrParserGlob[inst].sourcePosLookupLen);
                Hunk_UserFree(g_DebugHunkUser, gScrParserGlob[inst].sourcePosLookup);
                gScrParserGlob[inst].sourcePosLookup = (SourceLookup *)newSourcePosLookup;
            }
            if (gScrParserGlob[inst].currentCodePos == gScrCompilePub[inst].opcodePos)
            {
                if (!gScrParserGlob[inst].currentSourcePosCount
                    && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                        218,
                        0,
                        "%s",
                        "gScrParserGlob[inst].currentSourcePosCount"))
                {
                    __debugbreak();
                }
                opcodeLookup = &gScrParserGlob[inst].opcodeLookup[--gScrParserGlob[inst].opcodeLookupLen];
                if (gScrParserGlob[inst].currentSourcePosCount + opcodeLookup->sourcePosIndex != gScrParserGlob[inst].sourcePosLookupLen
                    && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                        224,
                        0,
                        "%s",
                        "opcodeLookup->sourcePosIndex + gScrParserGlob[inst].currentSourcePosCount == gScrParserGlob[inst].sourcePosLookupLen"))
                {
                    __debugbreak();
                }
                if (opcodeLookup->codePos != (const char *)gScrParserGlob[inst].currentCodePos
                    && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                        225,
                        0,
                        "%s",
                        "opcodeLookup->codePos == (char *)gScrParserGlob[inst].currentCodePos"))
                {
                    __debugbreak();
                }
            }
            else
            {
                gScrParserGlob[inst].currentSourcePosCount = 0;
                gScrParserGlob[inst].currentCodePos = gScrCompilePub[inst].opcodePos;
                opcodeLookup = &gScrParserGlob[inst].opcodeLookup[gScrParserGlob[inst].opcodeLookupLen];
                opcodeLookup->sourcePosIndex = gScrParserGlob[inst].sourcePosLookupLen;
                opcodeLookup->codePos = (const char *)gScrParserGlob[inst].currentCodePos;
            }
            sourcePosLookupIndex = gScrParserGlob[inst].currentSourcePosCount + opcodeLookup->sourcePosIndex;
            sourcePosLookup = &gScrParserGlob[inst].sourcePosLookup[sourcePosLookupIndex];
            sourcePosLookup->sourcePos = sourcePos;
            if (sourcePos == -1)
            {
                if (gScrParserGlob[inst].delayedSourceIndex != -1
                    && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                        244,
                        0,
                        "%s",
                        "gScrParserGlob[inst].delayedSourceIndex == -1"))
                {
                    __debugbreak();
                }
                if ((type & 1) == 0
                    && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                        245,
                        0,
                        "%s",
                        "type & SOURCE_TYPE_BREAKPOINT"))
                {
                    __debugbreak();
                }
                gScrParserGlob[inst].delayedSourceIndex = sourcePosLookupIndex;
            }
            else if (sourcePos == -2)
            {
                gScrParserGlob[inst].threadStartSourceIndex = sourcePosLookupIndex;
            }
            else if (gScrParserGlob[inst].delayedSourceIndex >= 0 && (type & 1) != 0)
            {
                gScrParserGlob[inst].sourcePosLookup[gScrParserGlob[inst].delayedSourceIndex].sourcePos = sourcePos;
                gScrParserGlob[inst].delayedSourceIndex = -1;
            }
            sourcePosLookup->type |= type;
            opcodeLookup->sourcePosCount = ++gScrParserGlob[inst].currentSourcePosCount;
            ++gScrParserGlob[inst].opcodeLookupLen;
            ++gScrParserGlob[inst].sourcePosLookupLen;
        }
    }
}

void __cdecl RemoveOpcodePos(scriptInstance_t inst)
{
    OpcodeLookup *opcodeLookup; // [esp+0h] [ebp-4h]

    if (gScrVarPub[inst].developer)
    {
        if (gScrCompilePub[inst].developer_statement == 2)
        {
            if (gScrVarPub[inst].developer_script
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    281,
                    0,
                    "%s",
                    "!gScrVarPub[inst].developer_script"))
            {
                __debugbreak();
            }
        }
        else
        {
            if (!gScrParserGlob[inst].opcodeLookup
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    285,
                    0,
                    "%s",
                    "gScrParserGlob[inst].opcodeLookup"))
            {
                __debugbreak();
            }
            if (!gScrParserGlob[inst].opcodeLookupMaxLen
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    286,
                    0,
                    "%s",
                    "gScrParserGlob[inst].opcodeLookupMaxLen"))
            {
                __debugbreak();
            }
            if (!gScrParserGlob[inst].sourcePosLookup
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    287,
                    0,
                    "%s",
                    "gScrParserGlob[inst].sourcePosLookup"))
            {
                __debugbreak();
            }
            if (!gScrCompilePub[inst].opcodePos
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    288,
                    0,
                    "%s",
                    "gScrCompilePub[inst].opcodePos"))
            {
                __debugbreak();
            }
            if (!gScrParserGlob[inst].sourcePosLookupLen
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    290,
                    0,
                    "%s",
                    "gScrParserGlob[inst].sourcePosLookupLen"))
            {
                __debugbreak();
            }
            --gScrParserGlob[inst].sourcePosLookupLen;
            if (!gScrParserGlob[inst].opcodeLookupLen
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    293,
                    0,
                    "%s",
                    "gScrParserGlob[inst].opcodeLookupLen"))
            {
                __debugbreak();
            }
            --gScrParserGlob[inst].opcodeLookupLen;
            if (!gScrParserGlob[inst].currentSourcePosCount
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    296,
                    0,
                    "%s",
                    "gScrParserGlob[inst].currentSourcePosCount"))
            {
                __debugbreak();
            }
            --gScrParserGlob[inst].currentSourcePosCount;
            opcodeLookup = &gScrParserGlob[inst].opcodeLookup[gScrParserGlob[inst].opcodeLookupLen];
            if (gScrParserGlob[inst].currentCodePos != gScrCompilePub[inst].opcodePos
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    301,
                    0,
                    "%s",
                    "gScrParserGlob[inst].currentCodePos == gScrCompilePub[inst].opcodePos"))
            {
                __debugbreak();
            }
            if (gScrParserGlob[inst].currentSourcePosCount + opcodeLookup->sourcePosIndex != gScrParserGlob[inst].sourcePosLookupLen
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    302,
                    0,
                    "%s",
                    "opcodeLookup->sourcePosIndex + gScrParserGlob[inst].currentSourcePosCount == gScrParserGlob[inst].sourcePosLookupLen"))
            {
                __debugbreak();
            }
            if (opcodeLookup->codePos != (const char *)gScrParserGlob[inst].currentCodePos
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    303,
                    0,
                    "%s",
                    "opcodeLookup->codePos == (char *)gScrParserGlob[inst].currentCodePos"))
            {
                __debugbreak();
            }
            if (!gScrParserGlob[inst].currentSourcePosCount)
                gScrParserGlob[inst].currentCodePos = 0;
            opcodeLookup->sourcePosCount = gScrParserGlob[inst].currentSourcePosCount;
        }
    }
}

void __cdecl AddThreadStartOpcodePos(scriptInstance_t inst, unsigned int sourcePos)
{
    SourceLookup *sourcePosLookup; // [esp+0h] [ebp-4h]

    if (gScrVarPub[inst].developer)
    {
        if (gScrCompilePub[inst].developer_statement == 2)
        {
            if (gScrVarPub[inst].developer_script
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    323,
                    0,
                    "%s",
                    "!gScrVarPub[inst].developer_script"))
            {
                __debugbreak();
            }
        }
        else
        {
            if (gScrParserGlob[inst].threadStartSourceIndex < 0
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    327,
                    0,
                    "%s",
                    "gScrParserGlob[inst].threadStartSourceIndex >= 0"))
            {
                __debugbreak();
            }
            sourcePosLookup = &gScrParserGlob[inst].sourcePosLookup[gScrParserGlob[inst].threadStartSourceIndex];
            sourcePosLookup->sourcePos = sourcePos;
            if (sourcePosLookup->type
                && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    330,
                    0,
                    "%s",
                    "!sourcePosLookup->type"))
            {
                __debugbreak();
            }
            sourcePosLookup->type = 4;
            gScrParserGlob[inst].threadStartSourceIndex = -1;
        }
    }
}


const char *__cdecl Scr_GetOpcodePosOfType(
    scriptInstance_t inst,
    unsigned int bufferIndex,
    unsigned int startSourcePos,
    unsigned int endSourcePos,
    int type,
    unsigned int *sourcePos)
{
    const char *codePos; // [esp+0h] [ebp-34h]
    SourceBufferInfo *v8; // [esp+4h] [ebp-30h]
    unsigned int j; // [esp+8h] [ebp-2Ch]
    signed int sourcePosCount; // [esp+10h] [ebp-24h]
    unsigned int firstSourcePos; // [esp+14h] [ebp-20h]
    int k; // [esp+18h] [ebp-1Ch]
    SourceLookup *sourcePosLookup; // [esp+1Ch] [ebp-18h]
    SourceBufferInfo *sourceBufData; // [esp+20h] [ebp-14h]
    const char *startBufferCodePos; // [esp+24h] [ebp-10h]
    const char *firstOpcodePos; // [esp+28h] [ebp-Ch]
    const char *opcodePos; // [esp+2Ch] [ebp-8h]

    sourceBufData = &gScrParserPub[inst].sourceBufferLookup[bufferIndex];
    if (bufferIndex + 1 >= gScrParserPub[inst].sourceBufferLookupLen)
        v8 = 0;
    else
        v8 = &gScrParserPub[inst].sourceBufferLookup[bufferIndex + 1];
    startBufferCodePos = sourceBufData->codePos;
    if (sourceBufData->codePos)
    {
        firstOpcodePos = 0;
        firstSourcePos = 0;
        if (v8)
            codePos = v8->codePos;
        else
            codePos = 0;
        for (j = 0; j < gScrParserGlob[inst].opcodeLookupLen; ++j)
        {
            sourcePosCount = gScrParserGlob[inst].opcodeLookup[j].sourcePosCount;
            for (k = 0; k < sourcePosCount; ++k)
            {
                opcodePos = gScrParserGlob[inst].opcodeLookup[j].codePos;
                if (opcodePos >= startBufferCodePos)
                {
                    if (opcodePos <= codePos - 1)
                    {
                        sourcePosLookup = &gScrParserGlob[inst].sourcePosLookup[k
                            + gScrParserGlob[inst].opcodeLookup[j].sourcePosIndex];
                        if ((type & sourcePosLookup->type) == type
                            && sourcePosLookup->sourcePos >= startSourcePos
                            && sourcePosLookup->sourcePos < endSourcePos
                            && (!firstOpcodePos || gScrParserGlob[inst].opcodeLookup[j].codePos < firstOpcodePos))
                        {
                            firstOpcodePos = gScrParserGlob[inst].opcodeLookup[j].codePos;
                            firstSourcePos = sourcePosLookup->sourcePos;
                        }
                    }
                    else if (!v8
                        && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                            379,
                            0,
                            "%s",
                            "nextSourceBufData"))
                    {
                        __debugbreak();
                    }
                }
            }
        }
        *sourcePos = firstSourcePos;
        return firstOpcodePos;
    }
    else
    {
        *sourcePos = 0;
        return 0;
    }
}

unsigned int __cdecl Scr_GetClosestSourcePosOfType(
    scriptInstance_t inst,
    unsigned int bufferIndex,
    unsigned int sourcePos,
    int type)
{
    const char *codePos; // [esp+0h] [ebp-30h]
    SourceBufferInfo *v6; // [esp+4h] [ebp-2Ch]
    unsigned int j; // [esp+8h] [ebp-28h]
    signed int sourcePosCount; // [esp+10h] [ebp-20h]
    int k; // [esp+14h] [ebp-1Ch]
    SourceLookup *sourcePosLookup; // [esp+18h] [ebp-18h]
    SourceBufferInfo *sourceBufData; // [esp+1Ch] [ebp-14h]
    const char *startBufferCodePos; // [esp+20h] [ebp-10h]
    unsigned int bestSourcePos; // [esp+24h] [ebp-Ch]
    const char *opcodePos; // [esp+28h] [ebp-8h]

    bestSourcePos = 0;
    sourceBufData = &gScrParserPub[inst].sourceBufferLookup[bufferIndex];
    if (bufferIndex + 1 >= gScrParserPub[inst].sourceBufferLookupLen)
        v6 = 0;
    else
        v6 = &gScrParserPub[inst].sourceBufferLookup[bufferIndex + 1];
    startBufferCodePos = sourceBufData->codePos;
    if (!sourceBufData->codePos)
        return 0;
    if (v6)
        codePos = v6->codePos;
    else
        codePos = 0;
    for (j = 0; j < gScrParserGlob[inst].opcodeLookupLen; ++j)
    {
        sourcePosCount = gScrParserGlob[inst].opcodeLookup[j].sourcePosCount;
        for (k = 0; k < sourcePosCount; ++k)
        {
            opcodePos = gScrParserGlob[inst].opcodeLookup[j].codePos;
            if (opcodePos >= startBufferCodePos)
            {
                if (opcodePos <= codePos - 1)
                {
                    sourcePosLookup = &gScrParserGlob[inst].sourcePosLookup[k
                        + gScrParserGlob[inst].opcodeLookup[j].sourcePosIndex];
                    if ((type & sourcePosLookup->type) == type
                        && sourcePosLookup->sourcePos >= bestSourcePos
                        && sourcePosLookup->sourcePos <= sourcePos)
                    {
                        bestSourcePos = sourcePosLookup->sourcePos;
                    }
                }
                else if (!v6
                    && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                        439,
                        0,
                        "%s",
                        "nextSourceBufData"))
                {
                    __debugbreak();
                }
            }
        }
    }
    return bestSourcePos;
}

unsigned int __cdecl Scr_GetPrevSourcePos(scriptInstance_t inst, const char *codePos, unsigned int index)
{
    return gScrParserGlob[inst].sourcePosLookup[index + Scr_GetPrevSourcePosOpcodeLookup(inst, codePos)->sourcePosIndex].sourcePos;
}

OpcodeLookup *__cdecl Scr_GetPrevSourcePosOpcodeLookup(scriptInstance_t inst, const char *codePos)
{
    unsigned int low; // [esp+0h] [ebp-Ch]
    unsigned int middle; // [esp+4h] [ebp-8h]
    unsigned int high; // [esp+8h] [ebp-4h]

    if (!Scr_IsInOpcodeMemory(inst, codePos)
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            462,
            0,
            "%s",
            "Scr_IsInOpcodeMemory( inst, codePos )"))
    {
        __debugbreak();
    }
    if (!gScrParserGlob[inst].opcodeLookup
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            463,
            0,
            "%s",
            "gScrParserGlob[inst].opcodeLookup"))
    {
        __debugbreak();
    }
    low = 0;
    high = gScrParserGlob[inst].opcodeLookupLen - 1;
    while (low <= high)
    {
        middle = (high + low) >> 1;
        if (codePos < gScrParserGlob[inst].opcodeLookup[middle].codePos)
        {
            high = middle - 1;
        }
        else
        {
            low = middle + 1;
            if (middle + 1 == gScrParserGlob[inst].opcodeLookupLen
                || codePos < gScrParserGlob[inst].opcodeLookup[low].codePos)
            {
                return &gScrParserGlob[inst].opcodeLookup[middle];
            }
        }
    }
    if (!Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp", 482, 0, "unreachable"))
        __debugbreak();
    return 0;
}

unsigned int __cdecl Scr_GetLineNum(scriptInstance_t inst, unsigned int bufferIndex, unsigned int sourcePos)
{
    const char *startLine; // [esp+0h] [ebp-8h] BYREF
    int col; // [esp+4h] [ebp-4h] BYREF

    if (!gScrVarPub[inst].developer
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            645,
            0,
            "%s",
            "gScrVarPub[inst].developer"))
    {
        __debugbreak();
    }
    return Scr_GetLineNumInternal(
        gScrParserPub[inst].sourceBufferLookup[bufferIndex].sourceBuf,
        sourcePos,
        &startLine,
        &col);
}

unsigned int __cdecl Scr_GetLineNumInternal(const char *buf, unsigned int sourcePos, const char **startLine, int *col)
{
    unsigned int lineNum; // [esp+0h] [ebp-4h]

    if ( !buf
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp", 618, 0, "%s", "buf") )
    {
        __debugbreak();
    }
    *startLine = buf;
    lineNum = 0;
    while ( sourcePos )
    {
        if ( !*buf )
        {
            *startLine = buf + 1;
            ++lineNum;
        }
        ++buf;
        --sourcePos;
    }
    *col = static_cast<int>((std::min)(buf - *startLine, ptrdiff_t{INT_MAX}));
    return lineNum;
}

unsigned int __cdecl Scr_GetFunctionLineNumInternal(const char *buf, unsigned int sourcePos, const char **startLine)
{
    unsigned int lineNum; // [esp+0h] [ebp-Ch]
    unsigned int functionLine; // [esp+4h] [ebp-8h]
    const char *functionStartLine; // [esp+8h] [ebp-4h]

    if ( !buf
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp", 564, 0, "%s", "buf") )
    {
        __debugbreak();
    }
    *startLine = buf;
    lineNum = 0;
    functionLine = 0;
    functionStartLine = buf;
    while ( sourcePos )
    {
        if ( !*buf )
        {
            if ( buf[1] == 123 )
            {
                functionLine = lineNum;
                functionStartLine = *startLine;
            }
            *startLine = buf + 1;
            ++lineNum;
        }
        ++buf;
        --sourcePos;
    }
    *startLine = functionStartLine;
    return functionLine;
}

int __cdecl Scr_GetSourcePosOfType(scriptInstance_t inst, const char *codePos, int type, Scr_SourcePos_t *pos)
{
    OpcodeLookup *SourcePosOpcodeLookup; // [esp+0h] [ebp-Ch]
    unsigned int index; // [esp+8h] [ebp-4h]

    if (type)
        SourcePosOpcodeLookup = Scr_GetSourcePosOpcodeLookup(inst, codePos);
    else
        SourcePosOpcodeLookup = Scr_GetPrevSourcePosOpcodeLookup(inst, codePos);
    if (SourcePosOpcodeLookup)
    {
        for (index = 0; index < SourcePosOpcodeLookup->sourcePosCount; ++index)
        {
            if ((type & gScrParserGlob[inst].sourcePosLookup[index + SourcePosOpcodeLookup->sourcePosIndex].type) == type)
            {
                pos->sourcePos = gScrParserGlob[inst].sourcePosLookup[index + SourcePosOpcodeLookup->sourcePosIndex].sourcePos;
                pos->bufferIndex = Scr_GetSourceBuffer(inst, codePos);
                pos->lineNum = Scr_GetLineNum(inst, pos->bufferIndex, pos->sourcePos);
                return 1;
            }
        }
    }
    pos->sourcePos = 0;
    pos->bufferIndex = 0;
    pos->lineNum = 0;
    return 0;
}

OpcodeLookup *__cdecl Scr_GetSourcePosOpcodeLookup(scriptInstance_t inst, const char *codePos)
{
    int low; // [esp+0h] [ebp-Ch]
    int middle; // [esp+4h] [ebp-8h]
    int high; // [esp+8h] [ebp-4h]

    if (!Scr_IsInOpcodeMemory(inst, codePos)
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            523,
            0,
            "%s",
            "Scr_IsInOpcodeMemory( inst, codePos )"))
    {
        __debugbreak();
    }
    if (!gScrParserGlob[inst].opcodeLookup
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            524,
            0,
            "%s",
            "gScrParserGlob[inst].opcodeLookup"))
    {
        __debugbreak();
    }
    low = 0;
    high = gScrParserGlob[inst].opcodeLookupLen - 1;
    while (low <= high)
    {
        middle = (high + low) / 2;
        if (codePos < gScrParserGlob[inst].opcodeLookup[middle].codePos)
        {
            high = middle - 1;
        }
        else
        {
            if (codePos == gScrParserGlob[inst].opcodeLookup[middle].codePos)
                return &gScrParserGlob[inst].opcodeLookup[middle];
            low = middle + 1;
        }
    }
    return 0;
}

void __cdecl Scr_SendSource(scriptInstance_t inst)
{
    unsigned int i; // [esp+0h] [ebp-8h]
    SourceBufferInfo *sourceBufferLookup; // [esp+4h] [ebp-4h]

    if (!Sys_IsRemoteDebugServer()
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            818,
            0,
            "%s",
            "Sys_IsRemoteDebugServer()"))
    {
        __debugbreak();
    }
    if (gScrVarPub[inst].developer)
    {
        Sys_WriteDebugSocketMessageType(2u);
        Sys_EndWriteDebugSocket();
        for (i = 0; i < gScrParserPub[inst].sourceBufferLookupLen; ++i)
        {
            sourceBufferLookup = &gScrParserPub[inst].sourceBufferLookup[i];
            if (sourceBufferLookup->codePos)
            {
                Sys_WriteDebugSocketMessageType(1u);
                Sys_WriteDebugSocketString(sourceBufferLookup->buf);
                Sys_WriteDebugSocketInt(sourceBufferLookup->len);
                if (sourceBufferLookup->len > 0)
                    Sys_WriteDebugSocketData((unsigned __int8 *)sourceBufferLookup->sourceBuf, sourceBufferLookup->len);
                Sys_EndWriteDebugSocket();
            }
        }
        Sys_WriteDebugSocketMessageType(3u);
        Sys_EndWriteDebugSocket();
    }
}

char *__cdecl Scr_AddSourceBuffer(
    scriptInstance_t inst,
    const char *filename,
    char *extFilename,
    const char *codePos,
    bool archive)
{
    char v6; // [esp+3h] [ebp-1Dh]
    const char *source; // [esp+4h] [ebp-1Ch]
    char c; // [esp+Bh] [ebp-15h]
    SaveSourceBufferInfo *saveSourceBuffer; // [esp+Ch] [ebp-14h]
    int len; // [esp+10h] [ebp-10h]
    char *dest; // [esp+14h] [ebp-Ch]
    int i; // [esp+18h] [ebp-8h]
    char *sourceBuf; // [esp+1Ch] [ebp-4h]

    if (!archive || !gScrParserGlob[inst].saveSourceBufferLookup)
        return Scr_ReadFile(inst, filename, extFilename, codePos, archive);
    if (!gScrParserGlob[inst].saveSourceBufferLookupLen
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1010,
            0,
            "%s",
            "gScrParserGlob[inst].saveSourceBufferLookupLen > 0"))
    {
        __debugbreak();
    }
    saveSourceBuffer = &gScrParserGlob[inst].saveSourceBufferLookup[--gScrParserGlob[inst].saveSourceBufferLookupLen];
    len = saveSourceBuffer->len;
    if (len < -1
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp", 1014, 0, "%s", "len >= -1"))
    {
        __debugbreak();
    }
    if (len >= 0)
    {
        sourceBuf = (char *)Hunk_AllocateTempMemoryHigh(len + 1, "Scr_AddSourceBuffer1");
        source = saveSourceBuffer->sourceBuf;
        dest = sourceBuf;
        for (i = 0; i < len; ++i)
        {
            c = *source++;
            if (c)
                v6 = c;
            else
                v6 = 10;
            *dest++ = v6;
        }
        *dest = 0;
        if (saveSourceBuffer->sourceBuf)
            Hunk_UserFree(
                g_DebugHunkUser,
                gScrParserGlob[inst].saveSourceBufferLookup[gScrParserGlob[inst].saveSourceBufferLookupLen].sourceBuf);
        Scr_AddSourceBufferInternal(inst, extFilename, codePos, sourceBuf, len, 1, archive);
    }
    else
    {
        sourceBuf = 0;
        Scr_AddSourceBufferInternal(inst, extFilename, codePos, 0, len, 1, archive);
    }
    return sourceBuf;
}

void __cdecl Scr_AddSourceBufferInternal(
                scriptInstance_t inst,
                const char *extFilename,
                const char *codePos,
                char *sourceBuf,
                int len,
                bool doEolFixup,
                bool archive)
{
    if (!gScrParserPub[inst].sourceBufferLookup)
    {
        gScrParserPub[inst].sourceBuf = nullptr;
        return;
    }

    const size_t filenameBytes = strlen(extFilename) + 1;
    const size_t textBytes = len >= 0 ? static_cast<size_t>(len) + 1 : 0;
    if (len < -1 || (textBytes != 0) != (sourceBuf != nullptr) ||
        textBytes >= INT_MAX || filenameBytes >= INT_MAX - textBytes)
    {
        Com_Error(ERR_DROP, "Invalid script source size in '%s'", extFilename);
        return;
    }

    auto *buffer = static_cast<char *>(Hunk_UserAlloc(g_DebugHunkUser, static_cast<int>(filenameBytes + textBytes + 1),
                                                     4, "Scr_AddSourceBuffer3"));
    memcpy(buffer, extFilename, filenameBytes);
    char *source = nullptr;
    if (sourceBuf)
    {
        source = buffer + filenameBytes;
        if (doEolFixup)
        {
            for (int i = 0; i < len; ++i)
            {
                const char c = sourceBuf[i];
                source[i] = c == '\n' || (c == '\r' && sourceBuf[i + 1] != '\n') ? '\0' : c;
            }
        }
        else
        {
            memcpy(source, sourceBuf, len);
        }
        source[len] = '\0';
        gScrParserPub[inst].sourceBuf = source;
    }

    auto *entry = Scr_GetNewSourceBuffer(inst);
    entry->codePos = codePos;
    entry->buf = buffer;
    entry->sourceBuf = source;
    entry->len = len;
    entry->sortedIndex = -1;
    entry->archive = archive;
}

SourceBufferInfo *__cdecl Scr_GetNewSourceBuffer(scriptInstance_t inst)
{
    unsigned __int8 *newSourceBufferInfo; // [esp+4h] [ebp-4h]

    if (!gScrParserPub[inst].sourceBufferLookup
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            700,
            0,
            "%s",
            "gScrParserPub[inst].sourceBufferLookup"))
    {
        __debugbreak();
    }
    if (!gScrParserGlob[inst].sourceBufferLookupMaxLen
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            701,
            0,
            "%s",
            "gScrParserGlob[inst].sourceBufferLookupMaxLen"))
    {
        __debugbreak();
    }
    if (gScrParserPub[inst].sourceBufferLookupLen >= gScrParserGlob[inst].sourceBufferLookupMaxLen)
    {
        gScrParserGlob[inst].sourceBufferLookupMaxLen += 0x4000;
        if (gScrParserPub[inst].sourceBufferLookupLen >= gScrParserGlob[inst].sourceBufferLookupMaxLen
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                706,
                0,
                "%s",
                "gScrParserPub[inst].sourceBufferLookupLen < gScrParserGlob[inst].sourceBufferLookupMaxLen"))
        {
            __debugbreak();
        }
        newSourceBufferInfo = (unsigned __int8 *)Hunk_UserAlloc(
            g_DebugHunkUser,
            sizeof(SourceBufferInfo) * gScrParserGlob[inst].sourceBufferLookupMaxLen,
            4,
            "Scr_AddSourceBuffer4");
        memset(newSourceBufferInfo, 0, sizeof(SourceBufferInfo) * gScrParserGlob[inst].sourceBufferLookupMaxLen);
        Com_Memcpy(
            newSourceBufferInfo,
            (unsigned char*)gScrParserPub[inst].sourceBufferLookup,
            sizeof(SourceBufferInfo) * gScrParserPub[inst].sourceBufferLookupLen);
        Hunk_UserFree(g_DebugHunkUser, gScrParserPub[inst].sourceBufferLookup);
        gScrParserPub[inst].sourceBufferLookup = (SourceBufferInfo *)newSourceBufferInfo;
    }
    return &gScrParserPub[inst].sourceBufferLookup[gScrParserPub[inst].sourceBufferLookupLen++];
}

// mod (L43): bo1_mod_scriptperf 1 rewrites, in the server's source text before it is compiled, two Five loops that
// cost O(n^2) script time with n zombies (notes/L43-report.md). The natives (g_scr_sp_ai.cpp) return what the loops
// computed. Matching ignores whitespace and case; the rewrite keeps the buffer length and every newline (moved to the end
// of the span), so line numbers and positions after it are unchanged. No match (another script version): left alone.
struct ScrModSourcePatch
{
    const char *file;
    const char *name;
    const char *original;
    const char *replacement;
    bool repeat = false;
};
static const ScrModSourcePatch s_scrModSourcePatches[] =
{
    { "maps/_zombiemode_utility.gsc", "get_enemy_count",
      "get_enemy_count(){enemies=[];valid_enemies=[];enemies=GetAiSpeciesArray(\"axis\",\"all\");"
      "for(i=0;i<enemies.size;i++){if(is_true(enemies[i].ignore_enemy_count)){continue;}"
      "if(isDefined(enemies[i].animname)){valid_enemies=array_add(valid_enemies,enemies[i]);}}return valid_enemies.size;}",
      "get_enemy_count(){return bo1_mod_getenemycount();}" },
    { "maps/_zombiemode_spawner.gsc", "find_flesh crowd loop",
      "near_zombies=getaiarray(\"axis\");same_enemy_count=0;for(i=0;i<near_zombies.size;i++){if(isdefined(near_zombies[i])"
      "&&isalive(near_zombies[i])){if(isdefined(near_zombies[i].favoriteenemy)&&isdefined(self.favoriteenemy)"
      "&&near_zombies[i].favoriteenemy==self.favoriteenemy){if(distancesquared(near_zombies[i].origin,"
      "self.favoriteenemy.origin)<225*225&&distancesquared(near_zombies[i].origin,self.origin)>525*525)"
      "{same_enemy_count++;}}}}",
      "same_enemy_count=self bo1_mod_sameenemycount();" },
    // mod (L55): the same value unless bo1_mod_ailod 1 (g_scr_sp_ai.cpp G_m_mod_runanimfreq)
    { "animscripts/zombie_run.gsc", "getRunAnimUpdateFrequency",
      "getRunAnimUpdateFrequency(){return GetDvarFloat(#\"ai_runAnimUpdateFrequency\");}",
      "getRunAnimUpdateFrequency(){return self bo1_mod_runanimfreq();}" },
};

static bool Scr_ModIsSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool Scr_ModIsIdent(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// end of the whitespace-insensitive match of pattern at src[start], or -1
static int Scr_ModMatchLoose(const char *src, int len, int start, const char *pattern)
{
    int s = start;
    for (const char *p = pattern; *p; ++p)
    {
        if (Scr_ModIsSpace(*p))
            continue;
        while (s < len && Scr_ModIsSpace(src[s]))
            ++s;
        if (s >= len || tolower((unsigned char)src[s]) != tolower((unsigned char)*p))
            return -1;
        ++s;
    }
    return s;
}

static bool Scr_ApplySourcePatch(char *&src, int &len, const ScrModSourcePatch &patch, bool allowGrowth = false,
    int *nextSearch = nullptr)
{
    int start = nextSearch ? *nextSearch : 0;
    int end = -1;
    for (; start < len; ++start)
    {
        if (tolower((unsigned char)src[start]) != tolower((unsigned char)patch.original[0])
            || (start && Scr_ModIsIdent(src[start - 1])))
            continue;
        end = Scr_ModMatchLoose(src, len, start, patch.original);
        if (end >= 0)
            break;
    }
    if (end < 0)
        return false;

    int newlines = 0;
    for (int i = start; i < end; ++i)
        newlines += src[i] == '\n';
    const int replacementLen = (int)strlen(patch.replacement);
    const int growth = replacementLen + newlines - (end - start);
    if (growth > 0)
    {
        if (!allowGrowth)
            return false;
        auto *expanded = static_cast<char *>(Hunk_AllocateTempMemoryHigh(len + growth + 1, "Scr_ReadFile"));
        memcpy(expanded, src, start);
        memcpy(expanded + end + growth, src + end, len - end + 1);
        src = expanded;
        len += growth;
        end += growth;
    }
    memcpy(src + start, patch.replacement, replacementLen);
    memset(src + start + replacementLen, ' ', end - start - replacementLen - newlines);
    memset(src + end - newlines, '\n', newlines);
    if (nextSearch)
        *nextSearch = end;
    return true;
}

static void Scr_ModPatchSource(scriptInstance_t inst, const char *extFilename, char *&src, int &len)
{
    static const dvar_s *scriptPerf;
    if (!src || len <= 0)
        return;
    if (!scriptPerf)
        scriptPerf = Dvar_FindVar("bo1_mod_scriptperf");
    char file[64];
    I_strncpyz(file, extFilename, sizeof(file));
    for (char *c = file; *c; ++c)
        if (*c == '\\')
            *c = '/';

    static constexpr ScrModSourcePatch legacyPatches[] = {
        { "clientscripts/_fx.csc", "emitter without a registered client effect",
          "self.looperFX=playFx(clientNum,level._effect[self.v[\"fxid\"]]",
          "if(!isDefined(level._effect) || !isDefined(level._effect[self.v[\"fxid\"]])) return;"
          "self.looperFX=playFx(clientNum,level._effect[self.v[\"fxid\"]]" },
        { "clientscripts/_muzzleflash_fx_saving.csc", "weapon with no scripted muzzle effect",
          "PlayViewmodelFx(localclientnum,fx,\"tag_flash\");",
          "if(isDefined(fx)) PlayViewmodelFx(localclientnum,fx,\"tag_flash\");", true },
        { "clientscripts/_muzzleflash_fx_saving.csc", "weapon with no scripted shell effect",
          "PlayViewmodelFx(localclientnum,fx_shelleject,\"tag_brass\");",
          "if(isDefined(fx_shelleject)) PlayViewmodelFx(localclientnum,fx_shelleject,\"tag_brass\");", true },
        { "maps/_utility.gsc", "client exploder with no registered client ID",
          "if(!isdefined(level._exploder_ids[num]))",
          "if(!isDefined(level._exploder_ids) || !isDefined(level._exploder_ids[num]))",
          true },
        { "maps/dlc3_teleporter.gsc", "skip the shared teleporter door routine when the map provides its own access",
          "door=getent(\"pack_door\",\"targetname\");",
          "door=getent(\"pack_door\",\"targetname\");if(!isDefined(door)) return;" },
        { "maps/_zombiemode_weapons.gsc", "allow a wall weapon trigger without a separate display model",
          "model=getent(weapon_spawns[i].target,\"targetname\");model hide();",
          "model=getent(weapon_spawns[i].target,\"targetname\");if(isDefined(model)) model hide();" },
        { "maps/dlc3_teleporter.gsc", "skip timers for undeclared teleporter pads",
          "trigger=level.teleporter_pad_trig[index];",
          "if(!isDefined(level.teleporter_pad_trig) || !isDefined(level.teleporter_pad_trig[index])) return;"
          "trigger=level.teleporter_pad_trig[index];" },
        { "maps/_zombiemode_lava_trap.gsc", "separate the lava trap count from the shared burning actors array",
          "level.burning_zombies", "level.lava_trap_burning_count", true },
        { "maps/_zombiemode_spawner.gsc", "check whether the killed actor was buried only if the map set that state",
          "if(zombie_can_drop_powerups(zombie)&&!zombie.in_the_ground)",
          "if(zombie_can_drop_powerups(zombie)&&(!isDefined(zombie.in_the_ground)||!zombie.in_the_ground))" },
        { "maps/_zombiemode_utility.gsc", "skip dialogue for categories the map has not registered",
          "variation=random(self.sound_dialog_available[dialog_category]);",
          "if(!isDefined(self.sound_dialog_available)||!isDefined(self.sound_dialog_available[dialog_category])"
          "||!self.sound_dialog_available[dialog_category].size) return;"
          "variation=random(self.sound_dialog_available[dialog_category]);" },
        { "maps/_zombiemode_spawner.gsc", "skip a dialogue request with no selected line",
          "self playsound(player_index+sound_to_play,\"sound_done\"+sound_to_play);",
          "if(!isDefined(sound_to_play)) return;"
          "self playsound(player_index+sound_to_play,\"sound_done\"+sound_to_play);", true },
        { "maps/_zombiemode_spawner.gsc", "play death vocals only while the dead actor still has a position",
          "_PlaySoundAtPosition(\"death_vocals\",zombie.origin);",
          "if(isDefined(zombie.origin)) _PlaySoundAtPosition(\"death_vocals\",zombie.origin);", true },
        { "maps/_zombiemode_spawner.gsc", "only check a player's perk once an attacker is known to be a player",
          "if(self.attacker hasPerk(\"specialty_bulletaccuracy\")",
          "if(isDefined(self.attacker)&&isPlayer(self.attacker)&&self.attacker hasPerk(\"specialty_bulletaccuracy\")", true },
        { "maps/dlc3_code.gsc", "leave custom power layouts to their own switch scripts",
          "master_switch=getent(\"power_switch\",\"targetname\");master_switch notsolid();",
          "master_switch=getent(\"power_switch\",\"targetname\");"
          "if(!isDefined(trig)||!isDefined(master_switch)) return;master_switch notsolid();" },
        { "maps/_zombiemode_blockers_new.gsc", "display the scripted door price on the native use prompt",
          "self set_hint_string(self,\"default_buy_door_\"+cost);",
          "self SetHintString(\"Press &&1 to Open Door [Cost: \"+cost+\"]\");" },
        { "maps/_zombiemode_blockers_new.gsc", "display the scripted debris price on the native use prompt",
          "self set_hint_string(self,\"default_buy_debris_\"+cost);",
          "self SetHintString(\"Press &&1 to Clear Debris [Cost: \"+cost+\"]\");" },
        { "maps/trem_hintstrings.gsc", "use the native prompt for the custom trigger hint helper",
          "self thread setHintString_fixed_thread(string);",
          "if(isDefined(string)){self SetHintString(string);self SetCursorHint(\"HINT_NOICON\");}" },
        { "maps/_zm_swag_graphics.gsc", "open the optional sky menu only for maps with a menu name",
          "self OpenMenu(StrTok(level.script,\"_\")[2]);self CloseMenu(StrTok(level.script,\"_\")[2]);",
          "parts=StrTok(level.script,\"_\");if(parts.size>2){self OpenMenu(parts[2]);self CloseMenu(parts[2]);}" },
        { "maps/_nt_power.gsc", "finish the switch animation when the map has no spark effect",
          "playFx(level._effect[\"switch_sparks\"],sparkle.origin);",
          "if(isDefined(level._effect)&&isDefined(level._effect[\"switch_sparks\"]))"
          " playFx(level._effect[\"switch_sparks\"],sparkle.origin);" },
        { "maps/_nt_ee.gsc", "replace the first truck seat marker with its linked mover",
          "seat_one delete();seat_one=spawn_seat;", "seat_one=spawn_seat;" },
        { "maps/_nt_ee.gsc", "replace the second truck seat marker with its linked mover",
          "seat_two delete();seat_two=spawn_seat;", "seat_two=spawn_seat;" },
        { "maps/_nt_ee.gsc", "replace the third truck seat marker with its linked mover",
          "seat_three delete();seat_three=spawn_seat;", "seat_three=spawn_seat;" },
        { "maps/_nt_ee.gsc", "replace the fourth truck seat marker with its linked mover",
          "seat_four delete();seat_four=spawn_seat;", "seat_four=spawn_seat;" },
        { "maps/nuketown.gsc", "keep the authored ammo placement marker after spawning the pickup",
          "loc delete();maxammo endon(\"powerup_grabbed\");", "maxammo endon(\"powerup_grabbed\");" },
        { "maps/galvaknuckles.gsc", "enable the Galvaknuckles buy without its optional chalk glow",
          "playFx(level._effect[\"wall_chalk_glow\"],trigger.origin);",
          "if(isDefined(level._effect)&&isDefined(level._effect[\"wall_chalk_glow\"]))"
          " playFx(level._effect[\"wall_chalk_glow\"],trigger.origin);" },
        { "maps/_zombiemode_claymore.gsc", "enable the equipment buy without its optional chalk glow",
          "playFx(level._effect[\"wall_chalk_glow\"],self.origin);",
          "if(isDefined(level._effect)&&isDefined(level._effect[\"wall_chalk_glow\"]))"
          " playFx(level._effect[\"wall_chalk_glow\"],self.origin);" },
        { "maps/_access_bunker.gsc", "run the door damage logic when its optional electricity effect is absent",
          "playFxOnTag(level._effect[\"door_electricity\"],electricity_damage,\"tag_origin\");",
          "if(isDefined(level._effect)&&isDefined(level._effect[\"door_electricity\"])) "
          "playFxOnTag(level._effect[\"door_electricity\"],electricity_damage,\"tag_origin\");" },
        { "maps/_zombiemode_blockers_new.gsc", "retain the current debris orientation without an authored angle",
          "self RotateTo(struct.angles,time*0.75);",
          "if(isDefined(struct.angles)) self RotateTo(struct.angles,time*0.75);", true },
        { "maps/_zombiemode_rotating_door.gsc", "initialize flags before the first door",
          "isDefined(self.script_flag)&&!IsDefined(level.flag[self.script_flag])",
          "isDefined(self.script_flag)&&(!IsDefined(level.flag)||!IsDefined(level.flag[self.script_flag]))" },
        { "maps/_zombiemode_perks.gsc", "register Tombstone with the perk helper's declared parameters",
          "\"mx_tombstone_sting\",\"multi\");",
          "\"mx_tombstone_sting\");" },
        { "maps/_zombiemode_perks.gsc", "skip an unavailable Thundergun when initializing a player's perks",
          "self giveWeapon(\"zombie_thundergun\");",
          "if(getWeaponIndexFromName(\"zombie_thundergun\")) self giveWeapon(\"zombie_thundergun\");" },
        { "maps/_zombiemode_perks.gsc", "check revive state before it is set",
          "!(self.being_revived)", "(!isDefined(self.being_revived)||!self.being_revived)", true },
        { "animscripts/traverse/shared.gsc", "use animation root motion when a node has no height override",
          "realHeight=startnode.traverse_height-startnode.origin[2];",
          "realHeight=normalHeight;"
          "if(isDefined(startnode.traverse_height)) realHeight=startnode.traverse_height-startnode.origin[2];" },
        { "animscripts/traverse/shared.gsc", "start vertical correction only for an authored height",
          "self thread teleportThread(realHeight-normalHeight);",
          "if(realHeight!=normalHeight) self thread teleportThread(realHeight-normalHeight);" },
        { "maps/_nt_pap_access.gsc", "preserve the pickup trigger in the eight-argument call",
          "take_part(piece,hud,ya,xa,origin,angles,trig)",
          "take_part(piece,hud,ya,xa,origin,angles,panel,trig)" },
        { "maps/_nt_pap_access.gsc", "the key is placed without an effect when its name is empty",
          "playFxOnTag(level._effect[\"\"],pap_key,\"tag_origin\");", "" },
        { "maps/_nt_pap_access.gsc", "tool pickup without the optional HUD hint",
          "piece.string destroy();piece.string=undefined;",
          "if(isDefined(piece.string)){piece.string destroy();piece.string=undefined;}", true },
        { "maps/motd_wolves.gsc", "initialize wolf state after the model spawns",
          "self.wolf_head_model.is_charged=0;", "" },
        { "maps/motd_wolves.gsc", "initialize spawned wolf",
          "self.wolf_head_model setmodel(\"bo2_c_zom_wolf_head\");",
          "self.wolf_head_model setmodel(\"bo2_c_zom_wolf_head\");self.wolf_head_model.is_charged=0;" },
        { "maps/motd_wolves.gsc", "optional wolf poster model",
          "self.poster setmodel(\"cell_wolf_symbol\");",
          "if(bo1_t4_has_model(\"cell_wolf_symbol\")) self.poster setmodel(\"cell_wolf_symbol\");"
          "else if(isDefined(self.model) && bo1_t4_has_model(self.model)) self.poster setmodel(self.model);",
          true },
        { "maps/motd_wolves.gsc", "use the killed actor's model when the authored feeding models are unavailable",
          "zombie_clone SetModel(limb_data[\"body\"]);zombie_clone Attach(limb_data[\"head\"]);"
          "zombie_clone Attach(limb_data[\"legs\"]);",
          "if(isDefined(limb_data[\"body\"]) && bo1_t4_has_model(limb_data[\"body\"])"
          " && isDefined(limb_data[\"head\"]) && bo1_t4_has_model(limb_data[\"head\"])"
          " && isDefined(limb_data[\"legs\"]) && bo1_t4_has_model(limb_data[\"legs\"])){"
          "zombie_clone SetModel(limb_data[\"body\"]);zombie_clone Attach(limb_data[\"head\"]);"
          "zombie_clone Attach(limb_data[\"legs\"]);}"
          "else if(!bo1_t4_copy_actor_model(self,zombie_clone)){zombie_clone delete();return undefined;}" },
        { "maps/motd_wolves.gsc", "animate an available feeding clone",
          "clone thread ai_eaten_func(wolf_mouth);",
          "if(isDefined(clone)) clone thread ai_eaten_func(wolf_mouth);", true },
        { "maps/motd_wolves.gsc", "keep the feeding body visible until it reaches the wolf",
          "self moveto(wolf_mouth,1);wait(.5);self hide();",
          "self moveto(wolf_mouth,1);self waittill(\"movedone\");self hide();" },
        { "maps/boat_escape.gsc", "make decorative fish optional during boat setup",
          "level.dead_fish hide();",
          "if(isDefined(level.dead_fish)) level.dead_fish hide();" },
        { "maps/ugx_easy_fx.gsc", "place emitters at map structs",
          "fxTag=\"tag_origin\";self.fx=Spawn(\"script_model\",self.origin);self.fx SetModel(\"tag_origin\");"
          "self.fx.angles=self.angles;self.fx.origin=self.origin;self.fx LinkTo(self,fxTag);",
          "if(!isDefined(fx) || !isDefined(level._effect) || !isDefined(level._effect[fx])) return;"
          "fxTag=\"tag_origin\";self.fx=Spawn(\"script_model\",self.origin);self.fx SetModel(\"tag_origin\");"
          "if(isDefined(self.angles)) self.fx.angles=self.angles;",
          true },
        { "maps/walking_anim.gsc", "walking before slide state is set",
          "if(!self.is_sliding)",
          "if(!isDefined(self.is_sliding) || !self.is_sliding)" },
        { "maps/_weather.gsc", "weather starts before the effect table",
          "rainInit(lvl){",
          "rainInit(lvl){if(!isDefined(level._effect)) level._effect=[];" },
        { "maps/_weather.gsc", "optional rain effect",
          "PlayFX(level._effect[\"rain_drops\"],self.origin+(0,0,650));self playloopsound(\"rain_pavement1\");",
          "if(isDefined(level._effect) && isDefined(level._effect[\"rain_drops\"]))"
          " PlayFX(level._effect[\"rain_drops\"],self.origin+(0,0,650));self playloopsound(\"rain_pavement1\");" },
        { "maps/_zombiemode_zone_manager.gsc", "optional zone volume",
          "if(IsDefined(level.zones[zone_name].volumes[0].target))",
          "if(IsDefined(level.zones[zone_name].volumes[0]) && IsDefined(level.zones[zone_name].volumes[0].target))" },
        { "maps/_zombiemode_spawner.gsc", "spawn blocker target walk",
          "result=is_spawner_targeted_by_blocker(targeters[i]);",
          "result=bo1_t4_has_blocker(targeters[i]);" },
        { "maps/_zombiemode_spawner.gsc", "start the riser before waiting for it",
          "self.do_rise=1;",
          "self thread zombie_rise();self.do_rise=1;" },
        { "maps/_zombiemode_spawner.gsc", "run one rise sequence per zombie",
          "zombie_rise(){self endon(\"death\");self endon(\"no_rise\");",
          "zombie_rise(){self endon(\"death\");self endon(\"no_rise\");"
          "if(IsDefined(self.bo1_rise_started)) return;self.bo1_rise_started=true;" },
        { "maps/_zombiemode_spawner.gsc", "use active zone rise spots when available",
          "if(spots.size<1){self unlink();self.anchor delete();return;}",
          "if(IsDefined(level.zombie_rise_spawners) && level.zombie_rise_spawners.size>0)"
          " spots=level.zombie_rise_spawners;"
          "if(spots.size<1){self unlink();self.anchor delete();self.in_the_ground=false;"
          "self notify(\"risen\",\"find_flesh\");return;}" },
        { "maps/_zombiemode_spawner.gsc", "detach a weapon only when equipped",
          "animscripts\\shared::placeWeaponOn(self.primaryweapon,\"none\");",
          "if(isDefined(self.primaryweapon) && isDefined(self.weaponInfo)"
          " && isDefined(self.weaponInfo[self.primaryweapon]))"
          " animscripts\\shared::placeWeaponOn(self.primaryweapon,\"none\");" },
        { "maps/_zombiemode_weapons.gsc", "nearest wall buy model",
          "model=getent(weapon_spawns[i].target,\"targetname\");",
          "model=bo1_t4_nearest_target(weapon_spawns[i]);" },
        { "maps/_zombiemode_powerups.gsc", "inactive Fire Sale timer",
          "if(level.fire_sale_time<5)",
          "if(!isDefined(level.fire_sale_time) || level.fire_sale_time < 5)" },
        { "maps/_zombiemode.gsc", "unset victory flag on a loss",
          "if(level.game_was_beaten==false)",
          "if(!isDefined(level.game_was_beaten) || level.game_was_beaten == false)" },
        { "maps/_zombiemode.gsc", "offline results without legacy online stats",
          "update_leaderboards(){if(level.systemLink||IsSplitScreen())",
          "update_leaderboards(){if(!GetDvarInt(\"onlinegame\") || level.systemLink || IsSplitScreen())" },
        { "maps/alcatraz_elevator.gsc", "optional lower indicator",
          "level.lower_green hide();level.upper_red=getent",
          "if(isDefined(level.lower_green)) level.lower_green hide();level.upper_red=getent" },
        { "maps/alcatraz_elevator.gsc", "optional upper indicator",
          "level.upper_green hide();level.elevator_trigger_up=getent",
          "if(isDefined(level.upper_green)) level.upper_green hide();level.elevator_trigger_up=getent" },
        { "maps/alcatraz_elevator.gsc", "optional charging indicators",
          "level.upper_green hide();level.lower_green hide();level.upper_red show();level.lower_red show();",
          "if(isDefined(level.upper_green)) level.upper_green hide();"
          "if(isDefined(level.lower_green)) level.lower_green hide();"
          "if(isDefined(level.upper_red)) level.upper_red show();"
          "if(isDefined(level.lower_red)) level.lower_red show();" },
        { "maps/alcatraz_elevator.gsc", "optional ready indicators",
          "level.upper_green show();level.lower_green show();level.upper_red hide();level.lower_red hide();",
          "if(isDefined(level.upper_green)) level.upper_green show();"
          "if(isDefined(level.lower_green)) level.lower_green show();"
          "if(isDefined(level.upper_red)) level.upper_red hide();"
          "if(isDefined(level.lower_red)) level.lower_red hide();" },
        { "maps/packapunch.gsc", "optional second boat model",
          "level.alcatraz_escape_boat2 hide();",
          "if(isDefined(level.alcatraz_escape_boat2)) level.alcatraz_escape_boat2 hide();" },
        { "maps/packapunch.gsc", "optional second boat trigger setup",
          "level.alcatraz_escape_boat2_trig setCursorHint(\"HINT_NOICON\");"
          "level.alcatraz_escape_boat2_trig setHintString(\"Press &&1 to Get on Boat\");"
          "disable_trigger_with_targetname(\"alcatraz_escape_boat2_trig\");",
          "if(isDefined(level.alcatraz_escape_boat2_trig)){"
          "level.alcatraz_escape_boat2_trig setCursorHint(\"HINT_NOICON\");"
          "level.alcatraz_escape_boat2_trig setHintString(\"Press &&1 to Get on Boat\");"
          "disable_trigger_with_targetname(\"alcatraz_escape_boat2_trig\");}" },
        { "maps/packapunch.gsc", "optional second boat trigger when enabling fuel pickups",
          "disable_trigger_with_targetname(\"alcatraz_escape_boat2_trig\");disable_trigger_with_targetname(\"boat_start_escape\");",
          "if(isDefined(level.alcatraz_escape_boat2_trig)) disable_trigger_with_targetname(\"alcatraz_escape_boat2_trig\");"
          "disable_trigger_with_targetname(\"boat_start_escape\");" },
        { "maps/_zombiemode_craftables.gsc", "optional prebuilt model",
          "test=harrybo21_craftables_get_radiant_model(craftable_name);test hide();",
          "test=harrybo21_craftables_get_radiant_model(craftable_name);if(isDefined(test)) test hide();" },
        { "maps/_zombiemode_craftables.gsc", "optional craftable HUD",
          "if(!touching) self.craftable_text_hud.alpha=0;else self.craftable_text_hud.alpha=1;",
          "if(isDefined(self.craftable_text_hud)) self.craftable_text_hud.alpha=touching;" },
        { "maps/_zombiemode_craftables.gsc", "craftable parts with authored spawn locations",
          "for(c=0;c<level.craftables.size;c++){for(i=0;i<level.craftables[temp[c]].craftable_parts.size;i++)",
          "for(c=0;c<temp.size;c++){"
          "parts=level.craftables[temp[c]].craftable_parts;"
          "for(i=0;i<parts.size;i++){"
          "locations=harrybo21_craftables_get_part_locations(parts[i].part_name);"
          "if(!locations.size) break;}"
          "if(!parts.size || i<parts.size){level.craftables[temp[c]]=undefined;continue;}"
          "for(i=0;i<parts.size;i++)" },
        { "maps/_zombiemode_craftables.gsc", "standalone Pack-a-Punch when no recipe was placed",
          "pack_a_punch_machine=getEnt(\"harrybo21_upgrade\",\"script_noteworthy\");pack_a_punch_machine.built=false;",
          "pack_a_punch_machine=getEnt(\"harrybo21_upgrade\",\"script_noteworthy\");"
          "if(!isDefined(pack_a_punch_machine)) return;"
          "parts=level.craftables[\"pack_a_punch\"].craftable_parts;"
          "for(i=0;i<parts.size;i++){"
          "locations=harrybo21_craftables_get_part_locations(parts[i].part_name);"
          "if(!locations.size){pack_a_punch_machine.built=true;return;}}"
          "pack_a_punch_machine.built=false;" },
        { "maps/_zombiemode_wunderfizz.gsc", "no Wunderfizz spawn locations",
          "rand=randomInt(vending_machines.size);vending_machines[rand].is_occupied=true;",
          "if(vending_machines.size){rand=randomInt(vending_machines.size);vending_machines[rand].is_occupied=true;}" },
        { "maps/spongebob.gsc", "read numeric settings when capturing the anti-cheat baseline",
          "getDvar(", "getDvarFloat(", true },
        { "maps/spongebob.gsc", "compare current settings at baseline precision",
          "getDvarInt(", "getDvarFloat(", true },
        { "common_scripts/utility.gsc", "read an uninitialized flag",
          "if(!level.flag[message])",
          "if(!isDefined(level.flag) || !isDefined(level.flag[message]) || !level.flag[message])" },
        { "common_scripts/utility.gsc", "wait for an uninitialized flag",
          "while(!level.flag[msg])",
          "while(!isDefined(level.flag) || !isDefined(level.flag[msg]) || !level.flag[msg])" },
    };
    if (T4_ScriptCompatActive())
    {
        for (const ScrModSourcePatch &patch : legacyPatches)
        {
            if (I_stricmp(file, patch.file))
                continue;
            int start = 0;
            int edits = 0;
            while (Scr_ApplySourcePatch(src, len, patch, true, &start))
            {
                ++edits;
                if (!patch.repeat)
                    break;
            }
            if (edits)
                Com_Printf(23, "t4 scripts: %s: %s rewritten (%d)\n", file, patch.name, edits);
        }
    }

    if (inst != SCRIPTINSTANCE_SERVER || !scriptPerf || !scriptPerf->current.integer)
        return;
    for (const ScrModSourcePatch &patch : s_scrModSourcePatches)
    {
        if (I_stricmp(file, patch.file))
            continue;
        Com_Printf(23, "bo1_mod_scriptperf: %s: %s %s\n", file, patch.name,
            Scr_ApplySourcePatch(src, len, patch) ? "rewritten" : "not found, left as is");
    }
}

static char *Scr_ArchiveSource(scriptInstance_t inst, const char *filename, const char *codePos,
    char *text, int length, bool archive)
{
    if (inst == SCRIPTINSTANCE_SERVER && T4_ScriptCompatActive()
        && (!I_stricmp(filename, "maps/_callbackglobal.gsc") || !I_stricmp(filename, "maps\\_callbackglobal.gsc"))
        && !I_stristr(text, "callback_actordamage"))
    {
        // Legacy callbacks leave actor damage to the engine. Supply the callback
        // expected by the native dispatcher when the loaded script lacks it.
        constexpr char callback[] =
            "\ncallback_actordamage(inflictor, attacker, damage, flags, cause, weapon, point, dir, hit, model, time)\n"
            "{\n"
            "    self finishactordamage(inflictor, attacker, damage, flags, cause, weapon, point, dir, hit, model, time);\n"
            "}\n";
        auto *withCallback = static_cast<char *>(Hunk_AllocateTempMemoryHigh(length + sizeof(callback), "Scr_ReadFile"));
        memcpy(withCallback, text, length);
        memcpy(withCallback + length, callback, sizeof(callback));
        text = withCallback;
        length += sizeof(callback) - 1;
    }
    Scr_ModPatchSource(inst, filename, text, length);
    Scr_AddSourceBufferInternal(inst, filename, codePos, text, length, true, archive);
    return text;
}

char *__cdecl Scr_ReadFile_LoadObj(
    scriptInstance_t inst,
    const char *filename,
    char *extFilename,
    const char *codePos,
    bool archive)
{
    int len; // [esp+4h] [ebp-Ch]
    int f; // [esp+8h] [ebp-8h] BYREF
    char *sourceBuf; // [esp+Ch] [ebp-4h]

    len = FS_FOpenFileByMode(extFilename, &f, FS_READ);
    if (len >= 0)
    {
        if (!FS_ModsActive()) // mod: was 'fs_game unset' (fs_mods is a mod too)
            g_loadedImpureScript = 1;
        sourceBuf = (char *)Hunk_AllocateTempMemoryHigh(len + 1, "Scr_ReadFile");
        FS_Read((unsigned __int8 *)sourceBuf, len, f);
        sourceBuf[len] = 0;
        FS_FCloseFile(f);
        return Scr_ArchiveSource(inst, extFilename, codePos, sourceBuf, len, archive);
    }
    else
    {
        Scr_AddSourceBufferInternal(inst, extFilename, codePos, 0, -1, 1, archive);
        return 0;
    }
}

char *__cdecl Scr_ReadFile(
                scriptInstance_t inst,
                const char *filename,
                char *extFilename,
                const char *codePos,
                bool archive)
{
    int file; // [esp+34h] [ebp-4h] BYREF

    // mod: fs_mods - maps/_modstack_list.gsc is written here, not read: register_all() calls maps\<name>\_hooks::register()
    // of each stacked mod that has that file, in load order (FS_ModStackNames). mods/_stack/maps/_modstack.gsc calls it.
    if ( FS_ModStackActive() && !I_stricmp(extFilename, "maps/_modstack_list.gsc") )
    {
        char names[16][64];
        int count = FS_ModStackNames(names, 16);
        const int size = 256 + 16 * 96;
        char *sourceBuf = (char *)Hunk_AllocateTempMemoryHigh(size, "Scr_ReadFile");
        int len = sprintf_s(sourceBuf, size, "// generated by the engine from fs_game / fs_mods (Scr_ReadFile)\nregister_all()\n{\n");
        for ( int m = 0; m < count; ++m )
        {
            if ( FS_FOpenFileRead(va("maps/%s/_hooks.gsc", names[m]), &file) < 0 )
                continue;
            FS_FCloseFile(file);
            len += sprintf_s(sourceBuf + len, size - len, "\tmaps\\%s\\_hooks::register();\n", names[m]);
            Com_Printf(24, "fs_mods: hooks of mods/%s\n", names[m]);
        }
        len += sprintf_s(sourceBuf + len, size - len, "}\n");
        Scr_AddSourceBufferInternal(inst, extFilename, codePos, sourceBuf, len, 1, archive);
        return sourceBuf;
    }
    // Older mods can ship a loose generic tree. The shared engine AI scripts
    // use blend nodes in the native tree and the loader adds legacy clip references.
    if (T4_ScriptCompatActive() && !I_stricmp(extFilename, "animtrees/generic_human.atr"))
    {
        const auto *tree = DB_FindXAssetEntry(ASSET_TYPE_RAWFILE, extFilename);
        if (tree && tree->entry.zoneIndex && !T4_IsZone(tree->entry.zoneIndex))
            return Scr_ReadFile_FastFile(inst, filename, extFilename, codePos, archive);
    }
    if ( FS_ModsActive() ) // mod: was 'fs_game set': with fs_mods the stacked mods' files win over the fastfile's too
    {
        if ( (FS_FOpenFileRead(extFilename, &file) & 0x80000000) != 0 )
        {
            return Scr_ReadFile_FastFile(inst, filename, extFilename, codePos, archive);
        }
        else
        {
            FS_FCloseFile(file);
            return Scr_ReadFile_LoadObj(inst, filename, extFilename, codePos, archive);
        }
    }
    else if ( useFastFile->current.enabled )
    {
        return Scr_ReadFile_FastFile(inst, filename, extFilename, codePos, archive);
    }
    else
    {
        return Scr_ReadFile_LoadObj(inst, filename, extFilename, codePos, archive);
    }
}

char *__cdecl Scr_ReadFile_FastFile(
                scriptInstance_t inst,
                const char *filename,
                const char *extFilename,
                const char *codePos,
                bool archive)
{
    RawFile *rawfile = useFastFile->current.enabled
        ? DB_FindXAssetHeader(ASSET_TYPE_RAWFILE, const_cast<char *>(extFilename), true, -1).rawfile
        : nullptr;
    if (!rawfile)
    {
        int length;
        if (const char *legacySource = T4_FindBaseRawFile(extFilename, length))
        {
            auto *text = static_cast<char *>(Hunk_AllocateTempMemoryHigh(length + 1, "Scr_ReadFile"));
            memcpy(text, legacySource, length);
            text[length] = '\0';
            return Scr_ArchiveSource(inst, extFilename, codePos, text, length, archive);
        }
        Scr_AddSourceBufferInternal(inst, extFilename, codePos, nullptr, -1, true, archive);
        return nullptr;
    }
    if (!rawfile->buffer || rawfile->len < 0)
    {
        Com_Error(ERR_DROP, "Invalid raw-file asset '%s'", extFilename);
        return nullptr;
    }
    const auto bytes = static_cast<size_t>(rawfile->len) + 1;
    const char *extension = Com_GetExtensionSubString(extFilename);
    if (I_stricmp(extension, ".gsc") && I_stricmp(extension, ".csc"))
    {
        const auto *end = static_cast<const char *>(memchr(rawfile->buffer, '\0', bytes));
        if (!end)
        {
            Com_Error(ERR_DROP, "Unterminated raw-file asset '%s'", extFilename);
            return nullptr;
        }
        char *source = const_cast<char *>(rawfile->buffer);
        Scr_AddSourceBufferInternal(inst, extFilename, codePos, source, static_cast<int>(end - source), true, archive);
        return source;
    }

    const auto source = ScrCompressedSource::Read({reinterpret_cast<const unsigned char *>(rawfile->buffer), bytes});
    if (source.compressed.empty())
    {
        Com_Error(ERR_DROP, "Invalid compressed script header in '%s'", extFilename);
        return nullptr;
    }
    const auto capacity = static_cast<int>(source.textBytes) + 1;
    auto *text = static_cast<char *>(Hunk_AllocateTempMemoryHigh(capacity, "Scr_ReadFile"));
    if (!text || !source.Inflate({text, static_cast<size_t>(capacity)}))
    {
        Com_Error(ERR_DROP, "Could not decompress script '%s'", extFilename);
        return nullptr;
    }
    return Scr_ArchiveSource(inst, extFilename, codePos, text, static_cast<int>(source.textBytes), archive);
}

char *__cdecl x(
                scriptInstance_t inst,
                const char *filename,
                char *extFilename,
                const char *codePos,
                bool archive)
{
    int len; // [esp+4h] [ebp-Ch]
    int f; // [esp+8h] [ebp-8h] BYREF
    char *sourceBuf; // [esp+Ch] [ebp-4h]

    len = FS_FOpenFileByMode(extFilename, &f, FS_READ);
    if ( len >= 0 )
    {
        if ( !FS_ModsActive() ) // mod: was 'fs_game unset' (fs_mods is a mod too)
            g_loadedImpureScript = 1;
        sourceBuf = (char *)Hunk_AllocateTempMemoryHigh(len + 1, "Scr_ReadFile");
        FS_Read((unsigned __int8 *)sourceBuf, len, f);
        sourceBuf[len] = 0;
        FS_FCloseFile(f);
        Scr_AddSourceBufferInternal(inst, extFilename, codePos, sourceBuf, len, 1, archive);
        return sourceBuf;
    }
    else
    {
        Scr_AddSourceBufferInternal(inst, extFilename, codePos, 0, -1, 1, archive);
        return 0;
    }
}

unsigned int __cdecl Scr_GetSourcePos(
    scriptInstance_t inst,
    unsigned int bufferIndex,
    unsigned int sourcePos,
    char *outBuf,
    unsigned int outBufLen)
{
    unsigned int lineNum; // [esp+4h] [ebp-40Ch]
    char line[1024]; // [esp+8h] [ebp-408h] BYREF
    int col; // [esp+40Ch] [ebp-4h] BYREF

    if (!gScrVarPub[inst].developer
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1190,
            0,
            "%s",
            "gScrVarPub[inst].developer"))
    {
        __debugbreak();
    }
    lineNum = Scr_GetLineInfo(gScrParserPub[inst].sourceBufferLookup[bufferIndex].sourceBuf, sourcePos, &col, line);
    if (gScrParserGlob[inst].saveSourceBufferLookup)
        Com_sprintf(
            outBuf,
            outBufLen,
            "%s // %s%s, line %d",
            line,
            gScrParserPub[inst].sourceBufferLookup[bufferIndex].buf,
            " (savegame)",
            lineNum + 1);
    else
        Com_sprintf(
            outBuf,
            outBufLen,
            "%s // %s%s, line %d",
            line,
            gScrParserPub[inst].sourceBufferLookup[bufferIndex].buf,
            "",
            lineNum + 1);
    return lineNum;
}

unsigned int __cdecl Scr_GetLineInfo(const char *buf, unsigned int sourcePos, int *col, char *line)
{
    const char *startLine; // [esp+0h] [ebp-8h] BYREF
    unsigned int lineNum; // [esp+4h] [ebp-4h]

    if ( buf )
    {
        lineNum = Scr_GetLineNumInternal(buf, sourcePos, &startLine, col);
    }
    else
    {
        lineNum = 0;
        startLine = "";
        *col = 0;
    }
    Scr_CopyFormattedLine(line, startLine);
    return lineNum;
}

void __cdecl Scr_CopyFormattedLine(char *line, const char *rawLine)
{
    constexpr size_t maxLength = 1023;
    size_t length = 0;
    while (length < maxLength && rawLine[length])
    {
        line[length] = rawLine[length] == '\t' ? ' ' : rawLine[length];
        ++length;
    }
    if (length && line[length - 1] == '\r')
        --length;
    line[length] = '\0';
}

unsigned int __cdecl Scr_GetSourceBuffer(scriptInstance_t inst, const char *codePos)
{
    unsigned int bufferIndex; // [esp+0h] [ebp-4h]

    if ( !Scr_IsInOpcodeMemory(inst, codePos)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    1202,
                    0,
                    "%s",
                    "Scr_IsInOpcodeMemory( inst, codePos )") )
    {
        __debugbreak();
    }
    if ( !gScrParserPub[inst].sourceBufferLookupLen
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                    1203,
                    0,
                    "%s",
                    "gScrParserPub[inst].sourceBufferLookupLen > 0") )
    {
        __debugbreak();
    }
    for ( bufferIndex = gScrParserPub[inst].sourceBufferLookupLen - 1;
                bufferIndex
         && (!gScrParserPub[inst].sourceBufferLookup[bufferIndex].codePos
            || gScrParserPub[inst].sourceBufferLookup[bufferIndex].codePos > codePos);
                --bufferIndex )
    {
        ;
    }
    return bufferIndex;
}

void __cdecl Scr_PrintPrevCodePos(scriptInstance_t inst, int channel, char *codePos, unsigned int index)
{
    char *v4; // eax
    unsigned int PrevSourcePos; // eax
    char *v6; // eax
    unsigned int bufferIndex; // [esp+0h] [ebp-4h]

    if (!codePos)
    {
        Com_PrintMessage(channel, (char*)"<frozen thread>\n", 0);
        return;
    }
    if (codePos == &g_EndPos)
    {
        Com_PrintMessage(channel, (char *)"<removed thread>\n", 0);
    }
    else
    {
        if (gScrVarPub[inst].developer)
        {
            if (gScrVarPub[inst].programBuffer && Scr_IsInOpcodeMemory(inst, codePos))
            {
                bufferIndex = Scr_GetSourceBuffer(inst, codePos - 1);
                PrevSourcePos = Scr_GetPrevSourcePos(inst, codePos - 1, index);
                Scr_PrintSourcePos(
                    inst,
                    channel,
                    gScrParserPub[inst].sourceBufferLookup[bufferIndex].buf,
                    gScrParserPub[inst].sourceBufferLookup[bufferIndex].sourceBuf,
                    PrevSourcePos);
                return;
            }
        }
        else if (Scr_IsInOpcodeMemory(inst, codePos - 1))
        {
            v4 = va("@ %d\n", codePos - gScrVarPub[inst].programBuffer);
            Com_PrintMessage(channel, v4, 0);
            return;
        }
        v6 = va("%s\n\n", codePos);
        Com_PrintMessage(channel, v6, 0);
    }
}

void __cdecl Scr_PrintSourcePos(
    scriptInstance_t inst,
    int channel,
    const char *filename,
    const char *buf,
    unsigned int sourcePos)
{
    char *v5; // eax
    char *v6; // eax
    const char *v7; // [esp+0h] [ebp-418h]
    unsigned int lineNum; // [esp+4h] [ebp-414h]
    char line[1028]; // [esp+8h] [ebp-410h] BYREF
    int i; // [esp+410h] [ebp-8h]
    int col; // [esp+414h] [ebp-4h] BYREF

    if (!filename
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp", 1136, 0, "%s", "filename"))
    {
        __debugbreak();
    }
    lineNum = Scr_GetLineInfo(buf, sourcePos, &col, line);
    if (gScrParserGlob[inst].saveSourceBufferLookup)
        v7 = " (savegame)";
    else
        v7 = "";
    v5 = va("(file '%s'%s, line %d)\n", filename, v7, lineNum + 1);
    Com_PrintMessage(channel, v5, 0);
    v6 = va("%s\n", line);
    Com_PrintMessage(channel, v6, 0);
    for (i = 0; i < col; ++i)
        Com_PrintMessage(channel, (char*)" ", 0);
    Com_PrintMessage(channel, (char *)"*\n", 0);
}

char *__cdecl Scr_PrevCodePosFileName(scriptInstance_t inst, char *codePos)
{
    if (!gScrVarPub[inst].developer
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1319,
            0,
            "%s",
            "gScrVarPub[inst].developer"))
    {
        __debugbreak();
    }
    if (!codePos)
        return (char*)"<frozen thread>";
    if (codePos == &g_EndPos)
        return (char *)"<removed thread>";
    if (gScrVarPub[inst].programBuffer && Scr_IsInOpcodeMemory(inst, codePos))
        return gScrParserPub[inst].sourceBufferLookup[Scr_GetSourceBuffer(inst, codePos - 1)].buf;
    return codePos;
}

const char *__cdecl Scr_PrevCodePosFunctionName(scriptInstance_t inst, char *codePos)
{
    unsigned int PrevSourcePos; // eax
    unsigned int bufferIndex; // [esp+0h] [ebp-8h]
    const char *startLine; // [esp+4h] [ebp-4h] BYREF

    if (!gScrVarPub[inst].developer
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1367,
            0,
            "%s",
            "gScrVarPub[inst].developer"))
    {
        __debugbreak();
    }
    if (!codePos)
        return "<frozen thread>";
    if (codePos == &g_EndPos)
        return "<removed thread>";
    if (!gScrVarPub[inst].programBuffer || !Scr_IsInOpcodeMemory(inst, codePos))
        return "<unknown>";
    bufferIndex = Scr_GetSourceBuffer(inst, codePos - 1);
    PrevSourcePos = Scr_GetPrevSourcePos(inst, codePos - 1, 0);
    Scr_GetFunctionLineNumInternal(
        gScrParserPub[inst].sourceBufferLookup[bufferIndex].sourceBuf,
        PrevSourcePos,
        &startLine);
    return startLine;
}

bool __cdecl Scr_PrevCodePosFileNameMatches(scriptInstance_t inst, char *codePos, const char *fileName)
{
    char *codePosFileName; // [esp+0h] [ebp-4h]

    if (!fileName
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp", 1422, 0, "%s", "fileName"))
    {
        __debugbreak();
    }
    if (!gScrVarPub[inst].developer
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1423,
            0,
            "%s",
            "gScrVarPub[inst].developer"))
    {
        __debugbreak();
    }
    codePosFileName = Scr_PrevCodePosFileName(inst, codePos);
    return codePosFileName && I_stristr(codePosFileName, fileName) != 0;
}

void __cdecl Scr_PrintPrevCodePosSpreadSheet(
    scriptInstance_t inst,
    int channel,
    char *codePos,
    bool summary,
    bool functionSummary)
{
    unsigned int PrevSourcePos; // eax
    char *v6; // eax
    unsigned int bufferIndex; // [esp+0h] [ebp-4h]

    if (!gScrVarPub[inst].developer
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1438,
            0,
            "%s",
            "gScrVarPub[inst].developer"))
    {
        __debugbreak();
    }
    if (codePos)
    {
        if (codePos == &g_EndPos)
        {
            Com_PrintMessage(channel, (char *)"<removed thread>\n", 0);
        }
        else if (gScrVarPub[inst].programBuffer && Scr_IsInOpcodeMemory(inst, codePos))
        {
            bufferIndex = Scr_GetSourceBuffer(inst, codePos - 1);
            if (summary)
            {
                Scr_GetPrevSourcePos(inst, codePos - 1, 0);
                Scr_PrintSourcePosSummary(inst, channel, gScrParserPub[inst].sourceBufferLookup[bufferIndex].buf);
            }
            else
            {
                PrevSourcePos = Scr_GetPrevSourcePos(inst, codePos - 1, 0);
                if (functionSummary)
                    Scr_PrintFunctionPosSpreadSheet(
                        inst,
                        channel,
                        gScrParserPub[inst].sourceBufferLookup[bufferIndex].buf,
                        gScrParserPub[inst].sourceBufferLookup[bufferIndex].sourceBuf,
                        PrevSourcePos);
                else
                    Scr_PrintSourcePosSpreadSheet(
                        inst,
                        channel,
                        gScrParserPub[inst].sourceBufferLookup[bufferIndex].buf,
                        gScrParserPub[inst].sourceBufferLookup[bufferIndex].sourceBuf,
                        PrevSourcePos);
            }
        }
        else
        {
            v6 = va("%s\n", codePos);
            Com_PrintMessage(channel, v6, 0);
        }
    }
    else
    {
        Com_PrintMessage(channel, (char*)"<frozen thread>\n", 0);
    }
}

void __cdecl Scr_PrintSourcePosSpreadSheet(
    scriptInstance_t inst,
    int channel,
    const char *filename,
    const char *buf,
    unsigned int sourcePos)
{
    char *v5; // eax
    const char *v6; // [esp+0h] [ebp-410h]
    unsigned int lineNum; // [esp+4h] [ebp-40Ch]
    char line[1024]; // [esp+8h] [ebp-408h] BYREF
    int col; // [esp+40Ch] [ebp-4h] BYREF

    if (!filename
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp", 1155, 0, "%s", "filename"))
    {
        __debugbreak();
    }
    lineNum = Scr_GetLineInfo(buf, sourcePos, &col, line);
    if (gScrParserGlob[inst].saveSourceBufferLookup)
        v6 = "(savegame)";
    else
        v6 = "";
    v5 = va("%s%s\t%d\t%s\t%d\n", filename, v6, lineNum + 1, line, col);
    Com_PrintMessage(channel, v5, 0);
}

void __cdecl Scr_PrintFunctionPosSpreadSheet(
    scriptInstance_t inst,
    int channel,
    const char *filename,
    const char *buf,
    unsigned int sourcePos)
{
    char *v5; // eax
    const char *v6; // [esp+0h] [ebp-410h]
    unsigned int lineNum; // [esp+4h] [ebp-40Ch]
    char line[1028]; // [esp+8h] [ebp-408h] BYREF

    if (!filename
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp", 1168, 0, "%s", "filename"))
    {
        __debugbreak();
    }
    lineNum = Scr_GetFunctionInfo(buf, sourcePos, line);
    if (gScrParserGlob[inst].saveSourceBufferLookup)
        v6 = "(savegame)";
    else
        v6 = "";
    v5 = va("%s%s\t%d\t%s\n", filename, v6, lineNum + 1, line);
    Com_PrintMessage(channel, v5, 0);
}

unsigned int __cdecl Scr_GetFunctionInfo(const char *buf, unsigned int sourcePos, char *line)
{
    const char *startLine; // [esp+0h] [ebp-8h] BYREF
    unsigned int lineNum; // [esp+4h] [ebp-4h]

    lineNum = Scr_GetFunctionLineNumInternal(buf, sourcePos, &startLine);
    Scr_CopyFormattedLine(line, startLine);
    return lineNum;
}

void __cdecl Scr_PrintSourcePosSummary(scriptInstance_t inst, int channel, const char *filename)
{
    char *v3; // eax
    const char *v4; // [esp+0h] [ebp-4h]

    if (!filename
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp", 1178, 0, "%s", "filename"))
    {
        __debugbreak();
    }
    if (gScrParserGlob[inst].saveSourceBufferLookup)
        v4 = "(savegame)";
    else
        v4 = "";
    v3 = va("%s%s\t\n", filename, v4);
    Com_PrintMessage(channel, v3, 0);
}

void __cdecl Scr_GetCodePos(
    scriptInstance_t inst,
    const char *codePos,
    unsigned int index,
    char *outBuf,
    unsigned int outBufLen)
{
    Scr_SourcePos_t pos; // [esp+0h] [ebp-Ch] BYREF

    if (gScrVarPub[inst].developer)
    {
        Scr_GetSourcePosOfType(inst, codePos, 4, &pos);
        Scr_GetSourcePos(inst, pos.bufferIndex, pos.sourcePos, outBuf, outBufLen);
    }
    else
    {
        if (!Scr_IsInOpcodeMemory(inst, codePos)
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
                1474,
                0,
                "%s",
                "Scr_IsInOpcodeMemory( inst, codePos )"))
        {
            __debugbreak();
        }
        Com_sprintf(outBuf, outBufLen, "@ %d", codePos - gScrVarPub[inst].programBuffer);
    }
}

void __cdecl Scr_GetFileAndLine(scriptInstance_t inst, const char *codePos, char **filename, int *linenum)
{
    unsigned int bufferIndex; // [esp+0h] [ebp-Ch]
    OpcodeLookup *opcodeLookup; // [esp+4h] [ebp-8h]
    unsigned int sourcePos; // [esp+8h] [ebp-4h]

    if (!Scr_IsInOpcodeMemory(inst, codePos)
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1489,
            0,
            "%s",
            "Scr_IsInOpcodeMemory( inst, codePos )"))
    {
        __debugbreak();
    }
    opcodeLookup = Scr_GetPrevSourcePosOpcodeLookup(inst, codePos);
    if (opcodeLookup)
    {
        sourcePos = gScrParserGlob[inst].sourcePosLookup[opcodeLookup->sourcePosIndex].sourcePos;
        bufferIndex = Scr_GetSourceBuffer(inst, codePos);
        *linenum = Scr_GetLineNum(inst, bufferIndex, sourcePos) + 1;
        *filename = gScrParserPub[inst].sourceBufferLookup[bufferIndex].buf;
    }
    else
    {
        *linenum = 0;
        *filename = (char *)"";
    }
}

void CompileError(scriptInstance_t inst, unsigned int sourcePos, const char *msg, ...)
{
    char line[1028]; // [esp+10h] [ebp-810h] BYREF
    int lineNumber; // [esp+414h] [ebp-40Ch]
    char text[1024]; // [esp+418h] [ebp-408h] BYREF
    int col; // [esp+81Ch] [ebp-4h] BYREF
    va_list va; // [esp+834h] [ebp+14h] BYREF

    va_start(va, msg);
    lineNumber = 0;
    _vsnprintf(text, 0x400u, msg, va);
    if (gScrVarPub[inst].evaluate)
    {
        if (!gScrVarPub[inst].error_message)
            gScrVarPub[inst].error_message = ::va("%s", text);
    }
    else
    {
        Monkey_GrabComPrints(1);
        Scr_IgnoreLeaks(inst);
        Scr_ShutdownAllocNode(inst);
        Com_PrintError(24, "\n");
        if (inst)
            Com_PrintError(24, "******* %s script compile error *******\n", "Client");
        else
            Com_PrintError(24, "******* %s script compile error *******\n", "Server");
        if (gScrVarPub[inst].developer && gScrParserPub[inst].sourceBuf)
        {
            Com_PrintError(24, "%s: ", text);
            Scr_PrintSourcePos(inst, 24, gScrParserPub[inst].scriptfilename, gScrParserPub[inst].sourceBuf, sourcePos);
            lineNumber = Scr_GetLineInfo(gScrParserPub[inst].sourceBuf, sourcePos, &col, line);
            Monkey_Error(0);
            if (inst)
                Com_Error(ERR_SCRIPT_DROP, " %s script compile error %s %s(%d): %s (see console for details)", "Client", text, gScrParserPub[inst].scriptfilename, lineNumber, line);
            else
                Com_Error(ERR_SCRIPT_DROP, " %s script compile error %s %s(%d): %s (see console for details)", "Server", text, gScrParserPub[0].scriptfilename, lineNumber, line);
        }
        else
        {
            Com_PrintError(24, "%s\n", text);
            line[0] = 0;
            Com_Printf(24, "************************************\n");
            Monkey_Error(0);
            if (inst)
                Com_Error(ERR_SCRIPT_DROP, " %s script compile error %s %s (see console for details)", "Client", text, line);
            else
                Com_Error(ERR_SCRIPT_DROP, " %s script compile error %s %s (see console for details)", "Server", text, line);
        }
    }
}

void __cdecl Scr_IgnoreLeaks(scriptInstance_t inst)
{
    if ( gScrStringDebugGlob[inst] )
        gScrStringDebugGlob[inst]->ignoreLeaks = 1;
    Scr_ClearScrVarDebugPub(inst);
}

void CompileError2(scriptInstance_t inst, char *codePos, const char *msg, ...)
{
    char line[1024]; // [esp+Ch] [ebp-808h] BYREF
    char text[1028]; // [esp+40Ch] [ebp-408h] BYREF
    va_list va; // [esp+828h] [ebp+14h] BYREF

    va_start(va, msg);
    if (gScrVarPub[inst].evaluate
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1894,
            0,
            "%s",
            "!gScrVarPub[inst].evaluate"))
    {
        __debugbreak();
    }
    if (!Scr_IsInOpcodeMemory(inst, codePos)
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1895,
            0,
            "%s",
            "Scr_IsInOpcodeMemory( inst, codePos )"))
    {
        __debugbreak();
    }
    Monkey_GrabComPrints(1);
    Scr_IgnoreLeaks(inst);
    Com_PrintError(24, "\n");
    if (inst)
        Com_PrintError(24, "******* %s script compile error *******\n", "Client");
    else
        Com_PrintError(24, "******* %s script compile error *******\n", "Server");
    _vsnprintf(text, 0x400u, msg, va);
    Com_PrintError(24, "%s: ", text);
    Scr_PrintPrevCodePos(inst, 24, codePos, 0);
    Com_Printf(24, "************************************\n");
    Monkey_Error(0);
    Scr_GetTextSourcePos(inst, gScrParserPub[inst].sourceBuf, codePos, line);
    if (inst)
        Com_Error(ERR_SCRIPT_DROP, "%s script compile error %s %s (see console for details)", "Client", text, line);
    else
        Com_Error(ERR_SCRIPT_DROP, "%s script compile error %s %s (see console for details)", "Server", text, line);
}

void __cdecl Scr_GetTextSourcePos(scriptInstance_t inst, const char *buf, char *codePos, char *line)
{
    unsigned int PrevSourcePos; // eax
    unsigned int bufferIndex; // [esp+0h] [ebp-8h]
    int col; // [esp+4h] [ebp-4h] BYREF

    if (gScrVarPub[inst].developer
        && codePos
        && codePos != &g_EndPos
        && gScrVarPub[inst].programBuffer
        && Scr_IsInOpcodeMemory(inst, codePos))
    {
        bufferIndex = Scr_GetSourceBuffer(inst, codePos - 1);
        PrevSourcePos = Scr_GetPrevSourcePos(inst, codePos - 1, 0);
        Scr_GetLineInfo(gScrParserPub[inst].sourceBufferLookup[bufferIndex].sourceBuf, PrevSourcePos, &col, line);
    }
    else
    {
        *line = 0;
    }
}

#include <game_sp/scr_sp_debug.h>

void __cdecl RuntimeError(
    scriptInstance_t inst,
    char *codePos,
    unsigned int index,
    const char *msg,
    const char *dialogMessage)
{
    const char *v5; // [esp+4h] [ebp-428h]
    const char *v6; // [esp+8h] [ebp-424h]
    bool v7; // [esp+Ch] [ebp-420h]
    bool abort_on_error; // [esp+13h] [ebp-419h]
    int bufferIndex; // [esp+14h] [ebp-418h]
    unsigned int lineNum; // [esp+18h] [ebp-414h]
    char line[1028]; // [esp+1Ch] [ebp-410h] BYREF
    int sourcePos; // [esp+424h] [ebp-8h]
    int col; // [esp+428h] [ebp-4h] BYREF

    if (Scr_SP_ReportRuntimeError(inst, codePos, msg))
        Scr_PrintPrevCodePos(inst, 0, codePos, index);
    if (gScrVarPub[inst].developer)
        goto LABEL_30;
    if (!Scr_IsInOpcodeMemory(inst, codePos)
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1962,
            0,
            "%s",
            "Scr_IsInOpcodeMemory( inst, codePos )"))
    {
        __debugbreak();
    }
    if (gScrVmPub[inst].terminal_error)
    {
    LABEL_30:
        if (gScrVmPub[inst].debugCode)
        {
            Com_Printf(24, "%s\n", msg);
            if (!gScrVmPub[inst].terminal_error)
                return;
            goto error;
        }
        v7 = gScrVmPub[inst].abort_on_error || gScrVmPub[inst].terminal_error;
        abort_on_error = v7;
        if (Scr_IgnoreErrors(inst) && inst != SCRIPTINSTANCE_CLIENT)
            abort_on_error = 0;
        RuntimeErrorInternal(inst, abort_on_error ? 24 : 6, codePos, index, msg);
        if (abort_on_error)
        {
        error:
            if (gScrVmPub[inst].terminal_error)
                Scr_IgnoreLeaks(inst);
            Monkey_Error(0);
            bufferIndex = Scr_GetSourceBuffer(inst, codePos - 1);
            sourcePos = Scr_GetPrevSourcePos(inst, codePos - 1, index);
            lineNum = Scr_GetLineInfo(gScrParserPub[inst].sourceBufferLookup[bufferIndex].sourceBuf, sourcePos, &col, line);
            if (dialogMessage)
                v6 = dialogMessage;
            else
                v6 = "";
            if (dialogMessage)
                v5 = "\n";
            else
                v5 = "";
            if (inst == SCRIPTINSTANCE_CLIENT)
                Com_Error(
                    (errorParm_t)(gScrVmPub[1].terminal_error + 4),
                    "%s script runtime error %s%s%s %s(%d) %s",
                    "client",
                    msg,
                    v5,
                    v6,
                    gScrParserPub[1].sourceBufferLookup[bufferIndex].buf,
                    lineNum,
                    line);
            else
                Com_Error(
                    (errorParm_t)(gScrVmPub[inst].terminal_error + 4),
                    "%s script runtime error %s%s%s %s(%d) %s",
                    "server",
                    msg,
                    v5,
                    v6,
                    gScrParserPub[inst].sourceBufferLookup[bufferIndex].buf,
                    lineNum,
                    line);
        }
    }
}

void __cdecl RuntimeErrorInternal(
    scriptInstance_t inst,
    int channel,
    char *codePos,
    unsigned int index,
    const char *msg)
{
    int i; // [esp+4h] [ebp-4h]

    if (!Scr_IsInOpcodeMemory(inst, codePos)
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\clientscript\\cscr_parser.cpp",
            1924,
            0,
            "%s",
            "Scr_IsInOpcodeMemory( inst, codePos )"))
    {
        __debugbreak();
    }
    Monkey_GrabComPrints(1);
    Com_PrintError(channel, "\n******* script runtime error *******\n%s: ", msg);
    Scr_PrintPrevCodePos(inst, channel, codePos, index);
    if (gScrVmPub[inst].function_count)
    {
        for (i = gScrVmPub[inst].function_count - 1; i >= 1; --i)
        {
            Com_PrintError(channel, "called from:\n");
            Scr_PrintPrevCodePos(
                inst,
                0,
                (char *)gScrVmPub[inst].function_frame_start[i].fs.pos,
                gScrVmPub[inst].function_frame_start[i].fs.localId == 0);
        }
        Com_PrintError(channel, "started from:\n");
        Scr_PrintPrevCodePos(inst, 0, (char *)gScrVmPub[inst].function_frame_start[0].fs.pos, 1u);
    }
    Com_PrintError(channel, "************************************\n");
}

void __cdecl Scr_SetLoadedImpureScript(bool loadedImpureScript)
{
    g_loadedImpureScript = loadedImpureScript;
}

