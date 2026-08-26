#ifndef STORE_H
#define STORE_H

#include <string>
#include <unordered_map>
#include <memory>
#include <shared_mutex>
#include <chrono>
#include <vector>
#include <list>

// Entry represents a stored key-value pair with optional expiration
struct Entry {
    std::string value;
    std::chrono::system_clock::time_point expirationTime;
    size_t memorySize;

    Entry(const std::string& v)
        : value(v), expirationTime(std::chrono::system_clock::time_point::min()),
          memorySize(v.length()) {}
};

// LRU Node for doubly-linked list ordering (O(1) access)
struct LRUNode {
    std::string key;
    std::shared_ptr<Entry> entry;
};

// TransactionState - per-connection state for MULTI/EXEC transactions
struct TransactionState {
    bool inTransaction = false;
    std::vector<std::vector<std::string>> queuedCommands;
};

// Store is a thread-safe in-memory key-value store with O(1) LRU eviction
// Uses std::shared_mutex for RWMutex-like behavior (multiple readers, single writer)
// Uses doubly-linked list + hash map for O(1) LRU: move-to-front on access, evict from back
class Store {
private:
    // O(1) LRU: hash map for key lookup + doubly-linked list for ordering
    std::unordered_map<std::string, std::list<LRUNode>::iterator> keyIndex;
    std::list<LRUNode> lruList;  // Most recent at front, least recent at back

    size_t totalMemoryUsed = 0;
    size_t maxMemory = 0;  // 0 = unlimited

    mutable std::shared_mutex mu;

public:
    Store() = default;
    ~Store() = default;

    // ===== CONFIGURATION =====
    void SetMaxMemory(size_t bytes) { maxMemory = bytes; }
    size_t GetMaxMemory() const { return maxMemory; }
    size_t GetMemoryUsed() const { return totalMemoryUsed; }

    // ===== STRING COMMANDS =====
    // Set stores a key-value pair (exclusive lock - writer)
    void Set(const std::string& key, const std::string& value);

    // SetWithExpire stores a key-value pair with expiration
    void SetWithExpire(const std::string& key, const std::string& value, int expirationSeconds);

    // Get retrieves a value (shared lock - reader)
    // Returns (value, found) pair
    std::pair<std::string, bool> Get(const std::string& key);

    // Delete removes a key
    bool Delete(const std::string& key);

    // Expire sets an expiration time on an existing key
    bool Expire(const std::string& key, int expirationSeconds);

    // TTL returns time-to-live in seconds
    // Returns: positive = seconds remaining, -1 = no expiration, -2 = key doesn't exist
    int TTL(const std::string& key);

    // Size returns the number of keys in the store
    int Size() const;

    // FlushDB clears all data
    void FlushDB();

    // StartExpirationSweeper starts background cleanup thread
    void StartExpirationSweeper(int intervalSeconds);

    // getMutex exposes the mutex for transaction handling (MULTI/EXEC)
    std::shared_mutex& getMutex() { return mu; }

private:
    void SweepExpiredKeys();
    bool IsExpired(const std::shared_ptr<Entry>& entry);
    void MoveToFront(std::list<LRUNode>::iterator node);
    void EvictLRU();
};

#endif // STORE_H
