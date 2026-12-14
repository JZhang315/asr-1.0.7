// Acceptor.h - owns the listening sockets; runs on its own thread and
// distributes accepted sockets round-robin over the IoLoops.
#pragma once

#include "net/Connection.h"
#include "net/IoLoop.h"
#include "net/Poller.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace arena::net {

struct ListenerConfig {
    std::string name;                 // for logs
    std::string bindAddress = "0.0.0.0";
    uint16_t port = 0;
    bool tls = false;
    int backlog = 1024;
    Connection::Limits limits;
    std::function<std::shared_ptr<ConnectionHandler>()> handlerFactory;
};

class Acceptor {
public:
    Acceptor(std::vector<IoLoop*> loops, int maxConnections);
    ~Acceptor();

    // Binds immediately. Returns false with `err` if the port is unavailable.
    bool addListener(const ListenerConfig& cfg, std::string* err);

    void start();
    void stop();

    size_t totalConnections() const;

private:
    struct Listener {
        ListenerConfig cfg;
        socket_t fd = kInvalidSocket;
    };
    void run();
    void acceptAll(Listener& l);

    std::vector<IoLoop*> loops_;
    int maxConnections_;
    std::vector<std::unique_ptr<Listener>> listeners_;
    Poller poller_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    size_t nextLoop_ = 0;
};

} // namespace arena::net
