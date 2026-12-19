#pragma once
// Join tickets (PROTOCOL.md §9.2): "vt1.<base64url(JSON)>.<hex HMAC-SHA256(key, "vt1."+base64url)>"
#include <cstdint>
#include <optional>
#include <string>

namespace vc::cluster {

struct Ticket {
    int64_t userId = 0;
    std::string serverId; // target game server
    std::string cityId;   // optional: enter this city after join
    int64_t expMs = 0;    // epoch ms
    std::string nonce;    // 16 hex chars, single use
    std::string reason = "login"; // login | transfer
};

std::string signTicket(const Ticket& t, const std::string& key);
// Returns the ticket or nullopt with `err` set (signature/format/expiry). Server id and replay are checked by the caller.
std::optional<Ticket> verifyTicket(const std::string& s, const std::string& key, int64_t nowMs, std::string& err);

} // namespace vc::cluster
