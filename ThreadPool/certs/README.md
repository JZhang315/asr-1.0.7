# Development certificate

`server.crt` / `server.key` are a **self-signed ECDSA P-256** pair for local testing only.
Regenerate with `tools/gen_cert.sh` (Linux) or `tools/gen_cert.ps1` (Windows).
For production, point `tls_cert` / `tls_key` in `config/server.conf` at a certificate issued
by your CA and make the client validate it (`--insecure false` in the test client).
