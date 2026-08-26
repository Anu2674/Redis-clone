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

// ===== SORTED SET COMMANDS =====

// ZADD: Add member(s) to sorted set with score
int Store::ZAdd(const std::string& key, double score, const std::string& member) {
    std::unique_lock<std::shared_mutex> lock(mu);

    // Get or create sorted set
    if (zsets.find(key) == zsets.end()) {
        zsets[key] = std::make_shared<SortedSet>();
    }
    auto zset = zsets[key];

    // Check if member already exists
    bool isNew = zset->memberScores.find(member) == zset->memberScores.end();

    if (!isNew) {
        // Remove old score entry
        double oldScore = zset->memberScores[member];
        zset->scoreToMembers[oldScore].erase(member);
        if (zset->scoreToMembers[oldScore].empty()) {
            zset->scoreToMembers.erase(oldScore);
        }
    }

    // Add new score entry
    zset->scoreToMembers[score].insert(member);
    zset->memberScores[member] = score;

    return isNew ? 1 : 0;
}

// ZRANGE: Get members by index range, optionally with scores
std::vector<std::string> Store::ZRange(const std::string& key, int start, int stop, bool withScores) {
    std::shared_lock<std::shared_mutex> lock(mu);

    std::vector<std::string> result;

    if (zsets.find(key) == zsets.end()) {
        return result;  // Empty set
    }

    auto zset = zsets[key];
    int size = zset->memberScores.size();

    // Handle negative indices
    if (start < 0) start += size;
    if (stop < 0) stop += size;

    // Clamp to valid range
    if (start < 0) start = 0;
    if (stop >= size) stop = size - 1;
    if (start > stop) return result;

    int idx = 0;
    for (auto& [score, members] : zset->scoreToMembers) {
        for (const auto& member : members) {
            if (idx >= start && idx <= stop) {
                result.push_back(member);
                if (withScores) {
                    result.push_back(std::to_string((long long)score));
                }
            }
            idx++;
            if (idx > stop) break;
        }
        if (idx > stop) break;
    }

    return result;
}

// ZSCORE: Get score of member
std::pair<double, bool> Store::ZScore(const std::string& key, const std::string& member) {
    std::shared_lock<std::shared_mutex> lock(mu);

    if (zsets.find(key) == zsets.end()) {
        return {0.0, false};
    }

    auto zset = zsets[key];
    if (zset->memberScores.find(member) == zset->memberScores.end()) {
        return {0.0, false};
    }

    return {zset->memberScores[member], true};
}

// ZCARD: Get number of members in sorted set
int Store::ZCard(const std::string& key) {
    std::shared_lock<std::shared_mutex> lock(mu);

    if (zsets.find(key) == zsets.end()) {
        return 0;
    }

    return zsets[key]->memberScores.size();
}

// ZCOUNT: Count members in score range
int Store::ZCount(const std::string& key, double min, double max) {
    std::shared_lock<std::shared_mutex> lock(mu);

    if (zsets.find(key) == zsets.end()) {
        return 0;
    }

    auto zset = zsets[key];
    int count = 0;

    for (auto& [score, members] : zset->scoreToMembers) {
        if (score >= min && score <= max) {
            count += members.size();
        }
    }

    return count;
}

// ZREM: Remove member from sorted set
int Store::ZRem(const std::string& key, const std::string& member) {
    std::unique_lock<std::shared_mutex> lock(mu);

    if (zsets.find(key) == zsets.end()) {
        return 0;
    }

    auto zset = zsets[key];
    if (zset->memberScores.find(member) == zset->memberScores.end()) {
        return 0;
    }

    // Remove from both maps
    double score = zset->memberScores[member];
    zset->memberScores.erase(member);
    zset->scoreToMembers[score].erase(member);

    if (zset->scoreToMembers[score].empty()) {
        zset->scoreToMembers.erase(score);
    }

    // Clean up empty sorted set
    if (zset->memberScores.empty()) {
        zsets.erase(key);
    }

    return 1;
}

// ===== STREAM COMMANDS =====

// XADD: Add entry to stream with auto-generated ID
std::string Store::XAdd(const std::string& key, const std::vector<std::string>& data) {
    std::unique_lock<std::shared_mutex> lock(mu);

    // Get or create stream
    if (streams.find(key) == streams.end()) {
        streams[key] = std::make_shared<Stream>();
    }
    auto stream = streams[key];

    // Generate ID: timestamp-sequence
    auto now = std::chrono::system_clock::now();
    auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count();

    if (timestamp <= stream->lastTimestamp) {
        timestamp = stream->lastTimestamp;
        stream->lastSequence++;
    } else {
        stream->lastTimestamp = timestamp;
        stream->lastSequence = 0;
    }

    std::string id = std::to_string(timestamp) + "-" + std::to_string(stream->lastSequence);

    // Add entry
    StreamEntry entry;
    entry.id = id;
    entry.data = data;
    stream->entries.push_back(entry);

    return id;
}

// XLEN: Get stream length
int Store::XLen(const std::string& key) {
    std::shared_lock<std::shared_mutex> lock(mu);

    if (streams.find(key) == streams.end()) {
        return 0;
    }

    return streams[key]->entries.size();
}

// XRANGE: Get entries in index range
std::vector<std::string> Store::XRange(const std::string& key, int start, int stop) {
    std::shared_lock<std::shared_mutex> lock(mu);

    std::vector<std::string> result;

    if (streams.find(key) == streams.end()) {
        return result;
    }

    auto stream = streams[key];
    int size = stream->entries.size();

    // Handle negative indices
    if (start < 0) start += size;
    if (stop < 0) stop += size;

    // Clamp to valid range
    if (start < 0) start = 0;
    if (stop >= size) stop = size - 1;
    if (start > stop) return result;

    for (int i = start; i <= stop && i < size; i++) {
        result.push_back(stream->entries[i].id);
        for (const auto& field : stream->entries[i].data) {
            result.push_back(field);
        }
    }

    return result;
}
