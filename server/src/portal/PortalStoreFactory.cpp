#include "core/Config.h"
#include "db/RepositoryFactory.h"
#include "portal/FilePortalStore.h"
#include "portal/MySqlPortalStore.h"

namespace arena::portal {

std::unique_ptr<PortalStore> createPortalStore(const ServerSettings& s, std::string* err) {
    if (s.dbType == "file") return std::make_unique<FilePortalStore>(s.dataDir);
    if (s.dbType == "mysql") return std::make_unique<MySqlPortalStore>(db::mysqlConfig(s));
    if (err) *err = "unknown db_type '" + s.dbType + "' (expected file or mysql)";
    return nullptr;
}

} // namespace arena::portal
