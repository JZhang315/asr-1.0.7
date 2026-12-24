#include "TestHarness.h"
#include "core/Logger.h"
#include "core/Platform.h"

#include <chrono>
#include <cstring>

int main(int argc, char** argv) {
    arena::platform::init();
    arena::Logger::instance().setLevel(arena::LogLevel::Warn);
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int passed = 0, failed = 0;
    for (auto& c : arena::test::registry()) {
        if (filter && !std::strstr(c.name, filter)) continue;
        auto t0 = std::chrono::steady_clock::now();
        try {
            c.fn();
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
            std::printf("[PASS] %-40s %4lld ms\n", c.name, (long long)ms);
            ++passed;
        } catch (const arena::test::Failure& f) {
            std::printf("[FAIL] %-40s %s\n", c.name, f.msg.c_str());
            ++failed;
        } catch (const std::exception& e) {
            std::printf("[FAIL] %-40s exception: %s\n", c.name, e.what());
            ++failed;
        }
    }
    std::printf("== %d passed, %d failed ==\n", passed, failed);
    arena::platform::shutdown();
    return failed ? 1 : 0;
}
