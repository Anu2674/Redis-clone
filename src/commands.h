#ifndef COMMANDS_H
#define COMMANDS_H

#include "store.h"
#include <string>
#include <vector>
#include <memory>

// Command handler - processes Redis commands and returns RESP responses
class CommandHandler {
private:
    std::shared_ptr<Store> store;

public:
    CommandHandler(std::shared_ptr<Store> s) : store(s) {}

    // HandleCommand processes a command and returns RESP response
    std::string HandleCommand(const std::vector<std::string>& command);

    // EXEC - execute transaction atomically (called from server for MULTI/EXEC)
    std::string HandleExec(const std::vector<std::string>& cmd, TransactionState& transaction);

    // Command implementations (public for testing)
    std::string HandlePing(const std::vector<std::string>& cmd);
    std::string HandleEcho(const std::vector<std::string>& cmd);
    std::string HandleSet(const std::vector<std::string>& cmd);
    std::string HandleGet(const std::vector<std::string>& cmd);
    std::string HandleDel(const std::vector<std::string>& cmd);
    std::string HandleExpire(const std::vector<std::string>& cmd);
    std::string HandleTTL(const std::vector<std::string>& cmd);
    std::string HandleFlushDB(const std::vector<std::string>& cmd);
    std::string HandleSync(const std::vector<std::string>& cmd);
    std::string HandleConfig(const std::vector<std::string>& cmd);
    std::string HandleZAdd(const std::vector<std::string>& cmd);
    std::string HandleZRange(const std::vector<std::string>& cmd);
    std::string HandleZScore(const std::vector<std::string>& cmd);
    std::string HandleZCard(const std::vector<std::string>& cmd);
    std::string HandleZCount(const std::vector<std::string>& cmd);
    std::string HandleZRem(const std::vector<std::string>& cmd);
    std::string HandleXAdd(const std::vector<std::string>& cmd);
    std::string HandleXLen(const std::vector<std::string>& cmd);
    std::string HandleXRange(const std::vector<std::string>& cmd);
};

#endif // COMMANDS_H
