#include "net/TlsContext.h"
#include "core/Logger.h"

namespace arena::net {

#if ARENA_HAS_TLS

TlsContext::~TlsContext() {
    if (ctx_) SSL_CTX_free(ctx_);
}

bool TlsContext::init(const std::string& certPath, const std::string& keyPath, std::string* err) {
    static bool libInit = false;
    if (!libInit) {
        OPENSSL_init_ssl(OPENSSL_INIT_LOAD_SSL_STRINGS | OPENSSL_INIT_LOAD_CRYPTO_STRINGS, nullptr);
        libInit = true;
    }
    ctx_ = SSL_CTX_new(TLS_server_method());
    if (!ctx_) {
        if (err) *err = "SSL_CTX_new failed: " + lastErrorString();
        return false;
    }
    SSL_CTX_set_min_proto_version(ctx_, TLS1_2_VERSION);
    long opts = SSL_OP_NO_COMPRESSION | SSL_OP_CIPHER_SERVER_PREFERENCE | SSL_OP_NO_RENEGOTIATION;
#ifdef SSL_OP_IGNORE_UNEXPECTED_EOF
    // A 3G client that vanishes without close_notify should look like a normal EOF.
    opts |= SSL_OP_IGNORE_UNEXPECTED_EOF;
#endif
    SSL_CTX_set_options(ctx_, opts);
    // Non-blocking friendly write semantics (see Connection::doWrite).
    SSL_CTX_set_mode(ctx_, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER | SSL_MODE_RELEASE_BUFFERS);
    // Game clients are anonymous; we do not request client certificates.
    SSL_CTX_set_verify(ctx_, SSL_VERIFY_NONE, nullptr);
    // Sessions are short lived, cache is unnecessary memory for 10k clients.
    SSL_CTX_set_session_cache_mode(ctx_, SSL_SESS_CACHE_OFF);

    if (SSL_CTX_use_certificate_chain_file(ctx_, certPath.c_str()) != 1) {
        if (err) *err = "cannot load certificate '" + certPath + "': " + lastErrorString();
        SSL_CTX_free(ctx_); ctx_ = nullptr;
        return false;
    }
    if (SSL_CTX_use_PrivateKey_file(ctx_, keyPath.c_str(), SSL_FILETYPE_PEM) != 1) {
        if (err) *err = "cannot load private key '" + keyPath + "': " + lastErrorString();
        SSL_CTX_free(ctx_); ctx_ = nullptr;
        return false;
    }
    if (SSL_CTX_check_private_key(ctx_) != 1) {
        if (err) *err = "private key does not match certificate: " + lastErrorString();
        SSL_CTX_free(ctx_); ctx_ = nullptr;
        return false;
    }
    return true;
}

SSL* TlsContext::newServerSession(socket_t fd) {
    if (!ctx_) return nullptr;
    SSL* ssl = SSL_new(ctx_);
    if (!ssl) return nullptr;
    SSL_set_fd(ssl, (int)fd);
    SSL_set_accept_state(ssl);
    return ssl;
}

void TlsContext::freeSession(SSL* ssl) {
    if (ssl) SSL_free(ssl);
}

std::string TlsContext::lastErrorString() {
    std::string out;
    unsigned long e;
    char buf[256];
    while ((e = ERR_get_error()) != 0) {
        ERR_error_string_n(e, buf, sizeof(buf));
        if (!out.empty()) out += "; ";
        out += buf;
    }
    return out.empty() ? "unknown error" : out;
}

#else // ------------------------------------------------------------ stub

TlsContext::~TlsContext() {}
bool TlsContext::init(const std::string&, const std::string&, std::string* err) {
    if (err) *err = "server was built without OpenSSL (ARENA_ENABLE_TLS=OFF)";
    return false;
}
SSL* TlsContext::newServerSession(socket_t) { return nullptr; }
void TlsContext::freeSession(SSL*) {}
std::string TlsContext::lastErrorString() { return "TLS not compiled in"; }

#endif

} // namespace arena::net
