#include "net/tls.hpp"

#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/x509v3.h>

#include <csignal>
#include <ctime>
#include <stdexcept>

#include "net/util.hpp"

namespace wf {
namespace {

SslCtxPtr makeContext(const SSL_METHOD* method) {
  // OpenSSL writes to the socket itself, and a peer that has just gone must not end the process.
  std::signal(SIGPIPE, SIG_IGN);
  SslCtxPtr ctx(SSL_CTX_new(method));
  if (!ctx) throw std::runtime_error("cannot set up encryption: " + tlsError());
  SSL_CTX_set_min_proto_version(ctx.get(), TLS1_2_VERSION);
  // Idle connections give their buffers back, which would otherwise be most of what they cost.
  SSL_CTX_set_mode(ctx.get(), SSL_MODE_RELEASE_BUFFERS | SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
  SSL_CTX_set_read_ahead(ctx.get(), 1);
  SSL_CTX_set_session_cache_mode(ctx.get(), SSL_SESS_CACHE_OFF);  // returning clients bring a ticket of their own
  SSL_CTX_set_num_tickets(ctx.get(), 1);  // enough for one reconnect, and a quarter KB less for each handshake
  SSL_CTX_set_options(ctx.get(), SSL_OP_NO_RENEGOTIATION | SSL_OP_NO_COMPRESSION);
  return ctx;
}

}  // namespace

std::string tlsError() {
  const unsigned long code = ERR_peek_last_error();
  char text[256] = "unknown";
  if (code != 0) ERR_error_string_n(code, text, sizeof text);
  ERR_clear_error();
  return text;
}

// ---------------------------------------------------------------- server

TlsServer::TlsServer(std::string certFile, std::string keyFile) : certFile_(std::move(certFile)), keyFile_(std::move(keyFile)) {
  loaded_ = changedAt();
  load();
}

void TlsServer::load() {
  SslCtxPtr ctx = makeContext(TLS_server_method());
  if (SSL_CTX_use_certificate_chain_file(ctx.get(), certFile_.c_str()) != 1)
    throw std::runtime_error("cannot use the certificate " + certFile_ + ": " + tlsError());
  if (SSL_CTX_use_PrivateKey_file(ctx.get(), keyFile_.c_str(), SSL_FILETYPE_PEM) != 1 || SSL_CTX_check_private_key(ctx.get()) != 1)
    throw std::runtime_error("cannot use the key " + keyFile_ + ": " + tlsError());
  take(std::move(ctx));
}

void TlsServer::take(SslCtxPtr ctx) {
  const X509* cert = SSL_CTX_get0_certificate(ctx.get());
  unsigned char* der = nullptr;
  const int size = i2d_X509(cert, &der);
  if (size <= 0) throw std::runtime_error("cannot read the certificate: " + tlsError());
  fingerprint_ = sha256Hex(std::string_view(reinterpret_cast<const char*>(der), static_cast<std::size_t>(size)));
  OPENSSL_free(der);
  std::tm end{};
  ASN1_TIME_to_tm(X509_get0_notAfter(cert), &end);
  expiresAt_ = timegm(&end);
  ctx_ = std::move(ctx);
}

std::filesystem::file_time_type TlsServer::changedAt() const {
  std::error_code ec;
  const auto cert = std::filesystem::last_write_time(certFile_, ec);
  const auto key = std::filesystem::last_write_time(keyFile_, ec);
  return ec ? loaded_ : std::max(cert, key);  // being replaced at this moment: look again later
}

void TlsServer::refresh() {
  if (certFile_.empty()) return;
  const auto changed = changedAt();
  if (changed == loaded_) return;
  loaded_ = changed;
  try {
    load();
    logLine("the certificate was renewed");
  } catch (const std::exception& e) {
    logLine(std::string("the new certificate is no good, staying with the old one: ") + e.what(), Level::Error);
  }
}

TlsServer TlsServer::selfSigned() {
  const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(EVP_EC_gen("P-256"), EVP_PKEY_free);
  const std::unique_ptr<X509, decltype(&X509_free)> cert(X509_new(), X509_free);
  SslCtxPtr ctx = makeContext(TLS_server_method());
  std::int64_t serial = 0;
  bool good = key && cert && RAND_bytes(reinterpret_cast<unsigned char*>(&serial), sizeof serial) == 1;
  if (good) {
    X509_set_version(cert.get(), X509_VERSION_3);
    ASN1_INTEGER_set_int64(X509_get_serialNumber(cert.get()), serial & INT64_MAX);
    X509_gmtime_adj(X509_getm_notBefore(cert.get()), -86400);
    X509_gmtime_adj(X509_getm_notAfter(cert.get()), 10L * 365 * 86400);
    X509_set_pubkey(cert.get(), key.get());
    X509_NAME* name = X509_get_subject_name(cert.get());
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("wickfall match server"), -1, -1, 0);
    X509_set_issuer_name(cert.get(), name);
    good = X509_sign(cert.get(), key.get(), EVP_sha256()) > 0 && SSL_CTX_use_certificate(ctx.get(), cert.get()) == 1 &&
           SSL_CTX_use_PrivateKey(ctx.get(), key.get()) == 1;
  }
  if (!good) throw std::runtime_error("cannot make a certificate: " + tlsError());
  TlsServer server;
  server.take(std::move(ctx));
  return server;
}

SslPtr TlsServer::accept(int socket) const {
  SslPtr ssl(SSL_new(ctx_.get()));
  if (!ssl || SSL_set_fd(ssl.get(), socket) != 1) return nullptr;
  SSL_set_accept_state(ssl.get());
  return ssl;
}

// ---------------------------------------------------------------- client

TlsClient::TlsClient(const std::string& caFile) : ctx_(makeContext(TLS_client_method())) {
  const int ok = caFile.empty() ? SSL_CTX_set_default_verify_paths(ctx_.get()) : SSL_CTX_load_verify_locations(ctx_.get(), caFile.c_str(), nullptr);
  if (ok != 1) throw std::runtime_error("cannot use the certificates in " + caFile + ": " + tlsError());
  SSL_CTX_set_verify(ctx_.get(), SSL_VERIFY_PEER, nullptr);
}

SslPtr TlsClient::connect(int socket, const std::string& host) const {
  SslPtr ssl(SSL_new(ctx_.get()));
  if (!ssl || SSL_set_fd(ssl.get(), socket) != 1) return nullptr;
  // An address in a certificate is something else than a name.
  X509_VERIFY_PARAM* check = SSL_get0_param(ssl.get());
  const bool isAddress = X509_VERIFY_PARAM_set1_ip_asc(check, host.c_str()) == 1;
  ERR_clear_error();
  if (!isAddress && (SSL_set1_host(ssl.get(), host.c_str()) != 1 || SSL_set_tlsext_host_name(ssl.get(), host.c_str()) != 1)) return nullptr;
  SSL_set_connect_state(ssl.get());
  return ssl;
}

}  // namespace wf
