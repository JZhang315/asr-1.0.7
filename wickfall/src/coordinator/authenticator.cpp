#include "coordinator/authenticator.hpp"

#include <algorithm>
#include <stdexcept>

namespace wf {
namespace {

constexpr std::size_t kMaxTicketHex = 2 * 2560;  // the size of Steam's ticket buffer
constexpr int kMaxInFlight = 64;                 // so a flood of logins cannot become a flood at Steam
constexpr std::size_t kMaxName = 20;

bool nameChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ' ';
}

// Steam names can hold anything, so keep what we can display instead of refusing.
std::string cleanName(std::string_view raw) {
  std::string out;
  for (char c : raw)
    if (nameChar(c) && !(c == ' ' && out.empty()) && out.size() < kMaxName) out += c;
  while (out.ends_with(' ')) out.pop_back();
  return out.empty() ? "Warden" : out;
}

bool isHex(std::string_view s) {
  return !s.empty() && s.size() % 2 == 0 && std::all_of(s.begin(), s.end(), [](char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
  });
}

bool isPlain(std::string_view s) {  // needs no escaping in a URL
  return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return nameChar(c) && c != ' '; });
}

const json::object* member(const json::object& o, std::string_view key) {
  const json::value* v = o.if_contains(key);
  return v != nullptr ? v->if_object() : nullptr;
}

}  // namespace

bool validName(std::string_view name) {
  return !name.empty() && name.size() <= kMaxName && name.front() != ' ' && name.back() != ' ' &&
         std::all_of(name.begin(), name.end(), nameChar);
}

void DevAuthenticator::authenticate(const json::object& hello, Done done) {
  if (const auto token = getString(hello, "token", 128))
    return done({.identity = "token:" + sha256Hex(*token)});  // only the hash is ever stored
  const auto name = getString(hello, "name", kMaxName);
  if (!name || !validName(*name)) return done({.error = "bad_name"});
  const std::string token = randomToken(16);
  done({.identity = "token:" + sha256Hex(token), .name = *name, .mayCreate = true, .newToken = token});
}

SteamAuthenticator::SteamAuthenticator(boost::asio::io_context& io, Config config)
    : steam_(io, config.host, config.port) {
  if (!isPlain(config.key)) throw std::invalid_argument("set WICKFALL_STEAM_KEY to your Steam publisher Web API key");
  if (config.appId <= 0) throw std::invalid_argument("--steam-app-id is required with --auth steam");
  if (!isPlain(config.identity)) throw std::invalid_argument("--steam-identity may only use letters, digits, - and _");
  query_ = "/ISteamUserAuth/AuthenticateUserTicket/v1/?key=" + config.key + "&appid=" + std::to_string(config.appId) +
           "&identity=" + config.identity + "&ticket=";
}

void SteamAuthenticator::authenticate(const json::object& hello, Done done) {
  const auto ticket = getString(hello, "steam_ticket", kMaxTicketHex);
  if (!ticket || !isHex(*ticket)) return done({.error = "steam_ticket_required"});
  if (inFlight_ >= kMaxInFlight) return done({.error = "auth_busy"});
  ++inFlight_;
  steam_.get(query_ + *ticket, [this, done = std::move(done), name = getString(hello, "name", 256).value_or("")](
                                   HttpsClient::Response response) {
    --inFlight_;
    // A failed request says why; it never repeats the address, which holds our key.
    if (response.status == 0) logLine("cannot reach Steam: " + response.body);
    else if (response.status != 200) logLine("Steam answered with HTTP " + std::to_string(response.status));
    AuthResult result = interpret(response.status, response.body);
    result.name = cleanName(name);
    done(std::move(result));
  });
}

AuthResult SteamAuthenticator::interpret(int status, std::string_view body) {
  constexpr std::string_view kUnavailable = "auth_unavailable";  // our problem or Steam's: worth retrying
  constexpr std::string_view kRejected = "steam_ticket_rejected";
  if (status != 200) return {.error = kUnavailable};
  boost::system::error_code ec;
  const json::value parsed = json::parse(body, ec);
  const json::object* root = ec ? nullptr : parsed.if_object();
  const json::object* response = root != nullptr ? member(*root, "response") : nullptr;
  if (response == nullptr) return {.error = kUnavailable};
  const json::object* params = member(*response, "params");
  if (params == nullptr) return {.error = response->contains("error") ? kRejected : kUnavailable};

  // Let someone in only on a clear yes.
  const auto id = getString(*params, "steamid", 20);
  const bool isId = id && !id->empty() && *id != "0" &&
                    std::all_of(id->begin(), id->end(), [](char c) { return c >= '0' && c <= '9'; });
  if (!isId || getString(*params, "result", 32) != "OK") return {.error = kRejected};
  if (getBool(*params, "publisherbanned", false)) return {.error = "banned"};
  return {.identity = "steam:" + *id, .mayCreate = true};
}

}  // namespace wf
