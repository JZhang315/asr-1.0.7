-- Run once as a MySQL administrator:  mysql -u root -p < scripts/mysql-setup.sql
-- Then set database.type = "mysql" in config/server.json and export VC_DB_PASSWORD (preferred over the config file).
-- Tables are created automatically by the game server on first start.
CREATE DATABASE IF NOT EXISTS virtualcity CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci;
CREATE USER IF NOT EXISTS 'virtualcity'@'%' IDENTIFIED BY 'CHANGE-ME-strong-password';
-- Least privilege: data + schema creation in this database only.
GRANT SELECT, INSERT, UPDATE, DELETE, CREATE, INDEX, ALTER ON virtualcity.* TO 'virtualcity'@'%';
-- Recommended for production: require TLS for the game server account
-- ALTER USER 'virtualcity'@'%' REQUIRE SSL;
FLUSH PRIVILEGES;
