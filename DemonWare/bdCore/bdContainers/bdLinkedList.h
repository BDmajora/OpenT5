#pragma once

#include <DemonWare/bdCore/bdMemory/bdMemory.h>
#include <DemonWare/bdCore/bdReference/bdReferencable.h>

// Doubly linked list of counted references to T with nodes from bdMemory.
template <typename T>
struct bdLinkedList
{
    // List entry holding one counted reference.
    struct Node
    {
        // Counted reference stored in the node.
        bdReference<T> m_value;
        // Following node or null.
        Node *m_next;
        // Preceding node or null.
        Node *m_prev;
    };

    // First node or null.
    Node *m_head;
    // Last node or null.
    Node *m_tail;
    // Number of nodes.
    unsigned int m_size;

    // Creates an empty list.
    inline bdLinkedList()
        : m_head(nullptr)
        , m_tail(nullptr)
        , m_size(0)
    {
    }

    // Prevents copying a list that owns its nodes.
    bdLinkedList(const bdLinkedList &) = delete;
    // Prevents assigning a list that owns its nodes.
    bdLinkedList &operator=(const bdLinkedList &) = delete;

    // Releases every node.
    inline ~bdLinkedList()
    {
        clear();
    }

    // Unlinks and releases the node in slot and stores its successor in slot and returns slot.
    inline Node **removeAt(Node **slot)
    {
        if (!slot || !*slot)
            return slot;
        Node *node = *slot;
        *slot = node->m_next;
        if (node->m_prev)
            node->m_prev->m_next = node->m_next;
        else
            m_head = node->m_next;
        if (node->m_next)
            node->m_next->m_prev = node->m_prev;
        else
            m_tail = node->m_prev;
        releaseNode(node);
        --m_size;
        return slot;
    }

    // Inserts a copy of value after the node after or at the tail when after is null and returns the new node or null.
    inline Node *insertAfter(Node *after, const bdReference<T> *value)
    {
        Node *node = static_cast<Node *>(bdMemory::allocate(sizeof(Node)));
        if (!node)
            return nullptr;
        node->m_value.m_ptr = nullptr;
        if (value)
            node->m_value = *value;
        Node *prev = after ? after : m_tail;
        node->m_prev = prev;
        node->m_next = prev ? prev->m_next : nullptr;
        if (prev)
            prev->m_next = node;
        else
            m_head = node;
        if (node->m_next)
            node->m_next->m_prev = node;
        else
            m_tail = node;
        ++m_size;
        return node;
    }

    // Releases every node and returns the number released.
    inline int clear()
    {
        int released = 0;
        while (m_head)
        {
            Node *next = m_head->m_next;
            releaseNode(m_head);
            m_head = next;
            ++released;
        }
        m_tail = nullptr;
        m_size = 0;
        return released;
    }

private:
    // Drops the reference of node and frees it.
    static void releaseNode(Node *node)
    {
        node->m_value = static_cast<T *>(nullptr);
        bdMemory::deallocate(node);
    }
};

LAYOUT32_ASSERT(sizeof(bdLinkedList<void *>) == 0x0C, "bdLinkedList size mismatch");
