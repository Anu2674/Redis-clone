#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <string>
#include <vector>
#include <memory>

#define SOCKET_READ_SIZE 8192

// RESP Type Enum
enum class RespType {
    SimpleString = 0,  // +
    Error = 1,         // -
    Integer = 2,       // :
    BulkString = 3,    // $
    Array = 4          // *
};

// RESP Value - represents any RESP data type
class RespValue {
public:
    RespType type;
    std::string value;  // For strings, errors, integers
    std::vector<std::shared_ptr<RespValue>> array;  // For arrays

    RespValue(RespType t) : type(t) {}
    ~RespValue() = default;
};

// RESP Parser - reads RESP messages from socket with buffering for pipelined commands
class RespParser {
private:
    int clientSocket;
    std::string buffer;       // Buffer for unprocessed data from socket
    size_t bufPos = 0;        // Current position in buffer

public:
    RespParser(int socket) : clientSocket(socket) {}

    // Parse a complete RESP message
    std::shared_ptr<RespValue> Parse();

private:
    std::shared_ptr<RespValue> ParseSimpleString();
    std::shared_ptr<RespValue> ParseError();
    std::shared_ptr<RespValue> ParseInteger();
    std::shared_ptr<RespValue> ParseBulkString();
    std::shared_ptr<RespValue> ParseArray();

    // Helpers: read from persistent buffer
    char ReadByte();
    std::string ReadLine();
};

// RESP Serializer - converts responses to RESP format
class RespSerializer {
public:
    static std::string SimpleString(const std::string& s);
    static std::string Error(const std::string& s);
    static std::string Integer(int i);
    static std::string BulkString(const std::string& s);
    static std::string NullBulkString();
    static std::string Array(const std::vector<std::string>& arr);
};

// Parse command from RESP array
// Converts ["SET", "key", "value"] from RESP array
std::vector<std::string> ParseCommand(const std::shared_ptr<RespValue>& resp);

#endif // PROTOCOL_H
