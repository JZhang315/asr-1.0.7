#include "TestHarness.h"
#include "proto/Messages.h"

using namespace arena::proto;

TEST(bytestream_roundtrip) {
    ByteWriter w;
    w.u8(0xAB); w.u16(0x1234); w.u32(0xDEADBEEF); w.u64(0x0102030405060708ull); w.i32(-42); w.f32(3.5f); w.str("héllo");
    const auto& d = w.data();
    // little-endian layout checks
    CHECK_EQ((int)d[0], 0xAB);
    CHECK_EQ((int)d[1], 0x34); CHECK_EQ((int)d[2], 0x12);
    CHECK_EQ((int)d[3], 0xEF); CHECK_EQ((int)d[6], 0xDE);
    ByteReader r(d);
    CHECK_EQ((int)r.u8(), 0xAB);
    CHECK_EQ((int)r.u16(), 0x1234);
    CHECK_EQ(r.u32(), 0xDEADBEEFu);
    CHECK_EQ(r.u64(), 0x0102030405060708ull);
    CHECK_EQ(r.i32(), -42);
    CHECK_NEAR(r.f32(), 3.5, 1e-6);
    CHECK_EQ(r.str(), std::string("héllo"));
    CHECK(r.ok());
    CHECK_EQ(r.remaining(), (size_t)0);
    r.u8();
    CHECK(!r.ok());   // reading past the end flags an error instead of crashing
}

TEST(messages_roundtrip) {
    LoginReq lr; lr.username = "alice"; lr.password = "pw"; lr.clientVersion = 1;
    { ByteWriter w; encode(w, lr); ByteReader r(w.data()); LoginReq o; CHECK(decode(r, o)); CHECK_EQ(o.username, lr.username); CHECK_EQ(o.password, lr.password); }

    LoginRes res; res.result = Result::Ok; res.accountId = 77; res.sessionToken = "tok"; res.state = PlayerState::InBattle; res.roomId = 5; res.wins = 3; res.losses = 1;
    { ByteWriter w; encode(w, res); ByteReader r(w.data()); LoginRes o; CHECK(decode(r, o)); CHECK_EQ(o.accountId, 77ull); CHECK_EQ(o.sessionToken, std::string("tok")); CHECK((int)o.state == 4); CHECK_EQ(o.roomId, 5u); CHECK_EQ(o.wins, 3u); }

    RoomEnterMsg re; re.roomId = 9; re.roomSize = 4; re.yourSlot = 2; re.yourTeam = 0; re.phase = RoomPhase::Waiting;
    for (int i = 0; i < 4; ++i) { RoomPlayerInfo p; p.slot = (uint8_t)i; p.team = i % 2; p.accountId = 100 + i; p.name = "p" + std::to_string(i); p.isBot = i == 3; p.connected = i != 1; re.players.push_back(p); }
    { ByteWriter w; encode(w, re); ByteReader r(w.data()); RoomEnterMsg o; CHECK(decode(r, o)); CHECK_EQ(o.players.size(), (size_t)4); CHECK_EQ(o.players[3].isBot, true); CHECK_EQ(o.players[1].connected, false); CHECK_EQ(o.players[2].name, std::string("p2")); }

    BattleSnapshotMsg s; s.tick = 123; s.elapsedMs = 12300; s.phase = RoomPhase::Running;
    for (int i = 0; i < 40; ++i) { UnitSnapshot u; u.unitId = (uint16_t)(100 + i); u.type = UnitType::Creep; u.team = i % 2; u.x = 1.5f * i; u.y = 2.f; u.hp = 150; u.maxHp = 200; u.flags = kUnitMoving; s.units.push_back(u); }
    { ByteWriter w; encode(w, s); CHECK_EQ(w.size(), (size_t)(11 + 40 * 23)); ByteReader r(w.data()); BattleSnapshotMsg o; CHECK(decode(r, o)); CHECK_EQ(o.units.size(), (size_t)40); CHECK_NEAR(o.units[10].x, 15.0, 1e-5); CHECK_EQ((int)o.units[10].flags, (int)kUnitMoving); }

    BattleEndMsg e; e.roomId = 3; e.winnerTeam = 1; e.reason = BattleEndReason::BaseDestroyed; e.durationSec = 300;
    { BattleEndPlayer p; p.slot = 0; p.team = 0; p.accountId = 1; p.kills = 4; p.deaths = 2; p.won = false; p.level = 5; e.players.push_back(p); }
    { ByteWriter w; encode(w, e); ByteReader r(w.data()); BattleEndMsg o; CHECK(decode(r, o)); CHECK_EQ((int)o.winnerTeam, 1); CHECK_EQ(o.players.size(), (size_t)1); CHECK_EQ((int)o.players[0].level, 5); }

    // truncated body must fail cleanly
    { ByteWriter w; encode(w, res); ByteReader r(w.data().data(), w.size() - 3); LoginRes o; CHECK(!decode(r, o)); }
}

TEST(ping_optional_rtt_field) {
    // Old clients send only the 4-byte clientTimeMs; new ones append u16 lastRttMs.
    std::vector<uint8_t> legacy = {0x10, 0x00, 0x00, 0x00};
    { ByteReader r(legacy); PingMsg m; CHECK(decode(r, m)); CHECK_EQ(m.clientTimeMs, 16u); CHECK_EQ((int)m.lastRttMs, 0); }
    PingMsg p; p.clientTimeMs = 7; p.lastRttMs = 150;
    ByteWriter w; encode(w, p);
    CHECK_EQ(w.size(), (size_t)6);
    { ByteReader r(w.data()); PingMsg m; CHECK(decode(r, m)); CHECK_EQ((int)m.lastRttMs, 150); }

    RoomReadyMsg rr; rr.roomId = 3; rr.slot = 2; rr.ready = true; rr.readyCount = 3; rr.needed = 4;
    { ByteWriter w2; encode(w2, rr); CHECK_EQ(w2.size(), (size_t)8); ByteReader r(w2.data()); RoomReadyMsg o; CHECK(decode(r, o)); CHECK_EQ((int)o.readyCount, 3); CHECK_EQ((int)o.needed, 4); CHECK(o.ready); }
}

TEST(frame_parser_split_and_merged) {
    PingMsg p1; p1.clientTimeMs = 1;
    PingMsg p2; p2.clientTimeMs = 2;
    auto f1 = pack(p1), f2 = pack(p2);
    CHECK_EQ(f1.size(), (size_t)10);   // 4 header + u32 clientTimeMs + u16 lastRttMs
    std::vector<uint8_t> stream;
    stream.insert(stream.end(), f1.begin(), f1.end());
    stream.insert(stream.end(), f2.begin(), f2.end());

    FrameParser parser;
    std::vector<uint32_t> got;
    auto fn = [&](MsgId id, const uint8_t* body, size_t len) { CHECK(id == MsgId::C2S_Ping); ByteReader r(body, len); PingMsg m; CHECK(decode(r, m)); got.push_back(m.clientTimeMs); };

    // feed byte by byte
    std::vector<uint8_t> buf;
    for (uint8_t b : stream) { buf.push_back(b); CHECK(parser.consume(buf, fn)); }
    CHECK_EQ(got.size(), (size_t)2);
    CHECK_EQ(got[0], 1u); CHECK_EQ(got[1], 2u);
    CHECK(buf.empty());

    // both at once
    got.clear();
    buf = stream;
    CHECK(parser.consume(buf, fn));
    CHECK_EQ(got.size(), (size_t)2);

    // msgId 0 is a protocol error
    buf = {0, 0, 0, 0};
    std::string err;
    CHECK(!parser.consume(buf, fn, &err));
}
