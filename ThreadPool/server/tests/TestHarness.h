// TestHarness.h - tiny self-contained test framework (no external dependency).
#pragma once

#include <cmath>
#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace arena::test {

struct Case { const char* name; std::function<void()> fn; };
inline std::vector<Case>& registry() { static std::vector<Case> r; return r; }
struct Registrar { Registrar(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); } };

struct Failure { std::string msg; };

inline void fail(const char* file, int line, const std::string& what) {
    std::ostringstream os;
    os << file << ":" << line << ": " << what;
    throw Failure{os.str()};
}

} // namespace arena::test

#define TEST(name) \
    static void test_##name(); \
    static ::arena::test::Registrar reg_##name(#name, test_##name); \
    static void test_##name()

#define CHECK(expr) do { if (!(expr)) ::arena::test::fail(__FILE__, __LINE__, "CHECK failed: " #expr); } while (0)
#define CHECK_EQ(a, b) do { auto _a = (a); auto _b = (b); if (!(_a == _b)) { std::ostringstream _o; _o << "CHECK_EQ failed: " #a " == " #b " (" << _a << " vs " << _b << ")"; ::arena::test::fail(__FILE__, __LINE__, _o.str()); } } while (0)
#define CHECK_NEAR(a, b, eps) do { double _a = (a), _b = (b); if (std::fabs(_a - _b) > (eps)) { std::ostringstream _o; _o << "CHECK_NEAR failed: " #a " ~ " #b " (" << _a << " vs " << _b << ")"; ::arena::test::fail(__FILE__, __LINE__, _o.str()); } } while (0)
