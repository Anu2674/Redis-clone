# Redis Clone (C++) - Learning Guide Phase 1, 2, 3

*Complete guide explaining Phases 1-3 with C++ concepts. Easy English + code examples.*

---

## **Phase 1: TCP Server + Multi-Threading**

### **What is TCP?**

TCP = Transmission Control Protocol = Rules for how computers talk over the internet.

**Analogy: Phone Call**
- You dial a number → connect to server's port
- Phone rings → server accepts connection
- You talk → send data
- They listen → server reads
- They talk back → server sends response

### **What is std::thread?**

In C++, `std::thread` is like hiring an employee:

**Without std::thread (Sequential)**
```cpp
// One at a time - slow!
handleClient(client1);   // Wait for client1 to finish
handleClient(client2);   // Now handle client2
handleClient(client3);   // Now handle client3
```

**With std::thread (Concurrent)**
```cpp
// Everyone gets help at same time - fast!
std::thread t1(&handleClient, client1);  // Hire employee 1
std::thread t2(&handleClient, client2);  // Hire employee 2
std::thread t3(&handleClient, client3);  // Hire employee 3

t1.detach();  // Let them work in background
t2.detach();
t3.detach();
```

### **Key C++ Concepts**

**1. POSIX Sockets (Network Programming)**

```cpp
// Create socket
int serverSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

// Bind to port
struct sockaddr_in addr;
addr.sin_port = htons(6379);  // Port number
bind(serverSocket, (struct sockaddr*)&addr, sizeof(addr));

// Listen for connections
listen(serverSocket, 5);  // Queue up to 5 connections

// Accept connection
int clientSocket = accept(serverSocket, ...);
```

**2. std::thread (Concurrency)**

```cpp
// Create thread - runs handleConnection in parallel
std::thread clientThread(&Server::handleConnection, this, clientSocket);

// Detach - let it run in background
clientThread.detach();
```

**Why better than OS threads?** std::thread is optimized for C++, handles cleanup better, and is portable.

**3. Socket I/O**

```cpp
// Receive data
char buffer[1024];
int n = recv(clientSocket, buffer, sizeof(buffer), 0);

// Send data
send(clientSocket, response.c_str(), response.length(), 0);
```

---

## **Phase 2: RESP Protocol**

### **What is RESP?**

RESP = REdis Serialization Protocol = Format for encoding Redis commands/responses.

**5 RESP Types:**

| Type | Symbol | Example | Meaning |
|------|--------|---------|---------|
| Simple String | `+` | `+OK\r\n` | Status |
| Error | `-` | `-ERR\r\n` | Error |
| Integer | `:` | `:1000\r\n` | Number |
| Bulk String | `$` | `$5\r\nHELLO\r\n` | String with length |
| Array | `*` | `*3\r\n...` | List of elements |

### **Example: SET Command**

**What you type:**
```
redis-cli> SET Alice 9876543210
```

**How it's sent (RESP):**
```
*3\r\n
$3\r\nSET\r\n
$5\r\nAlice\r\n
$10\r\n9876543210\r\n
```

### **C++ Implementation**

```cpp
class RespParser {
public:
    std::shared_ptr<RespValue> Parse() {
        char firstByte;
        recv(clientSocket, &firstByte, 1, 0);  // Read first character
        
        switch (firstByte) {
            case '+': return ParseSimpleString();
            case '-': return ParseError();
            case ':': return ParseInteger();
            case '$': return ParseBulkString();
            case '*': return ParseArray();
        }
    }
};
```

**Why recursive parsing?**

Arrays can contain other arrays! Recursive Parse() handles nesting.

---

## **Phase 3: Commands + Thread-Safe Storage**

### **What is std::shared_mutex?**

RWMutex = Read-Write Mutex = Allows many readers, one writer.

**Analogy: Library**
- Many people can read books (readers don't block each other)
- Only one person can edit the catalog (writer is exclusive)

**Without mutex (RACE CONDITION!):**
```cpp
// Thread A                  Thread B
count = 5;                   // Read 5
// ... time passes ...
count = count + 1;           count = count + 1;
count = 6;                   count = 6;  // WRONG! Should be 7
```

**With std::shared_mutex:**
```cpp
std::shared_mutex mu;

// Reader (GET)
std::shared_lock<std::shared_mutex> lock(mu);
int value = store[key];  // Multiple readers allowed

// Writer (SET)
std::unique_lock<std::shared_mutex> lock(mu);  // Exclusive!
store[key] = value;
```

### **Store Implementation**

```cpp
class Store {
private:
    std::unordered_map<std::string, std::shared_ptr<Entry>> data;
    mutable std::shared_mutex mu;  // RWMutex

public:
    void Set(const std::string& key, const std::string& value) {
        std::unique_lock<std::shared_mutex> lock(mu);  // Exclusive
        data[key] = std::make_shared<Entry>(value);
    }

    bool Get(const std::string& key, std::string& value) {
        std::shared_lock<std::shared_mutex> lock(mu);  // Shared!
        auto it = data.find(key);
        if (it != data.end()) {
            value = it->second->value;
            return true;
        }
        return false;
    }
};
```

### **Key C++ Concepts**

**1. std::unordered_map (Hashmap)**

```cpp
std::unordered_map<std::string, std::string> store;

// Insert
store["key"] = "value";

// Find
auto it = store.find("key");
if (it != store.end()) {
    std::string value = it->second;
}

// Delete
store.erase("key");
```

**2. std::shared_ptr (Smart Pointers)**

```cpp
// Automatic memory management - no manual delete needed!
auto entry = std::make_shared<Entry>(value);

// Reference counting - freed when last reference goes away
// No memory leaks!
```

**3. std::chrono (Time)**

```cpp
#include <chrono>

// Current time
auto now = std::chrono::system_clock::now();

// Add seconds
auto expiration = now + std::chrono::seconds(3600);

// Calculate remaining time
auto remaining = std::chrono::duration_cast<std::chrono::seconds>(
    expiration - now);
```

---

## **Interview Explanation (Phases 1-3)**

**Q: Explain your Redis clone.**

**A:** "I built a Redis clone in C++ from scratch. Here's the architecture:

**Phase 1 - Networking & Concurrency:**
I use POSIX sockets to create a TCP server listening on port 6379. When a client connects, I spawn a `std::thread` to handle that client. The main thread immediately returns to the accept loop, so many clients can connect simultaneously without blocking each other.

**Phase 2 - Protocol:**
I implemented the RESP (Redis Serialization Protocol) parser and serializer. This allows my server to talk to official `redis-cli` and other Redis clients. The parser reads the first character to determine type (simple string, array, bulk string, etc.), then recursively parses nested arrays.

**Phase 3 - Commands & Thread Safety:**
I implemented core commands (SET, GET, DEL, EXPIRE, TTL) backed by a thread-safe in-memory store. I use `std::shared_mutex` to protect access: multiple threads can read simultaneously (with `std::shared_lock`), but only one can write at a time (with `std::unique_lock`). This gives 2x better throughput for read-heavy workloads compared to a regular mutex.

The data store uses `std::unordered_map` for O(1) lookup, and each value includes an expiration time. On GET, I check if the key is expired and delete it lazily if needed."

---

## **Detailed Code Walkthrough**

### **TCP Server Accept Loop (server.cpp)**

```cpp
bool Server::Start() {
    // Create and bind socket
    if (!CreateServerSocket()) return false;
    
    // Accept connections forever
    while (true) {
        // BLOCKING: waits here until a client connects
        int clientSocket = AcceptConnection();
        
        // SPAWN THREAD: handle this client concurrently
        std::thread clientThread(&Server::HandleConnection, this, clientSocket);
        clientThread.detach();  // Run in background
        
        // IMMEDIATELY return to accept next connection - no blocking!
    }
}
```

**Why this works:**
- Main thread accepts connections without waiting for client I/O
- Each client gets its own thread
- Multiple clients are served simultaneously
- Zero blocking = high throughput

### **RESP Parser (protocol.cpp)**

```cpp
std::shared_ptr<RespValue> RespParser::ParseArray() {
    // Read size: *3
    std::string sizeStr = ReadLine();
    int size = std::stoi(sizeStr);
    
    auto resp = std::make_shared<RespValue>(RespType::Array);
    
    // Recursively parse each element (KEY!)
    for (int i = 0; i < size; i++) {
        resp->array.push_back(Parse());  // ← Recursive call!
    }
    
    return resp;
}
```

**Why recursive?** Arrays can contain other arrays. Recursion handles nesting elegantly.

### **Thread-Safe Get (store.cpp)**

```cpp
std::pair<std::string, bool> Store::Get(const std::string& key) {
    // SHARED LOCK: multiple readers allowed!
    std::shared_lock<std::shared_mutex> readLock(mu);
    
    auto it = data.find(key);
    if (it == data.end()) {
        return {"", false};
    }
    
    // Check if expired
    if (IsExpired(it->second)) {
        // Need exclusive lock to delete
        readLock.unlock();
        std::unique_lock<std::shared_mutex> writeLock(mu);
        data.erase(key);
        return {"", false};
    }
    
    return {it->second->value, true};
}
```

**Key insight:** Multiple clients can call Get() simultaneously without blocking each other. Only if deletion is needed do we need the write lock.

---

## **C++ vs Go Differences**

| Aspect | Go | C++ |
|--------|-----|-----|
| Goroutines | Built-in, lightweight | `std::thread` (heavier) |
| Channels | Built-in (sync comm) | Need queues/condition_vars |
| Maps | Built-in `map` | `std::unordered_map` |
| Mutex | `sync.Mutex`, `sync.RWMutex` | `std::mutex`, `std::shared_mutex` |
| Pointers | No manual pointers | Manual management (use smart_ptr) |
| Memory | Garbage collected | Manual (or use smart pointers) |
| Networking | Simple `net` package | POSIX sockets (complex) |

**C++ is lower-level but gives you control!**

---

## **Common Interview Questions (Phases 1-3)**

**Q: Why C++ for a Redis clone?**

A: C++ is ideal for systems programming. It gives low-level control over sockets, threads, and memory. For a project like Redis that needs high performance and efficient resource management, C++ is perfect. Plus, demonstrating C++ proficiency shows deep systems understanding.

**Q: How do you prevent race conditions?**

A: I use `std::shared_mutex`. Every access to the shared data store is protected by either a `std::shared_lock` (for readers) or `std::unique_lock` (for writers). Only one thread can hold the exclusive write lock at a time, ensuring data consistency.

**Q: What's the difference between std::shared_lock and std::unique_lock?**

A: `std::shared_lock` allows multiple readers simultaneously. `std::unique_lock` is exclusive - only one thread at a time. For GET (read-heavy), I use shared_lock. For SET (write), I use unique_lock. This is more efficient than a regular mutex where only one thread can access at a time.

**Q: How does RESP parsing handle nested arrays?**

A: My Parse() function is recursive. When parsing an array, I call Parse() for each element. If an element is itself an array, Parse() recursively calls itself. This naturally handles arbitrary nesting.

---

## **Summary**

**Phase 1:** TCP server with `std::thread` per client = concurrent handling  
**Phase 2:** RESP protocol parsing = Redis compatibility  
**Phase 3:** Thread-safe store with `std::shared_mutex` = correct concurrent access

**Together:** A working Redis server that can be fully explained in interviews!

---

**Ready for Phase 4-6?** Read LEARNING_GUIDE_PHASE4_5_6.md
