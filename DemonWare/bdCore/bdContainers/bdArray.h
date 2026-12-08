#pragma once

#include <cstdint>
#include <new>
#include <utility>

#include <DemonWare/bdCore/bdMemory/bdMemory.h>

// Growable array of T stored in a block from bdMemory.
template <typename T>
struct bdArray
{
    // Element storage or null.
    T *m_data;
    // Number of elements the storage holds.
    unsigned int m_capacity;
    // Number of constructed elements.
    unsigned int m_size;

    // Creates an empty array without storage.
    bdArray()
        : m_data(nullptr)
        , m_capacity(0)
        , m_size(0)
    {
    }

    // Creates a copy of other with the same capacity or an empty array when storage runs out.
    bdArray(const bdArray &other)
        : m_data(uninitializedCopy(other))
        , m_capacity(m_data ? other.m_capacity : 0)
        , m_size(m_data ? other.m_size : 0)
    {
    }

    // Destroys every element and releases the storage.
    ~bdArray()
    {
        clear();
    }

    // Destroys every element and releases the storage and returns this.
    inline std::intptr_t clear()
    {
        destroyRange(m_data, 0, m_size);
        bdMemory::deallocate(m_data);
        m_data = nullptr;
        m_capacity = 0;
        m_size = 0;
        return reinterpret_cast<std::intptr_t>(this);
    }

    // Shrinks the storage by at least half when it is more than four times the size and returns this.
    inline std::intptr_t decreaseCapacity(unsigned int amount)
    {
        if (m_capacity <= 4ull * m_size)
            return reinterpret_cast<std::intptr_t>(this);
        const unsigned int spare = m_capacity - m_size;
        const unsigned int reduce = amount <= spare ? amount : spare;
        const unsigned int delta = reduce <= (m_capacity >> 1) ? (m_capacity >> 1) : reduce;
        if (delta)
            relocate(m_capacity - delta);
        return reinterpret_cast<std::intptr_t>(this);
    }

    // Grows the storage by the larger of amount and the current capacity and returns this.
    inline std::intptr_t increaseCapacity(unsigned int amount)
    {
        const unsigned int grow = amount <= m_capacity ? m_capacity : amount;
        if (grow && grow <= maxCapacity() - m_capacity)
            relocate(m_capacity + grow);
        return reinterpret_cast<std::intptr_t>(this);
    }

    // Replaces the elements with copies of the elements of rhs and returns the new size.
    inline std::intptr_t operator=(const bdArray &rhs)
    {
        if (this == &rhs)
            return m_size;
        const unsigned int rhsSize = rhs.m_size;
        if (rhsSize <= m_capacity)
        {
            const unsigned int common = rhsSize <= m_size ? rhsSize : m_size;
            for (unsigned int i = 0; i < common; ++i)
                m_data[i] = rhs.m_data[i];
            for (unsigned int i = common; i < rhsSize; ++i)
                new (&m_data[i]) T(rhs.m_data[i]);
            destroyRange(m_data, rhsSize, m_size);
            m_size = rhsSize;
            decreaseCapacity(0);
            return m_size;
        }
        T *copy = uninitializedCopy(rhs);
        if (!copy)
            return m_size;
        clear();
        m_data = copy;
        m_capacity = rhs.m_capacity;
        m_size = rhsSize;
        return m_size;
    }

    // Appends a copy of value and returns the new size or the old size when storage runs out.
    inline int pushBack(const T *value)
    {
        if (!value)
            return static_cast<int>(m_size);
        if (m_size < m_capacity)
        {
            new (&m_data[m_size]) T(*value);
            return static_cast<int>(++m_size);
        }
        T saved(*value);
        increaseCapacity(1);
        if (m_size == m_capacity)
            return static_cast<int>(m_size);
        new (&m_data[m_size]) T(std::move(saved));
        return static_cast<int>(++m_size);
    }

    // Returns storage with the capacity of src holding copies of its elements or null when it has none.
    static inline T *uninitializedCopy(const bdArray &src)
    {
        if (!src.m_capacity || src.m_capacity > maxCapacity())
            return nullptr;
        T *out = static_cast<T *>(bdMemory::allocate(static_cast<unsigned int>(sizeof(T) * src.m_capacity)));
        if (!out)
            return nullptr;
        for (unsigned int i = 0; i < src.m_size; ++i)
            new (&out[i]) T(src.m_data[i]);
        return out;
    }

private:
    // Returns the largest capacity whose byte size fits in an unsigned int.
    static constexpr unsigned int maxCapacity()
    {
        return static_cast<unsigned int>(0xFFFFFFFFu / sizeof(T));
    }

    // Destroys the elements of data from first up to last.
    static void destroyRange(T *data, unsigned int first, unsigned int last)
    {
        for (unsigned int i = first; i < last; ++i)
            data[i].~T();
    }

    // Moves the elements into new storage of capacity elements and keeps the old storage when allocation fails.
    void relocate(unsigned int capacity)
    {
        T *fresh = nullptr;
        if (capacity)
        {
            fresh = static_cast<T *>(bdMemory::allocate(static_cast<unsigned int>(sizeof(T) * capacity)));
            if (!fresh)
                return;
            for (unsigned int i = 0; i < m_size; ++i)
                new (&fresh[i]) T(std::move(m_data[i]));
        }
        destroyRange(m_data, 0, m_size);
        bdMemory::deallocate(m_data);
        m_data = fresh;
        m_capacity = capacity;
    }
};
