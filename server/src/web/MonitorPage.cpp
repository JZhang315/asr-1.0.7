#include "web/MonitorPage.h"

namespace arena::web {

// Defined in the generated MonitorPageData.cpp (see server/CMakeLists.txt).
namespace embedded {
extern const unsigned char kMonitorHtmlData[];
extern const std::size_t kMonitorHtmlSize;
} // namespace embedded

const char* monitorHtml() { return reinterpret_cast<const char*>(embedded::kMonitorHtmlData); }
std::size_t monitorHtmlSize() { return embedded::kMonitorHtmlSize; }

} // namespace arena::web
