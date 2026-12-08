#pragma once

#include <cstdint>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

struct PhysObjUserData;

class PhysObjectIds
{
public:
    int32_t Insert(PhysObjUserData *object)
    {
        std::unique_lock lock(m_mutex);
        if (!object || m_next > std::numeric_limits<int32_t>::max())
            return 0;
        const auto id = static_cast<int32_t>(m_next);
        m_objects.emplace(id, object);
        ++m_next;
        return id;
    }

    PhysObjUserData *Find(int32_t id) const
    {
        std::shared_lock lock(m_mutex);
        const auto entry = m_objects.find(id);
        return entry == m_objects.end() ? nullptr : entry->second;
    }

    void Erase(int32_t id)
    {
        std::unique_lock lock(m_mutex);
        m_objects.erase(id);
    }

private:
    mutable std::shared_mutex m_mutex;
    std::unordered_map<int32_t, PhysObjUserData *> m_objects;
    uint32_t m_next = 1;
};
