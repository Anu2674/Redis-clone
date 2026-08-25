#ifndef STORE_H
#define STORE_H

#include <string>
#include <unordered_map>
#include <memory>
#include <shared_mutex>
#include <chrono>
#include <vector>

// Entry represents a stored key-value pair with optional expiration
struct Entry {
    std::string value;
    std::chrono::system_clock::time_point expirationTime;

    Entry(const std::string& v)
        : value(v), expirationTime(std::chrono::system_clock::time_point::min()) {}
};

// TransactionState - per-connection state for MULTI/EXEC transactions
struct TransactionState {
    bool inTransaction = false;
    std::vector<std::vector<std::string>> queuedCommands;
};

// Store is a thread-safe in-memory key-value store
// Uses std::shared_mutex for RWMutex-like behavior (multiple readers, single writer)
class Store {
private:
    std::unordered_map<std::string, std::shared_ptr<Entry>> data;
    mutable std::shared_mutex mu;  // RWMutex equivalent: multiple readers, single writer

public:
    Store() = default;
    ~Store() = default;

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
    // Sweep expired keys (called by background thread)
    void SweepExpiredKeys();

    // Check if entry is expired
    bool IsExpired(const std::shared_ptr<Entry>& entry);
};

#endif // STORE_H
