-- Arena game server schema (MySQL 8 / MariaDB 10). The server creates these
-- tables itself when mysql_auto_schema=true; this file is for manual setup.
CREATE DATABASE IF NOT EXISTS arena CHARACTER SET utf8mb4;
CREATE USER IF NOT EXISTS 'arena'@'%' IDENTIFIED BY 'arena';
GRANT ALL ON arena.* TO 'arena'@'%';
USE arena;

CREATE TABLE IF NOT EXISTS accounts (
  id            BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  username      VARCHAR(24)     NOT NULL,
  salt          CHAR(16)        NOT NULL,
  pass_hash     CHAR(64)        NOT NULL,          -- hex SHA-256 chain, see core/Sha256.h
  wins          INT UNSIGNED    NOT NULL DEFAULT 0,
  losses        INT UNSIGNED    NOT NULL DEFAULT 0,
  kills         INT UNSIGNED    NOT NULL DEFAULT 0,
  deaths        INT UNSIGNED    NOT NULL DEFAULT 0,
  battles       INT UNSIGNED    NOT NULL DEFAULT 0,
  created_ms    BIGINT          NOT NULL,
  last_login_ms BIGINT          NOT NULL DEFAULT 0,
  UNIQUE KEY uq_username (username)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS battles (
  id           BIGINT UNSIGNED  NOT NULL AUTO_INCREMENT PRIMARY KEY,
  room_id      INT UNSIGNED     NOT NULL,
  room_size    TINYINT UNSIGNED NOT NULL,
  winner_team  TINYINT UNSIGNED NOT NULL,          -- 255 = draw
  reason       TINYINT UNSIGNED NOT NULL,          -- BattleEndReason
  duration_sec INT UNSIGNED     NOT NULL,
  started_ms   BIGINT           NOT NULL,
  ended_ms     BIGINT           NOT NULL,
  KEY ix_ended (ended_ms)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS battle_players (
  battle_id  BIGINT UNSIGNED   NOT NULL,
  account_id BIGINT UNSIGNED   NOT NULL,           -- bots use ids >= 0xB000000000000000
  slot       TINYINT UNSIGNED  NOT NULL,
  team       TINYINT UNSIGNED  NOT NULL,
  kills      SMALLINT UNSIGNED NOT NULL DEFAULT 0,
  deaths     SMALLINT UNSIGNED NOT NULL DEFAULT 0,
  level      SMALLINT UNSIGNED NOT NULL DEFAULT 1,
  won        TINYINT UNSIGNED  NOT NULL DEFAULT 0,
  is_bot     TINYINT UNSIGNED  NOT NULL DEFAULT 0,
  PRIMARY KEY (battle_id, slot),
  KEY ix_account (account_id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Distributed session registry: where each logged-in account currently lives.
-- Written by the lobby node (write-behind); read back after a lobby restart so
-- clients can resume with their session token.
CREATE TABLE IF NOT EXISTS sessions (
  account_id  BIGINT UNSIGNED  NOT NULL PRIMARY KEY,
  username    VARCHAR(24)      NOT NULL,
  lobby_node  VARCHAR(64)      NOT NULL,            -- lobby that owns the session
  owner_node  VARCHAR(64)      NOT NULL DEFAULT '', -- gateway holding the socket ('' = lobby itself)
  conn_id     BIGINT UNSIGNED  NOT NULL DEFAULT 0,
  token       CHAR(32)         NOT NULL,            -- reconnect credential
  state       TINYINT UNSIGNED NOT NULL DEFAULT 0,  -- PlayerState
  room_id     INT UNSIGNED     NOT NULL DEFAULT 0,
  battle_node VARCHAR(64)      NOT NULL DEFAULT '',
  connected   TINYINT UNSIGNED NOT NULL DEFAULT 0,
  updated_ms  BIGINT           NOT NULL,
  KEY ix_lobby (lobby_node, updated_ms)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- ---------------------------------------------------------------- player portal (docs/portal.md)
-- Same statements as kPortalSchema in server/src/portal/MySqlPortalStore.cpp.

CREATE TABLE IF NOT EXISTS portal_profiles (
  account_id BIGINT UNSIGNED NOT NULL PRIMARY KEY,
  username VARCHAR(24) NOT NULL DEFAULT '',
  role TINYINT UNSIGNED NOT NULL DEFAULT 0,
  status TINYINT UNSIGNED NOT NULL DEFAULT 0,
  ban_reason VARCHAR(200) NOT NULL DEFAULT '',
  nickname VARCHAR(32) NOT NULL DEFAULT '',
  email VARCHAR(120) NOT NULL DEFAULT '',
  birthday CHAR(10) NOT NULL DEFAULT '',
  coins BIGINT NOT NULL DEFAULT 0,
  logins INT UNSIGNED NOT NULL DEFAULT 0,
  last_login_ms BIGINT NOT NULL DEFAULT 0,
  last_login_day INT NOT NULL DEFAULT -1,
  streak INT UNSIGNED NOT NULL DEFAULT 0,
  best_streak INT UNSIGNED NOT NULL DEFAULT 0,
  KEY ix_role (role), KEY ix_status (status)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS portal_logins (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  account_id BIGINT UNSIGNED NOT NULL,
  at_ms BIGINT NOT NULL,
  day INT NOT NULL,
  source TINYINT UNSIGNED NOT NULL,
  ip VARCHAR(45) NOT NULL DEFAULT '',
  KEY ix_account (account_id, id), KEY ix_day (day, account_id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS portal_battles (
  account_id BIGINT UNSIGNED NOT NULL,
  room_id INT UNSIGNED NOT NULL,
  started_ms BIGINT NOT NULL,
  at_ms BIGINT NOT NULL,
  day INT NOT NULL,
  won TINYINT UNSIGNED NOT NULL,
  kills SMALLINT UNSIGNED NOT NULL,
  deaths SMALLINT UNSIGNED NOT NULL,
  PRIMARY KEY (account_id, room_id, started_ms), KEY ix_day (day, account_id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS portal_rewards (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  account_id BIGINT UNSIGNED NOT NULL,
  kind TINYINT UNSIGNED NOT NULL,
  ref VARCHAR(40) NOT NULL,
  amount BIGINT NOT NULL,
  balance BIGINT NOT NULL,
  at_ms BIGINT NOT NULL,
  day INT NOT NULL,
  UNIQUE KEY uq_occasion (account_id, kind, ref), KEY ix_day (day, kind)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS portal_settings (
  name VARCHAR(40) NOT NULL PRIMARY KEY,
  value TEXT NOT NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS portal_files (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  kind TINYINT UNSIGNED NOT NULL,
  name VARCHAR(255) NOT NULL,
  disk_name VARCHAR(80) NOT NULL,
  content_type VARCHAR(100) NOT NULL,
  size BIGINT UNSIGNED NOT NULL,
  sha256 CHAR(64) NOT NULL,
  shared TINYINT UNSIGNED NOT NULL DEFAULT 0,
  uploaded_by VARCHAR(24) NOT NULL DEFAULT '',
  created_ms BIGINT NOT NULL,
  KEY ix_kind (kind, id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS portal_ads (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  type TINYINT UNSIGNED NOT NULL,
  title VARCHAR(120) NOT NULL DEFAULT '',
  body VARCHAR(500) NOT NULL DEFAULT '',
  image_id BIGINT UNSIGNED NOT NULL DEFAULT 0,
  sort_order BIGINT NOT NULL DEFAULT 0,
  active TINYINT UNSIGNED NOT NULL DEFAULT 1,
  start_ms BIGINT NOT NULL DEFAULT 0,
  end_ms BIGINT NOT NULL DEFAULT 0,
  created_ms BIGINT NOT NULL,
  updated_ms BIGINT NOT NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS portal_news (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  title VARCHAR(200) NOT NULL,
  body MEDIUMTEXT NOT NULL,
  image_id BIGINT UNSIGNED NOT NULL DEFAULT 0,
  pinned TINYINT UNSIGNED NOT NULL DEFAULT 0,
  published TINYINT UNSIGNED NOT NULL DEFAULT 1,
  publish_ms BIGINT NOT NULL,
  created_ms BIGINT NOT NULL,
  updated_ms BIGINT NOT NULL,
  KEY ix_order (pinned, publish_ms)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS portal_releases (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  platform VARCHAR(20) NOT NULL,
  version VARCHAR(40) NOT NULL,
  notes TEXT NOT NULL,
  file_id BIGINT UNSIGNED NOT NULL,
  mandatory TINYINT UNSIGNED NOT NULL DEFAULT 0,
  published TINYINT UNSIGNED NOT NULL DEFAULT 1,
  downloads BIGINT UNSIGNED NOT NULL DEFAULT 0,
  created_ms BIGINT NOT NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS portal_feedback (
  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
  account_id BIGINT UNSIGNED NOT NULL,
  username VARCHAR(24) NOT NULL,
  category VARCHAR(20) NOT NULL,
  title VARCHAR(120) NOT NULL,
  message TEXT NOT NULL,
  status TINYINT UNSIGNED NOT NULL DEFAULT 0,
  reply TEXT NOT NULL,
  replied_by VARCHAR(24) NOT NULL DEFAULT '',
  replied_ms BIGINT NOT NULL DEFAULT 0,
  created_ms BIGINT NOT NULL,
  KEY ix_account (account_id, id), KEY ix_status (status, id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
