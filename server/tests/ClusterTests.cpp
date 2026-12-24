// ClusterTests.cpp - lobby restart in a cluster: room adoption from battle nodes,
// registry rows that keep a seat, and the mesh/proto messages that carry it.
#include "TestHarness.h"
#include "core/Random.h"
#include "core/Scheduler.h"
#include "core/ThreadPool.h"
#include "db/FileAccountRepository.h"
#include "game/Lobby.h"
#include "mesh/MeshProto.h"

#include <filesystem>
#include <future>

using namespace arena;
using namespace arena::game;
using namespace arena::proto;

namespace {

// Records what the coordinator asks of the battle nodes.
struct FakeHost : RemoteBattleHost {
    int memberSessions = 0, routes = 0, terminates = 0;
    std::string pickBattleNode() override { return "b1"; }
    void roomCreate(const std::string&, uint32_t, uint8_t, const std::vector<RemoteMember>&) override {}
    void roomMemberSession(const std::string&, uint32_t, uint64_t, const std::string&, uint64_t) override { ++memberSessions; }
    void roomMemberLeft(const std::string&, uint32_t, uint64_t) override {}
    void roomReady(const std::string&, uint32_t, uint64_t) override {}
    void roomTerminate(const std::string&, uint32_t, BattleEndReason) override { ++terminates; }
    void routeSet(Session&, const std::string&, uint32_t) override { ++routes; }
};

SessionLocation row(uint64_t id, PlayerState st, uint32_t roomId, const char* node) {
    SessionLocation r;
    r.accountId = id;
    r.name = "p" + std::to_string(id);
    r.token = "tok" + std::to_string(id);
    r.state = st;
    r.roomId = roomId;
    r.battleNode = node;
    r.ownerNode = "gw-1";
    r.connId = 100 + id;
    r.connected = true;
    return r;
}

// Runs fn on the lobby strand and waits for it.
template <typename F>
void onStrand(Lobby& lobby, F fn) {
    std::promise<void> done;
    lobby.strand()->post([&] { fn(); done.set_value(); });
    done.get_future().wait();
}

} // namespace

TEST(mesh_room_adopt_roundtrip) {
    mesh::RoomAdoptMsg m;
    m.roomId = 0x7A000001; m.size = 4; m.phase = (uint8_t)RoomPhase::Running; m.createdWallMs = 1765638000123LL;
    mesh::RoomMemberInfo a; a.accountId = 11; a.slot = 0; a.name = "alice"; a.ownerNode = "gw-1"; a.connId = 77;
    mesh::RoomMemberInfo b; b.accountId = 0xB000000000000005ull; b.slot = 1; b.name = "Bot-5"; b.isBot = true;
    m.members = {a, b};
    auto frame = mesh::meshPack(mesh::MeshType::RoomAdopt, m);
    std::vector<uint8_t> buf(frame);
    int seen = 0;
    mesh::MeshParser parser;
    CHECK(parser.consume(buf, [&](mesh::MeshType t, const uint8_t* body, size_t len) {
        CHECK(t == mesh::MeshType::RoomAdopt);
        ByteReader r(body, len);
        mesh::RoomAdoptMsg d;
        CHECK(decode(r, d));
        CHECK_EQ(d.roomId, m.roomId); CHECK_EQ((int)d.size, 4); CHECK_EQ((int)d.phase, (int)RoomPhase::Running); CHECK_EQ(d.createdWallMs, m.createdWallMs);
        CHECK_EQ(d.members.size(), (size_t)2);
        CHECK_EQ(d.members[0].name, std::string("alice")); CHECK_EQ(d.members[0].ownerNode, std::string("gw-1")); CHECK_EQ(d.members[0].connId, (uint64_t)77);
        CHECK(d.members[1].isBot); CHECK_EQ(d.members[1].accountId, b.accountId);
        ++seen;
    }));
    CHECK_EQ(seen, 1);
    CHECK(buf.empty());

    mesh::RoomAdoptDoneMsg done; done.rooms = 622;
    ByteWriter w; encode(w, done);
    auto bytes = w.take();
    ByteReader r(bytes.data(), bytes.size());
    mesh::RoomAdoptDoneMsg d2; CHECK(decode(r, d2)); CHECK_EQ(d2.rooms, 622u);

    SessionResetMsg sr; sr.message = "lobby restarted";
    auto f = pack(sr);
    CHECK_EQ(f.size(), (size_t)(4 + 2 + sr.message.size()));
    CHECK_EQ(f[2] | (f[3] << 8), (int)MsgId::S2C_SessionReset);
}

TEST(lobby_restart_adopts_rooms_and_releases_lost_seats) {
    auto dir = std::filesystem::temp_directory_path() / ("arena_cluster_test-" + arena::randomToken());
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    ThreadPool pool(2, "t");
    pool.start();
    BattleWorkerPool workers(1);
    Scheduler sched;
    db::FileAccountRepository repo(dir.string());
    ServerSettings settings;
    FakeHost host;
    {
        Lobby lobby(pool, workers, sched, repo, settings, "lobby", /*localBattles=*/false);
        lobby.coordinator().setRemoteHost(&host);
        auto& L = lobby.logins();
        auto& C = lobby.coordinator();

        onStrand(lobby, [&] {
            // Rows of the previous incarnation arrive before any battle node reported.
            CHECK(L.restore(row(1, PlayerState::InBattle, 777, "b1")));
            CHECK(L.restore(row(2, PlayerState::InRoom, 778, "b1")));
            CHECK(L.restore(row(3, PlayerState::Matching, 0, "")));
            auto p1 = L.find(1); auto p3 = L.find(3);
            CHECK(p1 && p3);
            CHECK_EQ(p1->roomId, 777u); CHECK(p1->state == PlayerState::InBattle); CHECK(p1->roomRestoredAtMs != 0);
            CHECK_EQ(p1->restoredOwner, std::string("gw-1")); CHECK_EQ(p1->restoredConnId, (uint64_t)101);
            CHECK_EQ(p3->roomId, 0u); CHECK(p3->state == PlayerState::Lobby);   // a queue position is not restored
            CHECK_EQ(C.roomCount(), (size_t)0);

            // b1 reports room 777 (player 1 + a bot) but not 778: it ended while we were down.
            AdoptedRoom ar;
            ar.id = 777; ar.size = 2; ar.running = true; ar.createdMs = 5;
            RemoteMember m1; m1.accountId = 1; m1.slot = 0; m1.name = "p1"; m1.ownerNode = "gw-1"; m1.connId = 101;
            RemoteMember mb; mb.accountId = 0xB000000000000001ull; mb.slot = 1; mb.name = "Bot-1"; mb.isBot = true;
            ar.members = {m1, mb};
            C.adoptRoom("b1", ar);
            C.adoptRoom("b1", ar);   // re-announced after a link blip: no duplicate
            CHECK_EQ(C.roomCount(), (size_t)1);
            CHECK(C.hasRoom(777));
            CHECK_EQ((int)p1->slot, 0);
            CHECK_EQ(p1->roomRestoredAtMs, (int64_t)0);
            auto p2 = L.find(2);
            CHECK(p2 && p2->roomId == 778);   // still pending until the list is complete
            C.nodeReported("b1");
            CHECK_EQ(p2->roomId, 0u); CHECK(p2->state == PlayerState::Lobby); CHECK(p2->battleNode.empty());

            // A row that arrives after b1 reported, for a room b1 did not list: released at once.
            CHECK(L.restore(row(5, PlayerState::InBattle, 999, "b1")));
            auto p5 = L.find(5);
            CHECK(p5 && p5->roomId == 0 && p5->state == PlayerState::Lobby);

            // A row for a node that has not reported yet stays seated...
            CHECK(L.restore(row(6, PlayerState::InBattle, 555, "b2")));
            auto p6 = L.find(6);
            CHECK(p6 && p6->roomId == 555 && p6->state == PlayerState::InBattle);
            // ...until that room's queued result arrives: the seat is released, the result is not lost.
            BattleEndMsg end555; end555.roomId = 555; end555.winnerTeam = kNoTeam; end555.reason = BattleEndReason::TimeLimit;
            C.onRoomFinished(555, end555, db::BattleRecord{}, /*recordStats=*/false);
            CHECK_EQ(p6->roomId, 0u); CHECK(p6->state == PlayerState::Lobby);

            // ...or until nobody reports it for too long.
            CHECK(L.restore(row(7, PlayerState::InBattle, 444, "b3")));
            auto p7 = L.find(7);
            CHECK(p7 && p7->roomId == 444);
            C.releaseStaleRestored(p7->roomRestoredAtMs + 1000, 5000);   // not yet
            CHECK_EQ(p7->roomId, 444u);
            C.releaseStaleRestored(p7->roomRestoredAtMs + 6000, 5000);
            CHECK_EQ(p7->roomId, 0u); CHECK(p7->state == PlayerState::Lobby);

            // The adopted room finishing normally returns player 1 to the lobby and frees the room.
            BattleEndMsg end; end.roomId = 777; end.winnerTeam = 0;
            BattleEndPlayer bp; bp.slot = 0; bp.team = 0; bp.accountId = 1; bp.won = true; end.players.push_back(bp);
            C.onRoomFinished(777, end, db::BattleRecord{}, /*recordStats=*/false);
            CHECK_EQ(C.roomCount(), (size_t)0);
            CHECK_EQ(p1->roomId, 0u); CHECK(p1->state == PlayerState::Lobby);

            // A lobby-role shutdown leaves remote rooms alone; a single-process one terminates them.
            C.adoptRoom("b1", ar);
            C.terminateAll(BattleEndReason::ServerStop, /*localOnly=*/true);
            CHECK_EQ(host.terminates, 0);
            C.terminateAll(BattleEndReason::ServerStop, /*localOnly=*/false);
            CHECK_EQ(host.terminates, 1);
        });
    }
    pool.stop(true);
    std::filesystem::remove_all(dir);
}
