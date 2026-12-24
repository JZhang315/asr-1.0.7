// Platform.h - thin cross-platform layer over BSD sockets (Linux) and Winsock2.
#pragma once

#include <cstdint>
#include <string>

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <windows.h>
  using socket_t = SOCKET;
  constexpr socket_t kInvalidSocket = INVALID_SOCKET;
#else
  #include <sys/types.h>
  #include <sys/socket.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  #include <fcntl.h>
  #include <errno.h>
  using socket_t = int;
  constexpr socket_t kInvalidSocket = -1;
#endif

namespace arena::platform {

// Must be called once before any socket use (WSAStartup on Windows, SIGPIPE
// suppression on POSIX). Safe to call more than once.
void init();
void shutdown();

int  lastError();                       // errno / WSAGetLastError()
std::string errorString(int err);
bool wouldBlock(int err);               // EAGAIN / EWOULDBLOCK / WSAEWOULDBLOCK
bool isInterrupted(int err);            // EINTR / WSAEINTR

void closeSocket(socket_t s);
bool setNonBlocking(socket_t s, bool on);
bool setNoDelay(socket_t s, bool on);
bool setKeepAlive(socket_t s, bool on);
bool setReuseAddr(socket_t s, bool on);
bool setRecvBuffer(socket_t s, int bytes);
bool setSendBuffer(socket_t s, int bytes);

// Thin wrappers that normalise the signature differences (char* vs void*,
// int vs size_t). Return value: >0 bytes, 0 = peer closed (recv), <0 = error.
int  recvBytes(socket_t s, void* buf, int len);
int  sendBytes(socket_t s, const void* buf, int len);

// Creates a non-blocking TCP listener bound to addr:port. Returns kInvalidSocket on error.
socket_t listenTcp(const std::string& bindAddr, uint16_t port, int backlog, std::string* errOut);

// Human-readable "ip:port" of the remote peer.
std::string peerAddress(socket_t s);

// Blocking TCP connect with timeout ("host:port" or "host", port). Resolves
// names with getaddrinfo. Returns a non-blocking connected socket or kInvalidSocket.
socket_t connectTcp(const std::string& host, uint16_t port, int timeoutMs, std::string* errOut);
bool splitHostPort(const std::string& addr, std::string& host, uint16_t& port, uint16_t defaultPort);

// Monotonic clock in milliseconds.
int64_t monotonicMs();
// Wall clock in milliseconds since the Unix epoch.
int64_t wallClockMs();

// Current thread id as a small integer for logging.
uint64_t threadId();

void setThreadName(const char* name);

} // namespace arena::platform
