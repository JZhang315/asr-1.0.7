// PortalApi.h - HTTP side of the player portal: the JSON API under /api, file
// downloads, uploads, and the built React application from portal_web_root.
// The endpoints are documented in docs/portal-api.md.
//
// Access: a session cookie (browsers) or "Authorization: Bearer <token>" (the
// game client). Requests that change something must carry the header
// "X-Arena-Portal: 1" unless they use a bearer token; a foreign web page cannot
// send that header, which together with SameSite cookies stops cross-site
// request forgery.
#pragma once

#include "core/Executor.h"
#include "portal/PortalService.h"
#include "web/HttpServer.h"

#include <string>
#include <vector>

namespace arena::portal {

class PortalApi final : public web::HttpApp {
public:
    PortalApi(PortalService& service, Executor& workers);

    // Creates the upload directory and removes uploads a crash left unfinished.
    bool start(std::string* err);

    web::BodyPolicy admit(const web::HttpRequest& head) override;
    void handle(web::HttpRequest req, Done done) override;

    // Runs one request on the calling thread (used by handle() on a worker, and by tests).
    web::HttpReply process(web::HttpRequest& req);

    static constexpr size_t kMaxImageBytes = 10 * 1024 * 1024;

private:
    struct Ctx;                                       // request + parsed body + session
    web::HttpReply route(Ctx& c);
    web::HttpReply userRoute(Ctx& c);
    web::HttpReply adminRoute(Ctx& c);
    web::HttpReply staticFile(const web::HttpRequest& req);

    web::HttpReply signIn(Ctx& c);
    web::HttpReply signUp(Ctx& c);
    web::HttpReply me(Ctx& c);
    web::HttpReply home(Ctx& c);
    web::HttpReply downloadFile(Ctx& c, const StoredFile& f, bool attachment);
    web::HttpReply adminAccounts(Ctx& c);
    web::HttpReply adminFiles(Ctx& c);
    web::HttpReply adminStats(Ctx& c);

    Json accountJson(const db::AccountRecord& a, const Profile& p, const std::string& presence) const;
    std::string sessionToken(const web::HttpRequest& req) const;
    std::string filePath(const std::string& diskName) const;

    PortalService& svc_;
    Executor& workers_;
    std::string filesDir_;
    RateLimiter loginFailures_{8, 5 * 60 * 1000};        // per address + user name
    RateLimiter addressFailures_{100, 5 * 60 * 1000};    // per address
    RateLimiter signUps_{20, 60 * 60 * 1000};            // per address
    RateLimiter feedbacks_{10, 60 * 60 * 1000};          // per account
};

// Exposed for tests.
const char* sniffImage(const std::string& firstBytes);   // MIME type, or nullptr when it is no PNG/JPEG/GIF/WebP
int compareVersions(const std::string& a, const std::string& b);   // "1.10.0" > "1.9.3"

} // namespace arena::portal
