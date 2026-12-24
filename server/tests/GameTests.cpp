#include "TestHarness.h"
#include "core/Random.h"
#include "game/AccountStore.h"
#include "game/Battle.h"
#include "game/BattleWorker.h"
#include "game/Matchmaker.h"

#include <atomic>
#include <chrono>
#include <thread>

#include <filesystem>

using namespace arena::game;
using namespace arena::proto;

static BattleConfig cfg2() { BattleConfig c; c.roomSize = 2; c.seed = 7; return c; }

TEST(battle_setup_and_snapshot) {
    Battle b(cfg2());
    b.addHero(0, 0); b.addHero(1, 1);
    b.start();
    CHECK(b.base(0) && b.base(1));
    CHECK_NEAR(b.base(0)->hp, 3000.0, 1e-3);
    CHECK(b.hero(0) && b.hero(1));
    CHECK(b.hero(0)->x < 60 && b.hero(1)->x > 60);
    BattleSnapshotMsg s;
    b.fillSnapshot(s, RoomPhase::Running, 0);
    CHECK_EQ(s.units.size(), (size_t)4);
    CHECK(s.units[0].type == UnitType::Base);   // bases first
}

TEST(battle_move_order) {
    Battle b(cfg2());
    b.addHero(0, 0); b.addHero(1, 1);
    b.start();
    float x0 = b.hero(0)->x;
    BattleInputMsg in; in.cmd = InputCmd::Move; in.x = 60; in.y = 30;
    b.applyInput(0, in);
    for (int i = 0; i < 10; ++i) b.step();          // 1 second at 8 u/s
    CHECK_NEAR(b.hero(0)->x, x0 + 8.0, 0.2);
    for (int i = 0; i < 200; ++i) b.step();
    CHECK_NEAR(b.hero(0)->x, 60.0, 1e-3);           // arrived and stopped
    CHECK(!(b.hero(0)->moving));
    // bad input is ignored
    BattleInputMsg bad; bad.cmd = InputCmd::Move; bad.x = NAN; bad.y = 1;
    b.applyInput(0, bad);
    CHECK_NEAR(b.hero(0)->x, 60.0, 1e-3);
}

TEST(battle_attack_kill_level_respawn) {
    BattleConfig c = cfg2();
    c.firstWaveSec = 10000;   // no creeps in this test
    Battle b(c);
    b.addHero(0, 0); b.addHero(1, 1);
    b.start();
    // walk both heroes to the middle, 8 units apart (outside the 6 unit attack range)
    BattleInputMsg mv; mv.cmd = InputCmd::Move; mv.x = 58; mv.y = 30; b.applyInput(0, mv);
    mv.x = 66; b.applyInput(1, mv);
    for (int i = 0; i < 120; ++i) b.step();
    CHECK_NEAR(b.hero(0)->x, 58.0, 1e-2);
    CHECK_NEAR(b.hero(1)->hp, 600.0, 1e-3);   // nobody fought yet
    b.events().clear();
    uint16_t attacker = b.hero(0)->id, defender = b.hero(1)->id;
    BattleInputMsg atk; atk.cmd = InputCmd::Attack; atk.targetUnitId = defender;
    b.applyInput(0, atk);
    // The attacker walks in; the idle defender auto-attacks as soon as the attacker
    // is in range, one tick before the attacker's first swing, so with equal stats
    // the defender wins the duel: 12 hits of 50 at 1 s = about 113 ticks.
    int ticks = 0;
    while (!b.hero(0)->dead && !b.hero(1)->dead && ticks < 400) { b.step(); ++ticks; }
    CHECK(b.hero(0)->dead);
    CHECK(!b.hero(1)->dead);
    CHECK(ticks >= 100 && ticks <= 140);
    CHECK_NEAR(b.hero(1)->hp, 110.0, 1e-3);         // took 11 hits (50 left) then +60 hp from the level-up
    CHECK_EQ((int)b.hero(1)->kills, 1);
    CHECK_EQ((int)b.hero(0)->deaths, 1);
    CHECK_EQ((int)b.hero(1)->level, 2);
    CHECK_NEAR(b.hero(1)->dmg, 58.0, 1e-3);
    CHECK_NEAR(b.hero(1)->maxHp, 660.0, 1e-3);
    bool sawKill = false, sawLevel = false;
    for (auto& e : b.events()) {
        if (e.type == BattleEventType::Kill && e.a == defender && e.b == attacker) sawKill = true;
        if (e.type == BattleEventType::LevelUp && e.a == defender) sawLevel = true;
    }
    CHECK(sawKill && sawLevel);
    b.events().clear();
    // respawn after 5 s (level 1 victim) at full health beside its base
    for (int i = 0; i < 52; ++i) b.step();
    CHECK(!b.hero(0)->dead);
    CHECK_NEAR(b.hero(0)->hp, 600.0, 1e-3);
    CHECK(b.hero(0)->x < 20);
    bool sawRespawn = false;
    for (auto& e : b.events()) if (e.type == BattleEventType::Respawn && e.a == attacker) sawRespawn = true;
    CHECK(sawRespawn);
}

TEST(battle_base_destroyed_ends_game) {
    BattleConfig c = cfg2();
    c.firstWaveSec = 10000;
    c.baseHpPer2Players = 200;    // weak base for a quick test
    c.baseDmg = 0;                // base cannot defend itself here
    Battle b(c);
    b.addHero(0, 0); b.addHero(1, 1);
    b.start();
    BattleInputMsg atk; atk.cmd = InputCmd::Attack; atk.targetUnitId = b.base(1)->id;
    b.applyInput(0, atk);
    int ticks = 0;
    while (!b.finished() && ticks < 3000) { b.step(); ++ticks; }
    CHECK(b.finished());
    CHECK_EQ((int)b.winnerTeam(), 0);
    CHECK(b.endReason() == BattleEndReason::BaseDestroyed);
    bool sawBaseDamaged = false;
    for (auto& e : b.events()) if (e.type == BattleEventType::BaseDamaged) sawBaseDamaged = true;
    CHECK(sawBaseDamaged);
}

TEST(battle_time_limit_winner_by_base_hp) {
    BattleConfig c = cfg2();
    c.maxDurationSec = 5;
    c.firstWaveSec = 10000;
    Battle b(c);
    b.addHero(0, 0); b.addHero(1, 1);
    b.start();
    for (int i = 0; i < 60 && !b.finished(); ++i) b.step();
    CHECK(b.finished());
    CHECK(b.endReason() == BattleEndReason::TimeLimit);
    CHECK_EQ((int)b.winnerTeam(), (int)kNoTeam);   // untouched bases: draw
}

TEST(battle_creeps_spawn_and_march) {
    BattleConfig c = cfg2();
    c.firstWaveSec = 1;
    Battle b(c);
    b.addHero(0, 0); b.addHero(1, 1);
    b.start();
    for (int i = 0; i < 15; ++i) b.step();
    int creeps = 0;
    float minX = 1000, maxX = -1;
    for (auto& u : b.units()) if (u.type == UnitType::Creep) { ++creeps; minX = std::min(minX, u.x); maxX = std::max(maxX, u.x); }
    CHECK_EQ(creeps, 4);   // roomSize/2+1 = 2 per team
    for (int i = 0; i < 30; ++i) b.step();
    float minX2 = 1000, maxX2 = -1;
    for (auto& u : b.units()) if (u.type == UnitType::Creep) { minX2 = std::min(minX2, u.x); maxX2 = std::max(maxX2, u.x); }
    CHECK(minX2 > minX);   // team 0 creeps walked right
    CHECK(maxX2 < maxX);   // team 1 creeps walked left
}

TEST(battle_bots_finish_a_game_deterministically) {
    auto run = [](uint64_t seed) {
        BattleConfig c; c.roomSize = 4; c.seed = seed; c.maxDurationSec = 600;
        Battle b(c);
        for (uint8_t s = 0; s < 4; ++s) b.addHero(s, s % 2);
        b.start();
        int ticks = 0;
        while (!b.finished() && ticks < 6000) {
            if (ticks % 5 == 0) for (uint8_t s = 0; s < 4; ++s) b.runBotAi(s);
            b.step();
            ++ticks;
        }
        return std::make_pair(b.finished(), std::make_pair(ticks, (int)b.winnerTeam()));
    };
    auto a = run(99), bb = run(99);
    CHECK(a.first);
    CHECK_EQ(a.second.first, bb.second.first);      // same seed -> same length
    CHECK_EQ(a.second.second, bb.second.second);    // same winner
    CHECK(a.second.first <= 6000);
}

TEST(battle_disconnected_hero_idles) {
    Battle b(cfg2());
    b.addHero(0, 0); b.addHero(1, 1);
    b.start();
    BattleInputMsg mv; mv.cmd = InputCmd::Move; mv.x = 60; mv.y = 30; b.applyInput(0, mv);
    b.step();
    b.setDisconnected(0, true);
    float x = b.hero(0)->x;
    for (int i = 0; i < 10; ++i) b.step();
    CHECK_NEAR(b.hero(0)->x, x, 1e-4);   // order cleared
    BattleSnapshotMsg s; b.fillSnapshot(s, RoomPhase::Running, 0);
    bool flagged = false;
    for (auto& u : s.units) if (u.unitId == b.hero(0)->id && (u.flags & kUnitDisconnected)) flagged = true;
    CHECK(flagged);
}

TEST(account_store_create_verify_persist) {
    std::string dir = "test_data_accounts-" + arena::randomToken();
    std::filesystem::remove_all(dir);
    {
        AccountStore st;
        std::string err;
        CHECK(st.load(dir, &err));
        CHECK_EQ(st.count(), (size_t)0);
        CHECK(AccountStore::validUsername("bob_1.x-y"));
        CHECK(!AccountStore::validUsername("bad name"));
        CHECK(!AccountStore::validUsername(""));
        Account* a = st.create("bob", "secret");
        CHECK(a != nullptr);
        CHECK(st.create("bob", "x") == nullptr);
        CHECK(st.verifyPassword(*a, "secret"));
        CHECK(!st.verifyPassword(*a, "Secret"));
        a->wins = 2;
        st.markDirty();
        CHECK(st.save(&err));
    }
    {
        AccountStore st;
        std::string err;
        CHECK(st.load(dir, &err));
        CHECK_EQ(st.count(), (size_t)1);
        Account* a = st.find("bob");
        CHECK(a != nullptr);
        CHECK_EQ(a->wins, 2u);
        CHECK(st.verifyPassword(*a, "secret"));
        CHECK(st.findById(a->id) == a);
    }
    std::filesystem::remove_all(dir);
}

TEST(battle_skill_walks_into_range) {
    BattleConfig c = cfg2();
    c.firstWaveSec = 10000;
    Battle b(c);
    b.addHero(0, 0); b.addHero(1, 1);
    b.start();
    BattleInputMsg mv; mv.cmd = InputCmd::Move; mv.x = 50; mv.y = 30; b.applyInput(0, mv);
    mv.x = 70; b.applyInput(1, mv);
    for (int i = 0; i < 120; ++i) b.step();      // 20 units apart: outside skill range 10
    b.events().clear();
    BattleInputMsg sk; sk.cmd = InputCmd::Skill; sk.targetUnitId = b.hero(1)->id;
    b.applyInput(0, sk);
    CHECK(b.hero(0)->pendingSkill);               // queued, not dropped
    bool cast = false;
    for (int i = 0; i < 40 && !cast; ++i) {
        b.step();
        for (auto& e : b.events()) if (e.type == BattleEventType::SkillCast && e.a == b.hero(0)->id) cast = true;
    }
    CHECK(cast);
    CHECK(!b.hero(0)->pendingSkill);
    CHECK_NEAR(b.hero(1)->hp, 600.0 - 150.0, 50.0 + 1e-3);   // skill landed (maybe one auto-attack too)
}

TEST(matchmaker_groups_and_bot_fill) {
    Matchmaker mm(5);
    auto alive = [](uint64_t) { return true; };
    CHECK(Matchmaker::validSize(2) && Matchmaker::validSize(4) && Matchmaker::validSize(8));
    CHECK(!Matchmaker::validSize(3) && !Matchmaker::validSize(0));
    for (uint64_t i = 1; i <= 5; ++i) mm.enqueue(i, 2, 1000);
    mm.enqueue(10, 4, 1000);
    CHECK_EQ(mm.queued(2), (size_t)5);
    auto groups = mm.run(1000, alive);
    CHECK_EQ(groups.size(), (size_t)2);          // two full 1v1 rooms, one player + the 4-queue wait
    CHECK_EQ(groups[0].accountIds.size(), (size_t)2);
    CHECK_EQ(groups[0].accountIds[0], 1ull); CHECK_EQ(groups[0].accountIds[1], 2ull);
    CHECK_EQ(groups[0].bots, 0);
    CHECK_EQ(mm.queued(2), (size_t)1);
    // nobody waited 5 s yet
    CHECK_EQ(mm.run(3000, alive).size(), (size_t)0);
    // after 5 s both leftovers get bot-filled rooms
    groups = mm.run(6001, alive);
    CHECK_EQ(groups.size(), (size_t)2);
    for (auto& g : groups) {
        CHECK_EQ((int)g.accountIds.size() + g.bots, (int)g.size);
        CHECK(g.bots >= 1);
    }
    CHECK_EQ(mm.queuedTotal(), (size_t)0);
    // stale players are dropped, remove() works, team allocation alternates
    mm.enqueue(20, 2, 0); mm.enqueue(21, 2, 0);
    groups = mm.run(0, [](uint64_t id) { return id != 20; });
    CHECK_EQ(groups.size(), (size_t)0);
    CHECK(mm.contains(21) && !mm.contains(20));
    CHECK(mm.remove(21));
    CHECK(!mm.remove(21));
    CHECK_EQ((int)Matchmaker::teamForSlot(0), 0); CHECK_EQ((int)Matchmaker::teamForSlot(1), 1);
    CHECK_EQ((int)Matchmaker::teamForSlot(6), 0); CHECK_EQ((int)Matchmaker::teamForSlot(7), 1);
}

TEST(battle_worker_pool_pins_and_balances) {
    BattleWorkerPool pool(3);
    pool.start();
    // least loaded picks the lowest index on ties, then balances by room count
    CHECK_EQ(pool.leastLoaded().index(), 0);
    pool.at(0).addRoom();
    CHECK_EQ(pool.leastLoaded().index(), 1);
    pool.at(1).addRoom(); pool.at(2).addRoom(); pool.at(2).addRoom();
    CHECK_EQ(pool.leastLoaded().index(), 0);
    pool.at(2).removeRoom(); pool.at(2).removeRoom(); pool.at(0).addRoom();
    CHECK_EQ(pool.leastLoaded().index(), 2);
    // tasks run on the worker's own thread, in order
    std::vector<int> order;
    std::atomic<int> done{0};
    std::thread::id tid;
    for (int i = 0; i < 100; ++i) pool.at(1).submit([&, i] { if (i == 0) tid = std::this_thread::get_id(); order.push_back(i); done++; });
    for (int i = 0; i < 200 && done.load() < 100; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK_EQ(done.load(), 100);
    for (int i = 0; i < 100; ++i) CHECK_EQ(order[i], i);
    CHECK(tid != std::this_thread::get_id());
    CHECK_EQ((int)pool.at(1).executed(), 100);
    pool.stop();
    CHECK(!pool.at(1).submit([] {}));
}
