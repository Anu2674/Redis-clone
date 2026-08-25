#include "server.h"
#include "aof.h"
#include "replication.h"
#include <iostream>
#include <cstring>

void PrintUsage(const char* programName) {
    std::cout << "Usage: " << programName << " [-port PORT] [-fsync POLICY] [-replicaof HOST PORT]\n";
    std::cout << "  -port PORT           TCP port to listen on (default: 6379)\n";
    std::cout << "  -fsync POLICY        AOF fsync policy: always, every-second, never (default: every-second)\n";
    std::cout << "  -replicaof HOST PORT Connect to master at HOST:PORT (makes this a replica)\n";
}

int main(int argc, char* argv[]) {
    std::string port = "6379";
    std::string fsyncPolicy = "every-second";  // Default: good tradeoff
    std::string masterHost = "";
    int masterPort = -1;

    // Parse command-line arguments
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "-port" && i + 1 < argc) {
            port = argv[i + 1];
            i++;
        } else if (std::string(argv[i]) == "-fsync" && i + 1 < argc) {
            fsyncPolicy = argv[i + 1];
            i++;
        } else if (std::string(argv[i]) == "-replicaof" && i + 2 < argc) {
            masterHost = argv[i + 1];
            masterPort = std::stoi(argv[i + 2]);
            i += 2;
        } else if (std::string(argv[i]) == "-h" || std::string(argv[i]) == "--help") {
            PrintUsage(argv[0]);
            return 0;
        }
    }

    // Validate fsync policy
    if (fsyncPolicy != "always" && fsyncPolicy != "every-second" && fsyncPolicy != "never") {
        std::cerr << "Invalid fsync policy: " << fsyncPolicy << "\n";
        std::cerr << "Must be: always, every-second, or never\n";
        return 1;
    }

    std::cout << "=== Redis-Compatible Server (C++) with AOF Persistence & Replication ===\n";
    std::cout << "Starting Redis-compatible server on port " << port << "...\n";
    std::cout << "AOF fsync policy: " << fsyncPolicy << "\n";

    if (!masterHost.empty()) {
        std::cout << "Replication mode: REPLICA of " << masterHost << ":" << masterPort << "\n";
    } else {
        std::cout << "Replication mode: MASTER\n";
    }

    try {
        // Create in-memory store
        auto store = std::make_shared<Store>();

        // Create AOF logger with specified fsync policy
        auto aofLogger = std::make_shared<AOFLogger>("aof.log", fsyncPolicy);

        // Replay AOF to restore state from previous crash
        aofLogger->Replay(store);

        // Create and start server with AOF logger
        Server server(port, store, aofLogger);

        // If this is a replica, connect to master
        if (!masterHost.empty() && masterPort > 0) {
            auto replica = std::make_shared<Replica>(masterHost, masterPort, store);

            // Start replication in background thread
            std::thread replicationThread([replica]() {
                replica->ConnectToMaster();
            });
            replicationThread.detach();

            std::cout << "Replica mode activated, connecting to master...\n";
        }

        // This blocks forever, accepting connections
        if (!server.Start()) {
            std::cerr << "Failed to start server\n";
            return 1;
        }

    } catch (const std::exception& e) {
        std::cerr << "Server error: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
