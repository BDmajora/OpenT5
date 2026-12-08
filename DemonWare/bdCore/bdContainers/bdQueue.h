#pragma once

#include "bdLinkedList.h"

// First in first out queue of counted references to T.
template <typename T>
struct bdQueue
{
    // Node list ordered from front to back.
    bdLinkedList<T> m_list;

    // Creates an empty queue.
    inline bdQueue() = default;

    // Returns the number of queued references.
    inline unsigned int size() const
    {
        return m_list.m_size;
    }

    // Returns whether the queue holds no references.
    inline bool empty() const
    {
        return m_list.m_size == 0;
    }

    // Releases every queued reference.
    inline void clear()
    {
        m_list.clear();
    }
};

LAYOUT32_ASSERT(sizeof(bdQueue<void *>) == 0x0C, "bdQueue size mismatch");
