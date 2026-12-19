#include "cluster/Ticket.h"

#include "common/Crypto.h"
#include "common/Json.h"

namespace vc::cluster {
namespace {
std::string b64url(std::string_view raw) {
    std::string s = crypto::base64Encode(raw);
    for (auto& c : s) c = c == '+' ? '-' : c == '/' ? '_' : c;
    while (!s.empty() && s.back() == '=') s.pop_back();
    return s;
}
std::optional<std::string> unb64url(std::string s) {
    for (auto& c : s) {
        if (c == '-') c = '+';
        else if (c == '_') c = '/';
        else if (c == '+' || c == '/' || c == '=') return std::nullopt; // only the url alphabet is accepted
    }
    while (s.size() % 4) s.push_back('=');
    return crypto::base64Decode(s, 2048);
}
} // namespace

std::string signTicket(const Ticket& t, const std::string& key) {
    json::object o{{"uid", t.userId}, {"sid", t.serverId}, {"city", t.cityId}, {"exp", t.expMs}, {"n", t.nonce}, {"r", t.reason}};
    std::string head = "vt1." + b64url(json::serialize(o));
    return head + "." + crypto::hmacSha256Hex(key, head);
}

std::optional<Ticket> verifyTicket(const std::string& s, const std::string& key, int64_t nowMs, std::string& err) {
    if (s.size() > 2048 || s.rfind("vt1.", 0) != 0) { err = "malformed ticket"; return std::nullopt; }
    auto dot = s.rfind('.');
    if (dot <= 4) { err = "malformed ticket"; return std::nullopt; }
    std::string head = s.substr(0, dot), mac = s.substr(dot + 1);
    if (mac.size() != 64 || !crypto::constantTimeEquals(mac, crypto::hmacSha256Hex(key, head))) { err = "bad ticket signature"; return std::nullopt; }
    auto raw = unb64url(head.substr(4));
    if (!raw) { err = "malformed ticket"; return std::nullopt; }
    boost::system::error_code ec;
    auto v = json::parse(*raw, ec);
    if (ec || !v.is_object()) { err = "malformed ticket"; return std::nullopt; }
    auto& o = v.as_object();
    Ticket t;
    try {
        t.userId = o.at("uid").as_int64();
        t.serverId = std::string(o.at("sid").as_string());
        t.cityId = std::string(o.at("city").as_string());
        t.expMs = o.at("exp").as_int64();
        t.nonce = std::string(o.at("n").as_string());
        t.reason = std::string(o.at("r").as_string());
    } catch (const std::exception&) {
        err = "malformed ticket";
        return std::nullopt;
    }
    if (t.userId <= 0 || t.nonce.size() < 16) { err = "malformed ticket"; return std::nullopt; }
    if (t.expMs < nowMs) { err = "ticket expired"; return std::nullopt; }
    return t;
}

} // namespace vc::cluster
