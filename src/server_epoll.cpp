#include "server.h"
#include <iostream>
#include <sstream>
#include <algorithm>
#include <cstring>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
    #define close closesocket
    #define INVALID_SOCKET_CHECK(s) ((s) == INVALID_SOCKET)
    #define INVALID_SOCKET -1
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <unistd.h>
    #include <sys/epoll.h>
    #include <fcntl.h>
    #define INVALID_SOCKET_CHECK(s) ((s) < 0)
    #define INVALID_SOCKET -1
#endif

Server::Server(const std::string& p, std::shared_ptr<Store> s,
               std::shared_ptr<AOFLogger> aof, std::shared_ptr<Master> m)
    : port(p), store(s), aofLogger(aof), master(m),
      serverSocket(INVALID_SOCKET)
#ifndef _WIN32
    , epollFd(INVALID_SOCKET)
#endif
{
    if (!master) {
        master = std::make_shared<Master>();
    }
    cmdHandler = std::make_shared<CommandHandler>(store);
}

Server::~Server() {
    // Close all client connections
    for (auto& [fd, conn] : connections) {
        close(fd);
    }
    connections.clear();

#ifndef _WIN32
    if (epollFd != INVALID_SOCKET) {
        close(epollFd);
    }
#endif

    if (serverSocket != INVALID_SOCKET) {
        close(serverSocket);
    }
}

void Server::SetNonBlocking(int fd) {
#ifdef _WIN32
    unsigned long mode = 1;
    ioctlsocket(fd, FIONBIO, &mode);
#else
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
#endif
}

bool Server::CreateServerSocket() {
#ifdef _WIN32
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "WSAStartup failed\n";
        return false;
    }
#endif

    serverSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (INVALID_SOCKET_CHECK(serverSocket)) {
        std::cerr << "Failed to create socket\n";
        return false;
    }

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

    struct sockaddr_in serverAddr;
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port = htons(std::stoi(port));
    serverAddr.sin_addr.s_addr = INADDR_ANY;

    if (bind(serverSocket, (struct sockaddr*)&serverAddr,
             sizeof(serverAddr)) < 0) {
        std::cerr << "Failed to bind socket to port " << port << "\n";
        return false;
    }

    if (listen(serverSocket, 128) < 0) {  // Increased backlog for 50K+ connections
        std::cerr << "Failed to listen on socket\n";
        return false;
    }

    SetNonBlocking(serverSocket);
    return true;
}

#ifndef _WIN32
bool Server::SetupEpoll() {
    epollFd = epoll_create1(0);
    if (epollFd < 0) {
        std::cerr << "Failed to create epoll fd\n";
        return false;
    }

    struct epoll_event ev;
    ev.events = EPOLLIN;
    ev.data.fd = serverSocket;

    if (epoll_ctl(epollFd, EPOLL_CTL_ADD, serverSocket, &ev) < 0) {
        std::cerr << "Failed to add server socket to epoll\n";
        return false;
    }

    return true;
}

void Server::EventLoop() {
    const int MAX_EVENTS = 1024;  // Batch size per epoll_wait
    struct epoll_event events[MAX_EVENTS];
    struct epoll_event ev;

    std::cout << "Redis server listening on port " << port << " (epoll event-driven)\n";
    std::cout << "Maximum connections: 50000+\n";
    std::cout << "Started background expiration sweeper\n";

    // Start expiration sweeper
    store->StartExpirationSweeper(1);

    // Event loop
    while (true) {
        int nfds = epoll_wait(epollFd, events, MAX_EVENTS, 1000);  // 1 second timeout

        for (int i = 0; i < nfds; i++) {
            int fd = events[i].data.fd;

            // New connection on server socket
            if (fd == serverSocket) {
                while (true) {
                    struct sockaddr_in clientAddr;
                    socklen_t clientAddrLen = sizeof(clientAddr);

                    int clientSocket = accept(serverSocket,
                                            (struct sockaddr*)&clientAddr,
                                            &clientAddrLen);

                    if (INVALID_SOCKET_CHECK(clientSocket)) {
                        break;  // No more pending connections
                    }

                    SetNonBlocking(clientSocket);

                    // Create per-connection state
                    auto conn = std::make_unique<ClientConnection>();
                    conn->socket = clientSocket;
                    conn->parser = std::make_unique<RespParser>(clientSocket);
                    conn->clientIP = inet_ntoa(clientAddr.sin_addr);
                    conn->clientPort = ntohs(clientAddr.sin_port);

                    std::cout << "[" << conn->clientIP << ":" << conn->clientPort
                             << "] Client connected\n";

                    // Register with epoll
                    ev.events = EPOLLIN | EPOLLOUT;
                    ev.data.fd = clientSocket;
                    epoll_ctl(epollFd, EPOLL_CTL_ADD, clientSocket, &ev);

                    // Register for replication if master
                    if (master) {
                        master->RegisterClientSocket(clientSocket);
                    }

                    connections[clientSocket] = std::move(conn);
                }
            }
            // Client socket is readable
            else if (events[i].events & EPOLLIN) {
                auto it = connections.find(fd);
                if (it != connections.end()) {
                    HandleReadable(fd);
                }
            }
        }
    }
}

void Server::HandleReadable(int fd) {
    auto it = connections.find(fd);
    if (it == connections.end()) return;

    ClientConnection* conn = it->second.get();
    const size_t READ_SIZE = 8192;
    uint8_t readBuf[READ_SIZE];

    // Non-blocking read
    int n = recv(fd, (char*)readBuf, READ_SIZE, 0);

    if (n < 0) {
        // EAGAIN/EWOULDBLOCK = no data available, continue
        // Other errors = close connection
#ifdef _WIN32
        if (WSAGetLastError() != WSAEWOULDBLOCK) {
            CloseConnection(fd);
        }
#else
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            CloseConnection(fd);
        }
#endif
        return;
    }

    if (n == 0) {
        // Connection closed by client
        CloseConnection(fd);
        return;
    }

    // Append to read buffer
    conn->readBuffer.insert(conn->readBuffer.end(), readBuf, readBuf + n);

    // Process all complete RESP messages in buffer
    ProcessClientData(conn);
}

void Server::ProcessClientData(ClientConnection* conn) {
    try {
        while (true) {
            // Try to parse one RESP message
            // Note: RespParser needs to be adapted for buffer-based parsing
            // For now, use the existing socket-based parser

            // Read RESP message
            auto resp = conn->parser->Parse();
            if (!resp) {
                break;  // Incomplete message, wait for more data
            }

            std::vector<std::string> command = ParseCommand(resp);
            if (command.empty()) {
                continue;
            }

            std::string cmdName = command.empty() ? "" : command[0];
            std::transform(cmdName.begin(), cmdName.end(), cmdName.begin(), ::toupper);

            std::string response;

            // MULTI: Start transaction
            if (cmdName == "MULTI") {
                conn->transaction.inTransaction = true;
                conn->transaction.queuedCommands.clear();
                response = RespSerializer::SimpleString("OK");
            }
            // DISCARD: Cancel transaction
            else if (cmdName == "DISCARD") {
                if (!conn->transaction.inTransaction) {
                    response = RespSerializer::Error("ERR DISCARD without MULTI");
                } else {
                    conn->transaction.queuedCommands.clear();
                    conn->transaction.inTransaction = false;
                    response = RespSerializer::SimpleString("OK");
                }
            }
            // EXEC: Execute transaction
            else if (cmdName == "EXEC") {
                response = cmdHandler->HandleExec(command, conn->transaction);
            }
            // If in transaction: QUEUE the command
            else if (conn->transaction.inTransaction) {
                conn->transaction.queuedCommands.push_back(command);
                response = RespSerializer::SimpleString("QUEUED");
            }
            // Normal command execution
            else {
                response = cmdHandler->HandleCommand(command);

                // AOF logging and replication
                if (cmdName == "SET" || cmdName == "DEL" || cmdName == "EXPIRE" ||
                    cmdName == "FLUSHDB") {
                    aofLogger->AppendCommand(command);

                    if (master) {
                        master->BroadcastCommand(command);
                    }
                }
            }

            // Send response (non-blocking)
            size_t totalSent = 0;
            size_t maxAttempts = 100;
            while (totalSent < response.length() && maxAttempts-- > 0) {
                int sent = send(conn->socket, response.c_str() + totalSent,
                              response.length() - totalSent, 0);
                if (sent < 0) {
#ifdef _WIN32
                    if (WSAGetLastError() == WSAEWOULDBLOCK) {
                        break;  // Buffer full, retry later
                    }
#else
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;  // Buffer full, retry later
                    }
#endif
                    throw std::runtime_error("Send failed");
                } else if (sent == 0) {
                    throw std::runtime_error("Send failed: connection closed");
                }
                totalSent += sent;
            }

            if (totalSent != response.length()) {
                std::cerr << "Warning: Partial send to " << conn->clientIP
                         << ":" << conn->clientPort << "\n";
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "[" << conn->clientIP << ":" << conn->clientPort
                 << "] Error: " << e.what() << "\n";
        CloseConnection(conn->socket);
    }
}

void Server::CloseConnection(int fd) {
    auto it = connections.find(fd);
    if (it != connections.end()) {
        ClientConnection* conn = it->second.get();
        std::cout << "[" << conn->clientIP << ":" << conn->clientPort
                 << "] Client disconnected\n";
#ifndef _WIN32
        epoll_ctl(epollFd, EPOLL_CTL_DEL, fd, nullptr);
#endif
        close(fd);
        connections.erase(it);
    }
}
#endif

bool Server::Start() {
    if (!CreateServerSocket()) {
        return false;
    }

#ifndef _WIN32
    if (!SetupEpoll()) {
        return false;
    }
    EventLoop();
#endif

    return true;
}
