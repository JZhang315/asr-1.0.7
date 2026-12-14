#include "net/IoLoop.h"
#include "core/Logger.h"
#include "core/Stats.h"

#include <chrono>

namespace arena::net {

IoLoop::IoLoop(int index, TlsContext* tls)
    : index_(index), tls_(tls), nextConnId_(((uint64_t)(index + 1) << 40) | 1) {}

IoLoop::~IoLoop() {
    stop();
    join();
}

void IoLoop::start() {
    if (running_.exchange(true)) return;
    thread_ = std::thread([this] { run(); });
}

void IoLoop::stop() {
    if (!running_.exchange(false)) return;
    wakeup_.notify();
}

void IoLoop::join() {
    if (thread_.joinable()) thread_.join();
}

void IoLoop::post(Task t) {
    bool wake = false;
    {
        std::lock_guard<std::mutex> lk(postMu_);
        posted_.push_back(std::move(t));
        if (!wakePending_) {
            wakePending_ = true;
            wake = true;
        }
    }
    if (wake) wakeup_.notify();
}

void IoLoop::adopt(socket_t fd, bool tls, std::shared_ptr<ConnectionHandler> handler, const Connection::Limits& limits) {
    post([this, fd, tls, handler, limits] {
        SSL* ssl = nullptr;
        if (tls) {
            ssl = tls_ ? tls_->newServerSession(fd) : nullptr;
            if (!ssl) {
                LOG_ERROR() << "io-" << index_ << ": cannot create TLS session, dropping connection";
                platform::closeSocket(fd);
                return;
            }
        }
        uint64_t id = nextConnId_.fetch_add(1);
        auto c = std::make_shared<Connection>(*this, fd, ssl, handler, id, limits);
        conns_[c.get()] = c;
        connCount_.store(conns_.size());
        Stats::instance().connectionsCurrent.fetch_add(1);
        LOG_DEBUG() << "io-" << index_ << ": conn " << id << " from " << c->peer() << (tls ? " (tls)" : "");
        c->start();
    });
}

void IoLoop::closeAll(const std::string& reason) {
    post([this, reason] {
        std::vector<std::shared_ptr<Connection>> all;
        all.reserve(conns_.size());
        for (auto& kv : conns_) all.push_back(kv.second);
        for (auto& c : all) c->doClose(reason);
    });
}

void IoLoop::onConnectionClosed(Connection* c) {
    auto it = conns_.find(c);
    if (it == conns_.end()) return;
    graveyard_.push_back(std::move(it->second));
    conns_.erase(it);
    connCount_.store(conns_.size());
    Stats::instance().connectionsCurrent.fetch_sub(1);
}

void IoLoop::runPosted() {
    std::vector<Task> local;
    {
        std::lock_guard<std::mutex> lk(postMu_);
        local.swap(posted_);
        wakePending_ = false;
    }
    for (auto& t : local) {
        try {
            t();
        } catch (const std::exception& e) {
            LOG_ERROR() << "io-" << index_ << ": exception in posted task: " << e.what();
        } catch (...) {
            LOG_ERROR() << "io-" << index_ << ": non-standard exception in posted task";
        }
    }
}

void IoLoop::sweepTimeouts(int64_t now) {
    std::vector<std::shared_ptr<Connection>> all;
    all.reserve(conns_.size());
    for (auto& kv : conns_) all.push_back(kv.second);
    for (auto& c : all) c->checkTimeouts(now);
}

void IoLoop::run() {
    threadId_ = std::this_thread::get_id();
    std::string tn = "io-" + std::to_string(index_);
    platform::setThreadName(tn.c_str());
    if (!wakeup_.valid() || !poller_.add(wakeup_.fd(), PollIn, nullptr)) {
        LOG_ERROR() << tn << ": cannot set up wakeup fd; loop will poll with timeouts only";
    }
    LOG_INFO() << tn << " started";

    std::vector<PollEvent> evs;
    lastSweepMs_ = platform::monotonicMs();
    while (running_.load()) {
        int n = poller_.wait(evs, 512, 500);
        if (n < 0) {
            LOG_ERROR() << tn << ": poll failed: " << platform::errorString(platform::lastError());
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        for (auto& e : evs) {
            if (e.ud == nullptr) {
                wakeup_.drain();
                continue;
            }
            Connection* c = static_cast<Connection*>(e.ud);
            if (conns_.find(c) == conns_.end()) continue;   // closed earlier in this batch
            c->handleEvents(e.events);
        }
        runPosted();
        int64_t now = platform::monotonicMs();
        if (now - lastSweepMs_ >= 1000) {
            lastSweepMs_ = now;
            sweepTimeouts(now);
        }
        graveyard_.clear();
    }

    // Shutdown: close everything still open, run final tasks, release memory.
    {
        std::vector<std::shared_ptr<Connection>> all;
        for (auto& kv : conns_) all.push_back(kv.second);
        for (auto& c : all) c->doClose("server shutdown");
    }
    runPosted();
    graveyard_.clear();
    conns_.clear();
    connCount_.store(0);
    LOG_INFO() << tn << " stopped";
}

} // namespace arena::net
