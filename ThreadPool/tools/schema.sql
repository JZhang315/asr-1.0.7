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
