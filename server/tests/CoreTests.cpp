#include "TestHarness.h"
#include "core/Config.h"
#include "core/Scheduler.h"
#include "core/Sha256.h"
#include "core/Strand.h"
#include "core/ThreadPool.h"
#include "core/Random.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <thread>

using namespace arena;

TEST(sha256_known_vectors) {
    CHECK_EQ(sha256Hex(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK_EQ(sha256Hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    // 56 bytes: exercises the two-block padding path
    CHECK_EQ(sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
             std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    std::string h1 = hashPassword("secret", "salt1"), h2 = hashPassword("secret", "salt2");
    CHECK(h1 != h2);
    CHECK_EQ(h1, hashPassword("secret", "salt1"));
}

TEST(random_token_unique) {
    std::string a = randomToken(), b = randomToken();
    CHECK_EQ(a.size(), (size_t)32);
    CHECK(a != b);
    Rng r1(42), r2(42);
    for (int i = 0; i < 100; ++i) CHECK_EQ(r1.next(), r2.next());
    for (int i = 0; i < 1000; ++i) { float f = r1.unit(); CHECK(f >= 0.f && f < 1.f); }
}

TEST(config_parse_and_override) {
    std::string path = "test_config.conf-" + arena::randomToken();
    { std::ofstream f(path); f << "# comment\nlisten_port = 9000 ; trailing\n tls_enabled=false \nio_threads=3\nbad line\n"; }
    Config c;
    std::string err;
    CHECK(c.loadFile(path, &err));
    CHECK(!err.empty());   // "bad line" reported, parsing continues
    CHECK_EQ(c.getInt("listen_port", 0), 9000);
    CHECK_EQ(c.getBool("tls_enabled", true), false);
    const char* argv[] = {"prog", "--io_threads=5", "--extra"};
    std::vector<std::string> rest;
    c.applyArgs(3, (char**)argv, &rest);
    CHECK_EQ(c.getInt("io_threads", 0), 5);
    CHECK_EQ(rest.size(), (size_t)1);
    ServerSettings s = ServerSettings::fromConfig(c);
    CHECK_EQ((int)s.gamePort, 9000);
    CHECK_EQ(s.tlsEnabled, false);
    CHECK_EQ(s.ioThreads, 5);
    std::remove(path.c_str());
}

TEST(threadpool_runs_all_tasks) {
    ThreadPool pool(4, "test");
    pool.start();
    std::atomic<int> n{0};
    for (int i = 0; i < 1000; ++i) pool.submit([&] { n.fetch_add(1); });
    pool.stop(true);
    CHECK_EQ(n.load(), 1000);
    CHECK_EQ((int)pool.completed(), 1000);
}

TEST(strand_serializes_and_orders) {
    ThreadPool pool(8, "test");
    pool.start();
    auto strand = Strand::create(pool);
    int counter = 0;              // deliberately not atomic
    std::vector<int> order;
    std::atomic<int> inside{0};
    std::atomic<bool> overlap{false};
    std::atomic<int> done{0};
    for (int i = 0; i < 5000; ++i) {
        strand->post([&, i] {
            if (inside.fetch_add(1) != 0) overlap = true;
            ++counter;
            order.push_back(i);
            inside.fetch_sub(1);
            done.fetch_add(1);
        });
    }
    for (int i = 0; i < 500 && done.load() < 5000; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK_EQ(done.load(), 5000);
    CHECK_EQ(counter, 5000);
    CHECK(!overlap.load());
    for (int i = 0; i < 5000; ++i) CHECK_EQ(order[i], i);
    pool.stop();
}

TEST(scheduler_once_repeat_cancel) {
    Scheduler s;
    s.start();
    std::atomic<int> once{0}, rep{0}, cancelled{0};
    s.scheduleOnce(20, [&] { once++; });
    TimerId r = s.scheduleRepeat(10, [&] { rep++; });
    TimerId c = s.scheduleOnce(50, [&] { cancelled++; });
    CHECK(s.cancel(c));
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK_EQ(once.load(), 1);
    CHECK(rep.load() >= 8);
    CHECK_EQ(cancelled.load(), 0);
    CHECK(s.cancel(r));
    int before = rep.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK_EQ(rep.load(), before);
    s.stop();
}
