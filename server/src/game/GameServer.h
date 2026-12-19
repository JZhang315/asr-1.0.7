#pragma once
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <boost/asio.hpp>

#include "common/Config.h"
#include "common/Json.h"
#include "common/Log.h"
#include "common/Stats.h"
#include "common/Time.h"
#include "db/Db.h"
#include "net/Session.h"
#include "telemetry/HostMetrics.h"

namespace vc::cluster { class Redis; struct Reply; }

namespace vc::game {
namespace asio = boost::asio;

struct Player;
struct City;
struct Facility;

struct Vehicle {
    std::string id;
    City* city = nullptr;
    double x = 0, z = 0, yaw = 0;
    int seats = 4;
    std::vector<uint32_t> occupants; // playerIds; occupants[0] is the driver
    json::object toJson() const;
};

struct EatingRoom {
    RoomCfg cfg;
    Facility* fac = nullptr;
    int64_t reservationId = 0;
    int64_t owner = 0; // 0 = free
    std::set<int64_t> accepted, pending, members;
    int64_t startedAtMs = 0, expiresAtMs = 0;
    std::string chatId() const { return "eat:" + cfg.id; }
};

struct Order {
    int64_t id = 0, userId = 0;
    Facility* fac = nullptr;
    std::string itemId, name, roomId, status;
    int qty = 1;
    int64_t total = 0;
    time::TimePoint readyAt;
    json::object toJson() const;
};

struct Party {
    int64_t id = 0;
    Facility* fac = nullptr;
    int64_t leader = 0;
    std::vector<int64_t> members;
};

struct QueueEntry {
    int64_t leader = 0;
    std::vector<int64_t> members;
    std::string mode;
    time::TimePoint since;
    double rating = 1000;
    int64_t partyId = 0;
};

struct Invite {
    int64_t id = 0, from = 0, to = 0;
    Facility* fac = nullptr;
    std::string mode;
    time::TimePoint created;
};

struct Match {
    int64_t id = 0;
    Facility* fac = nullptr;
    const SportCfg* sport = nullptr;
    const ModeCfg* mode = nullptr;
    std::string state = "waiting"; // waiting | running | finished | cancelled
    std::vector<std::vector<int64_t>> teams;
    std::set<int64_t> ready, spectators, left;
    std::map<int64_t, time::TimePoint> disconnected;
    int instance = -1;
    time::TimePoint created, started;
    int64_t startedAtMs = 0;
    int durationSec = 8;
    bool allMembers(const std::function<bool(int64_t)>& f) const;
    std::vector<int64_t> participants() const;
    std::string roomId() const { return "match:" + std::to_string(id); }
};

struct Facility {
    FacilityCfg cfg;
    City* city = nullptr;
    Facility* parent = nullptr;
    std::vector<Facility*> children;
    bool open = true;
    int capacity = 0, minLevel = 0;
    std::set<int64_t> members;
    // restaurant
    std::vector<std::unique_ptr<EatingRoom>> rooms;
    // sport
    const SportCfg* sport = nullptr;
    std::vector<int64_t> instances; // matchId per instance or 0
    std::vector<QueueEntry> queue;
    // stats
    uint64_t purchases = 0, ordersTotal = 0, photoUploads = 0, trainings = 0, matchesPlayed = 0;
    RateTracker trainingRate;
    int occupancy() const; // incl. children
    std::string status() const;
    json::object infoJson() const;
};

struct City {
    CityCfg cfg;
    std::string status;
    int capacity = 0, minLevel = 0;
    std::map<uint32_t, Player*> players; // playerId -> player
    std::vector<std::unique_ptr<Vehicle>> vehicles;
    std::vector<Facility*> facilities;
    std::map<std::string, uint64_t> admissionFailures;
    uint64_t chatMessages = 0, chatBlocked = 0;
    RateTracker chatRate, chatBlockedRate;
    double simTimeMsAvg = 0;
    const ZoneCfg& zoneAt(double x, double z) const;
    Vehicle* vehicle(const std::string& id);
};

struct KnownEntity {
    float x = 0, y = 0, z = 0;
    uint16_t yawQ = 0;
    uint8_t anim = 0, state = 0;
    bool dirty = true;
};

struct RankRow { double rating = 1000; int wins = 0, losses = 0, matches = 0; };

struct Player {
    int64_t userId = 0;
    std::string username, nickname;
    int level = 0;
    int64_t exp = 0, currency = 0;
    std::string modelId;
    json::object appearance;
    // connection
    uint64_t sessionId = 0;
    std::shared_ptr<net::Session> session;
    bool linkdead = false;
    time::TimePoint linkdeadSince;
    // world
    City* city = nullptr;
    uint32_t playerId = 0;
    float x = 0, y = 0, z = 0, yaw = 0;
    uint8_t anim = 0;
    double moveBudget = 0;
    time::TimePoint lastMoveAt;
    uint32_t lastInputSeq = 0, lastAckSent = 0;
    bool correction = false;
    const ZoneCfg* zone = nullptr;
    Facility* facility = nullptr;
    Vehicle* vehicle = nullptr;
    std::set<std::string> rooms; // eat:<roomId>
    int64_t partyId = 0;
    Facility* queueFac = nullptr;
    int64_t matchId = 0, spectating = 0;
    std::unordered_map<uint32_t, KnownEntity> known;
    uint64_t interestEpoch = 0;
    bool mapSubscribed = false;
    std::string lastMapSig;
    time::TimePoint lastMapSent;
    TokenBucket chatBucket;
    time::TimePoint lastTypingAt;
    // private-chat receipts given this session: convId -> highest (deliveredSeq, readSeq); dirty ones are written
    // behind by flushChatAcks (~1 s)
    struct ChatAck { int64_t delivered = 0, read = 0, peer = 0; };
    std::map<std::string, ChatAck> chatAcks;
    std::set<std::string> dirtyChatAcks;
    std::map<std::string, time::TimePoint> lastTrainAt;
    // persistent caches (write-through)
    std::map<std::string, std::map<std::string, double>> skills;
    std::map<std::string, RankRow> ranks;
    std::set<std::string> achievements;
    std::map<std::string, int64_t> inventory;
    std::set<int64_t> blocked;
    std::map<std::string, int64_t> purchaseCounts;
    struct FriendInfo { std::string nickname; int level = 0; };
    std::map<int64_t, FriendInfo> friends;          // accepted
    std::map<int64_t, std::string> incomingFriends; // pending requests to me
    // write-behind state (flushed to the DB about once per second)
    bool dirtyProgress = false, dirtyAppearance = false;
    std::set<std::pair<std::string, std::string>> dirtySkills;
    std::set<std::string> dirtyRanks;
    int pendingMoneyOps = 0;

    bool online() const { return session && !linkdead; }
    uint8_t stateBits() const;
    bool inInteractionArea() const;
};

struct SessionCtx {
    std::shared_ptr<net::Session> session;
    int64_t userId = 0;
    TokenBucket reqBucket;
    bool authBusy = false;
    bool helloDone = false;
};

struct Ctx {
    SessionCtx& sc;
    Player* p;
    int64_t rid;
    bool deferred = false;
};

// Data loaded from the database for a player (built on a DB worker, consumed on the logic thread).
struct PlayerData {
    int64_t userId = 0;
    std::string username, nickname, modelId, appearance;
    int level = 0;
    int64_t exp = 0, currency = 0;
    std::map<std::string, int64_t> inventory, purchaseCounts;
    std::map<std::string, std::map<std::string, double>> skills;
    std::map<std::string, RankRow> ranks;
    std::set<std::string> achievements;
    std::set<int64_t> blocked;
    std::map<int64_t, Player::FriendInfo> friends;
    std::map<int64_t, std::string> incomingFriends;
};

class GameServer : public net::SessionHandler {
public:
    GameServer(const ServerConfig& cfg, WorldConfig world, asio::io_context& logicIo, asio::thread_pool& cryptoPool);
    ~GameServer() override;
    void start();

    // SessionHandler (called on IO threads)
    void onOpen(const std::shared_ptr<net::Session>& s) override;
    void onFrame(uint64_t sessionId, uint16_t type, std::string payload) override;
    void onClose(uint64_t sessionId, const std::string& reason) override;

    // Admin/telemetry interface (thread-safe; callbacks run on the logic thread)
    using StrCb = std::function<void(int status, std::string body)>;
    void postTelemetry(StrCb cb);
    void postSessions(std::string q, StrCb cb);
    void postAudit(int limit, StrCb cb);
    void postPhotos(std::string queue, int limit, int64_t before, StrCb cb);
    void postAdmin(std::string action, json::object body, std::string actor, StrCb cb);
    void requestShutdown(int graceSec, const std::string& reason);
    std::function<void()> onShutdownComplete; // invoked on logic thread
    void setHostMetrics(telemetry::HostMetrics* h) { host_ = h; }
    // Cluster mode (PROTOCOL.md §9). Call before start(); `cmd` for commands, `sub` is the subscriber connection.
    void setCluster(std::shared_ptr<cluster::Redis> cmd, std::shared_ptr<cluster::Redis> sub) { redis_ = std::move(cmd); redisSub_ = std::move(sub); }
    void onClusterMessage(std::string channel, std::string message); // thread-safe
    void onRedisConnected();                                         // thread-safe

private:
    using Handler = json::object (GameServer::*)(Ctx&, const json::object&);
    template <class F> void post(F&& f);

    // ---- core (GameServer.cpp)
    void registerHandlers();
    void handleRequest(uint64_t sid, std::string payload);
    void handleMove(uint64_t sid, const std::string& payload);
    void sendResponse(SessionCtx& sc, int64_t rid, json::object o);
    void sendError(SessionCtx& sc, int64_t rid, const std::string& code, const std::string& msg);
    void sendEvent(Player* p, const char* ev, json::object o);
    void sendEventToUser(int64_t userId, const char* ev, const json::object& o);
    void sendRaw(SessionCtx& sc, uint16_t type, std::string payload);
    void tick();
    void secondTick();
    void scheduleTick();
    void scheduleSecond();
    void onLinkdead(Player* p, const std::string& reason);
    void removePlayer(Player* p, const std::string& reason); // full logout/expiry
    void kickSession(SessionCtx& sc, const std::string& reason);
    void finishShutdown();
    SessionCtx* sessionCtx(uint64_t sid);
    Player* player(int64_t userId);
    Player& requirePlayer(Ctx& c);
    Player& requireCharacter(Ctx& c);
    Player& requireCity(Ctx& c);
    Facility& requireInFacility(Ctx& c, const std::string& facilityId, const char* type = nullptr);
    void devOnly() const;

    // ---- async database helpers (GameServer.cpp). Jobs run on a DB worker and must not touch game state;
    // capture copies. `done` runs on the logic thread.
    using DbJob = std::function<json::object(db::Connection&)>;
    using DbAfter = std::function<json::object(json::object)>;
    void dbRespond(Ctx& c, uint64_t key, DbJob job, DbAfter after = {}, std::function<void()> onFail = {});
    void dbDo(uint64_t key, DbJob job, std::function<void(json::object*, const std::string& err, const std::string& msg)> done);
    void dbExec(uint64_t key, std::string sql, db::Params params);
    void dbRun(uint64_t key, std::function<void(db::Connection&)> job);
    // Idempotent ops: returns the stored response if `key` was used before, otherwise runs `body` (on the logic
    // thread, with a fresh Ctx) which validates and performs the operation.
    void withIdempotency(Ctx& c, const std::string& op, const std::string& key, std::function<json::object(Ctx&)> body);
    void flushPlayer(Player* p);
    void flushDirtyPlayers();
    static PlayerData loadPlayerData(db::Connection& c, int64_t userId);

    // ---- auth & profile (Auth.cpp)
    json::object opHello(Ctx&, const json::object&);
    json::object opRegister(Ctx&, const json::object&);
    json::object opLogin(Ctx&, const json::object&);
    json::object opResume(Ctx&, const json::object&);
    json::object opLogout(Ctx&, const json::object&);
    json::object opGetProfile(Ctx&, const json::object&);
    // Shared tail of login/join: takeover of a local copy, load from DB, new resume token, install, respond.
    void completeLogin(uint64_t sid, int64_t rid, int64_t userId, std::string cityId, bool transfer);
    Player* installPlayer(PlayerData d);
    void attachSession(Player* p, SessionCtx& sc);
    std::string issueResumeToken(int64_t userId);
    json::object profileJson(Player* p, bool full);
    json::object stateJson(Player* p);
    bool ipRateLimited(std::map<std::string, std::deque<time::TimePoint>>& m, const std::string& ip, int perMin);

    // ---- progression helpers (Progress.cpp)
    int levelForExp(int64_t exp) const;
    void addExp(Player* p, int64_t exp, json::array* newAchievements = nullptr);
    bool addCurrency(Player* p, int64_t delta, const std::string& kind, const std::string& ref); // reward/adjust, async write
    void grantAchievement(Player* p, const std::string& code, json::array* out = nullptr);
    void markProgress(Player* p) { p->dirtyProgress = true; }
    void sendProfileUpdate(Player* p);
    double skillValue(Player* p, const std::string& sport, const std::string& skill);
    void setSkill(Player* p, const std::string& sport, const std::string& skill, double v);
    RankRow& rank(Player* p, const std::string& sport);
    static std::optional<json::object> idemLookup(db::Connection& c, int64_t userId, const std::string& key, const std::string& op);
    static void idemStore(db::Connection& c, int64_t userId, const std::string& key, const std::string& op, const json::object& resp);
    static std::string requireIdemKey(const json::object& req);

    // ---- character (Character.cpp)
    json::object opListModels(Ctx&, const json::object&);
    json::object opSelectCharacter(Ctx&, const json::object&);
    json::object opCustomize(Ctx&, const json::object&);
    json::object opEquip(Ctx&, const json::object&);
    json::object opUnequip(Ctx&, const json::object&);
    json::object opInventory(Ctx&, const json::object&);
    json::array inventoryJson(Player* p);
    void persistAppearance(Player* p) { p->dirtyAppearance = true; }
    void broadcastAppearance(Player* p);
    bool ownsItemForSlot(Player* p, const std::string& itemId, const std::string& slot);

    // ---- world (World.cpp)
    json::object opListCities(Ctx&, const json::object&);
    json::object opEnterCity(Ctx&, const json::object&);
    json::object enterCity(Ctx& c, Player& p, const std::string& cityId, bool allowTransfer);
    json::object opLeaveCity(Ctx&, const json::object&);
    json::object opEnterVehicle(Ctx&, const json::object&);
    json::object opExitVehicle(Ctx&, const json::object&);
    json::object opDevTeleport(Ctx&, const json::object&);
    json::object opDevGrantExp(Ctx&, const json::object&);
    json::object opDevSetCurrency(Ctx&, const json::object&);
    json::object opWhereAmI(Ctx&, const json::object&);
    json::object opMapStatus(Ctx&, const json::object&);
    json::object opMapSubscribe(Ctx&, const json::object&);
    json::object opNavigate(Ctx&, const json::object&);
    City* city(const std::string& id);
    void placeInCity(Player* p, City* c);
    void leaveCity(Player* p, const std::string& reason);
    void exitVehicle(Player* p);
    void applyMove(Player* p, uint32_t seq, float x, float y, float z, float yaw, uint8_t anim);
    void setPosition(Player* p, float x, float y, float z, float yaw, bool resetBudget);
    void updateInterestAndSnapshots();
    void buildSnapshot(Player* p, bool nearDue, bool farDue, bool reevaluate);
    json::object spawnJson(Player* p);
    json::array spawnsFor(Player* p);
    void broadcastVehicle(Vehicle* v);
    json::object mapJson(City* c, Player* viewer);
    std::string mapSignature(City* c);
    void pushMapUpdates();
    void forgetEntity(Player* p); // remove p from everyone's known set (despawn)

    // ---- chat & social (Chat.cpp)
    json::object opChat(Ctx&, const json::object&);
    json::object opFriendRequest(Ctx&, const json::object&);
    json::object opFriendRespond(Ctx&, const json::object&);
    json::object opFriends(Ctx&, const json::object&);
    json::object opRemoveFriend(Ctx&, const json::object&);
    json::object opBlock(Ctx&, const json::object&);
    json::object opUnblock(Ctx&, const json::object&);
    json::object opReport(Ctx&, const json::object&);
    json::object opSearchUsers(Ctx&, const json::object&);
    std::string chatScope(Player* p) const;
    std::vector<int64_t> roomMembers(const std::string& roomId);
    json::array friendsJson(Player* p);
    void notifyPresence(Player* p, bool online);
    // chat history / receipts / typing (Chat.cpp, docs/ARCHITECTURE.md §6)
    json::object opChatHistory(Ctx&, const json::object&);
    json::object opChatSync(Ctx&, const json::object&);
    json::object opChatAck(Ctx&, const json::object&);
    json::object opTyping(Ctx&, const json::object&);
    json::object opConversations(Ctx&, const json::object&);
    struct ChatMsg { int64_t seq = 0, from = 0, ts = 0; std::string nickname, text, clientMsgId; };
    // Room and public conversations live in memory on the server hosting them. `id` = base + "~" + random tag, so a
    // new stream (new reservation, restart, other instance) is a new conversation for clients.
    struct LiveConv {
        std::string id, base;
        int64_t seq = 0;
        std::deque<ChatMsg> recent;
        std::map<int64_t, std::pair<int64_t, int64_t>> receipts; // userId -> (delivered, read)
        std::set<int64_t> receiptsDirty;
        time::TimePoint lastActive;
    };
    struct ConvRef {
        enum Kind { Dm, Room, Public } kind = Dm;
        std::string id;     // full conversation id
        int64_t peer = 0;   // Dm
        std::string roomId; // Room
        LiveConv* live = nullptr;
    };
    static std::string dmConvId(int64_t a, int64_t b);
    static uint64_t convKey(const std::string& convId);
    std::string convIdFromReq(Player& p, const json::object& req); // convId, or channel + to/roomId
    ConvRef resolveConv(Player& p, const std::string& id);        // access check; live streams are created on demand
    LiveConv& liveConv(const std::string& base);
    static json::object chatMsgJson(const ChatMsg& m);
    void chatTick(); // from secondTick: receipts out, write-behind acks, GC, retention purge
    void flushChatAcks(Player* p);
    void purgeChatHistory();

    // ---- facilities, shops, restaurants (Commerce.cpp)
    json::object opEnterFacility(Ctx&, const json::object&);
    json::object opLeaveFacility(Ctx&, const json::object&);
    json::object opFacilityInfo(Ctx&, const json::object&);
    json::object opCatalog(Ctx&, const json::object&);
    json::object opPurchase(Ctx&, const json::object&);
    json::object opMenu(Ctx&, const json::object&);
    json::object opOrderFood(Ctx&, const json::object&);
    json::object opCancelOrder(Ctx&, const json::object&);
    json::object opListRooms(Ctx&, const json::object&);
    json::object opReserveRoom(Ctx&, const json::object&);
    json::object opRequestJoinRoom(Ctx&, const json::object&);
    json::object opRespondJoin(Ctx&, const json::object&);
    json::object opEnterRoom(Ctx&, const json::object&);
    json::object opLeaveRoom(Ctx&, const json::object&);
    json::object opReleaseRoom(Ctx&, const json::object&);
    Facility* facility(const std::string& id);
    void leaveFacility(Player* p, const std::string& reason, bool notify);
    EatingRoom* room(const std::string& roomId);
    json::object reservationJson(EatingRoom* r);
    void leaveRoom(Player* p, EatingRoom* r);
    void endReservation(EatingRoom* r, const std::string& reason);
    void restaurantTick();
    const ProductCfg* product(const std::string& id) const;
    int64_t stockOf(const ProductCfg& pc);
    json::object facilitySections(Facility* f);

    // ---- photo studio (Photo.cpp)
    json::object opTakePhoto(Ctx&, const json::object&);
    json::object opListPhotos(Ctx&, const json::object&);
    json::object opGetPhoto(Ctx&, const json::object&);
    json::object opRatePhoto(Ctx&, const json::object&);
    json::object opPhotoFeedback(Ctx&, const json::object&);
    json::object opDeletePhoto(Ctx&, const json::object&);
    json::object opSetPhotoExhibit(Ctx&, const json::object&);
    json::object opReportPhoto(Ctx&, const json::object&);
    struct PhotoSigner {
        std::string baseUrl, key;
        int ttlSec = 600;
        std::string download(int64_t photoId, const char* variant) const;
        std::string upload(int64_t photoId, int64_t userId, int64_t exp) const;
    };
    PhotoSigner photoSigner() const { return {cfg_.mediaBaseUrl, cfg_.mediaSigningKey, cfg_.downloadUrlTtlSec}; }
    static json::object photoJson(const db::Row& r, const PhotoSigner& sg, int64_t viewerId, bool moderator = false);
    void buildPhotoList(const std::string& queue, int limit, int64_t before, StrCb cb);

    // ---- activities (Activity.cpp)
    json::object opActivityInfo(Ctx&, const json::object&);
    json::object opTrain(Ctx&, const json::object&);
    json::object opPlayers(Ctx&, const json::object&);
    json::object opInvite(Ctx&, const json::object&);
    json::object opRespondInvite(Ctx&, const json::object&);
    json::object opLeaveParty(Ctx&, const json::object&);
    json::object opJoinQueue(Ctx&, const json::object&);
    json::object opLeaveQueue(Ctx&, const json::object&);
    json::object opReady(Ctx&, const json::object&);
    json::object opLeaveMatch(Ctx&, const json::object&);
    json::object opSpectate(Ctx&, const json::object&);
    json::object opRankings(Ctx&, const json::object&);
    json::object opSkills(Ctx&, const json::object&);
    Facility& requireSportFacility(Ctx& c, const std::string& facilityId);
    std::string activityStatus(Player* p) const;
    json::object partyJson(Party* party);
    void sendPartyUpdate(Party* party);
    void leaveParty(Player* p);
    void leaveQueue(Player* p);
    void matchmakingTick();
    void matchesTick();
    void formMatch(Facility* f, const ModeCfg& mode, std::vector<std::vector<QueueEntry>>& teams);
    void startMatch(Match* m, int instance);
    void finishMatch(Match* m);
    void cancelMatch(Match* m, const std::string& reason, bool requeueReady);
    void playerLeftMatch(Player* p, Match* m, bool forfeit);
    json::object matchJson(Match* m);
    void sendToMatch(Match* m, const char* ev, const json::object& o, bool includeSpectators = true);
    double playerRating(Player* p, const std::string& sport);
    double playerStrength(Player* p, const SportCfg& s);
    int64_t activeMatches(City* c, bool competitionsOnly) const;

    // ---- cluster (Cluster.cpp)
    struct RemoteServer {
        std::string id, host, status;
        int port = 0;
        int64_t ts = 0;
        json::object cities;
        bool alive(int64_t nowMs, int ttlSec) const { return nowMs - ts < ttlSec * 1000LL; }
    };
    struct Presence { std::string serverId, cityId; };
    json::object opJoin(Ctx&, const json::object&);
    bool clusterOn() const { return cfg_.cluster.enabled && redis_ != nullptr; }
    void vcmd(std::vector<std::string> args, std::function<void(cluster::Reply)> onLogic = {});
    void clusterTick();                       // from secondTick
    void sendHeartbeat();
    void refreshRegistry();
    void presenceSet(Player* p);
    void presenceSetRaw(int64_t uid, const std::string& serverId, const std::string& cityId);
    void presenceDel(int64_t uid);
    void presenceRefreshAll();
    void withPresence(std::vector<int64_t> uids, std::function<void(std::map<int64_t, Presence>)> cb);
    void publishTo(const std::string& serverId, const json::object& msg);
    void publishToUser(int64_t uid, json::object msg);           // to whichever server the user is on (if any)
    void sendEventCluster(const std::vector<int64_t>& uids, const char* ev, const json::object& data);
    void releaseElsewhere(int64_t uid, std::function<void()> then); // other server saves + drops the user first
    void handleClusterMessage(const json::object& m);
    void broadcastAnnouncement(const std::string& text, int* delivered = nullptr);
    const RemoteServer* pickServerForCity(const std::string& cityId, bool excludeSelf) const;
    std::string makeTicket(int64_t uid, const std::string& serverId, const std::string& cityId, const char* reason);
    json::object transferPlayer(Ctx& c, Player& p, const RemoteServer& s, const std::string& cityId);
    json::object clusterCitiesJson();
    const CityCfg* cityCfg(const std::string& id) const;

    // ---- telemetry/admin (Telemetry.cpp)
    std::string buildTelemetry();
    std::string buildSessions(const std::string& q);
    void buildAudit(int limit, StrCb cb);
    std::pair<int, std::string> doAdmin(const std::string& action, const json::object& body, const std::string& actor, StrCb cb);
    void audit(const std::string& actor, const std::string& action, const json::object& params, const std::string& result);

    // ---- state
    ServerConfig cfg_;
    WorldConfig world_;
    asio::io_context& logic_;
    asio::thread_pool& crypto_;
    asio::steady_timer tickTimer_, secondTimer_;
    db::DbConfig dbCfg_;
    std::unique_ptr<db::Pool> pool_;
    int64_t photosTotal_ = 0, exhibitionsTotal_ = 0;
    json::object photoCounts_;
    std::map<std::string, std::deque<time::TimePoint>> uploadsByUser_;
    telemetry::HostMetrics* host_ = nullptr;
    std::mt19937_64 rng_;

    std::unordered_map<std::string, Handler> handlers_;
    std::unordered_map<uint64_t, SessionCtx> sessions_;
    std::unordered_map<int64_t, std::unique_ptr<Player>> players_;
    std::vector<std::unique_ptr<City>> cities_;
    std::unordered_map<std::string, City*> cityById_;
    std::vector<std::unique_ptr<Facility>> facilities_;
    std::unordered_map<std::string, Facility*> facilityById_;
    // cluster: cities hosted by other servers (static layout for mapStatus only; never used for gameplay)
    std::map<std::string, std::unique_ptr<City>> shadowCities_;
    std::vector<std::unique_ptr<Facility>> shadowFacilities_;
    std::unordered_map<std::string, EatingRoom*> roomById_;
    std::unordered_map<std::string, const ProductCfg*> productById_;
    std::unordered_map<std::string, int64_t> stockCache_;
    std::map<int64_t, Order> orders_;
    std::map<int64_t, std::unique_ptr<Party>> parties_;
    std::map<int64_t, Invite> invites_;
    std::map<int64_t, std::unique_ptr<Match>> matches_;
    std::unordered_map<std::string, LiveConv> liveConvs_;                       // base id -> live stream
    std::map<std::pair<int64_t, std::string>, Player::ChatAck> dmReceiptsOut_; // (recipient, convId) -> sender's state
    time::TimePoint lastChatPurge_;
    uint64_t chatStored_ = 0, chatDuplicates_ = 0, chatHistoryReqs_ = 0, chatSyncReqs_ = 0, typingFwd_ = 0, typingDropped_ = 0,
             receiptsOut_ = 0, chatPurged_ = 0;
    uint32_t nextPlayerId_ = 1;
    int64_t nextPartyId_ = 1, nextInviteId_ = 1, nextMatchId_ = 1;
    uint64_t tickNo_ = 0;
    bool maintenance_ = false;
    bool shuttingDown_ = false;
    std::string status_ = "online";
    time::TimePoint startTime_;

    // cluster
    std::shared_ptr<cluster::Redis> redis_, redisSub_;
    std::map<std::string, RemoteServer> servers_;               // registry snapshot (other servers + self)
    std::unordered_map<std::string, int64_t> usedNonces_;       // join ticket nonce -> expiry (ms)
    std::unordered_map<int64_t, std::vector<std::function<void()>>> waitingRelease_;
    time::TimePoint lastHeartbeat_, lastRegistry_, lastPresenceRefresh_;
    bool registryOk_ = false;
    uint64_t joinsOk_ = 0, joinsRejected_ = 0, transfersOut_ = 0, remoteKicks_ = 0, clusterMsgsIn_ = 0, clusterMsgsOut_ = 0;

    // rate limiting / security
    std::map<std::string, std::deque<time::TimePoint>> loginByIp_, registerByIp_;
    std::map<std::string, std::pair<int, time::TimePoint>> failedLogins_; // username -> (count, lockedUntil)

    // metrics (logic thread)
    std::atomic<int64_t> logicQueue_{0};
    std::atomic<uint64_t> logicBusyNs_{0};
    uint64_t lastBusyNs_ = 0;
    double logicUtil_ = 0;
    double tickMsAvg_ = 0, tickMsMax_ = 0, tickMsMaxWindow_ = 0;
    uint64_t ticksInWindow_ = 0;
    double actualTickHz_ = 0;
    time::TimePoint tickWindowStart_;
    uint64_t errorsTotal_ = 0, messagesIn_ = 0, messagesOut_ = 0;
    uint64_t reconnectAttempts_ = 0, reconnectSucceeded_ = 0, reconnectRestored_ = 0, failedRecoveries_ = 0;
    double reconnectDurationSumMs_ = 0;
    uint64_t reconnectDurationCount_ = 0;
    RateTracker connectRate_, disconnectRate_, errorRate_, msgInRate_, msgOutRate_, bytesInRate_, bytesOutRate_;
    double dbLatencyMs_ = 0;
    bool dbOk_ = true;
    std::atomic<bool> dbPingInFlight_{false};
    time::TimePoint lastDbOk_;
};

template <class F> inline void GameServer::post(F&& f) {
    logicQueue_++;
    asio::post(logic_, [this, f = std::forward<F>(f)]() mutable {
        logicQueue_--;
        auto t0 = time::now();
        try {
            f();
        } catch (const std::exception& e) {
            ++errorsTotal_;
            log::error("logic handler exception: {}", e.what());
        }
        logicBusyNs_ += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(time::now() - t0).count());
    });
}

} // namespace vc::game
