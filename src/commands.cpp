#include "commands.h"
#include "protocol.h"
#include <cctype>
#include <algorithm>
#include <mutex>
#include <fstream>

// Convert string to uppercase for case-insensitive comparison
static std::string ToUpper(const std::string& s) {
    std::string result = s;
    std::transform(result.begin(), result.end(), result.begin(), ::toupper);
    return result;
}

// Main command dispatcher
std::string CommandHandler::HandleCommand(const std::vector<std::string>& command) {
    if (command.empty()) {
        return RespSerializer::Error("ERR empty command");
    }

    std::string cmdName = ToUpper(command[0]);

    if (cmdName == "PING") {
        return HandlePing(command);
    } else if (cmdName == "ECHO") {
        return HandleEcho(command);
    } else if (cmdName == "SET") {
        return HandleSet(command);
    } else if (cmdName == "GET") {
        return HandleGet(command);
    } else if (cmdName == "DEL") {
        return HandleDel(command);
    } else if (cmdName == "EXPIRE") {
        return HandleExpire(command);
    } else if (cmdName == "TTL") {
        return HandleTTL(command);
    } else if (cmdName == "FLUSHDB") {
        return HandleFlushDB(command);
    } else if (cmdName == "SYNC") {
        return HandleSync(command);
    } else if (cmdName == "CONFIG") {
        return HandleConfig(command);
    } else {
        return RespSerializer::Error("ERR unknown command '" + cmdName + "'");
    }
}

// PING [message] - responds with PONG or echoes message
std::string CommandHandler::HandlePing(const std::vector<std::string>& cmd) {
    if (cmd.size() == 1) {
        return RespSerializer::SimpleString("PONG");
    }
    // PING with message: echo it back
    return RespSerializer::BulkString(cmd[1]);
}

// ECHO message - echo back the message
std::string CommandHandler::HandleEcho(const std::vector<std::string>& cmd) {
    if (cmd.size() < 2) {
        return RespSerializer::Error("ERR wrong number of arguments for 'echo' command");
    }
    return RespSerializer::BulkString(cmd[1]);
}

// SET key value [EX seconds] - store key-value pair
std::string CommandHandler::HandleSet(const std::vector<std::string>& cmd) {
    if (cmd.size() < 3) {
        return RespSerializer::Error("ERR wrong number of arguments for 'set' command");
    }

    std::string key = cmd[1];
    std::string value = cmd[2];
    int expirationSeconds = 0;

    // Check for EX flag
    if (cmd.size() >= 5 && ToUpper(cmd[3]) == "EX") {
        try {
            expirationSeconds = std::stoi(cmd[4]);
        } catch (...) {
            return RespSerializer::Error("ERR value is not an integer or out of range");
        }
    }

    // Store in database
    if (expirationSeconds > 0) {
        store->SetWithExpire(key, value, expirationSeconds);
    } else {
        store->Set(key, value);
    }

    return RespSerializer::SimpleString("OK");
}

// GET key - retrieve value for key
std::string CommandHandler::HandleGet(const std::vector<std::string>& cmd) {
    if (cmd.size() < 2) {
        return RespSerializer::Error("ERR wrong number of arguments for 'get' command");
    }

    std::string key = cmd[1];
    auto result = store->Get(key);
    std::string value = result.first;
    bool found = result.second;

    if (!found) {
        return RespSerializer::NullBulkString();
    }

    return RespSerializer::BulkString(value);
}

// DEL key [key ...] - delete one or more keys
std::string CommandHandler::HandleDel(const std::vector<std::string>& cmd) {
    if (cmd.size() < 2) {
        return RespSerializer::Error("ERR wrong number of arguments for 'del' command");
    }

    int deletedCount = 0;
    for (size_t i = 1; i < cmd.size(); i++) {
        if (store->Delete(cmd[i])) {
            deletedCount++;
        }
    }

    return RespSerializer::Integer(deletedCount);
}

// EXPIRE key seconds - set key expiration
std::string CommandHandler::HandleExpire(const std::vector<std::string>& cmd) {
    if (cmd.size() < 3) {
        return RespSerializer::Error("ERR wrong number of arguments for 'expire' command");
    }

    std::string key = cmd[1];
    int seconds;

    try {
        seconds = std::stoi(cmd[2]);
    } catch (...) {
        return RespSerializer::Error("ERR value is not an integer or out of range");
    }

    if (seconds <= 0) {
        return RespSerializer::Error("ERR timeout is negative");
    }

    if (store->Expire(key, seconds)) {
        return RespSerializer::Integer(1);
    }

    return RespSerializer::Integer(0);
}

// TTL key - get time-to-live
std::string CommandHandler::HandleTTL(const std::vector<std::string>& cmd) {
    if (cmd.size() < 2) {
        return RespSerializer::Error("ERR wrong number of arguments for 'ttl' command");
    }

    std::string key = cmd[1];
    int ttl = store->TTL(key);

    return RespSerializer::Integer(ttl);
}

// FLUSHDB - clear all data
std::string CommandHandler::HandleFlushDB(const std::vector<std::string>& cmd) {
    store->FlushDB();
    return RespSerializer::SimpleString("OK");
}

// EXEC - execute all queued commands atomically (MULTI/EXEC transaction)
std::string CommandHandler::HandleExec(const std::vector<std::string>& cmd, TransactionState& transaction) {
    if (!transaction.inTransaction) {
        return RespSerializer::Error("ERR EXEC without MULTI");
    }

    // Execute all queued commands and collect responses
    std::vector<std::string> responses;
    for (const auto& queuedCmd : transaction.queuedCommands) {
        // Each command acquires its own lock
        std::string response = HandleCommand(queuedCmd);
        responses.push_back(response);
    }

    // Clear transaction state
    transaction.queuedCommands.clear();
    transaction.inTransaction = false;

    // Return all responses as RESP array
    return RespSerializer::Array(responses);
}

// SYNC - send AOF replay to replica
// NOTE: This is a special command that needs special handling in server
// It sends the AOF file and the client (replica) should handle streaming
std::string CommandHandler::HandleSync(const std::vector<std::string>& cmd) {
    // For SYNC, we return a special marker that tells the server
    // to stream the AOF file to this client connection
    // The actual file streaming is done in server.cpp
    return "__SYNC_MARKER__";
}

// CONFIG GET/SET - configure server parameters
std::string CommandHandler::HandleConfig(const std::vector<std::string>& cmd) {
    if (cmd.size() < 2) {
        return RespSerializer::Error("ERR wrong number of arguments for 'config' command");
    }

    std::string subCmd = ToUpper(cmd[1]);

    if (subCmd == "GET") {
        if (cmd.size() < 3) {
            return RespSerializer::Error("ERR wrong number of arguments for 'config|get' command");
        }
        std::string param = ToUpper(cmd[2]);

        if (param == "MAXMEMORY") {
            size_t maxMemory = store->GetMaxMemory();
            return RespSerializer::Array({
                "maxmemory",
                std::to_string(maxMemory)
            });
        } else if (param == "MEMORY-USED") {
            size_t memUsed = store->GetMemoryUsed();
            return RespSerializer::Array({
                "memory-used",
                std::to_string(memUsed)
            });
        } else {
            return RespSerializer::Array({});
        }

    } else if (subCmd == "SET") {
        if (cmd.size() < 4) {
            return RespSerializer::Error("ERR wrong number of arguments for 'config|set' command");
        }
        std::string param = ToUpper(cmd[2]);
        std::string value = cmd[3];

        if (param == "MAXMEMORY") {
            try {
                size_t bytes = std::stoull(value);
                store->SetMaxMemory(bytes);
                return RespSerializer::SimpleString("OK");
            } catch (...) {
                return RespSerializer::Error("ERR value is not an integer or out of range");
            }
        } else {
            return RespSerializer::Error("ERR Unsupported CONFIG parameter: " + param);
        }
    } else {
        return RespSerializer::Error("ERR Unknown subcommand or wrong number of arguments for 'config' command");
    }
}
