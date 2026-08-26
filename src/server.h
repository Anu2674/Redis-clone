#ifndef SERVER_H
#define SERVER_H

#include "store.h"
#include "aof.h"
#include "replication.h"
#include "protocol.h"
#include "commands.h"
#include <string>
#include <memory>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
#else
    #include <sys/epoll.h>
    #include <fcntl.h>
#endif

// Per-client connection state (replaces thread-per-connection)
struct ClientConnection {
    int socket;
    std::unique_ptr<RespParser> parser;
    TransactionState transaction;
    std::string clientIP;
    int clientPort;
    std::vector<uint8_t> readBuffer;
    size_t readPos = 0;
};

// Server - Event-driven TCP server using epoll (Linux/Mac) or select (Windows)
// Handles 50K+ concurrent connections with non-blocking sockets
class Server {
private:
    std::string port;
    std::shared_ptr<Store> store;
    std::shared_ptr<AOFLogger> aofLogger;
    std::shared_ptr<Master> master;
    std::shared_ptr<CommandHandler> cmdHandler;

    int serverSocket;
#ifndef _WIN32
    int epollFd;
#endif

    // Per-connection state (replaces threads)
    std::unordered_map<int, std::unique_ptr<ClientConnection>> connections;

public:
    Server(const std::string& p, std::shared_ptr<Store> s, std::shared_ptr<AOFLogger> aof, std::shared_ptr<Master> m = nullptr);
    ~Server();

    bool Start();

private:
    bool CreateServerSocket();
#ifndef _WIN32
    bool SetupEpoll();
    void EventLoop();
    void HandleReadable(int fd);
    void HandleWritable(int fd);
#else
    void EventLoopWindows();
#endif

    void ProcessClientData(ClientConnection* conn);
    void CloseConnection(int fd);
    void SetNonBlocking(int fd);
};

#endif // SERVER_H
