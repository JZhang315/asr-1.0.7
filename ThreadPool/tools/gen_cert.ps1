# Generates a self-signed development certificate with OpenSSL on Windows.
# Uses openssl.exe from PATH (Git for Windows and the OpenSSL installer ship one), or the binary
# named by -OpenSsl / $env:OPENSSL, e.g. the one built from third_party/ with
# -DARENA_BUILD_OPENSSL_TOOL=ON (build\windows-vs2022\bin\Release\openssl.exe) on machines without OpenSSL.
# Usage: powershell -ExecutionPolicy Bypass -File tools\gen_cert.ps1 [-OutDir certs] [-CommonName arena-dev] [-OpenSsl path]
param(
  [string]$OutDir = (Join-Path $PSScriptRoot "..\certs"),
  [string]$CommonName = "arena-dev",
  [string]$OpenSsl = $(if ($env:OPENSSL) { $env:OPENSSL } else { "openssl" })
)
# A self-contained config so the command works even when the tool has no default openssl.cnf.
if (-not $env:OPENSSL_CONF) { $env:OPENSSL_CONF = Join-Path $PSScriptRoot "openssl.cnf" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$key = Join-Path $OutDir "server.key"
$crt = Join-Path $OutDir "server.crt"
& $OpenSsl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes `
  -keyout $key -out $crt -days 3650 -subj "/CN=$CommonName/O=Arena Dev" `
  -addext "subjectAltName=DNS:localhost,IP:127.0.0.1"
if ($LASTEXITCODE -ne 0) { Write-Error "openssl failed"; exit 1 }
Write-Host "wrote $crt and $key"
