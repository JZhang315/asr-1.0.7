// Public/private/room chat (SRS 4.5, 5) and social features (SRS 5.4, 14)
#include <algorithm>
#include <cctype>
#include <cstdio>

#include "cluster/Redis.h"
#include "common/Log.h"
#include "game/GameServer.h"

namespace vc::game {

namespace {
std::string sanitize(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (unsigned char c : in) out.push_back(c < 0x20 || c == 0x7f ? ' ' : static_cast<char>(c));
    return out;
}
} // namespace

std::string GameServer::chatScope(Player* p) const {
    if (p->facility) return "f:" + p->facility->cfg.id;
    return "z:" + (p->zone ? p->zone->id : std::string());
}

std::vector<int64_t> GameServer::roomMembers(const std::string& roomId) {
    std::vector<int64_t> v;
    if (roomId.rfind("eat:", 0) == 0) {
        if (auto r = room(roomId.substr(4))) v.assign(r->members.begin(), r->members.end());
    } else if (roomId.rfind("party:", 0) == 0) {
        auto it = parties_.find(std::atoll(roomId.c_str() + 6));
        if (it != parties_.end()) v = it->second->members;
    } else if (roomId.rfind("match:", 0) == 0) {
        auto it = matches_.find(std::atoll(roomId.c_str() + 6));
        if (it != matches_.end()) {
            v = it->second->participants();
            v.insert(v.end(), it->second->spectators.begin(), it->second->spectators.end());
        }
    }
    return v;
}

// ------------------------------------------------------------------------------------------------
// Conversations (docs/ARCHITECTURE.md §6)
//   dm:<lo>:<hi>              private 1:1, stored in the DB, seq from chat_conversations.last_seq
//   room:<roomId>~<tag>       restaurant / party / match room, in memory on the hosting server
//   pub:<city>:<scope>~<tag>  public area chat, in memory (short context for newcomers)
// Every message has a per-conversation `seq` (1, 2, 3 ...) assigned by the server; clients order by seq, detect gaps
// with it and send it back in receipts. `clientMsgId` makes a resend after a 3G drop idempotent.

std::string GameServer::dmConvId(int64_t a, int64_t b) {
    if (a > b) std::swap(a, b);
    return "dm:" + std::to_string(a) + ":" + std::to_string(b);
}

uint64_t GameServer::convKey(const std::string& convId) { return std::hash<std::string>{}(convId); }

json::object GameServer::chatMsgJson(const ChatMsg& m) {
    return {{"seq", m.seq}, {"fromUserId", m.from}, {"fromNickname", m.nickname}, {"text", m.text}, {"ts", m.ts}};
}

GameServer::LiveConv& GameServer::liveConv(const std::string& base) {
    auto it = liveConvs_.find(base);
    if (it != liveConvs_.end()) return it->second;
    static const char kDigits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    std::string tag;
    for (int i = 0; i < 6; ++i) tag.push_back(kDigits[rng_() % 36]);
    auto& lc = liveConvs_[base];
    lc.base = base;
    lc.id = base + "~" + tag;
    lc.lastActive = time::now();
    return lc;
}

std::string GameServer::convIdFromReq(Player& p, const json::object& req) {
    auto id = ju::str(req, "convId");
    if (!id.empty()) {
        if (id.size() > 160) throw ApiError("BAD_REQUEST", "convId too long");
        return id;
    }
    auto channel = ju::str(req, "channel");
    if (channel == "private") {
        auto to = ju::optInt(req, "to");
        if (!to || *to <= 0) throw ApiError("BAD_REQUEST", "'to' required for private chat");
        return dmConvId(p.userId, *to);
    }
    if (channel == "room") return "room:" + ju::reqStr(req, "roomId", 1, 64);
    if (channel == "public") {
        if (!p.city) throw ApiError("NOT_IN_CITY", "enter a city first");
        return "pub:" + p.city->cfg.id + ":" + chatScope(&p);
    }
    throw ApiError("BAD_REQUEST", "convId or channel (public|private|room) required");
}

GameServer::ConvRef GameServer::resolveConv(Player& p, const std::string& id) {
    ConvRef r;
    if (id.rfind("dm:", 0) == 0) {
        long long a = 0, b = 0;
        char tail = 0;
        if (std::sscanf(id.c_str(), "dm:%lld:%lld%c", &a, &b, &tail) != 2 || a <= 0 || a >= b || dmConvId(a, b) != id)
            throw ApiError("BAD_REQUEST", "invalid conversation id");
        if (p.userId != a && p.userId != b) throw ApiError("FORBIDDEN", "not a participant of this conversation");
        r.kind = ConvRef::Dm;
        r.id = id;
        r.peer = p.userId == a ? b : a;
        return r;
    }
    auto tilde = id.find('~');
    std::string base = id.substr(0, tilde);
    if (base.rfind("room:", 0) == 0) {
        r.kind = ConvRef::Room;
        r.roomId = base.substr(5);
        auto members = roomMembers(r.roomId);
        if (std::find(members.begin(), members.end(), p.userId) == members.end()) throw ApiError("NOT_IN_ROOM");
    } else if (base.rfind("pub:", 0) == 0) {
        r.kind = ConvRef::Public;
        if (!p.city || base != "pub:" + p.city->cfg.id + ":" + chatScope(&p)) throw ApiError("FORBIDDEN", "not in this chat area");
    } else {
        throw ApiError("BAD_REQUEST", "unknown conversation type");
    }
    if (tilde != std::string::npos) {
        auto it = liveConvs_.find(base);
        if (it == liveConvs_.end() || it->second.id != id) throw ApiError("CONV_EXPIRED", "this conversation has ended; history is gone");
    }
    r.live = &liveConv(base);
    r.id = r.live->id;
    return r;
}

json::object GameServer::opChat(Ctx& c, const json::object& req) {
    auto& p = requireCity(c);
    auto channel = ju::reqStr(req, "channel", 1, 16);
    auto text = sanitize(ju::reqStr(req, "text", 1, 500));
    auto clientMsgId = ju::str(req, "clientMsgId");
    if (clientMsgId.size() > 64) throw ApiError("BAD_REQUEST", "clientMsgId too long (max 64)");
    for (unsigned char ch : clientMsgId)
        if (!std::isalnum(ch) && ch != '-' && ch != '_' && ch != '.' && ch != ':') throw ApiError("BAD_REQUEST", "clientMsgId: use [A-Za-z0-9._:-]");
    if (channel != "public" && channel != "private" && channel != "room") throw ApiError("BAD_REQUEST", "channel must be public, private or room");
    City* city = p.city;
    int64_t me = p.userId, now = time::wallMs();

    if (channel == "private") {
        auto to = ju::optInt(req, "to");
        if (!to) throw ApiError("BAD_REQUEST", "'to' required for private chat");
        if (*to == me) throw ApiError("BAD_REQUEST", "cannot message yourself");
        if (!p.inInteractionArea()) { city->chatBlocked++; throw ApiError("CHAT_DISABLED", "chat is not available in this area"); }
        // SRS 5.2: same city and both in an interaction area. A link-dead target (3G drop) is accepted: the message is
        // stored and reaches them through chatSync after resume.
        Player* t = player(*to);
        if (!t || t->city != city) throw ApiError("TARGET_UNAVAILABLE", "user is not reachable");
        if (!t->inInteractionArea()) throw ApiError("TARGET_UNAVAILABLE", "user is in a non-interaction area");
        if (t->blocked.contains(me)) throw ApiError("BLOCKED", "you cannot message this user");
        if (!p.chatBucket.take()) { city->chatBlocked++; throw ApiError("RATE_LIMITED", "chat rate limit exceeded"); }
        city->chatMessages++;
        auto id = dmConvId(me, *to);
        int64_t target = *to;
        std::string nick = p.nickname;
        c.deferred = true;
        uint64_t sid = c.sc.session->id();
        int64_t rid = c.rid;
        // Routed by conversation: one worker per conversation keeps seq order = commit order = delivery order.
        dbDo(convKey(id), [=](db::Connection& cn) {
            db::Tx tx(cn);
            if (!clientMsgId.empty()) {
                auto d = cn.query("SELECT seq, created_at FROM chat_messages WHERE conv_id=? AND from_id=? AND client_msg_id=?", {id, me, clientMsgId});
                if (!d.empty()) return json::object{{"duplicate", true}, {"seq", d.first().i64(0)}, {"ts", d.first().i64(1)}};
            }
            const char* bump = "UPDATE chat_conversations SET last_seq=last_seq+1, last_ts=? WHERE conv_id=?";
            if (cn.query(bump, {now, id}).affected == 0) { // first message of this pair
                cn.query(cn.insertIgnore() + " INTO chat_conversations(conv_id,last_seq,last_ts) VALUES(?,0,?)", {id, now});
                cn.query(cn.insertIgnore() + " INTO chat_state(user_id,conv_id,peer_id) VALUES(?,?,?)", {me, id, target});
                cn.query(cn.insertIgnore() + " INTO chat_state(user_id,conv_id,peer_id) VALUES(?,?,?)", {target, id, me});
                cn.query(bump, {now, id});
            }
            int64_t seq = cn.query("SELECT last_seq FROM chat_conversations WHERE conv_id=?", {id}).first().i64(0);
            cn.query("INSERT INTO chat_messages(conv_id,seq,from_id,from_nick,text,client_msg_id,created_at) VALUES(?,?,?,?,?,?,?)",
                     {id, seq, me, nick, text, clientMsgId.empty() ? db::Value() : db::Value(clientMsgId), now});
            tx.commit();
            return json::object{{"seq", seq}, {"ts", now}};
        }, [this, sid, rid, id, me, target, nick, text](json::object* r, const std::string& err, const std::string& msg) {
            auto sc = sessionCtx(sid);
            if (!r) { if (sc) sendError(*sc, rid, err, msg); return; }
            int64_t seq = r->at("seq").as_int64(), ts = r->at("ts").as_int64();
            bool dup = r->contains("duplicate");
            if (dup) {
                ++chatDuplicates_;
            } else {
                ++chatStored_;
                sendEventToUser(target, "chat", {{"channel", "private"}, {"convId", id}, {"seq", seq}, {"fromUserId", me},
                                                 {"fromNickname", nick}, {"toUserId", target}, {"text", text}, {"ts", ts}});
            }
            json::object resp{{"convId", id}, {"seq", seq}, {"ts", ts}};
            if (dup) resp["duplicate"] = true;
            if (sc) sendResponse(*sc, rid, std::move(resp));
        });
        return {};
    }

    // public / room: in memory on this server
    std::string base;
    std::vector<int64_t> to;
    if (channel == "public") {
        if (!p.inInteractionArea()) { city->chatBlocked++; throw ApiError("CHAT_DISABLED", "chat is not available in this area"); }
        auto scope = chatScope(&p);
        base = "pub:" + city->cfg.id + ":" + scope;
        for (auto& [pid, q] : city->players) if (chatScope(q) == scope) to.push_back(q->userId);
    } else {
        auto roomId = ju::reqStr(req, "roomId", 1, 64);
        to = roomMembers(roomId);
        if (std::find(to.begin(), to.end(), me) == to.end()) throw ApiError("NOT_IN_ROOM");
        base = "room:" + roomId;
    }
    auto& lc = liveConv(base);
    if (!clientMsgId.empty())
        for (auto& m : lc.recent)
            if (m.from == me && m.clientMsgId == clientMsgId) {
                ++chatDuplicates_;
                return {{"convId", lc.id}, {"seq", m.seq}, {"ts", m.ts}, {"duplicate", true}};
            }
    if (!p.chatBucket.take()) { city->chatBlocked++; throw ApiError("RATE_LIMITED", "chat rate limit exceeded"); }
    ChatMsg m{++lc.seq, me, now, p.nickname, text, clientMsgId};
    lc.recent.push_back(m);
    size_t keep = static_cast<size_t>(channel == "public" ? cfg_.chatPublicHistory : cfg_.chatRoomHistory);
    while (lc.recent.size() > keep) lc.recent.pop_front();
    lc.lastActive = time::now();
    json::object ev{{"channel", channel}, {"convId", lc.id}, {"seq", m.seq}, {"fromUserId", me}, {"fromNickname", p.nickname},
                    {"text", text}, {"ts", now}};
    if (channel == "public") ev["scope"] = chatScope(&p);
    else ev["roomId"] = base.substr(5);
    for (auto uid : to) {
        auto q = player(uid);
        if (q && !q->blocked.contains(me)) sendEvent(q, "chat", ev);
    }
    city->chatMessages++;
    return {{"convId", lc.id}, {"seq", m.seq}, {"ts", now}};
}

json::object GameServer::opChatHistory(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    auto ref = resolveConv(p, convIdFromReq(p, req));
    auto before = ju::optInt(req, "beforeSeq"), after = ju::optInt(req, "afterSeq");
    if (before && after) throw ApiError("BAD_REQUEST", "use beforeSeq or afterSeq, not both");
    int limit = static_cast<int>(std::clamp<int64_t>(ju::i64(req, "limit", 30), 1, 50));
    ++chatHistoryReqs_;
    if (ref.live) {
        auto& lc = *ref.live;
        std::vector<const ChatMsg*> sel;
        if (after) {
            for (auto& m : lc.recent)
                if (m.seq > *after && !p.blocked.contains(m.from) && sel.size() <= static_cast<size_t>(limit)) sel.push_back(&m);
        } else {
            int64_t b = before.value_or(INT64_MAX);
            for (auto it = lc.recent.rbegin(); it != lc.recent.rend() && sel.size() <= static_cast<size_t>(limit); ++it)
                if (it->seq < b && !p.blocked.contains(it->from)) sel.push_back(&*it);
            std::reverse(sel.begin(), sel.end());
        }
        bool more = sel.size() > static_cast<size_t>(limit);
        if (more) { if (after) sel.pop_back(); else sel.erase(sel.begin()); }
        json::array msgs, rc;
        for (auto m : sel) msgs.push_back(chatMsgJson(*m));
        for (auto& [uid, dr] : lc.receipts) rc.push_back(json::object{{"userId", uid}, {"delivered", dr.first}, {"read", dr.second}});
        return {{"convId", lc.id}, {"messages", msgs}, {"lastSeq", lc.seq}, {"hasMore", more}, {"receipts", rc}};
    }
    // Receipts given this session may still be in the write-behind queue: overlay the in-memory values.
    std::map<int64_t, Player::ChatAck> known;
    for (Player* q : {&p, player(ref.peer)})
        if (q) if (auto it = q->chatAcks.find(ref.id); it != q->chatAcks.end()) known[q->userId] = it->second;
    std::string id = ref.id;
    bool asc = after.has_value();
    int64_t from = after ? *after : before.value_or(INT64_MAX);
    dbRespond(c, static_cast<uint64_t>(p.userId), [=](db::Connection& cn) {
        std::string sql = "SELECT seq, from_id, from_nick, text, created_at FROM chat_messages WHERE conv_id=? AND seq";
        sql += asc ? ">? ORDER BY seq" : "<? ORDER BY seq DESC";
        sql += " LIMIT " + std::to_string(limit + 1);
        auto rows = cn.query(sql, {id, from}).rows;
        bool more = rows.size() > static_cast<size_t>(limit);
        if (more) rows.pop_back();
        if (!asc) std::reverse(rows.begin(), rows.end());
        json::array msgs, rc;
        for (auto& r : rows)
            msgs.push_back(json::object{{"seq", r.i64(0)}, {"fromUserId", r.i64(1)}, {"fromNickname", r.str(2)}, {"text", r.str(3)}, {"ts", r.i64(4)}});
        auto last = cn.query("SELECT last_seq FROM chat_conversations WHERE conv_id=?", {id});
        for (auto& r : cn.query("SELECT user_id, delivered_seq, read_seq FROM chat_state WHERE conv_id=?", {id}).rows)
            rc.push_back(json::object{{"userId", r.i64(0)}, {"delivered", r.i64(1)}, {"read", r.i64(2)}});
        return json::object{{"convId", id}, {"messages", msgs}, {"lastSeq", last.empty() ? 0 : last.first().i64(0)}, {"hasMore", more}, {"receipts", rc}};
    }, [known](json::object r) {
        for (auto& v : r["receipts"].as_array()) {
            auto& o = v.as_object();
            auto it = known.find(o["userId"].as_int64());
            if (it == known.end()) continue;
            o["delivered"] = std::max(o["delivered"].as_int64(), it->second.delivered);
            o["read"] = std::max(o["read"].as_int64(), it->second.read);
        }
        return r;
    });
    return {};
}

json::object GameServer::opChatSync(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    ++chatSyncReqs_;
    constexpr int kPerConv = 100;
    json::array liveOut;
    std::vector<std::pair<std::string, int64_t>> dmSince;
    if (auto since = ju::arr(req, "since")) {
        if (since->size() > 50) throw ApiError("BAD_REQUEST", "at most 50 entries in 'since'");
        for (auto& v : *since) {
            if (!v.is_object()) throw ApiError("BAD_REQUEST", "'since' entries are {convId, seq}");
            auto& o = v.as_object();
            auto id = ju::reqStr(o, "convId", 1, 160);
            int64_t seq = std::max<int64_t>(0, ju::i64(o, "seq", 0));
            ConvRef ref;
            try {
                ref = resolveConv(p, id);
            } catch (const ApiError& e) {
                liveOut.push_back(json::object{{"convId", id}, {"error", e.code}});
                continue;
            }
            if (!ref.live) { dmSince.emplace_back(id, seq); continue; }
            json::array msgs;
            bool more = false;
            for (auto& m : ref.live->recent) {
                if (m.seq <= seq || p.blocked.contains(m.from)) continue;
                if (msgs.size() >= kPerConv) { more = true; break; }
                msgs.push_back(chatMsgJson(m));
            }
            liveOut.push_back(json::object{{"convId", ref.live->id}, {"messages", msgs}, {"lastSeq", ref.live->seq}, {"hasMore", more}});
        }
    }
    flushChatAcks(&p);
    int64_t me = p.userId;
    dbRespond(c, static_cast<uint64_t>(me), [=](db::Connection& cn) {
        // Every private conversation with messages after what this user confirmed as delivered (or after the seq the
        // client gave for it).
        std::map<std::string, int64_t> from;
        for (auto& r : cn.query("SELECT s.conv_id, s.delivered_seq FROM chat_state s JOIN chat_conversations c ON c.conv_id=s.conv_id"
                                " WHERE s.user_id=? AND c.last_seq > s.delivered_seq ORDER BY c.last_ts DESC LIMIT 50", {me}).rows)
            from[r.str(0)] = r.i64(1);
        for (auto& [id, seq] : dmSince) from[id] = seq;
        json::array out;
        for (auto& [id, seq] : from) {
            auto rows = cn.query("SELECT seq, from_id, from_nick, text, created_at FROM chat_messages WHERE conv_id=? AND seq>? ORDER BY seq LIMIT " +
                                 std::to_string(kPerConv + 1), {id, seq}).rows;
            bool more = rows.size() > static_cast<size_t>(kPerConv);
            if (more) rows.pop_back();
            if (rows.empty()) continue;
            json::array msgs;
            for (auto& r : rows)
                msgs.push_back(json::object{{"seq", r.i64(0)}, {"fromUserId", r.i64(1)}, {"fromNickname", r.str(2)}, {"text", r.str(3)}, {"ts", r.i64(4)}});
            auto last = cn.query("SELECT last_seq FROM chat_conversations WHERE conv_id=?", {id});
            out.push_back(json::object{{"convId", id}, {"messages", msgs}, {"lastSeq", last.empty() ? 0 : last.first().i64(0)}, {"hasMore", more}});
        }
        return json::object{{"conversations", out}};
    }, [liveOut](json::object r) {
        auto& a = r["conversations"].as_array();
        for (auto& v : liveOut) a.push_back(v);
        return r;
    });
    return {};
}

json::object GameServer::opChatAck(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    auto ref = resolveConv(p, convIdFromReq(p, req));
    int64_t d = std::max<int64_t>(0, ju::i64(req, "delivered", 0)), r = std::max<int64_t>(0, ju::i64(req, "read", 0));
    d = std::max(d, r); // read implies delivered
    if (d == 0) throw ApiError("BAD_REQUEST", "'delivered' and/or 'read' (seq) required");
    if (ref.kind == ConvRef::Public) throw ApiError("BAD_REQUEST", "receipts are not used in public chat");
    if (ref.live) {
        auto& lc = *ref.live;
        d = std::min(d, lc.seq);
        r = std::min(r, lc.seq);
        auto& e = lc.receipts[p.userId];
        if (d > e.first || r > e.second) {
            e.first = std::max(e.first, d);
            e.second = std::max(e.second, r);
            lc.receiptsDirty.insert(p.userId);
        }
        return {};
    }
    // private: written behind (chatTick, ~1 s) and forwarded to the peer, coalesced per second
    auto& a = p.chatAcks[ref.id];
    if (d <= a.delivered && r <= a.read) return {}; // nothing new
    a.peer = ref.peer;
    a.delivered = std::max(a.delivered, d);
    a.read = std::max(a.read, r);
    p.dirtyChatAcks.insert(ref.id);
    auto& o = dmReceiptsOut_[{ref.peer, ref.id}];
    o.peer = p.userId;
    o.delivered = std::max(o.delivered, d);
    o.read = std::max(o.read, r);
    return {};
}

json::object GameServer::opTyping(Ctx& c, const json::object& req) {
    auto& p = requireCity(c);
    auto ref = resolveConv(p, convIdFromReq(p, req));
    if (ref.kind == ConvRef::Public) throw ApiError("BAD_REQUEST", "typing indicators are not used in public chat");
    bool on = ju::boolean(req, "on", true);
    auto now = time::now();
    if (on) {
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - p.lastTypingAt).count() < cfg_.typingMinIntervalMs) {
            ++typingDropped_;
            return {};
        }
        p.lastTypingAt = now;
    } else {
        p.lastTypingAt = {};
    }
    json::object ev{{"convId", ref.id}, {"userId", p.userId}, {"nickname", p.nickname}, {"on", on}};
    std::vector<int64_t> to;
    if (ref.kind == ConvRef::Dm) {
        auto t = player(ref.peer);
        if (!p.inInteractionArea() || !t || t->city != p.city) return {}; // ephemeral: silently dropped
        to.push_back(ref.peer);
    } else {
        to = roomMembers(ref.roomId);
    }
    for (auto uid : to) {
        if (uid == p.userId) continue;
        auto q = player(uid);
        if (q && !q->blocked.contains(p.userId)) { sendEvent(q, "typing", ev); ++typingFwd_; }
    }
    return {};
}

json::object GameServer::opConversations(Ctx& c, const json::object&) {
    auto& p = requirePlayer(c);
    int64_t me = p.userId;
    // room conversations this user is a member of (in memory)
    json::array rooms;
    std::vector<std::string> roomIds(p.rooms.begin(), p.rooms.end());
    if (p.partyId) roomIds.push_back("party:" + std::to_string(p.partyId));
    if (p.matchId) roomIds.push_back("match:" + std::to_string(p.matchId));
    else if (p.spectating) roomIds.push_back("match:" + std::to_string(p.spectating));
    for (auto& rid : roomIds) {
        auto members = roomMembers(rid);
        if (std::find(members.begin(), members.end(), me) == members.end()) continue;
        auto& lc = liveConv("room:" + rid);
        int64_t read = lc.receipts.contains(me) ? lc.receipts[me].second : 0;
        int64_t unread = 0;
        for (auto& m : lc.recent) if (m.seq > read && m.from != me && !p.blocked.contains(m.from)) ++unread;
        json::object o{{"convId", lc.id}, {"type", "room"}, {"roomId", rid}, {"lastSeq", lc.seq}, {"read", read}, {"unread", unread}};
        o["lastMessage"] = lc.recent.empty() ? json::value(nullptr) : json::value(chatMsgJson(lc.recent.back()));
        rooms.push_back(o);
    }
    flushChatAcks(&p);
    dbRespond(c, static_cast<uint64_t>(me), [me](db::Connection& cn) {
        json::array a;
        auto rows = cn.query(
            "SELECT s.conv_id, s.peer_id, u.nickname, s.delivered_seq, s.read_seq, c.last_seq, c.last_ts, m.from_id, m.text, m.created_at,"
            " (SELECT COUNT(*) FROM chat_messages x WHERE x.conv_id=s.conv_id AND x.seq>s.read_seq AND x.from_id<>s.user_id)"
            " FROM chat_state s JOIN chat_conversations c ON c.conv_id=s.conv_id"
            " LEFT JOIN users u ON u.id=s.peer_id"
            " LEFT JOIN chat_messages m ON m.conv_id=c.conv_id AND m.seq=c.last_seq"
            " WHERE s.user_id=? ORDER BY c.last_ts DESC LIMIT 50", {me}).rows;
        for (auto& r : rows) {
            json::object o{{"convId", r.str(0)}, {"type", "dm"},
                           {"peer", json::object{{"userId", r.i64(1)}, {"nickname", r.isNull(2) ? "" : r.str(2)}}},
                           {"delivered", r.i64(3)}, {"read", r.i64(4)}, {"lastSeq", r.i64(5)}, {"lastTs", r.i64(6)}, {"unread", r.i64(10)}};
            o["lastMessage"] = r.isNull(7) ? json::value(nullptr)
                                           : json::value(json::object{{"seq", r.i64(5)}, {"fromUserId", r.i64(7)}, {"text", r.str(8)}, {"ts", r.i64(9)}});
            a.push_back(o);
        }
        return json::object{{"conversations", a}};
    }, [rooms](json::object r) {
        r["rooms"] = rooms;
        return r;
    });
    return {};
}

void GameServer::flushChatAcks(Player* p) {
    if (p->dirtyChatAcks.empty()) return;
    std::vector<std::tuple<std::string, int64_t, int64_t>> acks;
    for (auto& id : p->dirtyChatAcks) { auto& a = p->chatAcks[id]; acks.emplace_back(id, a.delivered, a.read); }
    p->dirtyChatAcks.clear();
    dbRun(static_cast<uint64_t>(p->userId), [uid = p->userId, acks = std::move(acks)](db::Connection& cn) {
        db::Tx tx(cn);
        for (auto& [id, d, r] : acks)
            cn.query("UPDATE chat_state SET delivered_seq=CASE WHEN delivered_seq<? THEN ? ELSE delivered_seq END,"
                     " read_seq=CASE WHEN read_seq<? THEN ? ELSE read_seq END WHERE user_id=? AND conv_id=?", {d, d, r, r, uid, id});
        tx.commit();
    });
}

void GameServer::chatTick() {
    auto now = time::now();
    // private receipts: to the sender wherever they are (local, or another server via Redis)
    for (auto& [k, a] : dmReceiptsOut_) {
        sendEventCluster({k.first}, "chatReceipt", {{"convId", k.second}, {"userId", a.peer}, {"delivered", a.delivered}, {"read", a.read}});
        ++receiptsOut_;
    }
    dmReceiptsOut_.clear();
    // room receipts: to the other members
    for (auto& [base, lc] : liveConvs_) {
        if (lc.receiptsDirty.empty()) continue;
        auto members = lc.base.rfind("room:", 0) == 0 ? roomMembers(lc.base.substr(5)) : std::vector<int64_t>{};
        for (auto uid : lc.receiptsDirty) {
            auto& e = lc.receipts[uid];
            json::object ev{{"convId", lc.id}, {"userId", uid}, {"delivered", e.first}, {"read", e.second}};
            for (auto m : members) if (m != uid) { sendEventToUser(m, "chatReceipt", ev); ++receiptsOut_; }
        }
        lc.receiptsDirty.clear();
    }
    // garbage-collect live conversations: rooms that no longer exist / have no members, idle public areas
    if (tickNo_ / static_cast<uint64_t>(cfg_.tickRateHz) % 10 == 0) {
        for (auto it = liveConvs_.begin(); it != liveConvs_.end();) {
            auto& lc = it->second;
            bool drop = lc.base.rfind("room:", 0) == 0 ? roomMembers(lc.base.substr(5)).empty() : time::seconds(lc.lastActive, now) > 600;
            it = drop ? liveConvs_.erase(it) : std::next(it);
        }
    }
    for (auto& [uid, p] : players_) flushChatAcks(p.get());
    purgeChatHistory();
}

void GameServer::purgeChatHistory() {
    if (cfg_.chatDmRetentionDays <= 0) return;
    auto now = time::now();
    if (lastChatPurge_ != time::TimePoint{} && time::seconds(lastChatPurge_, now) < 3600) return;
    lastChatPurge_ = now;
    int64_t cutoff = time::wallMs() - static_cast<int64_t>(cfg_.chatDmRetentionDays) * 86400000LL;
    auto run = [this, cutoff] {
        dbDo(0, [cutoff](db::Connection& cn) {
            // In batches so a large purge never holds long locks. Conversation rows (seq counters) are kept so a
            // conversation that continues later never reuses a seq.
            int64_t total = 0;
            std::string sql = cn.dialect() == db::Dialect::Mysql
                                  ? "DELETE FROM chat_messages WHERE created_at < ? LIMIT 5000"
                                  : "DELETE FROM chat_messages WHERE rowid IN (SELECT rowid FROM chat_messages WHERE created_at < ? LIMIT 5000)";
            for (int i = 0; i < 1000; ++i) {
                auto n = cn.query(sql, {cutoff}).affected;
                total += n;
                if (n < 5000) break;
            }
            return json::object{{"deleted", total}};
        }, [this](json::object* r, const std::string& err, const std::string&) {
            if (!r) { log::warn("chat retention purge failed: {}", err); return; }
            int64_t n = r->at("deleted").as_int64();
            chatPurged_ += static_cast<uint64_t>(n);
            if (n) log::info("chat retention: deleted {} private messages older than {} days", n, cfg_.chatDmRetentionDays);
        });
    };
    // cluster: one server per hour does it
    if (clusterOn()) vcmd({"SET", "vc:lock:chatpurge", cfg_.serverId, "NX", "EX", "3300"}, [run](cluster::Reply r) { if (r.isStr() && r.str == "OK") run(); });
    else run();
}

// ------------------------------------------------------------------------------------------------
// Social. Friend lists are cached in memory (loaded at login); changes are written asynchronously.

json::array GameServer::friendsJson(Player* p) {
    json::array a;
    for (auto& [fid, info] : p->friends) {
        auto q = player(fid);
        a.push_back(json::object{{"userId", fid}, {"nickname", q ? q->nickname : info.nickname}, {"level", q ? q->level : info.level},
                                 {"online", q && q->online()},
                                 {"cityId", q && q->city ? json::value(q->city->cfg.id) : json::value(nullptr)}});
    }
    return a;
}

void GameServer::notifyPresence(Player* p, bool online) {
    std::vector<int64_t> ids;
    for (auto& [fid, info] : p->friends) ids.push_back(fid);
    sendEventCluster(ids, "presence", {{"userId", p->userId}, {"nickname", p->nickname}, {"online", online}}); // local + other servers
}

json::object GameServer::opFriendRequest(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t me = p.userId, target = ju::reqInt(req, "userId", 1, INT64_MAX);
    if (target == me) throw ApiError("BAD_REQUEST", "cannot befriend yourself");
    if (p.friends.contains(target)) return {{"status", "accepted"}};
    int64_t now = time::wallMs();
    dbRespond(c, static_cast<uint64_t>(me), [=](db::Connection& cn) {
        auto t = cn.query("SELECT nickname, level FROM users WHERE id=?", {target});
        if (t.empty()) throw ApiError("TARGET_NOT_FOUND");
        if (!cn.query("SELECT 1 FROM blocks WHERE user_id=? AND blocked_id=?", {target, me}).empty()) throw ApiError("BLOCKED");
        db::Tx tx(cn);
        bool reverse = !cn.query("SELECT 1 FROM friends WHERE user_id=? AND friend_id=?", {target, me}).empty();
        if (reverse) {
            cn.query("UPDATE friends SET status='accepted' WHERE user_id=? AND friend_id=?", {target, me});
            cn.query("REPLACE INTO friends(user_id,friend_id,status,created_at) VALUES(?,?,'accepted',?)", {me, target, now});
        } else {
            cn.query(cn.insertIgnore() + " INTO friends(user_id,friend_id,status,created_at) VALUES(?,?,'pending',?)", {me, target, now});
        }
        tx.commit();
        return json::object{{"status", reverse ? "accepted" : "pending"}, {"nickname", t.first().str(0)}, {"level", t.first().i64(1)}};
    }, [this, me, target](json::object r) {
        bool accepted = r.at("status").as_string() == "accepted";
        auto self = player(me);
        auto other = player(target);
        if (self) {
            if (accepted) {
                self->friends[target] = Player::FriendInfo{std::string(r.at("nickname").as_string()), static_cast<int>(r.at("level").as_int64())};
                self->incomingFriends.erase(target);
                grantAchievement(self, "socialite");
            }
        }
        if (other && self) {
            if (accepted) {
                other->friends[me] = Player::FriendInfo{self->nickname, self->level};
                grantAchievement(other, "socialite");
                sendEvent(other, "friendResponse", {{"userId", me}, {"nickname", self->nickname}, {"accepted", true}});
            } else {
                other->incomingFriends[me] = self->nickname;
                sendEvent(other, "friendRequest", {{"fromUserId", me}, {"nickname", self->nickname}, {"level", self->level}});
            }
        } else if (self && clusterOn()) { // target may be on another server
            publishToUser(target, json::object{{"t", "friend"}, {"uid", target}, {"op", accepted ? "accepted" : "request"},
                                               {"from", me}, {"nickname", self->nickname}, {"level", self->level}});
        }
        return json::object{{"status", r.at("status")}};
    });
    return {};
}

json::object GameServer::opFriendRespond(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t me = p.userId, from = ju::reqInt(req, "userId", 1, INT64_MAX);
    bool accept = ju::reqBool(req, "accept");
    int64_t now = time::wallMs();
    dbRespond(c, static_cast<uint64_t>(me), [=](db::Connection& cn) {
        db::Tx tx(cn);
        if (cn.query("SELECT 1 FROM friends WHERE user_id=? AND friend_id=? AND status='pending'", {from, me}).empty())
            throw ApiError("INVITE_NOT_FOUND", "no pending friend request from this user");
        if (accept) {
            cn.query("UPDATE friends SET status='accepted' WHERE user_id=? AND friend_id=?", {from, me});
            cn.query("REPLACE INTO friends(user_id,friend_id,status,created_at) VALUES(?,?,'accepted',?)", {me, from, now});
        } else {
            cn.query("DELETE FROM friends WHERE user_id=? AND friend_id=?", {from, me});
        }
        auto u = cn.query("SELECT nickname, level FROM users WHERE id=?", {from});
        tx.commit();
        return json::object{{"nickname", u.empty() ? "" : u.first().str(0)}, {"level", u.empty() ? 0 : u.first().i64(1)}};
    }, [this, me, from, accept](json::object r) {
        auto self = player(me);
        auto other = player(from);
        if (self) {
            self->incomingFriends.erase(from);
            if (accept) {
                self->friends[from] = Player::FriendInfo{std::string(r.at("nickname").as_string()), static_cast<int>(r.at("level").as_int64())};
                grantAchievement(self, "socialite");
            }
        }
        if (other && self) {
            if (accept) { other->friends[me] = Player::FriendInfo{self->nickname, self->level}; grantAchievement(other, "socialite"); }
            sendEvent(other, "friendResponse", {{"userId", me}, {"nickname", self->nickname}, {"accepted", accept}});
        } else if (self && clusterOn()) {
            publishToUser(from, json::object{{"t", "friend"}, {"uid", from}, {"op", accept ? "accepted" : "declined"},
                                             {"from", me}, {"nickname", self->nickname}, {"level", self->level}});
        }
        return json::object{};
    });
    return {};
}

json::object GameServer::opFriends(Ctx& c, const json::object&) {
    auto& p = requirePlayer(c);
    json::array incoming;
    for (auto& [uid, nick] : p.incomingFriends) incoming.push_back(json::object{{"userId", uid}, {"nickname", nick}});
    if (!clusterOn()) return {{"friends", friendsJson(&p)}, {"incoming", incoming}};
    // cluster: online state / city / server of friends on other servers come from Redis presence
    std::vector<int64_t> remote;
    for (auto& [fid, info] : p.friends) if (!player(fid)) remote.push_back(fid);
    c.deferred = true;
    uint64_t sid = c.sc.session->id();
    int64_t rid = c.rid, me = p.userId;
    withPresence(remote, [this, sid, rid, me, incoming](std::map<int64_t, Presence> pres) {
        auto sc = sessionCtx(sid);
        Player* self = player(me);
        if (!sc || !self) return;
        json::array a;
        for (auto& [fid, info] : self->friends) {
            json::object o{{"userId", fid}, {"nickname", info.nickname}, {"level", info.level}};
            if (auto q = player(fid)) {
                o["nickname"] = q->nickname;
                o["level"] = q->level;
                o["online"] = q->online();
                o["cityId"] = q->city ? json::value(q->city->cfg.id) : json::value(nullptr);
                o["serverId"] = q->online() ? json::value(cfg_.serverId) : json::value(nullptr);
            } else if (auto it = pres.find(fid); it != pres.end()) {
                o["online"] = true;
                o["cityId"] = ju::nullable(it->second.cityId);
                o["serverId"] = it->second.serverId;
            } else {
                o["online"] = false;
                o["cityId"] = nullptr;
                o["serverId"] = nullptr;
            }
            a.push_back(o);
        }
        sendResponse(*sc, rid, json::object{{"friends", a}, {"incoming", incoming}});
    });
    return {};
}

json::object GameServer::opRemoveFriend(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t other = ju::reqInt(req, "userId", 1, INT64_MAX);
    dbExec(static_cast<uint64_t>(p.userId), "DELETE FROM friends WHERE (user_id=? AND friend_id=?) OR (user_id=? AND friend_id=?)",
           {p.userId, other, other, p.userId});
    p.friends.erase(other);
    if (auto o = player(other)) o->friends.erase(p.userId);
    else if (clusterOn()) publishToUser(other, json::object{{"t", "friend"}, {"uid", other}, {"op", "removed"}, {"from", p.userId}});
    return {};
}

json::object GameServer::opBlock(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t other = ju::reqInt(req, "userId", 1, INT64_MAX);
    if (other == p.userId) throw ApiError("BAD_REQUEST");
    dbRun(static_cast<uint64_t>(p.userId), [me = p.userId, other](db::Connection& cn) {
        cn.query(cn.insertIgnore() + " INTO blocks(user_id,blocked_id) VALUES(?,?)", {me, other});
    });
    p.blocked.insert(other);
    return {};
}

json::object GameServer::opUnblock(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t other = ju::reqInt(req, "userId", 1, INT64_MAX);
    dbExec(static_cast<uint64_t>(p.userId), "DELETE FROM blocks WHERE user_id=? AND blocked_id=?", {p.userId, other});
    p.blocked.erase(other);
    return {};
}

json::object GameServer::opReport(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t me = p.userId, other = ju::reqInt(req, "userId", 1, INT64_MAX);
    auto reason = sanitize(ju::reqStr(req, "reason", 1, 300));
    int64_t now = time::wallMs();
    dbRespond(c, static_cast<uint64_t>(me), [=](db::Connection& cn) {
        auto id = cn.query("INSERT INTO reports(reporter_id,target_id,reason,created_at) VALUES(?,?,?,?)", {me, other, reason, now}).lastInsertId;
        return json::object{{"reportId", id}};
    }, [me, other](json::object r) {
        log::info("report {}: user {} reported user {}", r.at("reportId").as_int64(), me, other);
        return r;
    });
    return {};
}

json::object GameServer::opSearchUsers(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    auto q = ju::reqStr(req, "q", 2, 24);
    std::string pattern;
    for (char ch : q) {
        if (ch == '%' || ch == '_' || ch == '!') pattern.push_back('!'); // '!' is the LIKE escape char (portable)
        pattern.push_back(ch);
    }
    pattern += "%";
    auto query = [pattern](db::Connection& cn) {
        json::array a;
        for (auto& r : cn.query("SELECT id, nickname, level FROM users WHERE nickname LIKE ? ESCAPE '!' ORDER BY nickname LIMIT 20", {pattern}).rows)
            a.push_back(json::object{{"userId", r.i64(0)}, {"nickname", r.str(1)}, {"level", r.i64(2)}});
        return json::object{{"users", a}};
    };
    if (clusterOn()) {
        c.deferred = true;
        uint64_t sid = c.sc.session->id();
        int64_t rid = c.rid;
        dbDo(static_cast<uint64_t>(p.userId), query, [this, sid, rid](json::object* r, const std::string& err, const std::string& msg) {
            auto sc = sessionCtx(sid);
            if (!sc) return;
            if (!r) { sendError(*sc, rid, err, msg); return; }
            std::vector<int64_t> ids;
            for (auto& u : r->at("users").as_array()) ids.push_back(u.as_object().at("userId").as_int64());
            withPresence(ids, [this, sid, rid, res = std::move(*r)](std::map<int64_t, Presence> pres) mutable {
                auto sc2 = sessionCtx(sid);
                if (!sc2) return;
                for (auto& u : res.at("users").as_array()) {
                    auto& o = u.as_object();
                    int64_t id = o.at("userId").as_int64();
                    auto pl = player(id);
                    o["online"] = (pl && pl->online()) || pres.contains(id);
                }
                sendResponse(*sc2, rid, std::move(res));
            });
        });
        return {};
    }
    dbRespond(c, static_cast<uint64_t>(p.userId), query, [this](json::object r) {
        for (auto& u : r.at("users").as_array()) {
            auto& o = u.as_object();
            auto pl = player(o.at("userId").as_int64());
            o["online"] = pl && pl->online();
        }
        return r;
    });
    return {};
}

} // namespace vc::game
