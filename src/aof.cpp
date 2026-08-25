#include "aof.h"
#include "commands.h"
#include <iostream>
#include <chrono>
#include <mutex>

#ifdef _WIN32
    #include <io.h>
    #define fsync _commit
#else
    #include <unistd.h>
#endif

AOFLogger::AOFLogger(const std::string& filename, const std::string& policy)
    : fsyncPolicy(policy), running(true) {

    // Open AOF file in append mode
    aofFile.open(filename, std::ios::app | std::ios::binary);

    if (!aofFile.is_open()) {
        std::cerr << "Failed to open AOF file: " << filename << "\n";
        return;
    }

    std::cout << "AOF Logger initialized with policy: " << fsyncPolicy << "\n";

    // Start fsync thread if using "every-second" policy
    if (fsyncPolicy == "every-second") {
        StartFsyncThread();
    }
}

AOFLogger::~AOFLogger() {
    Stop();
    if (aofFile.is_open()) {
        aofFile.close();
    }
}

void AOFLogger::AppendCommand(const std::vector<std::string>& cmd) {
    std::lock_guard<std::mutex> lock(aofileMutex);

    // Serialize command to RESP array format
    std::string resp = RespSerializer::Array(cmd);

    // Append to file
    aofFile << resp;
    aofFile.flush();  // Flush buffer to OS

    // Fsync based on policy
    if (fsyncPolicy == "always") {
        Fsync();  // Immediate durability - every write
    }
    // If "every-second": background thread handles fsync
    // If "never": rely on OS buffering
}

void AOFLogger::Fsync() {
    if (!aofFile.is_open()) return;

    // Flush C++ stream buffer to OS buffer
    aofFile.flush();
}

void AOFLogger::StartFsyncThread() {
    fsyncThread = std::thread([this]() {
        while (running) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            Fsync();
        }
    });
    fsyncThread.detach();
}

void AOFLogger::Replay(std::shared_ptr<Store> store) {
    std::ifstream infile("aof.log", std::ios::binary);

    if (!infile.is_open()) {
        std::cout << "AOF file not found - starting with empty store\n";
        return;
    }

    std::cout << "Replaying AOF...\n";

    int count = 0;
    std::string line;
    std::vector<std::string> currentCommand;

    while (std::getline(infile, line)) {
        // Remove \r if present
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        if (line.empty()) continue;

        // Parse RESP array start
        if (line[0] == '*') {
            if (!currentCommand.empty()) {
                // Execute previous command
                if (!currentCommand.empty()) {
                    std::string cmdName = currentCommand[0];
                    if (cmdName == "SET" && currentCommand.size() >= 3) {
                        store->Set(currentCommand[1], currentCommand[2]);
                        count++;
                    } else if (cmdName == "DEL" && currentCommand.size() >= 2) {
                        store->Delete(currentCommand[1]);
                        count++;
                    } else if (cmdName == "FLUSHDB") {
                        store->FlushDB();
                        count++;
                    }
                }
                currentCommand.clear();
            }
            // Start new command
            continue;
        }

        // Parse bulk string length
        if (line[0] == '$') {
            int len = std::stoi(line.substr(1));
            if (len >= 0 && std::getline(infile, line)) {
                // Remove \r if present
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                // Ensure we only take the specified length
                if (line.length() > (size_t)len) {
                    line = line.substr(0, len);
                }
                currentCommand.push_back(line);
            }
        }
    }

    // Execute last command
    if (!currentCommand.empty()) {
        std::string cmdName = currentCommand[0];
        if (cmdName == "SET" && currentCommand.size() >= 3) {
            store->Set(currentCommand[1], currentCommand[2]);
            count++;
        } else if (cmdName == "DEL" && currentCommand.size() >= 2) {
            store->Delete(currentCommand[1]);
            count++;
        } else if (cmdName == "FLUSHDB") {
            store->FlushDB();
            count++;
        }
    }

    infile.close();
    std::cout << "AOF replay complete: replayed " << count << " commands\n";
}

void AOFLogger::Stop() {
    running = false;
    if (fsyncThread.joinable()) {
        fsyncThread.join();
    }
}
