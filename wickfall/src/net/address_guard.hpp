#pragma once
#include <boost/asio.hpp>
#include <map>
#include <memory>
#include <string>

#include "net/usage.hpp"
#include "net/util.hpp"

namespace wf {

// Limits how many connections one address may have that have not said yet who they are. Those
// who have do not count: on mobile networks, hundreds of players can share one address.
// Without this, a single machine could take up every place there is. Network thread only.
class AddressGuard {
 public:
  using Pass = std::shared_ptr<void>;  // give it back once they are known, or gone

  explicit AddressGuard(std::size_t most) : most_(most) {}

  // Null if there are too many already.
  Pass admit(const boost::asio::ip::tcp::socket& socket) {
    boost::system::error_code ec;
    const auto peer = socket.remote_endpoint(ec);
    if (ec) return nullptr;  // gone again
    return admit(peer.address());
  }
  Pass admit(const boost::asio::ip::address& address) {
    const std::string who = groupOf(address);
    Entry& entry = (*entries_)[who];
    if (entry.count >= most_) {
      netTotals().dropped.fetch_add(1, std::memory_order_relaxed);
      if (!entry.told) logLine("too many connections from " + who + " that do not say who they are", Level::Warning);
      entry.told = true;
      return nullptr;
    }
    ++entry.count;
    return Pass(entries_.get(), [entries = entries_, who](void*) {
      const auto it = entries->find(who);
      if (--it->second.count == 0) entries->erase(it);
    });
  }

  // One home or phone has a whole block of IPv6 addresses to choose from.
  static std::string groupOf(const boost::asio::ip::address& address) {
    if (!address.is_v6()) return address.to_string();
    const auto v6 = address.to_v6();
    if (v6.is_v4_mapped()) return boost::asio::ip::make_address_v4(boost::asio::ip::v4_mapped, v6).to_string();
    auto bytes = v6.to_bytes();
    std::fill(bytes.begin() + 8, bytes.end(), static_cast<unsigned char>(0));
    return boost::asio::ip::make_address_v6(bytes).to_string() + "/64";
  }

 private:
  struct Entry {
    std::size_t count = 0;
    bool told = false;  // in the log, once until they are all gone
  };
  std::size_t most_;
  std::shared_ptr<std::map<std::string, Entry>> entries_ = std::make_shared<std::map<std::string, Entry>>();
};

}  // namespace wf
