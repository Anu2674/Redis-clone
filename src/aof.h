#ifndef AOF_H
#define AOF_H

#include "store.h"
#include "protocol.h"
#include <string>
#include <vector>
#include <fstream>
#include <thread>
#include <memory>
#include <mutex>

// AOFLogger - Append-Only File for durability
// Implements Write-Ahead Logging (WAL) pattern:
// 1. Write command to disk
// 2. Fsync to guarantee durability
// 3. Execute command in-memory
class AOFLogger {
private:
    std::ofstream aofFile;
    std::string fsyncPolicy;  // "always", "every-second", "never"
    std::thread fsyncThread;
    bool running = false;
    std::mutex aofileMutex;

public:
    AOFLogger(const std::string& filename, const std::string& policy);
    ~AOFLogger();

    // Append command to AOF (called after executing a write command)
    void AppendCommand(const std::vector<std::string>& cmd);

    // Fsync to disk (based on policy)
    void Fsync();

    // Replay commands from AOF to restore state (called on startup)
    void Replay(std::shared_ptr<Store> store);

    // Stop the fsync thread gracefully
    void Stop();

private:
    // Start background fsync thread (for "every-second" policy)
    void StartFsyncThread();
};

#endif // AOF_H
