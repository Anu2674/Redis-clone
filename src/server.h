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

// Server - TCP server with thread-per-connection model
class Server {
private:
    std::string port;
    std::shared_ptr<Store> store;
    std::shared_ptr<AOFLogger> aofLogger;
    std::shared_ptr<Master> master;
    std::shared_ptr<CommandHandler> cmdHandler;

    int serverSocket;

public:
    Server(const std::string& p, std::shared_ptr<Store> s, std::shared_ptr<AOFLogger> aof, std::shared_ptr<Master> m = nullptr);
    ~Server();

    bool Start();

private:
    bool CreateServerSocket();
    void HandleConnection(int clientSocket);
    int AcceptConnection();

    void SetNonBlocking(int fd);
};

#endif // SERVER_H
