// MeshNode.h - node-to-node transport. One MeshNode per process: it accepts
// links from other nodes (listen) and/or keeps persistent outbound links
// (dial, with automatic reconnect). After the Hello handshake a link is
// addressed by the remote node id; services send frames with send(nodeId).
// Link I/O runs on the shared IoLoops; MeshHandler callbacks run on I/O
// threads and must post to their own strands.
#pragma once

#include "core/Scheduler.h"
#include "mesh/MeshProto.h"
#include "net/Acceptor.h"
#include "net/Connection.h"
#include "net/IoLoop.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace arena::mesh {

class MeshNode;

struct PeerInfo {
    std::string nodeId;
    NodeRole role = NodeRole::All;
    std::string addr;
    int64_t sinceMs = 0;
    uint64_t connId = 0;
};

class MeshHandler {
public:
    virtual ~MeshHandler() = default;
    virtual void onPeerUp(const std::string& nodeId, NodeRole role, const std::string& addr) = 0;
    virtual void onPeerDown(const std::string& nodeId, NodeRole role) = 0;
    virtual void onPeerMessage(const std::string& nodeId, NodeRole role, MeshType type, const uint8_t* body, size_t len) = 0;
};

// Protocol handler for one internal TCP link.
class MeshLink final : public net::ConnectionHandler, public std::enable_shared_from_this<MeshLink> {
public:
    MeshLink(MeshNode& node, bool outbound, std::string dialAddr);

    void onConnected(net::Connection& c) override;
    void onData(net::Connection& c, std::vector<uint8_t>& in) override;
    void onClosed(net::Connection& c, const std::string& reason) override;

    bool send(std::vector<uint8_t> frame);
    void close(const std::string& reason);

    bool ready() const { return ready_.load(); }
    bool outbound() const { return outbound_; }
    const std::string& dialAddr() const { return dialAddr_; }
    const std::string& peerId() const { return peerId_; }
    NodeRole peerRole() const { return peerRole_; }
    uint64_t connId() const { return connId_; }
    std::string peerAddr() const;

private:
    void handle(net::Connection& c, MeshType type, const uint8_t* body, size_t len);

    MeshNode& node_;
    bool outbound_;
    std::string dialAddr_;
    std::weak_ptr<net::Connection> conn_;
    uint64_t connId_ = 0;
    std::string peerAddr_;
    MeshParser parser_;
    std::string peerId_;
    NodeRole peerRole_ = NodeRole::All;
    std::atomic<bool> ready_{false};
    std::atomic<bool> closed_{false};
};

class MeshNode {
public:
    MeshNode(std::string selfId, NodeRole selfRole, std::string advertiseAddr, std::vector<net::IoLoop*> loops, Scheduler& sched);
    ~MeshNode();

    void setHandler(MeshHandler* h) { handler_ = h; }

    // Accept links from other nodes on bind:port (plain TCP, internal network).
    bool listen(net::Acceptor& acceptor, const std::string& bindAddr, uint16_t port, std::string* err);
    // Keep a persistent link to addr ("host:port"); reconnects forever. Idempotent.
    void dial(const std::string& addr);
    void undial(const std::string& addr);

    void start();
    void stop();

    // Thread-safe. False if the node is not connected (frame dropped).
    bool send(const std::string& nodeId, std::vector<uint8_t> frame);
    bool isUp(const std::string& nodeId) const;
    std::vector<PeerInfo> peers() const;
    std::vector<std::string> peersWithRole(NodeRole role) const;
    size_t peerCount() const;
    std::string peersJson() const;

    const std::string& selfId() const { return selfId_; }
    NodeRole selfRole() const { return selfRole_; }
    const std::string& advertiseAddr() const { return advertiseAddr_; }

    // ---- MeshLink callbacks (I/O threads)
    void linkReady(const std::shared_ptr<MeshLink>& link, const std::string& nodeId, NodeRole role, const std::string& addr);
    void linkClosed(MeshLink* link, const std::string& reason);
    void linkMessage(MeshLink* link, MeshType type, const uint8_t* body, size_t len);

    static net::Connection::Limits linkLimits();

private:
    struct Peer {
        NodeRole role = NodeRole::All;
        std::string addr;
        std::shared_ptr<MeshLink> link;
        int64_t sinceMs = 0;
    };
    struct DialTarget {
        std::string addr;
        int64_t nextAttemptMs = 0;
        int64_t lastLogMs = 0;
        bool connected = false;
        MeshLink* link = nullptr;
    };
    void dialerLoop();
    void pingAll();

    std::string selfId_;
    NodeRole selfRole_;
    std::string advertiseAddr_;
    std::vector<net::IoLoop*> loops_;
    Scheduler& sched_;
    MeshHandler* handler_ = nullptr;

    mutable std::mutex mu_;
    std::unordered_map<std::string, Peer> peers_;
    std::vector<DialTarget> dials_;
    std::atomic<bool> running_{false};
    std::thread dialer_;
    size_t nextLoop_ = 0;
    TimerId pingTimer_ = 0;
};

} // namespace arena::mesh
