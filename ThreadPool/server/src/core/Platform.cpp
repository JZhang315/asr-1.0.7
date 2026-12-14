#include "core/Platform.h"

#include <chrono>
#include <cstring>
#include <thread>
#include <mutex>
#include <sstream>

#ifdef _WIN32
  #ifdef _MSC_VER
    #pragma comment(lib, "ws2_32.lib")   // mingw links it through CMake instead
  #endif
#else
  #include <signal.h>
  #include <netdb.h>
  #include <poll.h>
  #include <pthread.h>
#endif

namespace arena::platform {

void init() {
    static std::once_flag once;
    std::call_once(once, [] {
#ifdef _WIN32
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
#else
        // A client that vanishes mid-write must not kill the whole server.
        signal(SIGPIPE, SIG_IGN);
#endif
    });
}

void shutdown() {
#ifdef _WIN32
    WSACleanup();
#endif
}

int lastError() {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

std::string errorString(int err) {
#ifdef _WIN32
    char* buf = nullptr;
    DWORD n = FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, (DWORD)err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPSTR)&buf, 0, nullptr);
    std::string s = (n && buf) ? std::string(buf, n) : ("error " + std::to_string(err));
    if (buf) LocalFree(buf);
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
#else
    return std::strerror(err);
#endif
}

bool wouldBlock(int err) {
#ifdef _WIN32
    return err == WSAEWOULDBLOCK;
#else
    return err == EAGAIN || err == EWOULDBLOCK;
#endif
}

bool isInterrupted(int err) {
#ifdef _WIN32
    return err == WSAEINTR;
#else
    return err == EINTR;
#endif
}

void closeSocket(socket_t s) {
    if (s == kInvalidSocket) return;
#ifdef _WIN32
    closesocket(s);
#else
    ::close(s);
#endif
}

bool setNonBlocking(socket_t s, bool on) {
#ifdef _WIN32
    u_long mode = on ? 1 : 0;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) return false;
    flags = on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return fcntl(s, F_SETFL, flags) == 0;
#endif
}

bool setNoDelay(socket_t s, bool on) {
    int v = on ? 1 : 0;
    return setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&v, sizeof(v)) == 0;
}

bool setKeepAlive(socket_t s, bool on) {
    int v = on ? 1 : 0;
    return setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, (const char*)&v, sizeof(v)) == 0;
}

bool setReuseAddr(socket_t s, bool on) {
    int v = on ? 1 : 0;
#ifdef _WIN32
    // On Windows SO_REUSEADDR allows another process to steal the port, which
    // is not what a server wants. SO_EXCLUSIVEADDRUSE is the safe equivalent.
    return setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&v, sizeof(v)) == 0;
#else
    return setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&v, sizeof(v)) == 0;
#endif
}

bool setRecvBuffer(socket_t s, int bytes) {
    return setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char*)&bytes, sizeof(bytes)) == 0;
}

bool setSendBuffer(socket_t s, int bytes) {
    return setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char*)&bytes, sizeof(bytes)) == 0;
}

int recvBytes(socket_t s, void* buf, int len) {
#ifdef _WIN32
    return ::recv(s, (char*)buf, len, 0);
#else
    return (int)::recv(s, buf, (size_t)len, 0);
#endif
}

int sendBytes(socket_t s, const void* buf, int len) {
#ifdef _WIN32
    return ::send(s, (const char*)buf, len, 0);
#else
    return (int)::send(s, buf, (size_t)len, MSG_NOSIGNAL);
#endif
}

socket_t listenTcp(const std::string& bindAddr, uint16_t port, int backlog, std::string* errOut) {
    socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == kInvalidSocket) {
        if (errOut) *errOut = "socket(): " + errorString(lastError());
        return kInvalidSocket;
    }
    setReuseAddr(s, true);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (bindAddr.empty() || bindAddr == "0.0.0.0" || bindAddr == "*") {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    } else if (inet_pton(AF_INET, bindAddr.c_str(), &addr.sin_addr) != 1) {
        if (errOut) *errOut = "invalid bind address: " + bindAddr;
        closeSocket(s);
        return kInvalidSocket;
    }
    if (::bind(s, (sockaddr*)&addr, sizeof(addr)) != 0) {
        if (errOut) *errOut = "bind(" + bindAddr + ":" + std::to_string(port) + "): " + errorString(lastError());
        closeSocket(s);
        return kInvalidSocket;
    }
    if (::listen(s, backlog) != 0) {
        if (errOut) *errOut = "listen(): " + errorString(lastError());
        closeSocket(s);
        return kInvalidSocket;
    }
    setNonBlocking(s, true);
    return s;
}

std::string peerAddress(socket_t s) {
    sockaddr_in addr{};
#ifdef _WIN32
    int len = sizeof(addr);
#else
    socklen_t len = sizeof(addr);
#endif
    if (getpeername(s, (sockaddr*)&addr, &len) != 0) return "?";
    char ip[INET_ADDRSTRLEN] = {0};
    inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));
    return std::string(ip) + ":" + std::to_string(ntohs(addr.sin_port));
}

bool splitHostPort(const std::string& addr, std::string& host, uint16_t& port, uint16_t defaultPort) {
    auto c = addr.rfind(':');
    if (c == std::string::npos) { host = addr; port = defaultPort; return !host.empty(); }
    host = addr.substr(0, c);
    try { port = (uint16_t)std::stoi(addr.substr(c + 1)); } catch (...) { return false; }
    return !host.empty();
}

socket_t connectTcp(const std::string& host, uint16_t port, int timeoutMs, std::string* errOut) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    std::string portStr = std::to_string(port);
    int rc = getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res);
    if (rc != 0 || !res) {
        if (errOut) *errOut = "resolve " + host + ": " + (rc ? gai_strerror(rc) : "no address");
        return kInvalidSocket;
    }
    socket_t s = kInvalidSocket;
    std::string lastErr;
    for (addrinfo* ai = res; ai; ai = ai->ai_next) {
        s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == kInvalidSocket) { lastErr = errorString(lastError()); continue; }
        setNonBlocking(s, true);
        int c = ::connect(s, ai->ai_addr, (int)ai->ai_addrlen);
        bool pending = false;
        if (c != 0) {
            int e = lastError();
#ifdef _WIN32
            pending = (e == WSAEWOULDBLOCK || e == WSAEINPROGRESS);
#else
            pending = (e == EINPROGRESS || e == EINTR);
#endif
            if (!pending) { lastErr = errorString(e); closeSocket(s); s = kInvalidSocket; continue; }
        }
        if (pending) {
#ifdef _WIN32
            WSAPOLLFD p{}; p.fd = s; p.events = POLLWRNORM;
            int n = WSAPoll(&p, 1, timeoutMs);
#else
            pollfd p{}; p.fd = s; p.events = POLLOUT;
            int n = ::poll(&p, 1, timeoutMs);
#endif
            if (n <= 0) { lastErr = n == 0 ? "connect timeout" : errorString(lastError()); closeSocket(s); s = kInvalidSocket; continue; }
            int soerr = 0;
#ifdef _WIN32
            int len = sizeof(soerr);
#else
            socklen_t len = sizeof(soerr);
#endif
            getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&soerr, &len);
            if (soerr != 0) { lastErr = errorString(soerr); closeSocket(s); s = kInvalidSocket; continue; }
        }
        break;   // connected
    }
    freeaddrinfo(res);
    if (s == kInvalidSocket && errOut) *errOut = "connect " + host + ":" + portStr + ": " + lastErr;
    return s;
}

int64_t monotonicMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int64_t wallClockMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

uint64_t threadId() {
    std::ostringstream os;
    os << std::this_thread::get_id();
    return std::stoull(os.str());
}

void setThreadName(const char* name) {
#ifdef _WIN32
    (void)name; // SetThreadDescription needs Win10 1607+; skipped to keep the build simple.
#elif defined(__linux__)
    pthread_setname_np(pthread_self(), name);
#else
    (void)name;
#endif
}

} // namespace arena::platform
