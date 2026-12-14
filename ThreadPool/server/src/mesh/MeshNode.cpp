#include "mesh/MeshNode.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"

#include <chrono>
#include <sstream>

namespace arena::mesh {

// ====================================================================== MeshLink

MeshLink::MeshLink(MeshNode& node, bool outbound, std::string dialAddr)
    : node_(node), outbound_(outbound), dialAddr_(std::move(dialAddr)) {}

std::string MeshLink::peerAddr() const { return peerAddr_; }

void MeshLink::onConnected(net::Connection& c) {
    conn_ = c.shared_from_this();
    connId_ = c.id();
    peerAddr_ = c.peer();
    if (outbound_) {
        HelloMsg h;
        h.nodeId = node_.selfId();
        h.role = node_.selfRole();
        h.advertiseAddr = node_.advertiseAddr();
        c.send(meshPack(MeshType::Hello, h));
    }
}

void MeshLink::onData(net::Connection& c, std::vector<uint8_t>& in) {
    std::string err;
    bool ok = parser_.consume(in, [&](MeshType type, const uint8_t* body, size_t len) {
        if (closed_.load() || c.isClosed()) return;
        Stats::instance().meshFramesIn.fetch_add(1);
        handle(c, type, body, len);
    }, &err);
    if (!ok) c.abort("mesh protocol error: " + err);
}

void MeshLink::handle(net::Connection& c, MeshType type, const uint8_t* body, size_t len) {
    proto::ByteReader r(body, len);
    if (!ready_.load()) {
        if (!outbound_ && type == MeshType::Hello) {
            HelloMsg h;
            if (!decode(r, h) || h.nodeId.empty()) { c.abort("bad Hello"); return; }
            HelloAckMsg ack;
            ack.nodeId = node_.selfId();
            ack.role = node_.selfRole();
            if (h.version != kMeshVersion) {
                ack.ok = false;
                ack.message = "mesh version mismatch";
                c.send(meshPack(MeshType::HelloAck, ack));
                c.close("mesh version mismatch");
                return;
            }
            if (h.nodeId == node_.selfId()) {
                ack.ok = false;
                ack.message = "duplicate node id";
                c.send(meshPack(MeshType::HelloAck, ack));
                c.close("duplicate node id " + h.nodeId);
                return;
            }
            peerId_ = h.nodeId;
            peerRole_ = h.role;
            ready_.store(true);
            c.send(meshPack(MeshType::HelloAck, ack));
            node_.linkReady(shared_from_this(), h.nodeId, h.role, h.advertiseAddr.empty() ? peerAddr_ : h.advertiseAddr);
            return;
        }
        if (outbound_ && type == MeshType::HelloAck) {
            HelloAckMsg ack;
            if (!decode(r, ack)) { c.abort("bad HelloAck"); return; }
            if (!ack.ok) { c.close("mesh rejected: " + ack.message); return; }
            peerId_ = ack.nodeId;
            peerRole_ = ack.role;
            ready_.store(true);
            node_.linkReady(shared_from_this(), ack.nodeId, ack.role, dialAddr_);
            return;
        }
        c.abort("mesh message before handshake");
        return;
    }
    switch (type) {
        case MeshType::Ping: {
            PingMsg p;
            if (decode(r, p)) { PongMsg q; q.timeMs = p.timeMs; c.send(meshPack(MeshType::Pong, q)); }
            return;
        }
        case MeshType::Pong:
            return;
        default:
            node_.linkMessage(this, type, body, len);
            return;
    }
}

void MeshLink::onClosed(net::Connection& c, const std::string& reason) {
    (void)c;
    closed_.store(true);
    node_.linkClosed(this, reason);
}

bool MeshLink::send(std::vector<uint8_t> frame) {
    if (closed_.load()) return false;
    auto c = conn_.lock();
    if (!c) return false;
    Stats::instance().meshFramesOut.fetch_add(1);
    return c->send(std::move(frame));
}

void MeshLink::close(const std::string& reason) {
    auto c = conn_.lock();
    if (c) c->close(reason);
}

// ====================================================================== MeshNode

MeshNode::MeshNode(std::string selfId, NodeRole selfRole, std::string advertiseAddr, std::vector<net::IoLoop*> loops, Scheduler& sched)
    : selfId_(std::move(selfId)), selfRole_(selfRole), advertiseAddr_(std::move(advertiseAddr)), loops_(std::move(loops)), sched_(sched) {}

MeshNode::~MeshNode() { stop(); }

net::Connection::Limits MeshNode::linkLimits() {
    net::Connection::Limits l;
    l.maxInBuffer = 8 * 1024 * 1024;
    l.maxOutBuffer = 64 * 1024 * 1024;   // a battle node pushes snapshots for thousands of clients through one link
    l.idleTimeoutMs = 20000;             // both sides ping every 5 s
    l.handshakeTimeoutMs = 10000;
    l.closeFlushTimeoutMs = 2000;
    return l;
}

bool MeshNode::listen(net::Acceptor& acceptor, const std::string& bindAddr, uint16_t port, std::string* err) {
    net::ListenerConfig cfg;
    cfg.name = "mesh";
    cfg.bindAddress = bindAddr;
    cfg.port = port;
    cfg.tls = false;
    cfg.backlog = 64;
    cfg.limits = linkLimits();
    cfg.handlerFactory = [this] { return std::make_shared<MeshLink>(*this, false, ""); };
    return acceptor.addListener(cfg, err);
}

void MeshNode::dial(const std::string& addr) {
    std::lock_guard<std::mutex> lk(mu_);
    for (auto& d : dials_) if (d.addr == addr) return;
    DialTarget t;
    t.addr = addr;
    dials_.push_back(t);
}

void MeshNode::undial(const std::string& addr) {
    std::shared_ptr<MeshLink> toClose;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto it = dials_.begin(); it != dials_.end(); ++it) {
            if (it->addr != addr) continue;
            for (auto& kv : peers_) if (kv.second.link.get() == it->link) toClose = kv.second.link;
            dials_.erase(it);
            break;
        }
    }
    if (toClose) toClose->close("undial");
}

void MeshNode::start() {
    if (running_.exchange(true)) return;
    dialer_ = std::thread([this] { dialerLoop(); });
    pingTimer_ = sched_.scheduleRepeat(5000, [this] { pingAll(); });
    LOG_INFO() << "mesh node '" << selfId_ << "' (" << toString(selfRole_) << ") started, advertise=" << advertiseAddr_;
}

void MeshNode::stop() {
    if (!running_.exchange(false)) return;
    if (pingTimer_) { sched_.cancel(pingTimer_); pingTimer_ = 0; }
    if (dialer_.joinable()) dialer_.join();
    std::vector<std::shared_ptr<MeshLink>> links;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : peers_) links.push_back(kv.second.link);
    }
    for (auto& l : links) if (l) l->close("mesh stop");
}

void MeshNode::pingAll() {
    std::vector<std::shared_ptr<MeshLink>> links;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : peers_) links.push_back(kv.second.link);
    }
    PingMsg p;
    p.timeMs = (uint64_t)platform::monotonicMs();
    auto frame = meshPack(MeshType::Ping, p);
    for (auto& l : links) if (l) l->send(frame);
}

void MeshNode::dialerLoop() {
    platform::setThreadName("mesh-dial");
    while (running_.load()) {
        int64_t now = platform::monotonicMs();
        std::vector<std::string> due;
        {
            std::lock_guard<std::mutex> lk(mu_);
            for (auto& d : dials_) if (!d.connected && now >= d.nextAttemptMs) due.push_back(d.addr);
        }
        for (const auto& addr : due) {
            std::string host, err;
            uint16_t port = 0;
            socket_t fd = kInvalidSocket;
            if (platform::splitHostPort(addr, host, port, 0) && port) fd = platform::connectTcp(host, port, 3000, &err);
            else err = "bad address";
            std::lock_guard<std::mutex> lk(mu_);
            DialTarget* t = nullptr;
            for (auto& d : dials_) if (d.addr == addr) t = &d;
            if (!t) { if (fd != kInvalidSocket) platform::closeSocket(fd); continue; }
            now = platform::monotonicMs();
            if (fd == kInvalidSocket) {
                t->nextAttemptMs = now + 2000;
                if (now - t->lastLogMs > 30000) {
                    t->lastLogMs = now;
                    LOG_WARN() << "mesh: cannot reach " << addr << " (" << err << "), retrying";
                }
                continue;
            }
            platform::setNoDelay(fd, true);
            platform::setKeepAlive(fd, true);
            auto link = std::make_shared<MeshLink>(*this, true, addr);
            t->connected = true;
            t->link = link.get();
            t->nextAttemptMs = now + 2000;
            net::IoLoop* loop = loops_[nextLoop_++ % loops_.size()];
            loop->adopt(fd, false, link, linkLimits());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
}

void MeshNode::linkReady(const std::shared_ptr<MeshLink>& link, const std::string& nodeId, NodeRole role, const std::string& addr) {
    std::shared_ptr<MeshLink> stale;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = peers_.find(nodeId);
        if (it != peers_.end() && it->second.link && it->second.link.get() != link.get()) {
            stale = it->second.link;   // the peer restarted or dialed twice: newest link wins
        }
        Peer& p = peers_[nodeId];
        p.role = role;
        p.addr = addr;
        p.link = link;
        p.sinceMs = platform::monotonicMs();
        Stats::instance().meshPeers.store((int64_t)peers_.size());
    }
    if (stale) {
        LOG_INFO() << "mesh: replacing stale link to " << nodeId;
        stale->close("superseded by a newer link");
    }
    LOG_INFO() << "mesh: peer up " << nodeId << " (" << toString(role) << ") at " << addr
               << (link->outbound() ? " [outbound]" : " [inbound]");
    if (handler_ && !stale) handler_->onPeerUp(nodeId, role, addr);
}

void MeshNode::linkClosed(MeshLink* link, const std::string& reason) {
    std::string nodeId;
    NodeRole role = NodeRole::All;
    bool notify = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& d : dials_) {
            if (d.link == link) {
                d.connected = false;
                d.link = nullptr;
                d.nextAttemptMs = platform::monotonicMs() + 2000;
            }
        }
        for (auto it = peers_.begin(); it != peers_.end(); ++it) {
            if (it->second.link.get() == link) {
                nodeId = it->first;
                role = it->second.role;
                peers_.erase(it);
                notify = true;
                break;
            }
        }
        Stats::instance().meshPeers.store((int64_t)peers_.size());
    }
    if (notify) {
        Stats::instance().meshLinkDrops.fetch_add(1);
        LOG_WARN() << "mesh: peer down " << nodeId << " (" << reason << ")";
        if (handler_) handler_->onPeerDown(nodeId, role);
    } else if (link->ready()) {
        LOG_DEBUG() << "mesh: superseded link to " << link->peerId() << " closed (" << reason << ")";
    } else {
        LOG_DEBUG() << "mesh: link closed before handshake (" << reason << ")";
    }
}

void MeshNode::linkMessage(MeshLink* link, MeshType type, const uint8_t* body, size_t len) {
    if (handler_) handler_->onPeerMessage(link->peerId(), link->peerRole(), type, body, len);
}

bool MeshNode::send(const std::string& nodeId, std::vector<uint8_t> frame) {
    std::shared_ptr<MeshLink> link;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = peers_.find(nodeId);
        if (it == peers_.end()) return false;
        link = it->second.link;
    }
    return link && link->send(std::move(frame));
}

bool MeshNode::isUp(const std::string& nodeId) const {
    std::lock_guard<std::mutex> lk(mu_);
    return peers_.count(nodeId) != 0;
}

std::vector<PeerInfo> MeshNode::peers() const {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<PeerInfo> out;
    for (auto& kv : peers_) {
        PeerInfo p;
        p.nodeId = kv.first;
        p.role = kv.second.role;
        p.addr = kv.second.addr;
        p.sinceMs = kv.second.sinceMs;
        p.connId = kv.second.link ? kv.second.link->connId() : 0;
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<std::string> MeshNode::peersWithRole(NodeRole role) const {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::string> out;
    for (auto& kv : peers_) if (kv.second.role == role) out.push_back(kv.first);
    return out;
}

size_t MeshNode::peerCount() const {
    std::lock_guard<std::mutex> lk(mu_);
    return peers_.size();
}

std::string MeshNode::peersJson() const {
    auto ps = peers();
    std::ostringstream o;
    o << "[";
    for (size_t i = 0; i < ps.size(); ++i) {
        o << (i ? "," : "") << "{\"nodeId\":\"" << ps[i].nodeId << "\",\"role\":\"" << toString(ps[i].role)
          << "\",\"addr\":\"" << ps[i].addr << "\",\"upSec\":" << (platform::monotonicMs() - ps[i].sinceMs) / 1000 << "}";
    }
    o << "]";
    return o.str();
}

} // namespace arena::mesh
