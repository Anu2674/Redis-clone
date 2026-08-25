#ifndef SERVER_H
#define SERVER_H

#include "store.h"
#include "aof.h"
#include "replication.h"
#include <string>
#include <memory>

// Server - TCP server handling multiple concurrent clients
// Each client connection runs in its own std::thread
class Server {
private:
    std::string port;
    std::shared_ptr<Store> store;
    std::shared_ptr<AOFLogger> aofLogger;
    std::shared_ptr<Master> master;  // For replication (master mode)
    int serverSocket;

public:
    Server(const std::string& p, std::shared_ptr<Store> s, std::shared_ptr<AOFLogger> aof, std::shared_ptr<Master> m = nullptr);
    ~Server();

    // Start listening for connections
    // Accepts incoming connections and spawns a thread for each
    bool Start();

private:
    // Handle one client connection (runs in separate thread)
    void HandleConnection(int clientSocket);

    // Helper: create server socket
    bool CreateServerSocket();

    // Helper: accept new connection
    int AcceptConnection();
};

#endif // SERVER_H
