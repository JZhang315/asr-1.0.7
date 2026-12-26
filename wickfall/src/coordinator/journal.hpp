#pragma once
#include <fstream>
#include <functional>
#include <string>

#include "net/json_fields.hpp"

namespace wf {

// An append-only file of JSON lines. Whoever keeps one reads it at startup, writes it anew in
// short form, and from then on adds a line for every change. Flushed per line, so it survives
// a crash of this process; Backup sees to it that it soon survives one of the machine, too.
class Journal {
 public:
  Journal(std::string path, std::string what);  // empty path: nothing is ever written

  void read(const std::function<void(const json::object&)>& line);
  using Write = std::function<void(const json::object&)>;
  void rewrite(const std::function<void(const Write&)>& everything);  // and opens it for append()
  void append(const json::object& line);

 private:
  std::string path_;
  std::string what_;  // for messages
  std::ofstream out_;
};

}  // namespace wf
