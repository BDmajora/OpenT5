#pragma once
#include <xanim/dobj.h>

DObj *__cdecl Com_GetServerDObj(unsigned int handle);
DObj *__cdecl Com_ClientDObjCreate(
                DObjModel_s *dobjModels,
                unsigned __int16 numModels,
                XAnimTree_s *tree,
                unsigned int handle,
                int localClientNum);
int __cdecl Com_GetFreeDObjIndex();
void __cdecl Com_ClientDObjClearAllSkel();
DObj *__cdecl Com_ServerDObjCreate(
                DObjModel_s *dobjModels,
                unsigned __int16 numModels,
                XAnimTree_s *tree,
                unsigned int handle);
void __cdecl Com_SafeClientDObjFree(unsigned int handle, int localClientNum);
void __cdecl Com_SafeServerDObjFree(unsigned int handle);
void __cdecl Com_InitDObj();
void __cdecl Com_ShutdownDObj();
void __cdecl DB_SaveDObjs();
void __cdecl DB_LoadDObjs();
DObj *__cdecl Com_GetClientDObj(unsigned int handle, int localClientNum);

// One DObj per slot, 3072 slots. The retail slot was 31 dwords (0x7C bytes) because that is the 32-bit sizeof(DObj); with 8-byte
// pointers inside DObj the native object is larger, and DObjCreateExt wrote each one over the start of the next slot.
constexpr size_t DOBJ_SLOT_DWORDS = (sizeof(DObj) + 7) / 8 * 2; // a multiple of 8 bytes, so every slot is aligned for a DObj
alignas(16) extern unsigned int objBuf[3072][DOBJ_SLOT_DWORDS];