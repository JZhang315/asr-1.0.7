// WebTests.cpp - the embedded monitoring page and the separate (web_root) copy.
#include "TestHarness.h"
#include "web/MonitorPage.h"
#include "web/NodeDashboard.h"
#include "web/StaticFiles.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

using namespace arena::web;

TEST(embedded_monitor_page_is_complete_html) {
    const char* html = monitorHtml();
    std::size_t n = monitorHtmlSize();
    CHECK(n > 10000);
    CHECK_EQ(std::strlen(html), n);                  // NUL-terminated, no NUL inside
    std::string s(html, n);
    CHECK_EQ(s.rfind("<!doctype html>", 0), (std::size_t)0);
    CHECK(s.find("/api/metrics") != std::string::npos);
    CHECK(s.find("</script>") != std::string::npos);
    CHECK(s.find("</html>") != std::string::npos);
}

TEST(static_paths_reject_traversal_and_odd_names) {
    std::string rel;
    CHECK(safeRelativePath("/monitor.html", rel));
    CHECK_EQ(rel, std::string("monitor.html"));
    CHECK(safeRelativePath("/css/site-1.0_min.css", rel));
    CHECK_EQ(rel, std::string("css/site-1.0_min.css"));
    CHECK(!safeRelativePath("/", rel));
    CHECK(!safeRelativePath("", rel));
    CHECK(!safeRelativePath("monitor.html", rel));
    CHECK(!safeRelativePath("/../etc/passwd", rel));
    CHECK(!safeRelativePath("/css/../../etc/passwd", rel));
    CHECK(!safeRelativePath("/./monitor.html", rel));
    CHECK(!safeRelativePath("/.htaccess", rel));
    CHECK(!safeRelativePath("/css//site.css", rel));
    CHECK(!safeRelativePath("/css/", rel));
    CHECK(!safeRelativePath("/c:\\windows\\win.ini", rel));
    CHECK(!safeRelativePath("/a b.css", rel));
    CHECK(!safeRelativePath("/x%2e%2e/y", rel));
    CHECK(!safeRelativePath("/" + std::string(300, 'a'), rel));

    CHECK_EQ(std::string(contentTypeFor("a/b.HTML")), std::string("text/html; charset=utf-8"));
    CHECK_EQ(std::string(contentTypeFor("x.css")), std::string("text/css; charset=utf-8"));
    CHECK_EQ(std::string(contentTypeFor("x.js")), std::string("application/javascript; charset=utf-8"));
    CHECK_EQ(std::string(contentTypeFor("x.png")), std::string("image/png"));
    CHECK_EQ(std::string(contentTypeFor("x.bin")), std::string("application/octet-stream"));
    CHECK_EQ(std::string(contentTypeFor("noext")), std::string("application/octet-stream"));
}

TEST(web_root_serves_files_live_and_falls_back_to_embedded) {
    namespace fs = std::filesystem;
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path dir = fs::temp_directory_path() / ("arena-web-test-" + std::to_string(stamp));
    fs::create_directories(dir / "css");
    { std::ofstream(dir / "monitor.html", std::ios::binary) << "<!doctype html><title>edited</title>"; }
    { std::ofstream(dir / "css" / "x.css", std::ios::binary) << "body{color:red}"; }
    const std::string root = dir.string();

    // "/" -> the disk copy
    HttpResponse page = monitorPageResponse(root);
    CHECK_EQ(page.status, 200);
    CHECK_EQ(page.contentType, std::string("text/html; charset=utf-8"));
    CHECK(page.body.find("edited") != std::string::npos);

    // an asset next to it, with its MIME type
    HttpResponse css;
    CHECK(serveStatic(root, "/css/x.css", css));
    CHECK_EQ(css.body, std::string("body{color:red}"));
    CHECK_EQ(css.contentType, std::string("text/css; charset=utf-8"));

    // missing, forbidden, directory, web_root unset
    HttpResponse none;
    CHECK(!serveStatic(root, "/css/none.css", none));
    CHECK(!serveStatic(root, "/../monitor.html", none));
    CHECK(!serveStatic(root, "/css", none));
    CHECK(!serveStatic("", "/monitor.html", none));

    // through the node router: page from disk, asset 200, unknown 404, api untouched
    auto stats = [] { return std::string("{\"ok\":1}"); };
    CHECK(nodeRoute(root, "/", "", stats, nullptr, nullptr).body.find("edited") != std::string::npos);
    CHECK_EQ(nodeRoute(root, "/css/x.css", "", stats, nullptr, nullptr).status, 200);
    CHECK_EQ(nodeRoute(root, "/nope.css", "", stats, nullptr, nullptr).status, 404);
    CHECK_EQ(nodeRoute(root, "/api/stats", "", stats, nullptr, nullptr).body, std::string("{\"ok\":1}"));

    // live edit: the next request sees the new content, no restart
    { std::ofstream(dir / "monitor.html", std::ios::binary) << "<!doctype html><title>edited twice</title>"; }
    CHECK(monitorPageResponse(root).body.find("edited twice") != std::string::npos);

    // no monitor.html in web_root -> embedded page; web_root unset -> embedded page
    fs::remove(dir / "monitor.html");
    CHECK_EQ(monitorPageResponse(root).body.size(), monitorHtmlSize());
    CHECK_EQ(nodeRoute("", "/", "", stats, nullptr, nullptr).body.size(), monitorHtmlSize());
    CHECK_EQ(nodeRoute("", "/css/x.css", "", stats, nullptr, nullptr).status, 404);

    std::error_code ec;
    fs::remove_all(dir, ec);
}
