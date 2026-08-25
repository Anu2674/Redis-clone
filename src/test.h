#ifndef TEST_H
#define TEST_H

#include <iostream>
#include <vector>
#include <string>
#include <functional>
#include <stdexcept>

struct TestResult {
    std::string name;
    bool passed;
    std::string error;
};

class TestRunner {
private:
    std::vector<TestResult> results;

public:
    void addTest(const std::string& name, std::function<void()> test) {
        try {
            test();
            results.push_back({name, true, ""});
        } catch (const std::exception& e) {
            results.push_back({name, false, e.what()});
        }
    }

    void report() {
        std::cout << "\n=== TEST RESULTS ===\n";
        int passed = 0, failed = 0;

        for (const auto& r : results) {
            if (r.passed) {
                std::cout << "✓ " << r.name << "\n";
                passed++;
            } else {
                std::cout << "✗ " << r.name << " - " << r.error << "\n";
                failed++;
            }
        }

        std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    }
};

#define ASSERT_EQ(actual, expected) \
    if ((actual) != (expected)) throw std::runtime_error(std::string("Expected ") + std::to_string(expected) + " but got " + std::to_string(actual))

#define ASSERT_TRUE(condition) \
    if (!(condition)) throw std::runtime_error("Assertion failed: condition is false")

#define ASSERT_FALSE(condition) \
    if ((condition)) throw std::runtime_error("Assertion failed: condition is true")

#define ASSERT_STR_EQ(actual, expected) \
    if ((actual) != (expected)) throw std::runtime_error(std::string("Expected '") + (expected) + "' but got '" + (actual) + "'")

#endif // TEST_H
