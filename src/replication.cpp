#include "replication.h"
#include <iostream>
#include <chrono>
#include <algorithm>
#include <mutex>

#ifdef _WIN32
    #include <winsock2.h>
    #define close closesocket
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <unistd.h>
#endif

// ============= ReplicationLog =============

void ReplicationLog::Append(const std::vector<std::string>& cmd) {
    std::lock_guard<std::mutex> lock(logMutex);

    ReplicationLogEntry entry{masterOffset++, cmd};
    buffer.push_back(entry);

    // Remove oldest entries if buffer exceeds max size
    while (buffer.size() > MAX_BUFFER_SIZE) {
        buffer.pop_front();
    }
}

std::vector<ReplicationLogEntry> ReplicationLog::GetCommands(long long fromOffset, long long toOffset) {
    std::lock_guard<std::mutex> lock(logMutex);

    std::vector<ReplicationLogEntry> result;

    for (const auto& entry : buffer) {
        if (entry.offset >= fromOffset && entry.offset <= toOffset) {
            result.push_back(entry);
        }
    }

    return result;
}

long long ReplicationLog::GetMasterOffset() const {
    std::lock_guard<std::mutex> lock(logMutex);
    return masterOffset - 1;  // Last offset
}

std::vector<ReplicationLogEntry> ReplicationLog::GetAllCommands() const {
    std::lock_guard<std::mutex> lock(logMutex);
    return std::vector<ReplicationLogEntry>(buffer.begin(), buffer.end());
}

// ============= ReplicaConnection =============

ReplicaConnection::ReplicaConnection(int socket, const std::string& host, int port)
    : replicaSocket(socket), replicaHost(host), replicaPort(port) {
}

ReplicaConnection::~ReplicaConnection() {
    if (replicaSocket != -1) {
        close(replicaSocket);
    }
}

void ReplicaConnection::SendCommand(const std::vector<std::string>& cmd, long long offset) {
    if (!IsConnected()) return;

    try {
        // Serialize command to RESP array format
        std::string resp = RespSerializer::Array(cmd);

        // Send to replica
        int sent = send(replicaSocket, resp.c_str(), resp.length(), 0);
        if (sent < 0) {
            replicaSocket = -1;  // Mark disconnected
        } else {
            replicaOffset = offset;
        }
    } catch (...) {
        replicaSocket = -1;
    }
}

long long ReplicaConnection::GetReplicaOffset() const {
    return replicaOffset;
}

bool ReplicaConnection::IsConnected() const {
    return replicaSocket != -1;
}

// ============= Master =============

Master::Master() {
}

Master::~Master() {
    // Clean up connections
    std::unique_lock<std::shared_mutex> lock(replicasMutex);
    replicas.clear();
}

void Master::SetMasterSocket(int socket) {
    masterSocket = socket;
}

void Master::RegisterClientSocket(int clientSocket) {
    std::unique_lock<std::shared_mutex> lock(replicasMutex);
    clientSockets.push_back(clientSocket);
}

void Master::BroadcastCommand(const std::vector<std::string>& cmd) {
    // Append to replication log
    replLog.Append(cmd);

    long long offset = replLog.GetMasterOffset();

    // Serialize command to RESP
    std::string respCmd = RespSerializer::Array(cmd);

    // Send to all connected client sockets (replicas)
    std::unique_lock<std::shared_mutex> lock(replicasMutex);

    // Remove disconnected sockets and send to connected ones
    std::vector<int> validSockets;
    for (int socket : clientSockets) {
        if (socket > 0) {
            // Try to send command
            int sent = send(socket, respCmd.c_str(), respCmd.length(), 0);
            if (sent > 0) {
                validSockets.push_back(socket);  // Still connected
            }
        }
    }
    clientSockets = validSockets;  // Update list with only connected sockets

    // Also send to traditional replicas (if any)
    for (auto& replica : replicas) {
        if (replica && replica->IsConnected()) {
            replica->SendCommand(cmd, offset);
        }
    }
}

void Master::AddReplica(std::shared_ptr<ReplicaConnection> replica) {
    std::unique_lock<std::shared_mutex> lock(replicasMutex);
    if (replica) {
        replicas.push_back(replica);
        std::cout << "Replica added. Total replicas: " << replicas.size() << "\n";
    }
}

long long Master::GetMasterOffset() const {
    return replLog.GetMasterOffset();
}

std::vector<ReplicationLogEntry> Master::GetMissingCommands(long long fromOffset) {
    return replLog.GetCommands(fromOffset, replLog.GetMasterOffset());
}

// ============= Replica =============

Replica::Replica(const std::string& host, int port, std::shared_ptr<Store> s)
    : masterHost(host), masterPort(port), store(s) {
}

Replica::~Replica() {
    Stop();
}

void Replica::ConnectToMaster() {
    std::cout << "Replica: Connecting to master at " << masterHost << ":" << masterPort << "\n";

    try {
        // Create socket and connect to master
        masterSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (masterSocket < 0) {
            std::cerr << "Failed to create replica socket: " << errno << "\n";
            return;
        }

        struct sockaddr_in masterAddr;
        masterAddr.sin_family = AF_INET;
        masterAddr.sin_port = htons(masterPort);

        // Use inet_aton for better compatibility
        if (inet_aton(masterHost.c_str(), &masterAddr.sin_addr) == 0) {
            std::cerr << "Failed to parse master address: " << masterHost << "\n";
            close(masterSocket);
            masterSocket = -1;
            return;
        }

        int retries = 3;
        while (retries > 0) {
            if (connect(masterSocket, (struct sockaddr*)&masterAddr, sizeof(masterAddr)) == 0) {
                break;
            }
            retries--;
            if (retries > 0) {
                std::cerr << "Connection failed, retrying... (" << retries << " left)\n";
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }

        if (retries == 0) {
            std::cerr << "Failed to connect to master after retries (errno: " << errno << ")\n";
            close(masterSocket);
            masterSocket = -1;
            return;
        }

        connected = true;
        std::cout << "Replica: Connected to master successfully\n";

        // Replica already loaded its AOF on startup
        // So we skip full sync and just stream LIVE commands from master
        std::cout << "Replica: Skipping full sync (using local AOF), ready for live commands\n";

        // Start streaming live commands from master
        StreamCommands();

    } catch (const std::exception& e) {
        std::cerr << "Replica connection error: " << e.what() << "\n";
        connected = false;
        if (masterSocket != -1) {
            close(masterSocket);
            masterSocket = -1;
        }
    }
}

void Replica::FullSync() {
    std::cout << "Replica: Starting full sync...\n";
    syncing = true;

    try {
        RespParser parser(masterSocket);

        // Receive SYNC response (bulk string containing AOF)
        auto resp = parser.Parse();
        if (!resp) {
            std::cerr << "Failed to receive SYNC response\n";
            syncing = false;
            return;
        }

        std::cout << "Replica: Received response type " << static_cast<int>(resp->type) << "\n";

        // Extract bulk string content (the AOF data)
        if (resp->type != RespType::BulkString && resp->type != RespType::SimpleString) {
            std::cerr << "Expected bulk/simple string from SYNC, got type: " << static_cast<int>(resp->type) << "\n";
            syncing = false;
            return;
        }

        std::string aofContent = resp->value;
        std::cout << "Replica: Received " << aofContent.length() << " bytes of AOF data\n";

        // Parse and execute AOF commands from the content
        int count = 0;
        size_t pos = 0;

        while (pos < aofContent.length()) {
            // Skip whitespace
            while (pos < aofContent.length() && (aofContent[pos] == '\r' || aofContent[pos] == '\n')) {
                pos++;
            }
            if (pos >= aofContent.length()) break;

            // Parse RESP array
            if (aofContent[pos] == '*') {
                pos++; // skip '*'
                size_t newlinePos = aofContent.find('\n', pos);
                if (newlinePos == std::string::npos) break;

                int arraySize = std::stoi(aofContent.substr(pos, newlinePos - pos));
                pos = newlinePos + 1;

                std::vector<std::string> command;
                for (int i = 0; i < arraySize; i++) {
                    // Skip to '$'
                    while (pos < aofContent.length() && aofContent[pos] != '$') pos++;
                    if (pos >= aofContent.length()) break;

                    pos++; // skip '$'
                    newlinePos = aofContent.find('\n', pos);
                    if (newlinePos == std::string::npos) break;

                    int strLen = std::stoi(aofContent.substr(pos, newlinePos - pos));
                    pos = newlinePos + 1;

                    // Read string
                    if (pos + strLen <= aofContent.length()) {
                        command.push_back(aofContent.substr(pos, strLen));
                        pos += strLen + 2; // skip string and \r\n
                    }
                }

                // Execute command
                if (!command.empty()) {
                    std::string cmdName = command[0];
                    if (cmdName == "SET" && command.size() >= 3) {
                        store->Set(command[1], command[2]);
                        count++;
                    } else if (cmdName == "DEL" && command.size() >= 2) {
                        store->Delete(command[1]);
                        count++;
                    }
                }
            } else {
                pos++;
            }
        }

        syncing = false;
        std::cout << "Replica: Full sync complete, loaded " << count << " commands from master\n";

    } catch (const std::exception& e) {
        std::cerr << "Replica full sync error: " << e.what() << "\n";
        syncing = false;
    }
}

void Replica::PartialSync() {
    std::cout << "Replica: Partial sync from offset " << replicaOffset << "\n";

    // Request missing commands from master (not implemented in basic version)
    // In production, this would:
    // 1. Send replica offset to master
    // 2. Receive missing commands
    // 3. Execute them
}

void Replica::StreamCommands() {
    std::cout << "Replica: Streaming commands from master...\n";

    try {
        RespParser parser(masterSocket);

        while (connected) {
            auto resp = parser.Parse();
            if (!resp) break;

            auto cmd = ParseCommand(resp);
            if (cmd.empty()) continue;

            // Execute command on replica
            std::string cmdName = cmd[0];
            if (cmdName == "SET" && cmd.size() >= 3) {
                store->Set(cmd[1], cmd[2]);
                replicaOffset++;
            } else if (cmdName == "DEL" && cmd.size() >= 2) {
                store->Delete(cmd[1]);
                replicaOffset++;
            }
        }

    } catch (...) {
        connected = false;
        std::cout << "Replica: Connection lost, will reconnect...\n";

        // Reconnect after delay
        if (masterSocket != -1) {
            close(masterSocket);
            masterSocket = -1;
        }

        std::this_thread::sleep_for(std::chrono::seconds(1));
        ConnectToMaster();
    }
}

void Replica::Stop() {
    connected = false;
    if (masterSocket != -1) {
        close(masterSocket);
        masterSocket = -1;
    }
    if (syncThread.joinable()) {
        syncThread.join();
    }
}

long long Replica::GetReplicaOffset() const {
    return replicaOffset;
}

bool Replica::IsConnected() const {
    return connected;
}
