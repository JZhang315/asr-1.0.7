// Session.h - one client as seen by the game layers, independent of where its
// socket lives:
//   GameSession   the socket is on this process (role all/lobby with direct clients)
//   RemoteSession the socket is on a gateway node; frames travel over the mesh
// Transport methods are safe from any thread. Binding state is written on the
// lobby strand and read on I/O threads under mu_.
#pragma once

#include "core/Stats.h"
#include "proto/Messages.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace arena {

namespace game { class Room; }

class Session : public std::enable_shared_from_this<Session> {
public:
    virtual ~Session() = default;

    // ---- transport (any thread)
    virtual bool send(std::vector<uint8_t> frame) = 0;
    template <typename M>
    bool sendMsg(const M& m) {
        Stats::instance().messagesOut.fetch_add(1);
        return send(proto::pack(m));
    }
    // Sends Kick, then closes after the buffer is flushed.
    virtual void kick(proto::KickReason reason, const std::string& message);
    virtual void close(const std::string& reason) = 0;
    virtual bool isClosed() const = 0;
    // Unique within the owner node.
    virtual uint64_t connectionId() const = 0;
    virtual std::string peer() const = 0;
    virtual uint16_t rttMs() const = 0;
    // Node id that holds the TCP connection; empty for this process.
    virtual const std::string& ownerNode() const = 0;

    // ---- binding (lobby strand writes, I/O threads read)
    void bind(uint64_t accountId, const std::string& name);
    void unbind();
    uint64_t accountId() const { return accountId_.load(); }
    std::string name() const;

    // Local room for direct input routing (role all / local battles).
    void setRoom(std::shared_ptr<game::Room> room);
    std::shared_ptr<game::Room> room() const;
    // Remote room: inputs are forwarded to this battle node over the mesh.
    void setRemoteRoute(const std::string& battleNode, uint32_t roomId);
    std::pair<std::string, uint32_t> remoteRoute() const;

protected:
    mutable std::mutex mu_;
    std::atomic<uint64_t> accountId_{0};
    std::string name_;
    std::weak_ptr<game::Room> room_;
    std::string routeNode_;
    uint32_t routeRoom_ = 0;
};

} // namespace arena
