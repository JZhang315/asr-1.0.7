// TlsContext.h - OpenSSL server context. Compiled to a stub when ARENA_HAS_TLS=0.
#pragma once

#include "core/Platform.h"

#include <string>

#if ARENA_HAS_TLS
  #include <openssl/ssl.h>
  #include <openssl/err.h>
#else
  typedef struct ssl_st SSL;
  typedef struct ssl_ctx_st SSL_CTX;
#endif

namespace arena::net {

class TlsContext {
public:
    TlsContext() = default;
    ~TlsContext();
    TlsContext(const TlsContext&) = delete;
    TlsContext& operator=(const TlsContext&) = delete;

    static bool available() { return ARENA_HAS_TLS != 0; }

    // Loads a PEM certificate chain + private key. Returns false with a message on failure.
    bool init(const std::string& certPath, const std::string& keyPath, std::string* err);
    bool ready() const { return ctx_ != nullptr; }

    // Creates a server-side SSL object attached to fd in non-blocking accept state.
    SSL* newServerSession(socket_t fd);
    static void freeSession(SSL* ssl);

    static std::string lastErrorString();

private:
    SSL_CTX* ctx_ = nullptr;
};

} // namespace arena::net
