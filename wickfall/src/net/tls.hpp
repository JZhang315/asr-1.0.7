#pragma once
#include <openssl/ssl.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace wf {

struct SslDelete {
  void operator()(SSL* ssl) const { SSL_free(ssl); }
};
struct SslCtxDelete {
  void operator()(SSL_CTX* ctx) const { SSL_CTX_free(ctx); }
};
using SslPtr = std::unique_ptr<SSL, SslDelete>;  // one connection's; keeps alive what it was made from
using SslCtxPtr = std::unique_ptr<SSL_CTX, SslCtxDelete>;

// What a server shows to prove who it is. TLS 1.2 or newer.
class TlsServer {
 public:
  // From files in PEM format, the certificate with its chain. Throws if they cannot be used.
  TlsServer(std::string certFile, std::string keyFile);
  // Made up on the spot. Only for clients that have learned the fingerprint from someone they trust.
  static TlsServer selfSigned();

  SslPtr accept(int socket) const;
  const std::string& fingerprint() const { return fingerprint_; }  // SHA-256 of the certificate, in hex
  std::int64_t expiresAt() const { return expiresAt_; }            // unix seconds
  // Certificates are renewed while servers run. Call now and then: takes new files into use for
  // connections from now on, and stays with the old ones if the new are no good.
  void refresh();

 private:
  TlsServer() = default;
  void load();
  void take(SslCtxPtr ctx);
  std::filesystem::file_time_type changedAt() const;

  std::string certFile_, keyFile_;
  std::filesystem::file_time_type loaded_{};
  SslCtxPtr ctx_;
  std::string fingerprint_;
  std::int64_t expiresAt_ = 0;
};

// The other side: checks that a server has a certificate for its name, signed by someone the
// system trusts, or by `caFile` if that is given.
class TlsClient {
 public:
  explicit TlsClient(const std::string& caFile);
  SslPtr connect(int socket, const std::string& host) const;

 private:
  SslCtxPtr ctx_;
};

std::string tlsError();  // what went wrong last, on this thread

}  // namespace wf
