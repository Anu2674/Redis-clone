#ifndef EVICTION_H
#define EVICTION_H

#include <string>
#include <unordered_map>
#include <list>
#include <memory>
#include <shared_mutex>

// Node in the LRU doubly-linked list
struct Node {
    std::string key;
    std::string value;
    std::shared_ptr<Node> prev;
    std::shared_ptr<Node> next;

    Node(const std::string& k, const std::string& v)
        : key(k), value(v), prev(nullptr), next(nullptr) {}
};

// LRUEviction - Least Recently Used cache with O(1) operations
// Uses HashMap + Doubly-Linked List
// Head = Most Recently Used, Tail = Least Recently Used
class LRUEviction {
private:
    std::unordered_map<std::string, std::shared_ptr<Node>> cache;
    std::shared_ptr<Node> head;   // Sentinel: most recent
    std::shared_ptr<Node> tail;   // Sentinel: least recent
    int capacity;
    int size;
    mutable std::shared_mutex mu;

public:
    explicit LRUEviction(int cap);

    // Get retrieves and marks as recently used - O(1)
    std::pair<std::string, bool> Get(const std::string& key);

    // Put stores or updates key - O(1)
    void Put(const std::string& key, const std::string& value);

    // Delete removes a key - O(1)
    bool Delete(const std::string& key);

    // Size returns current number of keys
    int Size() const;

    // Clear removes all keys
    void Clear();

private:
    // Move node to front (most recent)
    void MoveToFront(std::shared_ptr<Node> node);

    // Add node to front
    void AddToFront(std::shared_ptr<Node> node);

    // Remove node from list
    void RemoveNode(std::shared_ptr<Node> node);

    // Evict least recently used (from tail)
    void EvictLRU();
};

#endif // EVICTION_H
