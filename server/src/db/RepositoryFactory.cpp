#include "db/RepositoryFactory.h"
#include "db/FileAccountRepository.h"
#include "db/MySqlAccountRepository.h"

namespace arena::db {

MySqlConfig mysqlConfig(const ServerSettings& s) {
    MySqlConfig c;
    c.host = s.mysqlHost;
    c.port = s.mysqlPort;
    c.user = s.mysqlUser;
    c.password = s.mysqlPassword;
    c.database = s.mysqlDatabase;
    c.poolSize = s.mysqlPoolSize;
    c.connectTimeoutSec = s.mysqlConnectTimeoutSec;
    c.autoSchema = s.mysqlAutoSchema;
    return c;
}

std::unique_ptr<AccountRepository> createAccountRepository(const ServerSettings& s, std::string* err) {
    if (s.dbType == "file") return std::make_unique<FileAccountRepository>(s.dataDir);
    if (s.dbType == "mysql") return std::make_unique<MySqlAccountRepository>(mysqlConfig(s));
    if (err) *err = "unknown db_type '" + s.dbType + "' (expected file or mysql)";
    return nullptr;
}

} // namespace arena::db
