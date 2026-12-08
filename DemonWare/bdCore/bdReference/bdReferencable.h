#pragma once

#include <Windows.h>

// Counted pointer to a bdReferencable object.
template <typename T>
struct bdReference
{
    // Referenced object or null.
    T *m_ptr;

    // Drops the current object and takes a counted reference to the object of other.
    const bdReference<T> *operator=(const bdReference<T> &other)
    {
        if (&other != this)
            assign(other.m_ptr);
        return this;
    }

    // Drops the current object and takes a counted reference to ptr.
    bdReference &operator=(T *ptr)
    {
        if (m_ptr != ptr)
            assign(ptr);
        return *this;
    }

private:
    // Destroys the current object when its count reaches zero and references ptr.
    void assign(T *ptr)
    {
        if (ptr)
            InterlockedIncrement(&ptr->m_refCount);
        T *old = m_ptr;
        m_ptr = ptr;
        if (old && InterlockedDecrement(&old->m_refCount) == 0)
            old->~T();
    }
};

// Base of objects held by bdReference.
struct bdReferencable
{
    // Number of bdReference objects that hold this object.
    volatile unsigned int m_refCount;

    // Destroys the object.
    virtual ~bdReferencable() = default;
};
