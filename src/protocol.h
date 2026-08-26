#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <string>
#include <vector>
#include <memory>
#include <cstdint>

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
// Supports both blocking and non-blocking sockets
class RespParser {
private:
    int clientSocket;
    std::string buffer;       // Buffer for unprocessed data from socket
    size_t bufPos = 0;        // Current position in buffer
    bool nonBlockingMode = false;
    bool hasIncompleteData = false;

public:
    RespParser(int socket, bool nonBlocking = false)
        : clientSocket(socket), nonBlockingMode(nonBlocking) {}

    // Parse a complete RESP message
    // Returns nullptr if incomplete (in non-blocking mode) or on error
    std::shared_ptr<RespValue> Parse();

    // Check if there's incomplete data waiting for more socket reads
    bool HasIncompleteData() const { return hasIncompleteData; }

    // Feed external data into the buffer (for non-blocking mode)
    void FeedData(const uint8_t* data, size_t len) {
        buffer.append((const char*)data, len);
    }

private:
    std::shared_ptr<RespValue> ParseSimpleString();
    std::shared_ptr<RespValue> ParseError();
    std::shared_ptr<RespValue> ParseInteger();
    std::shared_ptr<RespValue> ParseBulkString();
    std::shared_ptr<RespValue> ParseArray();

    // Helpers: read from persistent buffer
    char ReadByte();
    std::string ReadLine();

    // Non-blocking read helper: returns false if would block
    bool TryReadFromSocket();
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
