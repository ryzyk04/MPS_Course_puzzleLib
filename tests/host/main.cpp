#include "Test.h"

#include <iostream>

int main(int argc, char **argv)
{
    registerProtocolTests();
    registerNodeTests();
    registerMasterTests();
    registerI2cTests();
    registerIntegrationTests();

    const std::string filter = argc > 1 ? argv[1] : "";
    size_t passed = 0;
    size_t failed = 0;

    for (const TestCase &test : testCases()) {
        if (test.name.find(filter) == std::string::npos) {
            continue;
        }

        try {
            test.run();
            ++passed;
            std::cout << "[PASS] " << test.name << "\n";
        } catch (const std::exception &error) {
            ++failed;
            std::cout << "[FAIL] " << test.name << "\n  " << error.what() << "\n";
        } catch (...) {
            ++failed;
            std::cout << "[FAIL] " << test.name << "\n  unexpected exception\n";
        }
    }

    std::cout << "\nPassed " << passed << ", failed " << failed
              << ", assertions " << assertionCount() << "\n";

    if (passed + failed == 0) {
        std::cerr << "No tests matched the filter.\n";
        return 2;
    }

    return failed == 0 ? 0 : 1;
}
