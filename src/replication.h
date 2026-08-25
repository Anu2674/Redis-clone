#ifndef REPLICATION_H
#define REPLICATION_H

#include "store.h"
#include "protocol.h"
#include <string>
#include <vector>
#include <thread>
#include <memory>
#include <mutex>
#include <deque>

// Replication log entry
struct ReplicationLogEntry {
    long long offset;
    std::vector<std::string> cmd;
};

// ReplicationLog - Master maintains log of all write commands
class ReplicationLog {
private:
    std::deque<ReplicationLogEntry> buffer;
    long long masterOffset = 0;
    const int MAX_BUFFER_SIZE = 1000;  // Keep last 1000 commands
    mutable std::mutex logMutex;

public:
    // Append command to replication log
    void Append(const std::vector<std::string>& cmd);

    // Get commands from specified offset onwards
    std::vector<ReplicationLogEntry> GetCommands(long long fromOffset, long long toOffset);

    // Get current master offset
    long long GetMasterOffset() const;

    // Get all commands for full sync
    std::vector<ReplicationLogEntry> GetAllCommands() const;
};

// Replica connection - represents connection to a replica
class ReplicaConnection {
private:
    int replicaSocket;
    long long replicaOffset = 0;
    std::string replicaHost;
    int replicaPort;

public:
    ReplicaConnection(int socket, const std::string& host, int port);
    ~ReplicaConnection();

    // Send command to replica
    void SendCommand(const std::vector<std::string>& cmd, long long offset);

    // Get replica's last known offset
    long long GetReplicaOffset() const;

    // Check if socket is still valid
    bool IsConnected() const;
};

// Master - handles replication to replicas
class Master {
private:
    ReplicationLog replLog;
    std::vector<std::shared_ptr<ReplicaConnection>> replicas;
    std::vector<int> clientSockets;  // Track all connected clients (for broadcast)
    std::shared_mutex replicasMutex;
    int masterSocket = -1;

public:
    Master();
    ~Master();

    // Set master socket (for accepting replica connections)
    void SetMasterSocket(int socket);

    // Register a client socket (for broadcast to replicas)
    void RegisterClientSocket(int clientSocket);

    // Broadcast command to all replicas
    void BroadcastCommand(const std::vector<std::string>& cmd);

    // Add new replica connection
    void AddReplica(std::shared_ptr<ReplicaConnection> replica);

    // Handle incoming replica connection
    void HandleReplicaConnection(int replicaSocket);

    // Get commands for partial sync
    std::vector<ReplicationLogEntry> GetMissingCommands(long long fromOffset);

    // Accept replica connections (runs in thread)
    void AcceptReplicas();

    // Get current master offset
    long long GetMasterOffset() const;
};

// Replica - connects to master and replicates data
class Replica {
private:
    std::string masterHost;
    int masterPort;
    long long replicaOffset = 0;
    std::shared_ptr<Store> store;
    int masterSocket = -1;
    bool connected = false;
    bool syncing = false;
    std::thread syncThread;

public:
    Replica(const std::string& host, int port, std::shared_ptr<Store> s);
    ~Replica();

    // Connect to master and start replication
    void ConnectToMaster();

    // Full sync - download all keys from master
    void FullSync();

    // Partial sync - download missing commands
    void PartialSync();

    // Stream commands from master
    void StreamCommands();

    // Stop replication
    void Stop();

    // Get current replica offset
    long long GetReplicaOffset() const;

    // Check if connected to master
    bool IsConnected() const;
};

#endif // REPLICATION_H
