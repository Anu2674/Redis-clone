#include "eviction.h"
#include <mutex>

LRUEviction::LRUEviction(int cap)
    : capacity(cap), size(0) {
    // Create sentinel nodes
    head = std::make_shared<Node>("HEAD", "");
    tail = std::make_shared<Node>("TAIL", "");

    // Connect sentinels
    head->next = tail;
    tail->prev = head;
}

// Get retrieves value and marks as recently used - O(1)
std::pair<std::string, bool> LRUEviction::Get(const std::string& key) {
    std::shared_lock<std::shared_mutex> lock(mu);

    auto it = cache.find(key);
    if (it == cache.end()) {
        return {"", false};
    }

    auto node = it->second;

    // Need to upgrade to write lock to move node
    lock.unlock();
    std::unique_lock<std::shared_mutex> writeLock(mu);

    // Move to front (most recently used)
    MoveToFront(node);

    return {node->value, true};
}

// Put stores or updates key - O(1)
void LRUEviction::Put(const std::string& key, const std::string& value) {
    std::unique_lock<std::shared_mutex> lock(mu);

    // If key already exists, update it
    auto it = cache.find(key);
    if (it != cache.end()) {
        it->second->value = value;
        MoveToFront(it->second);
        return;
    }

    // Create new node
    auto newNode = std::make_shared<Node>(key, value);
    cache[key] = newNode;

    // Add to front (most recently used)
    AddToFront(newNode);
    size++;

    // If over capacity, evict least recently used
    if (size > capacity) {
        EvictLRU();
    }
}

// Delete removes a key - O(1)
bool LRUEviction::Delete(const std::string& key) {
    std::unique_lock<std::shared_mutex> lock(mu);

    auto it = cache.find(key);
    if (it == cache.end()) {
        return false;
    }

    auto node = it->second;

    // Remove from list
    RemoveNode(node);

    // Remove from cache
    cache.erase(it);
    size--;

    return true;
}

// Size returns current number of keys
int LRUEviction::Size() const {
    std::shared_lock<std::shared_mutex> lock(mu);
    return size;
}

// Clear removes all keys
void LRUEviction::Clear() {
    std::unique_lock<std::shared_mutex> lock(mu);

    cache.clear();
    head->next = tail;
    tail->prev = head;
    size = 0;
}

// MoveToFront moves node to front (most recent)
void LRUEviction::MoveToFront(std::shared_ptr<Node> node) {
    // Remove from current position
    RemoveNode(node);

    // Add to front
    AddToFront(node);
}

// AddToFront adds node to front (after head sentinel)
void LRUEviction::AddToFront(std::shared_ptr<Node> node) {
    // Set node pointers
    node->prev = head;
    node->next = head->next;

    // Update neighbors
    head->next->prev = node;
    head->next = node;
}

// RemoveNode removes node from list
void LRUEviction::RemoveNode(std::shared_ptr<Node> node) {
    if (!node->prev || !node->next) {
        return;
    }

    node->prev->next = node->next;
    node->next->prev = node->prev;
}

// EvictLRU removes least recently used (from tail)
void LRUEviction::EvictLRU() {
    // Get node right before tail (least recently used)
    auto lruNode = tail->prev;

    // Don't evict sentinel nodes
    if (lruNode == head) {
        return;
    }

    // Remove from list
    RemoveNode(lruNode);

    // Remove from cache
    cache.erase(lruNode->key);
    size--;
}
