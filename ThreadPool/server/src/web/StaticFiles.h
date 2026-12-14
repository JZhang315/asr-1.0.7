// StaticFiles.h - serves the separate copy of the monitoring page from a
// directory (`web_root` in server.conf):
//   GET /            -> <web_root>/monitor.html   (embedded page when the file is missing)
//   GET /css/x.css   -> <web_root>/css/x.css      (any asset placed next to the page)
// Files are read on every request (the admin page is low traffic), so editing
// them takes effect on the next refresh. URL paths are limited to plain
// [A-Za-z0-9._-] segments; "..", ".", hidden files, backslashes and spaces are
// rejected, so nothing outside web_root can be reached.
#pragma once

#include "web/HttpHandler.h"

#include <string>

namespace arena::web {

// "/css/site.css" -> "css/site.css"; false when the URL path is not allowed.
bool safeRelativePath(const std::string& urlPath, std::string& rel);

// MIME type from the file extension ("application/octet-stream" when unknown).
const char* contentTypeFor(const std::string& path);

// Fill `out` from <webRoot>/<urlPath>. False when webRoot is empty, the path
// is not allowed, or the file does not exist / is not a regular file.
bool serveStatic(const std::string& webRoot, const std::string& urlPath, HttpResponse& out);

// The monitoring page: disk copy when web_root holds a monitor.html, the
// embedded copy otherwise.
HttpResponse monitorPageResponse(const std::string& webRoot);

} // namespace arena::web
