// Connection factory + schema migration for both dialects.
#include <string>
#include <vector>

#include "db/Db.h"

namespace vc::db {

std::unique_ptr<Connection> connectSqlite(const DbConfig& cfg);
std::unique_ptr<Connection> connectMysql(const DbConfig& cfg);

std::unique_ptr<Connection> connect(const DbConfig& cfg) {
    if (cfg.type == "mysql") return connectMysql(cfg);
    if (cfg.type == "sqlite") return connectSqlite(cfg);
    throw DbError("unknown database type '" + cfg.type + "' (sqlite|mysql)");
}

namespace {
// Schema written once with placeholders, expanded per dialect:
//   {PK}   auto-increment primary key      {ID} 64-bit integer      {K} short key string (indexed)
//   {T}    free text                       {BLOB} binary            {ENGINE} table options
const std::vector<std::string> kSchema = {
    "CREATE TABLE IF NOT EXISTS users (id {PK}, username {K} NOT NULL, nickname {K} NOT NULL,"
    " pass_hash {K} NOT NULL, salt {K} NOT NULL, iterations INT NOT NULL, level INT NOT NULL DEFAULT 0,"
    " exp {ID} NOT NULL DEFAULT 0, currency {ID} NOT NULL DEFAULT 0, model_id {K}, appearance {T},"
    " banned_until {ID} NOT NULL DEFAULT 0, ban_reason {T}, created_at {ID} NOT NULL, last_login {ID},"
    " UNIQUE (username)){ENGINE}",
    "CREATE INDEX idx_users_nick ON users(nickname)",
    "CREATE TABLE IF NOT EXISTS resume_tokens (token_hash {K} NOT NULL PRIMARY KEY, user_id {ID} NOT NULL, expires_at {ID} NOT NULL){ENGINE}",
    "CREATE INDEX idx_resume_user ON resume_tokens(user_id)",
    "CREATE TABLE IF NOT EXISTS inventory (user_id {ID} NOT NULL, product_id {K} NOT NULL, qty {ID} NOT NULL,"
    " acquired_at {ID} NOT NULL, PRIMARY KEY(user_id, product_id)){ENGINE}",
    "CREATE TABLE IF NOT EXISTS purchase_counts (user_id {ID} NOT NULL, product_id {K} NOT NULL, qty {ID} NOT NULL,"
    " PRIMARY KEY(user_id, product_id)){ENGINE}",
    "CREATE TABLE IF NOT EXISTS product_stock (product_id {K} NOT NULL PRIMARY KEY, remaining {ID} NOT NULL){ENGINE}",
    "CREATE TABLE IF NOT EXISTS transactions (id {PK}, user_id {ID} NOT NULL, kind {K} NOT NULL, amount {ID} NOT NULL,"
    " balance_after {ID} NOT NULL, ref {T}, created_at {ID} NOT NULL){ENGINE}",
    "CREATE INDEX idx_tx_user ON transactions(user_id)",
    "CREATE TABLE IF NOT EXISTS idempotency (user_id {ID} NOT NULL, idem_key {K} NOT NULL, op {K} NOT NULL,"
    " response {T} NOT NULL, created_at {ID} NOT NULL, PRIMARY KEY(user_id, idem_key)){ENGINE}",
    "CREATE TABLE IF NOT EXISTS skills (user_id {ID} NOT NULL, sport {K} NOT NULL, skill {K} NOT NULL, value DOUBLE NOT NULL,"
    " PRIMARY KEY(user_id, sport, skill)){ENGINE}",
    "CREATE TABLE IF NOT EXISTS ranks (user_id {ID} NOT NULL, sport {K} NOT NULL, rating DOUBLE NOT NULL,"
    " wins INT NOT NULL DEFAULT 0, losses INT NOT NULL DEFAULT 0, matches INT NOT NULL DEFAULT 0,"
    " PRIMARY KEY(user_id, sport)){ENGINE}",
    "CREATE INDEX idx_ranks_sport ON ranks(sport, rating)",
    "CREATE TABLE IF NOT EXISTS achievements (user_id {ID} NOT NULL, code {K} NOT NULL, earned_at {ID} NOT NULL,"
    " PRIMARY KEY(user_id, code)){ENGINE}",
    "CREATE TABLE IF NOT EXISTS friends (user_id {ID} NOT NULL, friend_id {ID} NOT NULL, status {K} NOT NULL,"
    " created_at {ID} NOT NULL, PRIMARY KEY(user_id, friend_id)){ENGINE}",
    "CREATE INDEX idx_friends_rev ON friends(friend_id, status)",
    "CREATE TABLE IF NOT EXISTS blocks (user_id {ID} NOT NULL, blocked_id {ID} NOT NULL, PRIMARY KEY(user_id, blocked_id)){ENGINE}",
    "CREATE TABLE IF NOT EXISTS reports (id {PK}, reporter_id {ID} NOT NULL, target_id {ID} NOT NULL, reason {T} NOT NULL,"
    " created_at {ID} NOT NULL){ENGINE}",
    "CREATE TABLE IF NOT EXISTS reservations (id {PK}, facility_id {K} NOT NULL, room_id {K} NOT NULL, owner_id {ID} NOT NULL,"
    " started_at {ID} NOT NULL, expires_at {ID} NOT NULL, status {K} NOT NULL){ENGINE}",
    "CREATE INDEX idx_res_status ON reservations(status)",
    "CREATE TABLE IF NOT EXISTS orders (id {PK}, user_id {ID} NOT NULL, facility_id {K} NOT NULL, item_id {K} NOT NULL,"
    " qty INT NOT NULL, room_id {K}, total {ID} NOT NULL, status {K} NOT NULL, created_at {ID} NOT NULL){ENGINE}",
    "CREATE INDEX idx_orders_status ON orders(status)",
    "CREATE TABLE IF NOT EXISTS photos (id {PK}, user_id {ID} NOT NULL, facility_id {K} NOT NULL, title {K} NOT NULL,"
    " category {K} NOT NULL, exhibited INT NOT NULL, image {BLOB}, created_at {ID} NOT NULL){ENGINE}",
    "CREATE INDEX idx_photos_fac ON photos(facility_id, exhibited)",
    "CREATE TABLE IF NOT EXISTS photo_ratings (photo_id {ID} NOT NULL, user_id {ID} NOT NULL, stars INT NOT NULL,"
    " PRIMARY KEY(photo_id, user_id)){ENGINE}",
    "CREATE TABLE IF NOT EXISTS photo_feedback (id {PK}, photo_id {ID} NOT NULL, user_id {ID} NOT NULL, text {T} NOT NULL,"
    " created_at {ID} NOT NULL){ENGINE}",
    "CREATE INDEX idx_pf_photo ON photo_feedback(photo_id)",
    "CREATE TABLE IF NOT EXISTS matches (id {ID} NOT NULL PRIMARY KEY, facility_id {K} NOT NULL, sport {K} NOT NULL, mode {K} NOT NULL,"
    " started_at {ID}, ended_at {ID} NOT NULL, result {T} NOT NULL){ENGINE}",
    "CREATE TABLE IF NOT EXISTS match_participants (match_id {ID} NOT NULL, user_id {ID} NOT NULL, team INT NOT NULL,"
    " score DOUBLE NOT NULL, rating_before DOUBLE NOT NULL, rating_after DOUBLE NOT NULL, exp_gained INT NOT NULL,"
    " PRIMARY KEY(match_id, user_id)){ENGINE}",
    "CREATE TABLE IF NOT EXISTS photo_reports (id {PK}, photo_id {ID} NOT NULL, reporter_id {ID} NOT NULL, reason {T} NOT NULL,"
    " created_at {ID} NOT NULL){ENGINE}",
    "CREATE INDEX idx_preports_photo ON photo_reports(photo_id)",
    // chat: private (1:1) conversations. seq is per conversation, assigned from chat_conversations.last_seq.
    "CREATE TABLE IF NOT EXISTS chat_conversations (conv_id {K} NOT NULL PRIMARY KEY, last_seq {ID} NOT NULL,"
    " last_ts {ID} NOT NULL){ENGINE}",
    "CREATE TABLE IF NOT EXISTS chat_messages (conv_id {K} NOT NULL, seq {ID} NOT NULL, from_id {ID} NOT NULL,"
    " from_nick {K} NOT NULL, text {T} NOT NULL, client_msg_id {K}, created_at {ID} NOT NULL, PRIMARY KEY(conv_id, seq)){ENGINE}",
    "CREATE INDEX idx_chat_created ON chat_messages(created_at)",
    "CREATE INDEX idx_chat_client ON chat_messages(conv_id, from_id, client_msg_id)",
    "CREATE TABLE IF NOT EXISTS chat_state (user_id {ID} NOT NULL, conv_id {K} NOT NULL, peer_id {ID} NOT NULL,"
    " delivered_seq {ID} NOT NULL DEFAULT 0, read_seq {ID} NOT NULL DEFAULT 0, PRIMARY KEY(user_id, conv_id)){ENGINE}",
    "CREATE INDEX idx_chat_state_conv ON chat_state(conv_id)",
    "CREATE TABLE IF NOT EXISTS admin_audit (id {PK}, ts {ID} NOT NULL, actor {K} NOT NULL, action {K} NOT NULL,"
    " params {T} NOT NULL, result {T} NOT NULL){ENGINE}",
};

std::string expand(std::string s, Dialect d) {
    auto rep = [&](const std::string& from, const std::string& to) {
        for (size_t p = 0; (p = s.find(from, p)) != std::string::npos; p += to.size()) s.replace(p, from.size(), to);
    };
    bool my = d == Dialect::Mysql;
    rep("{PK}", my ? "BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY" : "INTEGER PRIMARY KEY AUTOINCREMENT");
    rep("{ID}", my ? "BIGINT" : "INTEGER");
    rep("{K}", my ? "VARCHAR(128)" : "TEXT COLLATE NOCASE");
    rep("{T}", my ? "MEDIUMTEXT" : "TEXT");
    rep("{BLOB}", my ? "MEDIUMBLOB" : "BLOB");
    rep("{ENGINE}", my ? " ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci" : "");
    if (!my) rep("CREATE INDEX ", "CREATE INDEX IF NOT EXISTS ");
    return s;
}
// Columns added after the first release. Applied with ALTER TABLE; "duplicate column" errors are ignored.
const std::vector<std::string> kAddColumns = {
    "ALTER TABLE photos ADD COLUMN status {K} NOT NULL DEFAULT 'approved'",
    "ALTER TABLE photos ADD COLUMN width INT NOT NULL DEFAULT 0",
    "ALTER TABLE photos ADD COLUMN height INT NOT NULL DEFAULT 0",
    "ALTER TABLE photos ADD COLUMN bytes {ID} NOT NULL DEFAULT 0",
    "ALTER TABLE photos ADD COLUMN storage_key {K}",
    "ALTER TABLE photos ADD COLUMN updated_at {ID} NOT NULL DEFAULT 0",
    "ALTER TABLE photos ADD COLUMN reviewed INT NOT NULL DEFAULT 0",
    "ALTER TABLE photos ADD COLUMN report_count INT NOT NULL DEFAULT 0",
    "ALTER TABLE photos ADD COLUMN purged INT NOT NULL DEFAULT 0",
    "ALTER TABLE photos ADD COLUMN moderated_by {K}",
    "ALTER TABLE photos ADD COLUMN reject_reason {T}",
};
const std::vector<std::string> kLateIndexes = {
    "CREATE INDEX idx_photos_status ON photos(status, reviewed)",
    "CREATE INDEX idx_photos_user ON photos(user_id, status)",
};
} // namespace

void migrate(Connection& c) {
    for (auto& raw : kSchema) {
        auto sql = expand(raw, c.dialect());
        try {
            c.query(sql);
        } catch (const DbError& e) {
            // MySQL has no CREATE INDEX IF NOT EXISTS: ignore "duplicate key name" (1061)
            if (c.dialect() == Dialect::Mysql && std::string(e.what()).find("(1061)") != std::string::npos) continue;
            throw;
        }
    }
    for (auto& raw : kAddColumns) {
        try {
            c.query(expand(raw, c.dialect()));
        } catch (const DbError& e) {
            std::string m = e.what();
            if (m.find("duplicate column") != std::string::npos || m.find("(1060)") != std::string::npos) continue;
            throw;
        }
    }
    for (auto& raw : kLateIndexes) {
        try {
            c.query(expand(raw, c.dialect()));
        } catch (const DbError& e) {
            if (c.dialect() == Dialect::Mysql && std::string(e.what()).find("(1061)") != std::string::npos) continue;
            throw;
        }
    }
}

} // namespace vc::db
