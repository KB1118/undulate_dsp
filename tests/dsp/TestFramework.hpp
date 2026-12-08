#pragma once

#include <cmath>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace undulate::test {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        registry().push_back({name, std::move(fn)});
    }
};

#define UNDULATE_TEST(name) \
    static void test_##name(); \
    static ::undulate::test::Registrar reg_##name(#name, &test_##name); \
    static void test_##name()

#define EXPECT_TRUE(cond) \
    do { \
        if (!(cond)) { \
            std::ostringstream oss; \
            oss << __FILE__ << ":" << __LINE__ << " EXPECT_TRUE failed: " << #cond; \
            throw std::runtime_error(oss.str()); \
        } \
    } while (false)

#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))

#define EXPECT_NEAR(a, b, tol) \
    do { \
        const double va = static_cast<double>(a); \
        const double vb = static_cast<double>(b); \
        const double vt = static_cast<double>(tol); \
        if (std::isnan(va) || std::isnan(vb) || std::abs(va - vb) > vt) { \
            std::ostringstream oss; \
            oss << __FILE__ << ":" << __LINE__ << " EXPECT_NEAR failed: " \
                << #a << " (" << va << ") vs " << #b << " (" << vb << "), tol=" << vt; \
            throw std::runtime_error(oss.str()); \
        } \
    } while (false)

} // namespace undulate::test
