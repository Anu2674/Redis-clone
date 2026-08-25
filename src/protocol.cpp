#include "protocol.h"
#include <sstream>
#include <iostream>
#include <cstring>
#include <vector>

#ifdef _WIN32
    #include <winsock2.h>
    #define READ(s, b, n) recv(s, (char*)b, n, 0)
#else
    #include <unistd.h>
    #define READ(s, b, n) read(s, b, n)
#endif

// Read a line until \n (with persistent buffering for pipelined commands)
std::string RespParser::ReadLine() {
    std::string line;
    char readBuf[SOCKET_READ_SIZE];

    while (true) {
        // If buffer is empty, read more data
        if (bufPos >= buffer.length()) {
            int n = READ(clientSocket, readBuf, SOCKET_READ_SIZE);
            if (n <= 0) {
                throw std::runtime_error("Connection closed");
            }
            buffer.append(readBuf, n);
        }

        // Process bytes from buffer until we find \n
        while (bufPos < buffer.length()) {
            char ch = buffer[bufPos++];
            if (ch == '\n') {
                return line;
            }
            if (ch != '\r') {
                line += ch;
            }
        }
    }
}

// Helper: read one byte from buffer (ensuring we have data)
char RespParser::ReadByte() {
    char readBuf[SOCKET_READ_SIZE];

    while (true) {
        if (bufPos >= buffer.length()) {
            int n = READ(clientSocket, readBuf, SOCKET_READ_SIZE);
            if (n <= 0) {
                throw std::runtime_error("Connection closed");
            }
            buffer.append(readBuf, n);
        }

        if (bufPos < buffer.length()) {
            return buffer[bufPos++];
        }
    }
}

// Parse a complete RESP message
std::shared_ptr<RespValue> RespParser::Parse() {
    char firstByte = ReadByte();

    // Debug: log the byte we read
    if (firstByte < 32 || firstByte > 126) {
        std::cerr << "DEBUG: Read byte with value " << (int)firstByte << " (expected printable)\n";
    }

    switch (firstByte) {
        case '+': return ParseSimpleString();
        case '-': return ParseError();
        case ':': return ParseInteger();
        case '$': return ParseBulkString();
        case '*': return ParseArray();
        default:
            std::cerr << "DEBUG: Invalid RESP type byte: " << (int)firstByte << "\n";
            throw std::runtime_error(std::string("Invalid RESP type: ") + firstByte);
    }
}

// Parse simple string: +OK\r\n
std::shared_ptr<RespValue> RespParser::ParseSimpleString() {
    auto resp = std::make_shared<RespValue>(RespType::SimpleString);
    resp->value = ReadLine();
    return resp;
}

// Parse error: -ERR\r\n
std::shared_ptr<RespValue> RespParser::ParseError() {
    auto resp = std::make_shared<RespValue>(RespType::Error);
    resp->value = ReadLine();
    return resp;
}

// Parse integer: :1000\r\n
std::shared_ptr<RespValue> RespParser::ParseInteger() {
    auto resp = std::make_shared<RespValue>(RespType::Integer);
    resp->value = ReadLine();
    return resp;
}

// Parse bulk string: $5\r\nHELLO\r\n
std::shared_ptr<RespValue> RespParser::ParseBulkString() {
    std::string lengthStr = ReadLine();
    int length;
    try {
        length = std::stoi(lengthStr);
    } catch (const std::exception& e) {
        throw std::runtime_error("Invalid bulk string length: " + lengthStr);
    }

    auto resp = std::make_shared<RespValue>(RespType::BulkString);

    // Special case: -1 means null
    if (length == -1) {
        resp->value = "";
        return resp;
    }

    // Sanity check: length shouldn't be absurdly large (prevent memory bomb)
    if (length < 0 || length > 536870912) {  // 512MB limit
        throw std::runtime_error("Bulk string length out of bounds: " + std::to_string(length));
    }

    // Read exactly 'length' bytes from persistent buffer
    std::string data;
    for (int i = 0; i < length; i++) {
        data += ReadByte();  // Read from persistent buffer, not socket
    }

    resp->value = data;

    // Read trailing \r\n
    ReadLine();

    return resp;
}

// Parse array: *3\r\n$3\r\nSET\r\n...
std::shared_ptr<RespValue> RespParser::ParseArray() {
    std::string sizeStr = ReadLine();
    int size;
    try {
        size = std::stoi(sizeStr);
    } catch (const std::exception& e) {
        throw std::runtime_error("Invalid array size: " + sizeStr);
    }

    auto resp = std::make_shared<RespValue>(RespType::Array);

    // Special case: -1 means null
    if (size == -1) {
        return resp;
    }

    // Sanity check: array size shouldn't be absurdly large
    if (size < 0 || size > 1000000) {  // 1M elements limit
        throw std::runtime_error("Array size out of bounds: " + std::to_string(size));
    }

    // Recursively parse each element
    for (int i = 0; i < size; i++) {
        resp->array.push_back(Parse());
    }

    return resp;
}

// Serialize functions
std::string RespSerializer::SimpleString(const std::string& s) {
    return "+" + s + "\r\n";
}

std::string RespSerializer::Error(const std::string& s) {
    return "-" + s + "\r\n";
}

std::string RespSerializer::Integer(int i) {
    return ":" + std::to_string(i) + "\r\n";
}

std::string RespSerializer::BulkString(const std::string& s) {
    return "$" + std::to_string(s.length()) + "\r\n" + s + "\r\n";
}

std::string RespSerializer::NullBulkString() {
    return "$-1\r\n";
}

std::string RespSerializer::Array(const std::vector<std::string>& arr) {
    std::string result = "*" + std::to_string(arr.size()) + "\r\n";
    for (const auto& s : arr) {
        result += BulkString(s);
    }
    return result;
}

// Parse command from RESP array
std::vector<std::string> ParseCommand(const std::shared_ptr<RespValue>& resp) {
    std::vector<std::string> result;

    if (resp->type != RespType::Array) {
        throw std::runtime_error("Expected array, got different type");
    }

    if (resp->array.empty()) {
        throw std::runtime_error("Empty array");
    }

    for (const auto& element : resp->array) {
        if (element->type != RespType::BulkString) {
            throw std::runtime_error("Expected bulk string in array");
        }
        result.push_back(element->value);
    }

    return result;
}
