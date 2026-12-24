#include "web/StaticFiles.h"
#include "web/MonitorPage.h"

#include <cctype>
#include <filesystem>
#include <fstream>

namespace arena::web {

namespace {
constexpr std::size_t kMaxPathLen = 256;
constexpr std::size_t kMaxFileBytes = 8 * 1024 * 1024;

bool readWhole(const std::string& file, std::string& out) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    std::streamoff n = in.tellg();
    if (n < 0 || (std::size_t)n > kMaxFileBytes) return false;
    out.resize((std::size_t)n);
    in.seekg(0, std::ios::beg);
    return n == 0 || static_cast<bool>(in.read(&out[0], n));
}
} // namespace

bool safeRelativePath(const std::string& urlPath, std::string& rel) {
    rel.clear();
    if (urlPath.size() < 2 || urlPath.size() > kMaxPathLen) return false;
    if (urlPath.front() != '/' || urlPath.back() == '/') return false;
    std::size_t i = 1;
    while (i < urlPath.size()) {
        std::size_t j = urlPath.find('/', i);
        if (j == std::string::npos) j = urlPath.size();
        if (j == i) return false;                 // empty segment ("//")
        if (urlPath[i] == '.') return false;      // ".", ".." and hidden files
        for (std::size_t k = i; k < j; ++k) {
            unsigned char ch = (unsigned char)urlPath[k];
            if (!(std::isalnum(ch) || ch == '.' || ch == '_' || ch == '-')) return false;
        }
        if (!rel.empty()) rel += '/';
        rel.append(urlPath, i, j - i);
        i = j + 1;
    }
    return !rel.empty();
}

const char* contentTypeFor(const std::string& path) {
    std::string ext;
    auto dot = path.find_last_of('.');
    if (dot != std::string::npos) {
        ext = path.substr(dot + 1);
        for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
    }
    if (ext == "html" || ext == "htm") return "text/html; charset=utf-8";
    if (ext == "css")                  return "text/css; charset=utf-8";
    if (ext == "js" || ext == "mjs")   return "application/javascript; charset=utf-8";
    if (ext == "json" || ext == "map") return "application/json";
    if (ext == "svg")                  return "image/svg+xml";
    if (ext == "png")                  return "image/png";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "gif")                  return "image/gif";
    if (ext == "webp")                 return "image/webp";
    if (ext == "ico")                  return "image/x-icon";
    if (ext == "woff")                 return "font/woff";
    if (ext == "woff2")                return "font/woff2";
    if (ext == "ttf")                  return "font/ttf";
    if (ext == "txt" || ext == "md")   return "text/plain; charset=utf-8";
    return "application/octet-stream";
}

bool serveStatic(const std::string& webRoot, const std::string& urlPath, HttpResponse& out) {
    if (webRoot.empty()) return false;
    std::string rel;
    if (!safeRelativePath(urlPath, rel)) return false;
    std::string file = webRoot;
    if (file.back() != '/' && file.back() != '\\') file += '/';
    file += rel;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) return false;
    std::string body;
    if (!readWhole(file, body)) return false;
    out.status = 200;
    out.contentType = contentTypeFor(rel);
    out.body = std::move(body);
    return true;
}

HttpResponse monitorPageResponse(const std::string& webRoot) {
    HttpResponse r;
    if (serveStatic(webRoot, "/monitor.html", r)) return r;
    r.status = 200;
    r.contentType = "text/html; charset=utf-8";
    r.body.assign(monitorHtml(), monitorHtmlSize());
    return r;
}

} // namespace arena::web
