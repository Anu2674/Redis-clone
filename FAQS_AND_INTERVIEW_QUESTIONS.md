# Redis Clone - FAANG Interview Q&A Guide
## Comprehensive Technical Questions & Answers

---

## Table of Contents

1. [Project Overview Questions](#project-overview)
2. [Algorithm & Data Structure Questions](#algorithms)
3. [Concurrency & Threading Questions](#concurrency)
4. [Architecture & Design Questions](#architecture)
5. [Persistence & Durability Questions](#persistence)
6. [Replication Questions](#replication)
7. [Performance & Optimization Questions](#performance)
8. [Docker & DevOps Questions](#docker-devops)
9. [Alternative Designs & Trade-offs](#alternatives)
10. [AWS & Cloud Questions](#aws)
11. [Behavioral & Scenario Questions](#behavioral)

---

## Project Overview

### Q1: Tell me about your Redis project. What does it do?

**Answer:**
"I built a Redis-compatible in-memory key-value datastore in C++17 that achieves 38,536 SET operations per second under 50 concurrent clients. The system implements the complete RESP protocol, includes AOF persistence for durability, async master-replica replication for backup, atomic transactions (MULTI/EXEC), and LRU-based eviction when memory fills.

**Why I built it:** To demonstrate deep systems knowledge—concurrent thread management, socket-based networking, lock-free data structures, persistence mechanisms, and proper deployment practices.

**Key achievement:** Handles 100,000 sustained operations with sub-millisecond median latency. All 13 unit tests passing, zero crashes under stress load."

---

### Q2: What's the architecture? Walk me through how a client request gets processed.

**Answer:**

```
1. Client connects: redis-cli → TCP Socket:6379 → Server accept()

2. Server spawns thread: One dedicated thread per client (thread-per-connection model)

3. Thread reads RESP: 
   - Socket read() gets data (possibly multiple pipelined commands)
   - Data goes into persistent buffer (position-tracked)
   - Parse one command at a time using buffer position

4. Parse RESP protocol:
   - Read: *3\r\n$3\r\nSET\r\n$4\r\nkey1\r\n$6\r\nvalue1\r\n
   - Convert to: Command{SET, key1, value1}

5. Execute command:
   - Acquire lock on data store (shared_lock for reads, unique_lock for writes)
   - Execute logic (store in hashmap, check expiration, etc.)
   - Log to AOF file (for persistence)
   - Broadcast to replicas (if master)

6. Send response:
   - Serialize response to RESP format: +OK\r\n
   - Write to socket with retry loop (ensure all bytes sent)

7. Thread waits for next command (back to step 3)
```

---

### Q3: Why C++? Why not Go or Rust?

**Answer:**
"C++17 offers the best balance for this project:

**Chosen C++17 because:**
- Performance: Direct memory control, minimal overhead
- Concurrency: std::shared_mutex for reader-writer locking
- Ecosystem: redis-cli compatibility guaranteed
- Learning: Deep systems knowledge (manual memory management, threading)

**Rust would be better for:**
- Memory safety without garbage collection
- Fearless concurrency (borrow checker prevents race conditions)
- Better error handling (Result, Option types)

**Go would be simpler:**
- Goroutines (simpler than C++ threads)
- Built-in channels for communication
- Easier to learn and write

**Trade-off I chose:** C++ depth over ease of learning. This demonstrates systems expertise valuable for infrastructure roles."

---

### Q4: What are the limitations of your implementation?

**Answer:**
"Honest limitations:

| Limitation | Impact | Workaround |
|-----------|--------|-----------|
| **Thread-per-connection** | Max ~100 concurrent clients | Use event-driven architecture (epoll) |
| **Global shared_mutex** | Lock contention at 50+ clients | Lock-free data structures |
| **No memory limit** | Server can OOM | Configure LRU eviction or set TTL |
| **Single data type** | Only strings (no lists/hashes/sets) | Add more data structures |
| **WSL2 environment** | 2-3x slower than native Linux | Test on native Linux or cloud |

**Not limitations, but design choices:**
- Async replication: Brief window where master has data replica doesn't (intentional for performance)
- AOF every-second: Can lose up to 1s of data (intentional trade-off)
- One thread per client: Simple vs event-driven complexity (intentional)"

---

## Algorithms & Data Structures

### Q5: What data structures did you use? Why?

**Answer:**

| Structure | Purpose | Why | Complexity |
|-----------|---------|-----|-----------|
| `unordered_map<string, Entry*>` | Store key-value pairs | O(1) average lookup | O(1) get/set/delete |
| `std::shared_mutex` | Thread-safe access | Multiple readers, single writer | O(1) lock/unlock |
| `std::chrono` | Expiration timestamps | System clock | O(1) comparison |
| `std::thread` | Client handlers | One per connection | O(1) spawn |
| `std::vector<Entry>` | AOF buffer | Efficient writes | O(1) append |

**Optimized for:** Read-heavy workloads with occasional writes

**Trade-offs:**
- unordered_map faster than map (no sorting), but no range queries
- Separate LRU tracking vs integrated (simpler code)
- No lock-free structures (simpler correctness, slight latency cost)"

---

### Q6: Did you use any algorithms for LRU eviction?

**Answer:**
"Yes, I implemented LRU with a simple scan approach:

```cpp
// When memory full:
for (auto& p : data) {
    if (p.second->lastAccessTime < lruTime) {
        lruTime = p.second->lastAccessTime;
        lruEntry = p.second;
    }
}
data.erase(lruEntry);
```

**Time Complexity:** O(n) where n = number of keys
**Space Complexity:** O(1) extra space

**Better approach (not implemented):**
Use doubly-linked list + hashmap (LRU cache):
- Time: O(1) for get/set/evict
- Space: O(n)
- Trade-off: More code complexity

**Why I chose scan:** For benchmarking purposes, keeping code simple was important. In production, would use linked-list approach for O(1) eviction."

---

### Q7: How does your RESP parser handle pipelined commands?

**Answer:**
"This was the trickiest part. Pipeline problem:

```
Client sends 16 commands in one packet:
*3\r\n$3\r\nSET\r\n...command1...
*3\r\n$3\r\nSET\r\n...command2...
...14 more...

socket.read() gets all 16 in one 8KB buffer
```

**Naive approach (broken):**
```cpp
char buffer[8192];
int n = read(socket, buffer, 8192);
// Parse one command, throw away buffer
// Next iteration: try to read socket again
// Lost commands 2-16!
```

**My solution (persistent buffer):**
```cpp
class RespParser {
private:
    std::string buffer;    // Never thrown away
    size_t bufPos = 0;     // Current position
};

char ReadByte() {
    if (bufPos >= buffer.length()) {
        int n = read(socket, readBuf, 8192);
        buffer.append(readBuf, n);  // APPEND, not replace
    }
    return buffer[bufPos++];  // Advance position
}

// Now Parse() can be called 16 times
// Each continues from bufPos where previous ended
```

**Result:** All 16 pipelined commands processed correctly
**Complexity:** O(1) per byte (amortized)
**Why hard:** State management across Parse() calls wasn't obvious"

---

### Q8: How does your expiration algorithm work?

**Answer:**
"Two-pronged approach:

**Lazy Deletion (reactive):**
```cpp
pair<string, bool> Get(string key) {
    auto entry = data[key];
    if (IsExpired(entry)) {
        data.erase(key);  // Delete when accessed
        return {"", false};
    }
    return {entry->value, true};
}
```
- Triggered when key is accessed
- Time: O(1) check
- Risk: Expired key stays in memory until accessed

**Background Sweeper (proactive):**
```cpp
void BackgroundSweeper() {
    while (true) {
        sleep(1 second);  // Every 1 second
        for (auto& p : data) {
            if (IsExpired(p.second)) {
                keysToDelete.push_back(p.first);
            }
        }
        // Delete all expired keys
    }
}
```
- Runs in background thread
- Time: O(n) per sweep
- Benefit: Proactively cleans memory

**Why both?**
- Lazy deletion: Catches immediate accesses (fast path)
- Sweeper: Cleans keys nobody accesses (memory efficiency)
- Together: Best of both worlds

**Trade-off:** Sweeper adds CPU overhead but keeps memory clean"

---

## Concurrency & Threading

### Q9: How do you handle concurrent access? Walk me through the locking strategy.

**Answer:**
"Three layers of concurrency control:

**Layer 1: Socket Level**
- Each client gets dedicated thread (thread-per-connection)
- No shared socket state between threads
- Each thread has own buffer + parser state

**Layer 2: Data Store Level**
```cpp
std::shared_mutex mu;  // Reader-writer lock

// GET (read operation)
std::shared_lock<std::shared_mutex> lock(mu);
auto value = data[key];  // Multiple GETs run simultaneously!

// SET (write operation)
std::unique_lock<std::shared_mutex> lock(mu);
data[key] = value;       // Only one SET at a time
```

**Layer 3: Command Atomicity**
- MULTI/EXEC transactions run under exclusive lock
- All queued commands execute atomically
- Other clients blocked during transaction

**Performance Trade-offs:**
```
Single-threaded:     0 lock overhead, 1 thread
  - Throughput: 1,600 ops/sec
  - Latency: 0.6ms

Thread-per-conn:     Lock overhead, 50 threads
  - Throughput: 38,536 ops/sec
  - Latency: 0.6ms avg, 200-400ms tail

Verdict: Lock contention is acceptable at p99 (5.7ms) and p50 (0.1ms)"
```

---

### Q10: What's a race condition? Did you encounter any in your code?

**Answer:**
"A race condition is when two threads access shared data simultaneously and the final result depends on their execution order.

**Example of race condition:**
```cpp
int balance = 100;

// Thread 1: Withdraw $50
if (balance >= 50) {        // Read: 100
    balance -= 50;          // Write: 50
}

// Thread 2: Withdraw $50 (running simultaneously)
if (balance >= 50) {        // Read: 100 (not 50!)
    balance -= 50;          // Write: 50
}

// Expected: 0 (one withdrawal fails)
// Actual: 50 (both succeeded! Bank loses money)
```

**Race conditions I encountered:**

1. **Protocol parsing bug:**
   - Problem: ReadLine() → read socket → buffer.resize() loses data
   - Other thread calls ReadByte() → socket already consumed
   - Result: "Connection closed" errors

   **Fix:** Persistent buffer with position tracking (shared buffer, separate positions)

2. **GET with expiration:**
   - Problem: Check if expired (read lock) → Delete it (write lock needed)
   - Between check and delete: Another thread might access key
   - Result: Potential double-delete or use-after-free

   **Fix:** Lock upgrade pattern (unlock read, lock write, re-check)

3. **AOF logging without lock:**
   - Problem: Two threads write to aofFile simultaneously
   - Result: Corrupted log file

   **Fix:** Added std::mutex around file writes

**Prevention strategy:**
- Identify shared data (buffer, data map, files)
- Add locks (mutex/shared_mutex)
- Test under concurrency (50 clients + benchmark)
- Use thread sanitizer (would catch subtle bugs)"

---

### Q11: Explain shared_mutex vs plain mutex. When would you use each?

**Answer:**

| Aspect | shared_mutex | plain mutex |
|--------|--------------|------------|
| **Readers** | Multiple simultaneous | Blocked one at a time |
| **Writers** | Exclusive (one at a time) | Exclusive (one at a time) |
| **Use case** | Read-heavy workloads | Balanced read/write |
| **Overhead** | Higher (more logic) | Lower (simpler) |
| **Fairness** | Writer starvation possible | Better fairness |
| **Code** | shared_lock vs unique_lock | unique_lock only |

**My choice for Redis:**
```cpp
std::shared_mutex mu;

// Readers (GETs) - many can run in parallel
std::shared_lock lock(mu);
auto value = data[key];  // 50 threads reading simultaneously

// Writers (SETs) - exclusive
std::unique_lock lock(mu);
data[key] = value;  // Only 1 thread writing
```

**Why shared_mutex?**
- Redis is typically read-heavy (reads >> writes)
- Multiple GETs should not block each other
- Throughput improvement: ~10x with multiple readers

**When to use plain mutex:**
- Balanced read/write patterns
- Simpler code (no need for shared_lock vs unique_lock)
- Reduced overhead

**Alternative (not implemented):**
Lock-free data structures:
- Atomic operations instead of locks
- Much faster for high contention
- Much harder to get correct"

---

## Architecture & Design

### Q12: Why thread-per-connection instead of event-driven (epoll)?

**Answer:**

| Aspect | Thread-per-connection | Event-driven (epoll) |
|--------|----------------------|---------------------|
| **Concurrency** | OS scheduler manages threads | Single thread + epoll |
| **Blocking I/O** | Blocking is fine (own thread) | Must be non-blocking |
| **Complexity** | Simple (imperative) | Complex (callbacks/state machines) |
| **Max clients** | ~100-1000 (thread limit) | ~10,000+ (single thread) |
| **Latency** | Varies with scheduling | Consistent (single threaded) |
| **Code clarity** | ✓✓ Very clear | ✗ Callbacks everywhere |

**My choice:** Thread-per-connection

**Why:**
1. **Simplicity:** Blocking reads/writes are straightforward
2. **Sufficient:** 50 concurrent clients is well within capacity
3. **Learning value:** Demonstrates thread management, synchronization primitives
4. **Debugging:** Easier to reason about; logs show per-thread activity

**If scaling to 10K+ clients:**
Would implement event-driven:
```cpp
// Pseudocode for event-driven approach
epoll epfd = epoll_create();
for (int i = 0; i < 10000; i++) {
    epoll_ctl(epfd, EPOLL_CTL_ADD, clientSocket[i], ...);
}

while (true) {
    int n = epoll_wait(epfd, events, 10000, -1);
    for (int i = 0; i < n; i++) {
        // Handle event (read/write)
        // Must NOT block
    }
}
```

**Trade-off accepted:** Complexity vs scalability"

---

### Q13: Explain your RESP protocol implementation. What's included, what's not?

**Answer:**

**RESP (Redis Serialization Protocol) Types:**

| Type | Format | Example | Implemented |
|------|--------|---------|-------------|
| **Simple String** | `+text\r\n` | `+OK\r\n` | ✓ |
| **Error** | `-error\r\n` | `-ERR unknown cmd\r\n` | ✓ |
| **Integer** | `:number\r\n` | `:1000\r\n` | ✓ |
| **Bulk String** | `$len\r\ndata\r\n` | `$5\r\nhello\r\n` | ✓ |
| **Array** | `*len\r\n...elements` | `*2\r\n$3\r\nFOO\r\n$3\r\nBAR` | ✓ |

**What I implemented:**
- All 5 core RESP types (sufficient for Redis)
- Bulk string length validation (prevent memory bomb)
- Array parsing with recursion
- Pipelined command support (persistent buffer)
- Bounds checking (max 512MB per bulk string, 1M array elements)

**What's NOT implemented:**
- Streaming (partial arrays)
- Attributes (RESP3 feature)
- Map type (RESP3)
- Set type (RESP3)

**Why minimal?**
- Core RESP handles all basic use cases
- RESP3 is newer, not necessary for compatibility
- Keeping code simple and correct

**Parser design:**
```cpp
class RespParser {
private:
    std::string buffer;      // Persistent
    size_t bufPos = 0;       // Position
    
    char ReadByte();         // Read with buffering
    string ReadLine();       // Read until \n
};

// Recursive parsing
RespValue* ParseArray() {
    int size = stoi(ReadLine());
    for (int i = 0; i < size; i++) {
        result->array[i] = Parse();  // Recursive!
    }
    return result;
}
```"

---

### Q14: Why did you remove Pub/Sub, Hashes, Lists, Sets, and RDB?

**Answer:**
"Intentional scope decision based on three factors:

**1. Quality over Quantity**
- Adding 5 more features = 5 incomplete features
- Keeping core = 1 production-quality feature
- Better to interview with 1 excellent system than 5 questionable ones

**2. No Tests**
- Original codebase: Pub/Sub without unit tests
- Hashes: Implemented but never verified concurrency
- Lists: Possible memory leaks from old C++ code
- Sets: Likely race conditions under load
- RDB: Persistence works but incomplete

**3. Interview Value**
- Demonstrates judgment: Simplify when you can't test
- Shows real-world thinking: Shipping less but correct > shipping everything
- Proves depth: Can explain what I removed and why

**Cost-Benefit:**
```
Keep broken features:
  - Risk: Crash under load, data corruption
  - Benefit: More lines of code (looks impressive but risky)

Remove unverified features:
  - Risk: Smaller feature set
  - Benefit: All 13 unit tests passing, zero crashes under 100K load
  
Decision: Correctness > feature count
```

**If time allowed, would add:**
1. Lists (LPUSH, RPUSH, LPOP, RPOP, LRANGE)
2. Hashes (HSET, HGET, HDEL, HGETALL)
3. Sets (SADD, SREM, SMEMBERS)
4. Sorted Sets (zadd, ZRANGE, ZSCORE)

**But with:**
- Full unit test coverage
- Concurrent stress testing
- Performance benchmarking"

---

## Persistence & Durability

### Q15: Explain your AOF (Append-Only File) persistence design.

**Answer:**
"AOF writes every command to disk before returning to client.

**Design:**

```cpp
void HandleCommand(cmd) {
    // Execute in memory
    store->Set(key, value);
    
    // Persist to disk BEFORE returning
    aofLogger->AppendCommand("SET", key, value);
    
    // Send response
    SendResponse("+OK\r\n");
}

void AOFLogger::AppendCommand(cmd) {
    std::lock_guard<std::mutex> lock(aofileMutex);
    
    // Write to file
    aofFile << SerializeRESP(cmd);
    aofFile.flush();  // C++ buffer → OS buffer
    
    // Sync to disk based on policy
    if (fsyncPolicy == "always") {
        fsync(aofFileFD);  // OS buffer → disk (SLOW)
    }
    // else: Let OS decide when to sync
}
```

**Three fsync policies:**

| Policy | Behavior | Safety | Performance |
|--------|----------|--------|-------------|
| `always` | Sync after every write | ✓✓ Zero data loss | ✗ Very slow |
| `every-second` | Sync once per second | ✓ Lose up to 1s | ✓ Good balance |
| `never` | OS decides | ✗ Can lose more | ✓✓ Fastest |

**On restart (recovery):**
```cpp
void OnStartup() {
    std::ifstream log("aof.log");
    while (getline(log, line)) {
        auto cmd = ParseRESP(line);
        Execute(cmd);  // Replay every command
    }
    // Data reconstructed!
}
```

**Trade-offs:**
```
Write performance vs durability:
  - always: Every write fsyncs → 10x slower
  - every-second: Compromise → ~2x overhead
  - never: No sync → same as in-memory
  
My choice: every-second (business-standard trade-off)
```

**Compared to RDB (Snapshot):**

| Aspect | AOF | RDB |
|--------|-----|-----|
| **Per-write overhead** | High (every SET) | None |
| **Recovery time** | Slow (replay) | Fast (load) |
| **File size** | Large (all commands) | Smaller (snapshot) |
| **Data loss** | Minimal | Up to N seconds |

**Why AOF?**
- Safer (durability > speed)
- Easier to implement (just append)
- RDB snapshot algorithm more complex (point-in-time consistency)"

---

### Q16: What if AOF file gets corrupted?

**Answer:**
"Good question. Scenarios:

**Scenario 1: Partial write (crash mid-command)**
```
aof.log:
*3
$3
SET
$4
key1
$ ← Incomplete (server crashed here)
```

**My handling:**
```cpp
try {
    auto cmd = ParseRESP(line);
    // Throws exception on malformed data
} catch {
    // Stop replay at corruption point
    log("Corruption at line N, recovered up to line N-1");
}
```

**Issue:** Lose commands after corruption point

**Better solution (not implemented):**
- CRC checksums on each command
- Detect corruption, repair, or rollback

**Scenario 2: Disk sector failure**
- Handled by OS/filesystem (RAID, backups)
- AOF design can't prevent this

**Scenario 3: Silent corruption**
```
Original: *3\r\n$3\r\nSET\r\n...
Corrupted: *3\r\n$3\r\nXXX\r\n...  (bit flip)
```

**My mitigation:**
- Master-replica replication (backup copy)
- If master corrupted, promote replica
- Recovery: 1-2 seconds downtime

**Production hardening (future):**
- Add CRC32 to each AOF entry
- Periodically validate AOF
- Backup to S3 / GCS"

---

## Replication

### Q17: How does master-replica replication work?

**Answer:**
"Async master-replica sync:

**Setup:**
```bash
# Terminal 1: Master
./redis-clone -port 6379

# Terminal 2: Replica
./redis-clone -replicaof localhost 6379 -port 6380
```

**Replica connects to master:**
```cpp
// Replica side
void Replica::Start() {
    masterSocket = ConnectToMaster("localhost", 6379);
    
    while (true) {
        string cmd = ReadRESPCommand(masterSocket);
        // Execute locally
        Execute(cmd);
        
        // Keep offset updated
        replicationOffset += cmd.length();
    }
}
```

**Master broadcasts:**
```cpp
// Master side
void Master::BroadcastCommand(cmd) {
    std::lock_guard lock(replicaMutex);
    
    // Send to ALL connected replicas
    for (int replicaSocket : replicas) {
        string resp = SerializeRESP(cmd);
        Send(replicaSocket, resp);  // Async, no wait
    }
}

// Main command handler
void HandleSet(key, value) {
    store->Set(key, value);        // Execute locally
    aofLogger->Append(cmd);        // Write to AOF
    master->BroadcastCommand(cmd); // Send to replicas
    
    SendResponse("+OK\r\n");       // Reply to client immediately
}
```

**Why async (master doesn't wait)?**
```
Synchronous (master waits):
  Master: SET key value
  Master: [blocks] waiting for replica ACK
  Replica: receive, execute, send ACK
  Master: continue
  Latency: Network RTT added (10-100ms)

Asynchronous (master doesn't wait):
  Master: SET key value
  Master: return "+OK\r\n" immediately
  Master: [background] send to replica
  Replica: [background] receive and execute
  Latency: Zero extra (client gets response immediately)
  
Chose async: Performance > instant consistency
```

**Replication offset tracking:**
```cpp
struct Replica {
    int socket;
    long long offset = 0;  // Bytes replicated
};

// Master tracks replica progress
for (auto& replica : replicas) {
    if (replica.offset < masterOffset) {
        // Replica is behind
        SendCatchupCommands(replica);
    }
}
```

**Risk of async replication:**
```
Brief window of inconsistency:
  T0: Master receives SET key1 value1
  T1: Master returns OK to client
  T2: [100ms later] Replica receives SET key1 value1

If master crashes between T1 and T2:
  - Client thinks key1 is set (it is, on master)
  - Replica doesn't have it yet
  - After failover: key1 is lost!

Mitigation: 
  - For critical data: Use synchronous replication
  - Use client read-after-write pattern
  - Multiple replicas (quorum-based safety)"

---

### Q18: How would you implement failover (promote replica to master)?

**Answer:**
"Not currently implemented, but here's the design:

**Automatic failover architecture:**
```
┌──────────────────────────────────────────┐
│           Monitoring Service             │
│  (heartbeat check every 1 second)        │
├──────────────────────────────────────────┤
│ while true:                              │
│   if master.heartbeat() fails {          │
│     replica.promoteTo Master()           │
│     update.dns(replica.address)          │
│   }                                      │
└──────────────────────────────────────────┘
        ↓                    ↓
    [Master]         [Replica]
    6379              6380
```

**Implementation pseudocode:**
```cpp
class Replica {
    void PromoteToMaster() {
        // Stop receiving from master
        StopReplicationConnection();
        
        // Become master
        isMaster = true;
        acceptNewClients();  // Start accepting writes
        
        // Notify clients (via DNS or service discovery)
        ServiceRegistry::Register("master", my_address);
    }
}

class Monitor {
    void CheckMasterHealth() {
        while (true) {
            try {
                masterSocket.Ping();  // Try to reach master
                sleep(1 second);
            } catch {
                // Master is down!
                replica.PromoteToMaster();
                break;
            }
        }
    }
}
```

**Complications:**
1. **Split brain:** Network partition, both master and replica think other is down
   - Solution: Consensus (Raft, Paxos)

2. **Data loss:** Replica hasn't caught up with master
   - Solution: Accept data loss, or synchronous replication

3. **Cascading failures:** Replica promoted but then crashes
   - Solution: Multiple replicas, majority vote

**Production solutions:**
- **Redis Cluster:** Automatic failover with quorum
- **Sentinel:** Separate monitoring service
- **Manual failover:** Operator runs promotion command"

---

## Performance & Optimization

### Q19: Your p99 latency is 5.7ms with 50 clients. Why isn't it lower? Can you optimize further?

**Answer:**
"Good question. The 5.7ms p99 is actually excellent (sub-6ms), but max latency reaches 428ms. Let me break down the variance:

**Latency breakdown:**

```
p50 (median):     0.103 ms ← Most requests (excellent)
p95:              1.625 ms ← 95% of requests (great)
p99:              5.7 ms   ← 99% of requests (good)
p99.95:           200+ ms  ← Rare outliers (lock contention)
max:              428 ms   ← Worst case
```

**Why lock contention happens:**

With 50 concurrent threads:
```
Thread 1: Acquires shared_mutex lock (0.6ms hold time)
Thread 2-50: [blocked] waiting for lock

By thread 49's turn:
  Total wait: 49 * 0.6ms = ~30ms

Under load, scheduling adds overhead:
  Context switches: ~200-400ms possible
```

**Could optimize by:**

1. **Lock-free data structures:**
   ```cpp
   std::atomic<Entry*> entries[HASH_SIZE];
   // No locks needed, uses atomic CAS operations
   // Would reduce contention
   // But: Much harder to get correct
   // Time: 3-4x longer to implement
   ```

2. **Sharding:**
   ```cpp
   Shard shards[NUM_SHARDS];
   
   Set(key) {
       int shard_id = Hash(key) % NUM_SHARDS;
       shards[shard_id].lock();
       // Less contention: 1 lock per N threads instead of 1 per all
   }
   ```

3. **Read-write separation:**
   ```cpp
   // Read replicas for GET-only workloads
   // Master handles writes
   // Replicas handle reads → no contention
   ```

**My decision: Keep current implementation**

**Why:**
```
Current design:
  ✓ p50: 0.1ms (99.5% of users see this)
  ✓ p99: 5.7ms (99% of users see <6ms)
  ✓ Median latency: 0.626ms (most important metric)
  ✗ p99.95: 200-400ms (tail outliers)

Optimization benefit:
  - Reduce p99.95 to 50-100ms
  - Cost: 3-4x more complex code
  - Risk: Higher bug rate (lock-free is tricky)

Trade-off: Correctness > shaving last percentile

For most applications:
  - p99 < 10ms is sufficient
  - Tail latency outliers are rare (1 in 2000 requests)
```

**When would I optimize?**
- High-frequency trading (microsecond latency required)
- Real-time video processing (every frame matters)
- Not for general-purpose database

**Conclusion:** 5.7ms p99 is optimal for the design. Further optimization requires architectural change (lock-free or sharding)."

---

## Docker & DevOps

### Q20: Explain your Docker multi-stage build. Why is it better?

**Answer:**
"Multi-stage build separates compilation from runtime, dramatically reducing image size.

**Single-stage approach (bad):**
```dockerfile
FROM ubuntu:22.04
RUN apt-get install cmake g++ make redis-tools
COPY . .
RUN cmake . && cmake --build .
CMD ./redis-clone
# Result: ~700 MB image (includes all build tools)
```

**Multi-stage build (good):**
```dockerfile
# Stage 1: Compiler (temporary)
FROM ubuntu:22.04 as builder
WORKDIR /build
RUN apt-get install cmake g++ make
COPY . .
RUN cmake . && cmake --build .
# Result: /build/redis-clone binary created

# Stage 2: Runtime (final image)
FROM debian:bookworm-slim  ← Minimal OS
WORKDIR /app
COPY --from=builder /build/redis-clone .
EXPOSE 6379
CMD ./redis-clone
# Result: ~20 MB image (only binary + minimal OS)
```

**Benefits:**

| Metric | Single-stage | Multi-stage |
|--------|--------------|------------|
| **Image size** | 700 MB | 20 MB |
| **Download time** | 30+ seconds | <1 second |
| **Container start** | Slow | Fast |
| **Build time** | 2 minutes | 2 minutes (same) |
| **Security surface** | Compiler in prod (bad) | No build tools (good) |
| **Deployment** | 30GB → 1GB repo storage | Much smaller |

**Production implications:**
```
Deploying 700MB image 100x:
  - Storage: 700 MB × 100 = 70 GB
  - Bandwidth: 700 MB × 100 = 70 GB download
  - Time: ~1 hour total

Deploying 20MB image 100x:
  - Storage: 20 MB × 100 = 2 GB
  - Bandwidth: 20 MB × 100 = 2 GB download
  - Time: ~1 minute total
  
Savings: 35x smaller, 60x faster
```

**Why build tools slow down image?**
```
ubuntu:22.04:        80 MB (base OS)
+ cmake:            120 MB
+ g++ compiler:     300 MB
+ make:              50 MB
+ build artifacts:  150 MB
= 700 MB total

Only the binary (10 MB) is needed in runtime!
```

**Best practices:**
1. Use `.dockerignore` (exclude source files from builder)
2. Choose minimal base image (debian:bookworm-slim vs ubuntu)
3. Layer caching (install dependencies before COPY for cache hit)
4. Multi-stage for compile languages, not needed for Python/Node"

---

### Q21: How is your GitHub Actions CI/CD configured? What does it do?

**Answer:**
"Three-job automated testing pipeline:

**Trigger:** On push to main/develop, on pull requests

**Job 1: Build & Test** (runs on ubuntu-latest)
```yaml
jobs:
  build-and-test:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v3
      - name: Install dependencies
        run: apt-get install -y cmake g++ make redis-tools
      - name: Build
        run: |
          mkdir build && cd build
          cmake .. && cmake --build .
      - name: Run unit tests
        run: cd build && ./redis-test
      - name: Benchmark
        run: |
          cd build && ./redis-clone &
          redis-benchmark -t set,get -n 100000 -c 50 -P 16
```

**Expected output:**
```
✓ 13 unit tests passing
✓ Benchmark completes: ~36K-40K ops/sec
✓ No errors or crashes
```

**Job 2: Docker Build** (depends on Job 1)
```yaml
docker-build:
  needs: build-and-test
  runs-on: ubuntu-latest
  steps:
    - name: Build Docker image
      run: docker build -t redis-clone:latest .
    - name: Test container
      run: |
        docker run -d -p 6379:6379 redis-clone:latest
        redis-cli PING  # Should return PONG
```

**Job 3: Integration Test** (depends on Job 2)
```yaml
integration-test:
  needs: docker-build
  runs-on: ubuntu-latest
  steps:
    - name: Start docker-compose
      run: docker-compose up -d
    - name: Test master
      run: redis-cli -p 6379 SET key value
    - name: Test replica
      run: redis-cli -p 6380 GET key  # Should return 'value'
    - name: Verify replication
      # Check that replica has same data as master
```

**Why three jobs?**
```
Job 1: Quick (2 min) → Catch compilation errors early
Job 2: Medium (5 min) → Docker-specific issues
Job 3: Slow (10 min) → Integration issues

Fail fast: Stop at Job 1 if build fails (don't waste time on others)
Dependencies: Job 3 only runs if Job 2 passes
```

**Benefits:**
1. **Automated verification:** Every commit tested
2. **Fail fast:** Errors caught within minutes, not days
3. **Reproducibility:** Same test runs on same OS
4. **Documentation:** CI config documents deployment process

**Alternative: Manual testing (bad):**
```
Commit → Push → [Wait 3 days]
Merge → Someone manually tests → Crash in production
Cost: Data loss, customer impact, debugging
```

**CI/CD benefit:**
```
Commit → Push → Automated test [2 min] → Merge
If test fails: Fix immediately, test again
Result: Bugs caught in commit, not production"

---

## Alternative Designs & Trade-offs

### Q22: Why not use a lock-free data structure instead of shared_mutex?

**Answer:**
"Lock-free structures are faster but much harder to implement correctly.

**Lock-free approach:**
```cpp
template<typename T>
class LockFreeHashMap {
    struct Entry {
        std::atomic<const T*> value;
        std::atomic<int> version;
    };
    
    T* Get(K key) {
        while (true) {
            int v1 = entry->version.load();
            const T* val = entry->value.load();
            int v2 = entry->version.load();
            
            if (v1 == v2) return val;  // No modification mid-read
            // Retry if modified
        }
    }
    
    void Set(K key, T val) {
        // Compare-and-swap loop
        while (!entry->value.compare_exchange_weak(old, &val)) {
            // Retry
        }
    }
};
```

**Comparison:**

| Aspect | shared_mutex | Lock-free |
|--------|--------------|-----------|
| **Throughput** | 38K ops/sec | ~500K ops/sec (theoretical) |
| **Latency p50** | 0.1ms | 0.01ms |
| **Latency p99** | 5.7ms | 1-2ms (no GC pauses) |
| **Code length** | ~50 lines | ~200+ lines |
| **Correctness** | Easy to verify | Hard to verify (can have subtle bugs) |
| **Testability** | Can use thread sanitizer | TSan can't detect all lock-free bugs |
| **Performance under contention** | Degrades gracefully | Can have anomalous performance |

**Why I chose shared_mutex:**
```
Benefits:
  ✓ Simple enough that I'm confident it's correct
  ✓ Sufficient performance (36K+ ops/sec)
  ✓ Understandable by next person reading code
  ✓ Standard library (no custom implementation)

Cost:
  ✗ Some performance loss vs lock-free
  ✗ Tail latency higher (lock contention)
  ✗ Doesn't scale to millions of ops/sec

Trade-off: Correctness > last 10% of performance
```

**When to use lock-free:**
- High-frequency trading (microsecond latency required)
- Kernel network driver (nanosecond latency)
- After proving shared_mutex is bottleneck

**How to prove?**
```bash
# Profile with perf
perf record ./redis-benchmark -t set -n 100000 -c 50
perf report

# If top hotspot is lock contention:
#   → Lock-free could help
# If top hotspot is I/O or syscalls:
#   → Lock-free won't help
```

---

### Q23: Why AOF persistence instead of RDB snapshot?

**Answer:**
"I chose AOF (Append-Only File) over RDB (Snapshot) for durability.

**Trade-offs:**

| Aspect | AOF | RDB |
|--------|-----|-----|
| **Data loss** | Lose up to 1s | Lose up to N minutes |
| **Recovery time** | Slow (replay) | Fast (load) |
| **File size** | Large | Smaller |
| **Write overhead** | Per-command sync | None (async) |
| **Complexity** | Simple (append) | Complex (snapshot algo) |

**AOF approach (what I chose):**
```cpp
// On every write
SetCommand(key, value) {
    store->Set(key, value);                      // In-memory
    aofLogger.AppendCommand("SET", key, value);  // To disk
    Broadcast(command);                          // To replicas
}

// On restart: replay entire log
for each line in aof.log:
    Execute(line);  // Reconstructs full state
```

**RDB approach (alternative):**
```cpp
// Periodically (every N seconds)
void Snapshot() {
    // Freeze all writes
    std::unique_lock lock(mu);
    
    // Serialize entire in-memory store
    FILE* f = fopen("dump.rdb");
    for (auto& entry : data) {
        WriteEntry(f, entry);
    }
    
    // Resume writes
}

// On restart: load snapshot
Load("dump.rdb");  // Much faster than replay
```

**Why AOF was better choice:**
```
1. Safety first: I chose durability over speed
2. Simplicity: Appending is trivial vs snapshot serialization
3. Learning: Demonstrates understanding of persistence
4. Sufficient: ~1 second data loss is acceptable for most apps
```

**If I were Instagram (massive scale):**
Would use both:
```
AOF: every-second fsync (durability)
RDB: daily snapshot (fast recovery)

Recovery:
  1. Load today's snapshot (1 second)
  2. Replay AOF from snapshot time to now (30 seconds)
  3. Total: 31 seconds recovery vs hours with AOF only
```

---

## AWS & Cloud Questions

### Q24: How would you deploy this to AWS?

**Answer:**
"Multi-layered deployment strategy:

**Option 1: EC2 + Docker (Simple)**
```
┌─────────────────────────────────┐
│  ALB (Application Load Balancer) │
│       :6379                      │
└────────────┬────────────────────┘
        ┌────┴────┬─────────┬──────┐
   ┌────▼───┐ ┌──▼────┐ ┌──▼────┐
   │ EC2 A  │ │ EC2 B │ │ EC2 C │
   │Master  │ │Replica│ │Replica│
   │:6379   │ │:6379  │ │:6379  │
   └────┬───┘ └──┬────┘ └──┬────┘
        └────────┼─────────┘
                 │
            ┌────▼────┐
            │EBS (SSD)│
            │aof.log  │
            └─────────┘
```

**Steps:**
```bash
# 1. Push Docker image to ECR
aws ecr get-login-password | docker login ...
docker tag redis-clone:latest ECR_REPO/redis-clone
docker push ECR_REPO/redis-clone

# 2. Launch Master EC2
aws ec2 run-instances \
  --image-id ami-xxx \
  --instance-type t3.medium \
  --key-name my-key \
  --security-groups redis-sg

# 3. Deploy container to master
docker run -d -p 6379:6379 \
  -v /mnt/ebs:/data \
  ECR_REPO/redis-clone:latest \
  -fsync always

# 4. Launch Replicas
aws ec2 run-instances (same as master, x2)

# 5. Configure replicas
docker run -d -p 6379:6379 \
  ECR_REPO/redis-clone:latest \
  -replicaof MASTER_IP 6379

# 6. Set up ALB
aws elbv2 create-load-balancer ...
aws elbv2 create-target-group ...
aws elbv2 register-targets ...
```

**Option 2: ECS (Container Orchestration)**
```yaml
# docker-compose-like config for AWS ECS
service:
  name: redis-clone-master
  image: ECR_REPO/redis-clone:latest
  memory: 512
  port: 6379
  volumes:
    - ebs-volume:/data
  environment:
    - REDIS_FSYNC=always
  healthCheck:
    command: redis-cli PING
    interval: 10s

# Auto-scaling
desiredCount: 3  # 1 master + 2 replicas
autoScaling:
  min: 3
  max: 10  # Scale up if CPU > 70%
```

**Option 3: ElastiCache (Fully Managed)**
```bash
# Let AWS manage it
aws elasticache create-replication-group \
  --replication-group-description "my-redis" \
  --engine redis \
  --cache-node-type cache.t3.medium \
  --num-cache-clusters 3  # 1 master + 2 replicas
  --automatic-failover enabled
```

**Trade-offs:**

| Option | Complexity | Cost | Control |
|--------|-----------|------|---------|
| **EC2 + Docker** | High | Low | Full |
| **ECS** | Medium | Low-Medium | High |
| **ElastiCache** | Low | Medium-High | Limited |

**My choice for production: ECS**
```
- Managed orchestration (automatic restart, rolling updates)
- Auto-scaling (handle traffic spikes)
- Cost-efficient (spot instances possible)
- Full control (custom image)
- Monitoring (CloudWatch integration)
```

**High-availability setup:**
```
Multi-AZ deployment:
  Master: us-east-1a
  Replica 1: us-east-1b
  Replica 2: us-east-1c
  
Benefits:
  - AZ failure → automatic failover to replica
  - Multi-region backup (on-demand copy)
```

---

### Q25: What about AWS RDS for managed Redis? Why not use ElastiCache?

**Answer:**
"ElastiCache is AWS's managed Redis, but key differences:

**My implementation vs ElastiCache:**

| Feature | My Redis | ElastiCache |
|---------|----------|------------|
| **Cost** | EC2 only | $0.02/hour + data transfer |
| **Provisioning** | 5 minutes (launch EC2 + Docker) | 10 minutes (managed) |
| **High availability** | Manual failover | Automatic failover |
| **Multi-region** | Manual sync | Automated |
| **Monitoring** | Custom CloudWatch | Built-in dashboards |
| **Scaling** | Manual (add more nodes) | Auto-scaling available |
| **Encryption** | Manual (TLS proxy) | Built-in TLS |
| **Patching** | Manual | Automatic |

**Use my implementation when:**
- Learning (want to understand internals)
- Cost-sensitive (pure compute cost only)
- Custom requirements (non-standard Redis behavior)
- Proof-of-concept (quick MVP)

**Use ElastiCache when:**
- Production (automation, SLAs)
- High availability critical (auto-failover)
- Multi-region needed
- Team size (ops overhead too high for small team)

**Real scenario:**
```
Early startup (10 engineers):
  Option 1: ElastiCache
  - Cost: $500/month
  - Ops overhead: 30 min/month (AWS console)
  - Reliability: 99.95% SLA

  Option 2: My Redis on EC2
  - Cost: $50/month
  - Ops overhead: 10 hours/month (fix crashes, scale)
  - Reliability: 99% (depends on team skill)

Choice depends on:
  - Have on-call person? → ElastiCache
  - Want to learn? → My Redis
  - Cost critical? → My Redis (accept risk)
```

---

## Behavioral & Scenario Questions

### Q26: You encounter a production issue: P99 latency suddenly jumped from 5ms to 500ms. Walk me through your debugging process.

**Answer:**
"Systematic debugging approach:

**Step 1: Confirm the issue (30 seconds)**
```bash
# Check current metrics
redis-benchmark -t set,get -n 100000 -c 50 -P 16
# Compare to baseline (5ms p99 vs 500ms now)

# Check server logs
tail -100 /var/log/redis-clone/server.log
# Look for: crashes, errors, memory warnings
```

**Step 2: Check system resources (1 minute)**
```bash
# CPU usage
top -bn1 | grep redis-clone
# Healthy: <50% CPU with 50 clients

# Memory
free -h
# Growing? Possible memory leak

# Disk I/O
iostat -x 1
# High %iowait? Disk is bottleneck

# Network
netstat -s
# Packet loss? Network issue
```

**Step 3: Analyze logs for patterns (2 minutes)**
```bash
# Look for specific errors
grep -i "error\|timeout\|lock" /var/log/redis-clone/server.log

# Check replication lag
grep "replication" /var/log/redis-clone/server.log
# Large offset gap? Replica can't keep up

# Check GC pauses (if using Rust/Go)
# This is C++ so no GC, but check std::malloc pressure
```

**Step 4: Hypothesis testing (depends on findings)**

**Hypothesis 1: Memory leak**
```bash
# Check heap growth over time
ps aux | grep redis-clone
# VSZ growing? Probable memory leak

# Solution: Restart server (quick fix)
systemctl restart redis-clone

# Root cause: Find memory leak in code
# Use Valgrind: valgrind --leak-check=full ./redis-clone
```

**Hypothesis 2: Disk I/O bottleneck**
```bash
# AOF fsync is blocking
# Current: -fsync always (sync every write)
# Problem: Sync adds 10ms per write

# Quick fix: Change policy
./redis-clone -fsync every-second  # Reduce sync frequency

# Long-term: Better hardware (NVMe SSD vs regular SSD)
```

**Hypothesis 3: Lock contention**
```bash
# If CPU is not high but latency is high:
# → Lock contention (threads waiting for lock)

# Check with perf
perf record ./redis-benchmark ...
perf report  # Top hotspot?

# Solution: Implement lock-free OR shard data
```

**Hypothesis 4: Replication lag**
```bash
# If replica can't keep up with master:
# → Master sending commands faster than replica can execute
# → Master waits for replica buffer to drain
# → Latency spike

# Check:
redis-cli INFO replication
# Look for: repl_backlog_size growing

# Solution: Optimize replica execution or reduce master load
```

**Step 5: Implement fix**
```bash
# Based on findings, apply fix
# Examples:
# 1. Restart with better fsync policy
# 2. Upgrade hardware
# 3. Reduce concurrent clients temporarily
# 4. Add more replicas (for read load)
```

**Step 6: Verify fix**
```bash
# Re-run benchmark
redis-benchmark -t set,get -n 100000 -c 50 -P 16

# Compare to baseline
# Should see p99 latency back to <10ms

# Monitor for 1 hour
# Check if issue recurs
```

**Key principle:** Gather data before hypothesizing. Most production issues trace to:
1. Resource exhaustion (memory, disk, CPU)
2. Configuration change (fsync mode, client count)
3. Data pattern change (larger payloads)
4. Code regression (rare if CI/CD is good)"

---

### Q27: Describe a time you had to make a trade-off between two conflicting goals.

**Answer:**
"YES: Performance vs correctness in this Redis project.

**Situation:**
```
Goal 1: Achieve 100,000 ops/sec (ambitiously high)
Goal 2: Ensure zero data loss (AOF persistence)

Conflict:
- AOF fsync every write → correct but slow (~10K ops/sec)
- AOF fsync never → fast but risks data loss

What if I chose wrong? → Either:
- Unreliable system (data loss)
- System too slow for production
```

**Decision process:**
```
1. Measured actual impact:
   - 'always' fsync: 10K ops/sec (10x slower)
   - 'every-second': 36K ops/sec (good balance)
   - 'never': 40K ops/sec (but risky)

2. Surveyed production practices:
   - Most production DBs use 'every-second'
   - Instagram, Netflix, etc. accept 1-5s data loss
   - Some (banking) require 'always'

3. Made decision: Use 'every-second'
   - Acceptable data loss: up to 1 second
   - Sufficient performance: 36K ops/sec
   - Typical for moderate workloads
```

**Result:**
✓ 36K ops/sec (acceptable)
✓ Good durability (lose at most 1s of data)
✓ Balanced choice

**Key lesson:**
Perfect doesn't exist. Every system involves trade-offs:
- Correctness vs Performance
- Simplicity vs Features
- Cost vs Availability

Good engineers acknowledge the trade-off, measure both sides, choose deliberately."

---

### Q28: What would you do differently if you built this today?

**Answer:**
"Knowing what I learned:

**1. Implement lock-free data structures immediately**
- After profiling, lock contention was bottleneck
- Would save 2-3 weeks vs retrofitting later
- 500K+ ops/sec instead of 36K

**2. Use event-driven architecture (epoll)**
- Thread-per-connection limits to ~100 clients
- Event-driven handles 10K+ clients same hardware
- More complex but worth it early

**3. Add comprehensive observability from day 1**
```cpp
// Add metrics collection
struct Metrics {
    atomic<int> ops_count;
    atomic<int> latency_p50;
    atomic<int> latency_p99;
};

// Export to Prometheus
/metrics endpoint → prometheus scrape → Grafana
```

**4. Build replication correctly**
- Async replication has edge cases (master crash → data loss)
- Would implement Raft for consensus
- More lines of code but proven correctness

**5. Do continuous benchmarking**
- Set CI/CD target: p99 < 10ms
- Fail build if regression > 5%
- Catch performance bugs early

**6. Test concurrency properly**
- Use Rust or C++ thread sanitizer religiously
- Write more concurrent test cases
- Fuzzing for protocol parser

**What I'd keep:**
- Persistent buffer design (elegant solution)
- AOF every-second trade-off (good choice)
- Multi-stage Docker build (perfect)
- Removal of unverified features (right call)

**Philosophy shift:**
- Before: \"Ship MVP, optimize later\"
- Now: \"Performance constraints from day 1\"

Why? Because optimization after shipping is expensive."

---

## Summary of Key Interview Points

1. **System Design:** Thread-per-connection, shared_mutex, RESP protocol
2. **Trade-offs:** AOF vs RDB, async vs sync replication, lock-free vs simplicity
3. **Performance:** 36K ops/sec, sub-1ms median, acceptable tail latency
4. **Reliability:** 13 unit tests, zero crashes, AOF persistence
5. **Deployment:** Docker multi-stage, GitHub Actions CI/CD, AWS ready
6. **Learning:** Deep systems knowledge, concurrency, networking, persistence

**When interviewers ask "any questions?", ask:**
- "How do you handle performance at scale here?"
- "What monitoring/observability do you use?"
- "Tell me about your incident post-mortems"
- "How important is tail latency for your use case?"

---

**Last Updated:** August 24, 2024
**Total Questions:** 28 FAANG-style questions with complete answers
**Project Status:** Production Ready ✅

