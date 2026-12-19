# MySQL setup (production database)

The server supports two databases, selected in `server/config/server.json` → `database.type`:

| type | use | notes |
|------|-----|-------|
| `sqlite` | development, single machine | embedded, no setup, 1 DB worker |
| `mysql` | production | MySQL **8.4 LTS** server recommended (tested with 8.0.46; 8.0 is end-of-life April 2026). Client library: MySQL 8.4.11, bundled in `server/third_party/prebuilt/` |

```jsonc
"database": {
  "type": "mysql",
  "host": "10.0.0.20", "port": 3306,
  "user": "virtualcity", "password": "",      // prefer the VC_DB_PASSWORD environment variable
  "database": "virtualcity",
  "poolSize": 8,                               // DB worker threads (= connections) per game server process
  "tls": true, "tlsCaFile": "certs/mysql-ca.crt"  // verify the MySQL server certificate (internal CA)
}
```

1. Create database and account: `mysql -u root -p < server/scripts/mysql-setup.sql` (change the password first).
2. Start the game server – it creates/updates the tables itself (`CREATE TABLE IF NOT EXISTS`).

## How the server uses the database
* **No database call runs on the game logic thread.** Queries run on a pool of DB workers; results come back as callbacks.
  Jobs are routed by user id, so all writes of one user are executed in order.
* **Money, purchases, food orders, room reservations, registration**: one MySQL transaction each, response sent after
  COMMIT. Balances use relative updates (`currency = currency - ? WHERE currency >= ?`) and every change is recorded in
  `transactions` (ledger). Idempotency keys make client retries safe.
* **Progression (EXP/level, skills, ranks, appearance)**: kept in memory, written behind about once per second, on logout,
  after every match and on shutdown (`flushPlayer`). A crash can lose at most ~1 s of progression, never money.
* All queries are server-side prepared statements (no SQL built from user input).

## Recommended MySQL server settings (`my.cnf`)
```ini
[mysqld]
character-set-server      = utf8mb4
collation-server          = utf8mb4_0900_ai_ci
innodb_buffer_pool_size   = 60%-70% of RAM
innodb_flush_log_at_trx_commit = 1      # durability for money; keep 1
sync_binlog               = 1
max_connections           = (game servers × poolSize) + 50   # e.g. 100 × 8 + 50 = 850, or use ProxySQL
max_prepared_stmt_count   = 1000000     # each connection caches ~100 prepared statements
binlog_format             = ROW
gtid_mode                 = ON
enforce_gtid_consistency  = ON
require_secure_transport  = ON          # TLS only
```

## High availability (300k concurrent plan)
* **InnoDB Cluster** (3 nodes, Group Replication, single-primary) + **MySQL Router** on each game-server host,
  or primary + semi-synchronous replica (`rpl_semi_sync_source_enabled=1`) with manual/orchestrated failover.
* Point `database.host` at the local MySQL Router (`127.0.0.1:6446` read/write).
* After benchmarking, if one primary is not enough: split user-owned tables by `user_id` across 2–4 clusters.
* Backups: `mysqldump --single-transaction` for small sites; **MySQL Shell dump utilities** or Percona XtraBackup +
  binlog archiving for large ones. Test restores regularly.

## Monitoring
The telemetry API reports `service.database`: `ok`, `type`, `lastLatencyMs` (health ping every second), `errors`,
`workers`, `queueLength` (jobs waiting), `avgJobMs`, `jobsDone`. Alert when `queueLength` keeps growing or `ok=false`.

## Client library license
The server links `libmysqlclient` (GPLv2 with the Universal FOSS Exception). Internal (non-distributed) use is not affected;
if you distribute the server binary to third parties, review the license or build against MariaDB Connector/C (LGPL).
