// MonitorPage.h - the monitoring web page (Grafana-style dark dashboard)
// served as "/" by every node role. It renders /api/metrics with plain
// Canvas 2D: no external assets, works offline.
//
// The page has ONE source file: server/web/monitor.html. It is delivered in
// two ways:
//   embedded  cmake/EmbedFile.cmake compiles the file into the binary at build
//             time (default; single-file, offline deployment). Edit the html,
//             rebuild, done.
//   separate  with `web_root = <dir>` in server.conf the page (and any
//             css/js/images next to it) is read from that directory on every
//             request, so edits show up on the next browser refresh without a
//             rebuild. See web/StaticFiles.h.
// Layout, palette and panel list follow docs/monitoring-api.md (shared with
// the Qt monitor).
#pragma once

#include <cstddef>

namespace arena::web {

const char* monitorHtml();       // embedded copy, NUL-terminated
std::size_t monitorHtmlSize();   // byte count without the terminator

} // namespace arena::web
