#include "store.h"
#include <iostream>
#include <thread>
#include <chrono>
#include <mutex>
#include <shared_mutex>

// MoveToFront: O(1) move node to front (most recent)
void Store::MoveToFront(std::list<LRUNode>::iterator node) {
    if (node == lruList.begin()) {
        return;  // Already at front
    }
    LRUNode temp = *node;
    lruList.erase(node);
    lruList.push_front(temp);
}

// EvictLRU: O(1) remove least recently used (back of list)
void Store::EvictLRU() {
    if (lruList.empty()) {
        return;
    }
    const auto& lruKey = lruList.back().key;
    const auto& lruEntry = lruList.back().entry;

    totalMemoryUsed -= lruEntry->memorySize;
    keyIndex.erase(lruKey);
    lruList.pop_back();
}

// Set stores a key-value pair with O(1) LRU management
void Store::Set(const std::string& key, const std::string& value) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto entry = std::make_shared<Entry>(value);

    // If key exists, update in-place
    auto it = keyIndex.find(key);
    if (it != keyIndex.end()) {
        auto nodeIt = it->second;
        totalMemoryUsed -= nodeIt->entry->memorySize;
        nodeIt->entry = entry;
        totalMemoryUsed += entry->memorySize;
        MoveToFront(nodeIt);
    } else {
        // New key: add to front
        lruList.push_front({key, entry});
        keyIndex[key] = lruList.begin();
        totalMemoryUsed += entry->memorySize;
    }

    // Evict if over maxMemory
    while (maxMemory > 0 && totalMemoryUsed > maxMemory && !lruList.empty()) {
        EvictLRU();
    }
}

// SetWithExpire stores with expiration and O(1) LRU
void Store::SetWithExpire(const std::string& key, const std::string& value,
                         int expirationSeconds) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto entry = std::make_shared<Entry>(value);
    if (expirationSeconds > 0) {
        entry->expirationTime = std::chrono::system_clock::now() +
                               std::chrono::seconds(expirationSeconds);
    }

    auto it = keyIndex.find(key);
    if (it != keyIndex.end()) {
        auto nodeIt = it->second;
        totalMemoryUsed -= nodeIt->entry->memorySize;
        nodeIt->entry = entry;
        totalMemoryUsed += entry->memorySize;
        MoveToFront(nodeIt);
    } else {
        lruList.push_front({key, entry});
        keyIndex[key] = lruList.begin();
        totalMemoryUsed += entry->memorySize;
    }

    // Evict if over maxMemory
    while (maxMemory > 0 && totalMemoryUsed > maxMemory && !lruList.empty()) {
        EvictLRU();
    }
}

// Get retrieves value with O(1) LRU update (move-to-front)
std::pair<std::string, bool> Store::Get(const std::string& key) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto it = keyIndex.find(key);
    if (it == keyIndex.end()) {
        return {"", false};
    }

    auto nodeIt = it->second;
    const auto& entry = nodeIt->entry;

    // Check if expired (lazy deletion)
    if (IsExpired(entry)) {
        totalMemoryUsed -= entry->memorySize;
        keyIndex.erase(it);
        lruList.erase(nodeIt);
        return {"", false};
    }

    // Move to front: O(1) in our doubly-linked list
    MoveToFront(nodeIt);

    std::string value = entry->value;
    return {value, true};
}

// Delete removes a key: O(1) operation
bool Store::Delete(const std::string& key) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto it = keyIndex.find(key);
    if (it == keyIndex.end()) {
        return false;
    }

    auto nodeIt = it->second;
    totalMemoryUsed -= nodeIt->entry->memorySize;
    keyIndex.erase(it);
    lruList.erase(nodeIt);
    return true;
}

// Expire sets expiration on existing key
bool Store::Expire(const std::string& key, int expirationSeconds) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto it = keyIndex.find(key);
    if (it == keyIndex.end()) {
        return false;
    }

    it->second->entry->expirationTime = std::chrono::system_clock::now() +
                                        std::chrono::seconds(expirationSeconds);
    return true;
}

// TTL returns time-to-live in seconds
int Store::TTL(const std::string& key) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto it = keyIndex.find(key);
    if (it == keyIndex.end()) {
        return -2;  // Key doesn't exist
    }

    const auto& entry = it->second->entry;

    if (entry->expirationTime == std::chrono::system_clock::time_point::min()) {
        return -1;  // No expiration
    }

    auto now = std::chrono::system_clock::now();
    if (now >= entry->expirationTime) {
        return -2;  // Already expired
    }

    auto remaining = std::chrono::duration_cast<std::chrono::seconds>(
        entry->expirationTime - now);
    return static_cast<int>(remaining.count());
}

// Size returns number of keys
int Store::Size() const {
    std::shared_lock<std::shared_mutex> lock(mu);
    return keyIndex.size();
}

// FlushDB clears all data
void Store::FlushDB() {
    std::unique_lock<std::shared_mutex> lock(mu);
    keyIndex.clear();
    lruList.clear();
    totalMemoryUsed = 0;
}

// StartExpirationSweeper starts background cleanup
void Store::StartExpirationSweeper(int intervalSeconds) {
    std::thread sweeper([this, intervalSeconds]() {
        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(intervalSeconds));
            SweepExpiredKeys();
        }
    });
    sweeper.detach();
}

// SweepExpiredKeys scans and deletes expired keys: O(n) but runs in background
void Store::SweepExpiredKeys() {
    std::unique_lock<std::shared_mutex> lock(mu);

    for (auto it = lruList.begin(); it != lruList.end(); ) {
        if (IsExpired(it->entry)) {
            totalMemoryUsed -= it->entry->memorySize;
            keyIndex.erase(it->key);
            it = lruList.erase(it);
        } else {
            ++it;
        }
    }
}

// IsExpired checks if entry is expired
bool Store::IsExpired(const std::shared_ptr<Entry>& entry) {
    if (entry->expirationTime == std::chrono::system_clock::time_point::min()) {
        return false;  // No expiration
    }
    return std::chrono::system_clock::now() >= entry->expirationTime;
}
