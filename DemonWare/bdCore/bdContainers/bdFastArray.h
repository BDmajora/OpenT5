#pragma once

#include <cstring>
#include <cstdint>

#include <DemonWare/bdCore/bdMemory/bdMemory.h>

// Growable array of trivially copyable elements in bdMemory blocks.
template <typename T>
struct bdFastArray
{
    // Element storage.
    T *m_data;
    // Number of elements the storage holds.
    unsigned int m_capacity;
    // Number of elements in use.
    unsigned int m_size;

    // Creates an empty array.
    inline bdFastArray()
        : m_data(nullptr)
        , m_capacity(0)
        , m_size(0)
    {
    }

    // Releases the storage.
    inline ~bdFastArray()
    {
        bdMemory::deallocate(m_data);
        m_data = nullptr;
        m_capacity = 0;
        m_size = 0;
    }

    // Grows the storage by at least additional elements and at least doubles it and returns the new capacity.
    // Returns the old capacity and keeps the elements when the new size overflows or the allocation fails.
    inline unsigned int increaseCapacity(unsigned int additional)
    {
        const unsigned int grow = additional <= m_capacity ? m_capacity : additional;
        if (grow > UINT32_MAX - m_capacity)
            return m_capacity;
        const unsigned int newCapacity = grow + m_capacity;
        if (!newCapacity)
            return m_capacity;
        if (newCapacity > UINT32_MAX / sizeof(T))
            return m_capacity;
        T *newData = static_cast<T *>(bdMemory::allocate(static_cast<unsigned int>(newCapacity * sizeof(T))));
        if (!newData)
            return m_capacity;
        if (m_size)
            std::memcpy(newData, m_data, m_size * sizeof(T));
        bdMemory::deallocate(m_data);
        m_data = newData;
        m_capacity = newCapacity;
        return newCapacity;
    }

    // Stores value at index and extends the size to cover index.
    // Leaves the array unchanged when the storage cannot grow to index.
    inline T setGrow(unsigned int index, const T &value)
    {
        if (index >= m_size)
        {
            if (index == UINT32_MAX)
                return value;
            if (m_capacity < index + 1)
                increaseCapacity(index + 1 - m_capacity);
            if (m_capacity < index + 1)
                return value;
            m_size = index + 1;
        }
        m_data[index] = value;
        return value;
    }

    // Appends count elements from src.
    // Leaves the array unchanged when src is null with a nonzero count or the storage cannot grow.
    inline bdFastArray *pushBack(const T *src, unsigned int count)
    {
        if (!count)
            return this;
        if (!src || count > UINT32_MAX - m_size)
            return this;
        const unsigned int newSize = m_size + count;
        if (m_capacity < newSize)
            increaseCapacity(newSize - m_capacity);
        if (m_capacity < newSize)
            return this;
        std::memcpy(m_data + m_size, src, count * sizeof(T));
        m_size = newSize;
        return this;
    }

    // Removes every element and keeps the storage.
    inline void clear()
    {
        m_size = 0;
    }

    // Returns the element at i.
    inline T &operator[](unsigned int i)
    {
        return m_data[i];
    }

    // Returns the element at i.
    inline const T &operator[](unsigned int i) const
    {
        return m_data[i];
    }
};
