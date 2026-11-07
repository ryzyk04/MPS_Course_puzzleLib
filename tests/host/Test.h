#pragma once

#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

struct TestCase {
    std::string name;
    std::function<void()> run;
};

inline std::vector<TestCase> &testCases()
{
    static std::vector<TestCase> cases;
    return cases;
}

inline size_t &assertionCount()
{
    static size_t count = 0;
    return count;
}

inline void addTest(const std::string &name, std::function<void()> run)
{
    testCases().push_back({name, run});
}

inline void check(bool condition, const char *expression, const char *file, int line)
{
    ++assertionCount();
    if (!condition) {
        std::ostringstream message;
        message << file << "(" << line << "): " << expression;
        throw std::runtime_error(message.str());
    }
}

#define CHECK(expression) check(bool(expression), #expression, __FILE__, __LINE__)

void registerProtocolTests();
void registerNodeTests();
void registerMasterTests();
void registerI2cTests();
void registerIntegrationTests();
