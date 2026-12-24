// RepositoryFactory.h - picks the storage backend from ServerSettings::dbType.
#pragma once

#include "core/Config.h"
#include "db/AccountRepository.h"
#include "db/MySqlAccountRepository.h"

#include <memory>

namespace arena::db {

// The mysql_* settings, shared by every MySQL-backed store.
MySqlConfig mysqlConfig(const ServerSettings& s);

// Returns nullptr and sets err for an unknown/unsupported db_type.
std::unique_ptr<AccountRepository> createAccountRepository(const ServerSettings& s, std::string* err);

} // namespace arena::db
