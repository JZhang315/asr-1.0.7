'use strict';
// Append-only JSONL audit log of monitor-side actions (admin actions, logins).

const fs = require('fs');
const path = require('path');

class AuditLog {
  constructor(file) {
    this.file = file;
    fs.mkdirSync(path.dirname(file), { recursive: true });
  }

  record(entry) {
    const line = JSON.stringify({ ts: new Date().toISOString(), ...entry });
    // 'a' flag: O_APPEND – existing records are never rewritten.
    fs.appendFileSync(this.file, line + '\n', { flag: 'a', mode: 0o600 });
  }

  /** Last `limit` entries, newest first. Reads only the tail of the file. */
  tail(limit = 200, filter = null) {
    let fd;
    try { fd = fs.openSync(this.file, 'r'); } catch { return []; }
    try {
      const size = fs.fstatSync(fd).size;
      const chunk = 256 * 1024;
      let pos = size, buf = '', lines = [];
      while (pos > 0 && lines.length <= limit * (filter ? 4 : 1) + 1) {
        const len = Math.min(chunk, pos); pos -= len;
        const b = Buffer.alloc(len); fs.readSync(fd, b, 0, len, pos);
        buf = b.toString('utf8') + buf;
        lines = buf.split('\n');
      }
      const out = [];
      for (let i = lines.length - 1; i >= 0 && out.length < limit; i--) {
        if (!lines[i].trim() || (i === 0 && pos > 0)) continue;
        try { const e = JSON.parse(lines[i]); if (!filter || filter(e)) out.push(e); } catch { /* skip corrupt line */ }
      }
      return out;
    } finally { fs.closeSync(fd); }
  }
}

module.exports = { AuditLog };
