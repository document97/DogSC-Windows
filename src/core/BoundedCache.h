// Adapted from RecorderCore/BoundedMemoizationCache.swift. MIT; see LICENSE.
#pragma once
#include <algorithm>
#include <condition_variable>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <vector>
namespace dogsc {
template <class Key, class Value> class BoundedCache {
  public:
    explicit BoundedCache(size_t capacity) : m_capacity(std::max(capacity, size_t(1))) {}
    template <class Builder> std::optional<Value> valueIfBuilt(const Key &key, Builder build) {
        {
            std::unique_lock lock(m_mutex);
            for (;;) {
                if (auto it = m_values.find(key); it != m_values.end()) {
                    touch(key);
                    return it->second;
                }
                if (m_building.insert(key).second)
                    break;
                m_condition.wait(lock);
            }
        }
        std::optional<Value> created;
        try {
            created = build();
        } catch (...) {
            finish(key, std::nullopt);
            throw;
        }
        return finish(key, std::move(created));
    }
    template <class Builder> Value value(const Key &key, Builder build) {
        return *valueIfBuilt(key, [&] { return std::optional<Value>{build()}; });
    }
    size_t count() const {
        std::lock_guard lock(m_mutex);
        return m_values.size();
    }

  private:
    void touch(const Key &key) {
        m_recency.erase(std::remove(m_recency.begin(), m_recency.end(), key), m_recency.end());
        m_recency.push_back(key);
    }
    std::optional<Value> finish(const Key &key, std::optional<Value> created) {
        std::lock_guard lock(m_mutex);
        if (created) {
            m_values.insert_or_assign(key, *created);
            touch(key);
            while (m_recency.size() > m_capacity) {
                m_values.erase(m_recency.front());
                m_recency.erase(m_recency.begin());
            }
        }
        m_building.erase(key);
        m_condition.notify_all();
        return created;
    }
    size_t m_capacity;
    mutable std::mutex m_mutex;
    std::condition_variable m_condition;
    std::map<Key, Value> m_values;
    std::set<Key> m_building;
    std::vector<Key> m_recency;
};
} // namespace dogsc
