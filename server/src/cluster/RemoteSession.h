// RemoteSession.h - Session whose socket lives on another node (a gateway, or
// the lobby's direct client as seen from a battle node). send() wraps the
// client frame in a mesh ClientFrame addressed to the owner node.
#pragma once

#include "app/Session.h"
#include "mesh/MeshNode.h"

#include <atomic>
#include <string>

namespace arena::cluster {

class RemoteSession final : public Session {
public:
    RemoteSession(mesh::MeshNode& mesh, std::string ownerNode, uint64_t connId, std::string peer);

    bool send(std::vector<uint8_t> frame) override;
    void close(const std::string& reason) override;        // asks the owner to close the client
    bool isClosed() const override { return closed_.load(); }
    uint64_t connectionId() const override { return connId_; }
    std::string peer() const override { return peer_; }
    uint16_t rttMs() const override { return rtt_.load(); }
    const std::string& ownerNode() const override { return owner_; }

    void markClosed() { closed_.store(true); }
    void setRtt(uint16_t ms) { rtt_.store(ms); }

private:
    mesh::MeshNode& mesh_;
    std::string owner_;
    uint64_t connId_;
    std::string peer_;
    std::atomic<bool> closed_{false};
    std::atomic<uint16_t> rtt_{0};
};

// (ownerNode, connId) identifies a client connection cluster-wide.
struct SessionKey {
    std::string owner;
    uint64_t connId = 0;
    bool operator==(const SessionKey& o) const { return connId == o.connId && owner == o.owner; }
};
struct SessionKeyHash {
    size_t operator()(const SessionKey& k) const { return std::hash<std::string>()(k.owner) ^ (std::hash<uint64_t>()(k.connId) * 0x9E3779B97F4A7C15ull); }
};

} // namespace arena::cluster
