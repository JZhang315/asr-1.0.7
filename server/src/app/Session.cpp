#include "app/Session.h"
#include "game/Room.h"

namespace arena {

void Session::kick(proto::KickReason reason, const std::string& message) {
    proto::KickMsg k;
    k.reason = reason;
    k.message = message;
    sendMsg(k);
    close("kicked: " + message);
}

void Session::bind(uint64_t accountId, const std::string& name) {
    std::lock_guard<std::mutex> lk(mu_);
    accountId_.store(accountId);
    name_ = name;
}

void Session::unbind() {
    std::lock_guard<std::mutex> lk(mu_);
    accountId_.store(0);
    name_.clear();
    room_.reset();
    routeNode_.clear();
    routeRoom_ = 0;
}

std::string Session::name() const {
    std::lock_guard<std::mutex> lk(mu_);
    return name_;
}

void Session::setRoom(std::shared_ptr<game::Room> room) {
    std::lock_guard<std::mutex> lk(mu_);
    room_ = room;
}

std::shared_ptr<game::Room> Session::room() const {
    std::lock_guard<std::mutex> lk(mu_);
    return room_.lock();
}

void Session::setRemoteRoute(const std::string& battleNode, uint32_t roomId) {
    std::lock_guard<std::mutex> lk(mu_);
    routeNode_ = battleNode;
    routeRoom_ = roomId;
}

std::pair<std::string, uint32_t> Session::remoteRoute() const {
    std::lock_guard<std::mutex> lk(mu_);
    return {routeNode_, routeRoom_};
}

} // namespace arena
