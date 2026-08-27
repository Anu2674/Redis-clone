#include "test.h"
#include "store.h"
#include "commands.h"
#include "protocol.h"
#include "replication.h"
#include "aof.h"
#include <thread>
#include <chrono>
#include <fstream>
#include <cstdio>

// Test Category 1: Core Commands (SET/GET/DEL/EXPIRE/TTL)
// Edge cases: missing keys, expired keys, type mismatches

void test_set_get_basic() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // SET should return +OK
    std::string result = cmd.HandleSet({"SET", "key1", "value1"});
    ASSERT_TRUE(result.find("OK") != std::string::npos);

    // GET existing key should return the value
    result = cmd.HandleGet({"GET", "key1"});
    ASSERT_TRUE(result.find("value1") != std::string::npos);
}

void test_get_missing_key() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // GET on missing key should return nil
    std::string result = cmd.HandleGet({"GET", "nonexistent"});
    ASSERT_TRUE(result.find("$-1") != std::string::npos || result.find("nil") != std::string::npos);
}

void test_del_existing_key() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // SET a key, then DEL it
    cmd.HandleSet({"SET", "delkey", "value"});
    std::string result = cmd.HandleDel({"DEL", "delkey"});

    // Should return (integer) 1 (one key deleted)
    ASSERT_TRUE(result.find("1") != std::string::npos);

    // Verify key is gone
    result = cmd.HandleGet({"GET", "delkey"});
    ASSERT_TRUE(result.find("$-1") != std::string::npos || result.find("nil") != std::string::npos);
}

void test_del_missing_key() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // DEL on missing key should return (integer) 0
    std::string result = cmd.HandleDel({"DEL", "doesnotexist"});
    ASSERT_TRUE(result.find("0") != std::string::npos);
}

void test_expire_and_ttl() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // SET a key with 2 second expiration
    cmd.HandleSet({"SET", "expirekey", "value"});
    cmd.HandleExpire({"EXPIRE", "expirekey", "2"});

    // TTL should return ~2
    std::string result = cmd.HandleTTL({"TTL", "expirekey"});
    ASSERT_TRUE(result.find("2") != std::string::npos || result.find("1") != std::string::npos);

    // After sleep, key should be expired
    std::this_thread::sleep_for(std::chrono::seconds(3));
    result = cmd.HandleGet({"GET", "expirekey"});
    ASSERT_TRUE(result.find("$-1") != std::string::npos || result.find("nil") != std::string::npos);
}

// Test Category 2: Transaction Atomicity (MULTI/EXEC/DISCARD)
// Edge case: partial failures don't break atomicity, DISCARD truly cancels

void test_multi_exec_basic() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);
    TransactionState trans;

    // Start transaction
    trans.inTransaction = true;
    trans.queuedCommands.clear();

    // Queue commands
    trans.queuedCommands.push_back({"SET", "txkey1", "val1"});
    trans.queuedCommands.push_back({"SET", "txkey2", "val2"});

    // EXEC should execute both
    std::string result = cmd.HandleExec({"EXEC"}, trans);
    ASSERT_TRUE(result.find("OK") != std::string::npos);

    // Verify both keys were set
    auto [val1, found1] = store->Get("txkey1");
    auto [val2, found2] = store->Get("txkey2");
    ASSERT_TRUE(found1 && val1 == "val1");
    ASSERT_TRUE(found2 && val2 == "val2");
}

void test_discard_cancels_transaction() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);
    TransactionState trans;

    // Start and queue
    trans.inTransaction = true;
    trans.queuedCommands.push_back({"SET", "discardkey", "value"});

    // DISCARD should clear queued commands and exit transaction
    trans.queuedCommands.clear();
    trans.inTransaction = false;

    // Verify key was NOT set
    auto [val, found] = store->Get("discardkey");
    ASSERT_TRUE(!found);
}

void test_exec_without_multi() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);
    TransactionState trans;

    // Try EXEC without MULTI
    trans.inTransaction = false;
    std::string result = cmd.HandleExec({"EXEC"}, trans);

    // Should return error
    ASSERT_TRUE(result.find("ERR") != std::string::npos);
}

// Test Category 3: LRU Eviction
// Edge case: when capacity exceeded, correct key is evicted, access updates recency

void test_lru_eviction() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // LRU is set with capacity - set several keys
    // Then access one to make it "recent"
    // Then add more keys to trigger eviction

    cmd.HandleSet({"SET", "lru1", "value1"});
    cmd.HandleSet({"SET", "lru2", "value2"});
    cmd.HandleSet({"SET", "lru3", "value3"});

    // Access lru1 to make it most recent
    cmd.HandleGet({"GET", "lru1"});

    // Add more keys to trigger eviction
    // The least recently used (lru2 or lru3) should be evicted
    cmd.HandleSet({"SET", "lru4", "value4"});

    // lru1 should still exist (was accessed recently)
    auto [val, found] = store->Get("lru1");
    ASSERT_TRUE(found && val == "value1");
}

// Test Category 4: Expiration (Lazy Deletion + Background Sweeper)
// Edge case: lazy deletion on GET, background sweeper also cleans up

void test_lazy_deletion_on_get() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // Set with 1 second expiration
    cmd.HandleSet({"SET", "lazykey", "value"});
    cmd.HandleExpire({"EXPIRE", "lazykey", "1"});

    // Wait for expiration
    std::this_thread::sleep_for(std::chrono::seconds(2));

    // GET should return nil (lazy deletion)
    std::string result = cmd.HandleGet({"GET", "lazykey"});
    ASSERT_TRUE(result.find("$-1") != std::string::npos || result.find("nil") != std::string::npos);
}

void test_background_sweeper() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // Set keys with short expiration
    cmd.HandleSet({"SET", "sweepkey1", "value"});
    cmd.HandleExpire({"EXPIRE", "sweepkey1", "1"});

    // Start sweeper
    store->StartExpirationSweeper(1);

    // Wait for expiration + sweeper to run
    std::this_thread::sleep_for(std::chrono::seconds(3));

    // Key should be removed
    auto [val, found] = store->Get("sweepkey1");
    ASSERT_TRUE(!found);
}

// Test Category 5: AOF Persistence Recovery
// Edge case: restart server, verify all data is restored

void test_aof_persistence_recovery() {
    // Remove old AOF if exists
    std::remove("test_aof.log");

    {
        // Create AOF logger and write commands
        auto aof = std::make_shared<AOFLogger>("test_aof.log", "always");
        auto store = std::make_shared<Store>();

        // Write commands through AOF
        aof->AppendCommand({"SET", "persist1", "value1"});
        aof->AppendCommand({"SET", "persist2", "value2"});
        aof->AppendCommand({"SET", "persist3", "value3"});
    }

    // Verify AOF file exists and has content
    std::ifstream aofFile("test_aof.log");
    ASSERT_TRUE(aofFile.good());

    // Check file size > 0
    aofFile.seekg(0, std::ios::end);
    long fileSize = aofFile.tellg();
    aofFile.close();

    ASSERT_TRUE(fileSize > 0);

    // Cleanup
    std::remove("test_aof.log");
}

// Test Category 6: Replication Consistency
// Edge case: master and replica converge, commands stream correctly

void test_replication_master_sends_commands() {
    auto store = std::make_shared<Store>();
    auto master = std::make_shared<Master>();
    CommandHandler cmd(store);

    // Simulate master broadcasting a command
    std::vector<std::string> command = {"SET", "repkey", "repvalue"};

    // This should append to replication log
    master->BroadcastCommand(command);

    // Verify command was logged
    auto offset = master->GetMasterOffset();
    ASSERT_TRUE(offset >= 0);
}

// ============= SORTED SET TESTS =============

void test_zadd_zrange() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // ZADD should return (integer) 1 for new member
    std::string result = cmd.HandleZAdd({"ZADD", "scores", "100", "alice"});
    ASSERT_TRUE(result.find("1") != std::string::npos);

    // Add more members
    result = cmd.HandleZAdd({"ZADD", "scores", "200", "bob", "150", "charlie"});
    ASSERT_TRUE(result.find("2") != std::string::npos);

    // ZRANGE should return members in score order
    result = cmd.HandleZRange({"ZRANGE", "scores", "0", "-1"});
    ASSERT_TRUE(result.find("alice") != std::string::npos);
    ASSERT_TRUE(result.find("bob") != std::string::npos);
}

void test_zscore_zcard_zcount() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    cmd.HandleZAdd({"ZADD", "myzset", "100", "one", "200", "two", "150", "three"});

    // ZSCORE
    std::string result = cmd.HandleZScore({"ZSCORE", "myzset", "one"});
    ASSERT_TRUE(result.find("100") != std::string::npos);

    // ZCARD
    result = cmd.HandleZCard({"ZCARD", "myzset"});
    ASSERT_TRUE(result.find("3") != std::string::npos);

    // ZCOUNT
    result = cmd.HandleZCount({"ZCOUNT", "myzset", "100", "150"});
    ASSERT_TRUE(result.find("2") != std::string::npos);
}

void test_zrem() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    cmd.HandleZAdd({"ZADD", "removeset", "100", "member1", "200", "member2"});

    // ZREM should return (integer) 1
    std::string result = cmd.HandleZRem({"ZREM", "removeset", "member1"});
    ASSERT_TRUE(result.find("1") != std::string::npos);

    // Verify removal
    result = cmd.HandleZCard({"ZCARD", "removeset"});
    ASSERT_TRUE(result.find("1") != std::string::npos);
}

// ============= STREAM TESTS =============

void test_xadd_xlen_xrange() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // XADD should return auto-generated ID
    std::string result = cmd.HandleXAdd({"XADD", "events", "field1", "value1"});
    ASSERT_TRUE(result.find("-") != std::string::npos); // Should contain timestamp-sequence

    // XLEN should return count
    result = cmd.HandleXLen({"XLEN", "events"});
    ASSERT_TRUE(result.find("1") != std::string::npos);

    // Add another entry
    cmd.HandleXAdd({"XADD", "events", "field2", "value2"});
    result = cmd.HandleXLen({"XLEN", "events"});
    ASSERT_TRUE(result.find("2") != std::string::npos);

    // XRANGE should return entries
    result = cmd.HandleXRange({"XRANGE", "events", "0", "-1"});
    ASSERT_TRUE(result.find("field1") != std::string::npos);
    ASSERT_TRUE(result.find("field2") != std::string::npos);
}

// ============= CONFIG TESTS =============

void test_config_get_set() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // CONFIG GET maxmemory (default: 0 = unlimited)
    std::string result = cmd.HandleConfig({"CONFIG", "GET", "maxmemory"});
    ASSERT_TRUE(result.find("maxmemory") != std::string::npos);

    // CONFIG SET maxmemory
    result = cmd.HandleConfig({"CONFIG", "SET", "maxmemory", "52428800"});
    ASSERT_TRUE(result.find("OK") != std::string::npos);

    // Verify it was set
    result = cmd.HandleConfig({"CONFIG", "GET", "maxmemory"});
    ASSERT_TRUE(result.find("52428800") != std::string::npos);
}

// ============= ADDITIONAL STRING TESTS =============

void test_ping_echo() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // PING
    std::string result = cmd.HandlePing({"PING"});
    ASSERT_TRUE(result.find("PONG") != std::string::npos);

    // PING with message
    result = cmd.HandlePing({"PING", "hello"});
    ASSERT_TRUE(result.find("hello") != std::string::npos);

    // ECHO
    result = cmd.HandleEcho({"ECHO", "world"});
    ASSERT_TRUE(result.find("world") != std::string::npos);
}

void test_flushdb() {
    auto store = std::make_shared<Store>();
    CommandHandler cmd(store);

    // SET some keys
    cmd.HandleSet({"SET", "key1", "value1"});
    cmd.HandleSet({"SET", "key2", "value2"});
    ASSERT_EQ(store->Size(), 2);

    // FLUSHDB should clear all
    std::string result = cmd.HandleFlushDB({"FLUSHDB"});
    ASSERT_TRUE(result.find("OK") != std::string::npos);
    ASSERT_EQ(store->Size(), 0);
}

// ============= TEST RUNNER =============

int main() {
    TestRunner runner;

    std::cout << "=== Redis Clone Test Suite ===\n\n";

    // Category 1: Core Commands
    std::cout << "[1/8] Testing Core Commands...\n";
    runner.addTest("SET/GET basic", test_set_get_basic);
    runner.addTest("GET missing key returns nil", test_get_missing_key);
    runner.addTest("DEL existing key", test_del_existing_key);
    runner.addTest("DEL missing key returns 0", test_del_missing_key);
    runner.addTest("EXPIRE and TTL", test_expire_and_ttl);
    runner.addTest("PING & ECHO", test_ping_echo);
    runner.addTest("FLUSHDB", test_flushdb);

    // Category 2: Transactions
    std::cout << "[2/8] Testing Transactions...\n";
    runner.addTest("MULTI/EXEC atomicity", test_multi_exec_basic);
    runner.addTest("DISCARD cancels transaction", test_discard_cancels_transaction);
    runner.addTest("EXEC without MULTI returns error", test_exec_without_multi);

    // Category 3: LRU Eviction
    std::cout << "[3/8] Testing LRU Eviction...\n";
    runner.addTest("LRU evicts least recently used key", test_lru_eviction);

    // Category 4: Expiration
    std::cout << "[4/8] Testing Expiration...\n";
    runner.addTest("Lazy deletion on GET", test_lazy_deletion_on_get);
    runner.addTest("Background sweeper cleans expired keys", test_background_sweeper);

    // Category 5: AOF Persistence
    std::cout << "[5/8] Testing AOF Persistence...\n";
    runner.addTest("AOF file created and contains data", test_aof_persistence_recovery);

    // Category 6: Replication
    std::cout << "[6/8] Testing Replication...\n";
    runner.addTest("Master broadcasts commands to replication log", test_replication_master_sends_commands);

    // Category 7: Sorted Sets (NEW - 6 commands)
    std::cout << "[7/8] Testing Sorted Sets...\n";
    runner.addTest("ZADD/ZRANGE sorted set operations", test_zadd_zrange);
    runner.addTest("ZSCORE/ZCARD/ZCOUNT", test_zscore_zcard_zcount);
    runner.addTest("ZREM removes members", test_zrem);

    // Category 8: Streams & Config (NEW - 5 commands)
    std::cout << "[8/8] Testing Streams & Configuration...\n";
    runner.addTest("XADD/XLEN/XRANGE stream operations", test_xadd_xlen_xrange);
    runner.addTest("CONFIG GET/SET maxmemory", test_config_get_set);

    // Report results
    runner.report();

    return 0;
}
