'use strict';
// RFC 6238 TOTP (HMAC-SHA1, 6 digits, 30 s step) + RFC 4648 base32.

const crypto = require('crypto');

const ALPHABET = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ234567';

function base32Encode(buf) {
  let bits = 0, value = 0, out = '';
  for (const byte of buf) {
    value = (value << 8) | byte; bits += 8;
    while (bits >= 5) { out += ALPHABET[(value >>> (bits - 5)) & 31]; bits -= 5; }
  }
  if (bits > 0) out += ALPHABET[(value << (5 - bits)) & 31];
  return out;
}

function base32Decode(str) {
  const clean = String(str).toUpperCase().replace(/[\s=-]/g, '');
  let bits = 0, value = 0;
  const out = [];
  for (const ch of clean) {
    const idx = ALPHABET.indexOf(ch);
    if (idx < 0) throw new Error('invalid base32 character');
    value = (value << 5) | idx; bits += 5;
    if (bits >= 8) { out.push((value >>> (bits - 8)) & 255); bits -= 8; }
  }
  return Buffer.from(out);
}

function generateSecret(bytes = 20) { return base32Encode(crypto.randomBytes(bytes)); }

function hotp(key, counter, digits = 6) {
  const msg = Buffer.alloc(8);
  msg.writeBigUInt64BE(BigInt(counter));
  const mac = crypto.createHmac('sha1', key).update(msg).digest();
  const off = mac[mac.length - 1] & 0x0f;
  const bin = ((mac[off] & 0x7f) << 24) | (mac[off + 1] << 16) | (mac[off + 2] << 8) | mac[off + 3];
  return String(bin % 10 ** digits).padStart(digits, '0');
}

function totp(secret, timeMs = Date.now(), step = 30) {
  return hotp(base32Decode(secret), Math.floor(timeMs / 1000 / step));
}

/** Returns the matched counter (for replay protection) or -1. Accepts +/- `window` steps. */
function verifyTotp(secret, code, { timeMs = Date.now(), step = 30, window = 1 } = {}) {
  if (!/^\d{6}$/.test(String(code || ''))) return -1;
  const key = base32Decode(secret);
  const now = Math.floor(timeMs / 1000 / step);
  for (let i = -window; i <= window; i++) {
    const c = now + i;
    const expected = Buffer.from(hotp(key, c));
    if (crypto.timingSafeEqual(expected, Buffer.from(String(code)))) return c;
  }
  return -1;
}

function otpauthUri(secret, account, issuer = 'VirtualCity Monitor') {
  const label = encodeURIComponent(`${issuer}:${account}`);
  return `otpauth://totp/${label}?secret=${secret}&issuer=${encodeURIComponent(issuer)}&algorithm=SHA1&digits=6&period=30`;
}

module.exports = { base32Encode, base32Decode, generateSecret, hotp, totp, verifyTotp, otpauthUri };
