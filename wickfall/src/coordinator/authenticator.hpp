#pragma once
#include <functional>
#include <string>
#include <string_view>

#include "coordinator/profile_store.hpp"
#include "net/https_client.hpp"
#include "net/util.hpp"

namespace wf {

bool validName(std::string_view name);  // up to 20 plain letters, digits, spaces, - and _

struct AuthResult {
  std::string_view error{};  // set if the login is refused; nothing else is then valid
  std::string identity{};    // permanent key of the account, e.g. "steam:7656..."
  std::string name{};        // for a new account
  bool mayCreate = false;    // whether an unknown identity gets a new account
  std::string newToken{};    // to hand to the client, if one was made
};

// Proves who a connecting player is, from their `hello` message.
class Authenticator {
 public:
  using Done = std::function<void(AuthResult)>;
  virtual ~Authenticator() = default;
  virtual void authenticate(const json::object& hello, Done done) = 0;  // may answer later
};

// For development: anyone can make an account, and a random token leads back to it.
class DevAuthenticator : public Authenticator {
 public:
  void authenticate(const json::object& hello, Done done) override;
};

// For release: the game client gets a ticket from Steam, and Steam tells us whose
// it is. Players cannot reach accounts other than their own.
class SteamAuthenticator : public Authenticator {
 public:
  struct Config {
    std::string host = "partner.steam-api.com";
    std::string port = "443";
    std::string key;                    // publisher Web API key; never logged
    long appId = 0;
    std::string identity = "wickfall";  // must match what the client requests its ticket for
  };
  SteamAuthenticator(boost::asio::io_context& io, Config config);  // throws on bad configuration
  void authenticate(const json::object& hello, Done done) override;

  // What Steam's answer means. Separate from the network so it can be tested.
  static AuthResult interpret(int status, std::string_view body);

 private:
  HttpsClient steam_;
  std::string query_;  // everything but the ticket
  int inFlight_ = 0;
};

}  // namespace wf
