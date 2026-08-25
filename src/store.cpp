#include "store.h"
#include <iostream>
#include <thread>
#include <chrono>
#include <mutex>
#include <shared_mutex>

// Set stores a key-value pair (exclusive write lock)
void Store::Set(const std::string& key, const std::string& value) {
    std::unique_lock<std::shared_mutex> lock(mu);
    data[key] = std::make_shared<Entry>(value);
}

// SetWithExpire stores with expiration
void Store::SetWithExpire(const std::string& key, const std::string& value,
                         int expirationSeconds) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto entry = std::make_shared<Entry>(value);
    if (expirationSeconds > 0) {
        entry->expirationTime = std::chrono::system_clock::now() +
                               std::chrono::seconds(expirationSeconds);
    }
    data[key] = entry;
}

// Get retrieves value (shared read lock - multiple readers allowed)
std::pair<std::string, bool> Store::Get(const std::string& key) {
    std::shared_lock<std::shared_mutex> readLock(mu);

    auto it = data.find(key);
    if (it == data.end()) {
        return {"", false};
    }

    const auto& entry = it->second;

    // Check if expired (lazy deletion)
    if (IsExpired(entry)) {
        // Capture value before unlocking
        readLock.unlock();

        // Re-acquire write lock and re-check
        std::unique_lock<std::shared_mutex> writeLock(mu);
        auto it2 = data.find(key);
        if (it2 != data.end() && IsExpired(it2->second)) {
            data.erase(it2);
        }
        return {"", false};
    }

    // Copy value while holding lock
    std::string value = entry->value;
    return {value, true};
}

// Delete removes a key (exclusive write lock)
bool Store::Delete(const std::string& key) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto it = data.find(key);
    if (it == data.end()) {
        return false;
    }

    data.erase(it);
    return true;
}

// Expire sets expiration on existing key
bool Store::Expire(const std::string& key, int expirationSeconds) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto it = data.find(key);
    if (it == data.end()) {
        return false;
    }

    it->second->expirationTime = std::chrono::system_clock::now() +
                                std::chrono::seconds(expirationSeconds);
    return true;
}

// TTL returns time-to-live in seconds
int Store::TTL(const std::string& key) {
    std::shared_lock<std::shared_mutex> lock(mu);

    auto it = data.find(key);
    if (it == data.end()) {
        return -2;  // Key doesn't exist
    }

    const auto& entry = it->second;

    // Check if has expiration
    if (entry->expirationTime == std::chrono::system_clock::time_point::min()) {
        return -1;  // Key exists but no expiration
    }

    // Calculate remaining time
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
    return data.size();
}

// FlushDB clears all data
void Store::FlushDB() {
    std::unique_lock<std::shared_mutex> lock(mu);
    data.clear();
}

// StartExpirationSweeper starts background cleanup
void Store::StartExpirationSweeper(int intervalSeconds) {
    std::thread sweeper([this, intervalSeconds]() {
        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(intervalSeconds));
            SweepExpiredKeys();
        }
    });

    // Detach thread so it runs in background
    sweeper.detach();
}

// SweepExpiredKeys scans and deletes expired keys
void Store::SweepExpiredKeys() {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto now = std::chrono::system_clock::now();
    int deletedCount = 0;

    // Scan all keys
    for (auto it = data.begin(); it != data.end(); ) {
        if (IsExpired(it->second)) {
            it = data.erase(it);
            deletedCount++;
        } else {
            ++it;
        }
    }

    // Optional: log deletion (commented to reduce noise)
    // if (deletedCount > 0) {
    //     std::cout << "Sweeper deleted " << deletedCount << " keys\n";
    // }
}

// IsExpired checks if entry is expired
bool Store::IsExpired(const std::shared_ptr<Entry>& entry) {
    if (entry->expirationTime == std::chrono::system_clock::time_point::min()) {
        return false;  // No expiration
    }

    return std::chrono::system_clock::now() >= entry->expirationTime;
}
