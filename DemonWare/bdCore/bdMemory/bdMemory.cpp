#include "bdMemory.h"
#include <cstddef>
#include <DemonWare/bdCore/bdThread/bdMutex.h>

// Lock around the installed allocation functions.
static bdMutex g_MemoryThreadLock;

void(__cdecl *bdMemory::m_deallocateFunc)(void *) = NULL;
void *(__cdecl *bdMemory::m_allocateFunc)(unsigned int) = NULL;
void *(__cdecl *bdMemory::m_reallocateFunc)(void *, unsigned int) = NULL;
void *(__cdecl *bdMemory::m_alignedAllocateFunc)(unsigned int, unsigned int) = NULL;
void(__cdecl *bdMemory::m_alignedDeallocateFunc)(void *) = NULL;
void *(__cdecl *bdMemory::m_alignedReallocateFunc)(void *, unsigned int, unsigned int) = NULL;

// Returns a block from the installed allocator or null when none is installed.
void *__cdecl bdMemory::allocate(unsigned int size)
{
    if (!m_allocateFunc)
        return NULL;
    g_MemoryThreadLock.lock();
    void *block = m_allocateFunc(size);
    g_MemoryThreadLock.unlock();
    return block;
}

// Releases a block through the installed deallocator and ignores null blocks.
void __cdecl bdMemory::deallocate(void *block)
{
    if (!block || !m_deallocateFunc)
        return;
    g_MemoryThreadLock.lock();
    m_deallocateFunc(block);
    g_MemoryThreadLock.unlock();
}

// Resizes a block through the installed reallocator or returns null when none is installed.
void *__cdecl bdMemory::reallocate(void *block, unsigned int size)
{
    if (!m_reallocateFunc)
        return NULL;
    g_MemoryThreadLock.lock();
    void *resized = m_reallocateFunc(block, size);
    g_MemoryThreadLock.unlock();
    return resized;
}

// Stores the aligned allocation function.
void __cdecl bdMemory::setAlignedAllocateFunc(void *(__cdecl *const func)(unsigned int, unsigned int))
{
    m_alignedAllocateFunc = func;
}

// Stores the aligned deallocation function.
void __cdecl bdMemory::setAlignedDeallocateFunc(void(__cdecl *const func)(void *))
{
    m_alignedDeallocateFunc = func;
}

// Stores the aligned reallocation function.
void __cdecl bdMemory::setAlignedReallocateFunc(void *(__cdecl *const func)(void *, unsigned int, unsigned int))
{
    m_alignedReallocateFunc = func;
}

// Stores the allocation function.
void __cdecl bdMemory::setAllocateFunc(void *(__cdecl *const func)(unsigned int))
{
    m_allocateFunc = func;
}

// Stores the deallocation function.
void __cdecl bdMemory::setDeallocateFunc(void(__cdecl *const func)(void *))
{
    m_deallocateFunc = func;
}

// Stores the reallocation function.
void __cdecl bdMemory::setReallocateFunc(void *(__cdecl *const func)(void *, unsigned int))
{
    m_reallocateFunc = func;
}
