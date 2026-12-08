#include "TestFramework.hpp"

#include <iostream>

int main() {
    const auto& tests = undulate::test::registry();
    int passed = 0;
    int failed = 0;

    std::cout << "Running " << tests.size() << " Undulate DSP unit tests...\n";
    for (const auto& t : tests) {
        try {
            t.fn();
            std::cout << "  [PASS] " << t.name << "\n";
            ++passed;
        } catch (const std::exception& ex) {
            std::cerr << "  [FAIL] " << t.name << ": " << ex.what() << "\n";
            ++failed;
        }
    }

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed.\n";
    return failed == 0 ? 0 : 1;
}
