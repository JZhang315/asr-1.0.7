# DEVELOPMENT CERTIFICATES ONLY – NEVER USE IN PRODUCTION

`ca.crt` / `ca.key` (development root CA) and `server.crt` / `server.key` (SAN: `localhost`, `127.0.0.1`) were created
by `scripts/gen-dev-certs.sh` and are committed **on purpose** so that a fresh clone (also on Windows) can start the
servers and run the test client immediately.

Because the private keys are public, these certificates give **no security at all**: anyone can create certificates
that a client trusting this `ca.crt` accepts.

* Never install `ca.crt` into an operating-system or browser trust store.
* Production: use certificates from your own CA (or regenerate with `scripts/gen-dev-certs.sh` on a trusted machine
  and keep the keys out of git), and point `tls.certFile` / `tls.keyFile` in the configs at them.
