#include "server.h"
#include "protocol.h"
#include "commands.h"
#include <iostream>
#include <thread>
#include <sstream>
#include <algorithm>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
    #define close closesocket
    #define INVALID_SOCKET_CHECK(s) ((s) == INVALID_SOCKET)
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <unistd.h>
    #define INVALID_SOCKET_CHECK(s) ((s) < 0)
    #define INVALID_SOCKET -1
#endif

Server::Server(const std::string& p, std::shared_ptr<Store> s, std::shared_ptr<AOFLogger> aof, std::shared_ptr<Master> m)
    : port(p), store(s), aofLogger(aof), master(m), serverSocket(INVALID_SOCKET) {

    // If no master provided, create one (this is master mode)
    if (!master) {
        master = std::make_shared<Master>();
    }
}

Server::~Server() {
    if (serverSocket != INVALID_SOCKET) {
        close(serverSocket);
    }
}

// Create server socket and bind
bool Server::CreateServerSocket() {
#ifdef _WIN32
    // Initialize Winsock
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "WSAStartup failed\n";
        return false;
    }
#endif

    // Create socket
    serverSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (INVALID_SOCKET_CHECK(serverSocket)) {
        std::cerr << "Failed to create socket\n";
        return false;
    }

    // Set socket options
    int opt = 1;
#ifdef _WIN32
    if (setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR,
                   (const char*)&opt, sizeof(opt)) < 0) {
#else
    if (setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR,
                   &opt, sizeof(opt)) < 0) {
#endif
        std::cerr << "Failed to set socket options\n";
        return false;
    }

    // Bind socket
    struct sockaddr_in serverAddr;
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port = htons(std::stoi(port));
    serverAddr.sin_addr.s_addr = INADDR_ANY;

    if (bind(serverSocket, (struct sockaddr*)&serverAddr,
             sizeof(serverAddr)) < 0) {
        std::cerr << "Failed to bind socket to port " << port << "\n";
        return false;
    }

    // Listen for connections
    if (listen(serverSocket, 5) < 0) {
        std::cerr << "Failed to listen on socket\n";
        return false;
    }

    return true;
}

// Accept new client connection
int Server::AcceptConnection() {
    struct sockaddr_in clientAddr;
    socklen_t clientAddrLen = sizeof(clientAddr);

    int clientSocket = accept(serverSocket, (struct sockaddr*)&clientAddr,
                             &clientAddrLen);
    return clientSocket;
}

// Start server - accepts connections in infinite loop
bool Server::Start() {
    if (!CreateServerSocket()) {
        return false;
    }

    std::cout << "Redis server listening on port " << port << "\n";
    std::cout << "Started background expiration sweeper\n";

    // Start expiration sweeper (1 second interval)
    store->StartExpirationSweeper(1);

    // Accept connections forever
    while (true) {
        int clientSocket = AcceptConnection();
        if (INVALID_SOCKET_CHECK(clientSocket)) {
            std::cerr << "Failed to accept connection\n";
            continue;
        }

        // Spawn thread to handle this client
        // std::thread automatically destructs when scope ends,
        // so we detach it to keep running
        std::thread clientThread(&Server::HandleConnection, this, clientSocket);
        clientThread.detach();
    }

    return true;
}

// Handle one client connection (runs in separate thread)
void Server::HandleConnection(int clientSocket) {
    // Get client address for logging
    struct sockaddr_in clientAddr;
    socklen_t clientAddrLen = sizeof(clientAddr);
    getpeername(clientSocket, (struct sockaddr*)&clientAddr, &clientAddrLen);

    // Get client IP and port for logging
    const char* clientIP = inet_ntoa(clientAddr.sin_addr);
    if (!clientIP) clientIP = "unknown";
    int clientPort = ntohs(clientAddr.sin_port);

    std::cout << "[" << clientIP << ":" << clientPort << "] Client connected\n";

    try {
        // Register this client socket for replication broadcasts
        if (master) {
            master->RegisterClientSocket(clientSocket);
        }

        RespParser parser(clientSocket);
        CommandHandler cmdHandler(store);

        // Per-connection transaction state
        TransactionState transaction;

        while (true) {
            try {
                // Read RESP message
                auto resp = parser.Parse();

                // Parse command from RESP array
                std::vector<std::string> command = ParseCommand(resp);

                if (command.empty()) {
                    continue;
                }

                // Reduced logging for performance under load
                // std::cout << "[" << clientIP << ":" << clientPort << "] Command: ";
                // for (const auto& c : command) {
                //     std::cout << c << " ";
                // }
                // std::cout << "\n";

                std::string cmdName = command.empty() ? "" : command[0];
                // Convert to uppercase for comparison
                std::transform(cmdName.begin(), cmdName.end(), cmdName.begin(), ::toupper);

                std::string response;

                // MULTI: Start transaction
                if (cmdName == "MULTI") {
                    transaction.inTransaction = true;
                    transaction.queuedCommands.clear();
                    response = RespSerializer::SimpleString("OK");
                }
                // DISCARD: Cancel transaction
                else if (cmdName == "DISCARD") {
                    if (!transaction.inTransaction) {
                        response = RespSerializer::Error("ERR DISCARD without MULTI");
                    } else {
                        transaction.queuedCommands.clear();
                        transaction.inTransaction = false;
                        response = RespSerializer::SimpleString("OK");
                    }
                }
                // EXEC: Execute transaction atomically
                else if (cmdName == "EXEC") {
                    response = cmdHandler.HandleExec(command, transaction);
                }
                // If in transaction: QUEUE the command
                else if (transaction.inTransaction) {
                    transaction.queuedCommands.push_back(command);
                    response = RespSerializer::SimpleString("QUEUED");
                }
                // Normal command execution (not in transaction)
                else {
                    response = cmdHandler.HandleCommand(command);

                    // Append write commands to AOF (after execution)
                    if (cmdName == "SET" || cmdName == "DEL" || cmdName == "EXPIRE" ||
                        cmdName == "FLUSHDB") {
                        aofLogger->AppendCommand(command);

                        // Broadcast to replicas if this is master
                        if (master) {
                            master->BroadcastCommand(command);
                        }
                    }
                }

                // Send response (ensure all bytes are sent)
                size_t totalSent = 0;
                size_t maxAttempts = 100;  // Prevent infinite loops
                while (totalSent < response.length() && maxAttempts-- > 0) {
                    int sent = send(clientSocket, response.c_str() + totalSent,
                                   response.length() - totalSent, 0);
                    if (sent < 0) {
                        // Socket error - this is fatal
                        throw std::runtime_error("Send failed: socket error");
                    } else if (sent == 0) {
                        // Connection might be closed, but try one more time
                        if (maxAttempts > 0) continue;
                        throw std::runtime_error("Send failed: no bytes sent");
                    }
                    totalSent += sent;
                }
                if (totalSent != response.length()) {
                    throw std::runtime_error("Send incomplete");
                }

            } catch (const std::exception& e) {
                std::string errorMsg(e.what());

                // ANY protocol/parsing error means buffer is corrupted
                // Close connection instead of trying to continue
                std::cerr << "[" << clientIP << ":" << clientPort << "] Error: "
                         << errorMsg << " (closing connection)\n";
                break;  // Close this connection
            } catch (...) {
                std::cerr << "[" << clientIP << ":" << clientPort << "] Unknown error\n";
                break;
            }
        }

    } catch (const std::exception& e) {
        std::cerr << "[" << clientIP << ":" << clientPort << "] Connection error: "
                 << e.what() << "\n";
    }

    // Close connection
    close(clientSocket);
    std::cout << "[" << clientIP << ":" << clientPort << "] Client disconnected\n";
}
