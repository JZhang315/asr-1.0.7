#pragma once
#include <charconv>
#include <concepts>
#include <string>
#include <string_view>

namespace wf {

// Writes JSON text straight into a string. For the few messages that are sent
// constantly; everything else uses Boost.JSON, which is safer to get wrong.
class JsonWriter {
 public:
  explicit JsonWriter(std::size_t expectedSize) { out_.reserve(expectedSize); }

  JsonWriter& beginObject() { return open('{'); }
  JsonWriter& endObject() { return close('}'); }
  JsonWriter& beginArray() { return open('['); }
  JsonWriter& endArray() { return close(']'); }

  JsonWriter& key(std::string_view name) {  // names are ours, so they need no escaping
    separate();
    out_ += '"';
    out_ += name;
    out_ += "\":";
    first_ = true;
    return *this;
  }

  JsonWriter& value(std::integral auto v) {
    separate();
    if constexpr (std::same_as<decltype(v), bool>) {
      out_ += v ? "true" : "false";
    } else {
      char digits[24];
      out_.append(digits, std::to_chars(digits, digits + sizeof digits, v).ptr);
    }
    return *this;
  }
  JsonWriter& value(std::nullptr_t) {
    separate();
    out_ += "null";
    return *this;
  }
  JsonWriter& value(std::string_view text) {
    separate();
    out_ += '"';
    for (const char c : text) {
      if (c == '"' || c == '\\') {
        out_ += '\\';
        out_ += c;
      } else if (static_cast<unsigned char>(c) < 0x20) {
        static constexpr char kHex[] = "0123456789abcdef";
        out_ += "\\u00";
        out_ += kHex[c >> 4];
        out_ += kHex[c & 15];
      } else {
        out_ += c;
      }
    }
    out_ += '"';
    return *this;
  }

  template <class T>
  JsonWriter& field(std::string_view name, T v) {
    return key(name).value(v);
  }

  std::string take() { return std::move(out_); }

 private:
  void separate() {
    if (!first_) out_ += ',';
    first_ = false;
  }
  JsonWriter& open(char bracket) {
    separate();
    out_ += bracket;
    first_ = true;
    return *this;
  }
  JsonWriter& close(char bracket) {
    out_ += bracket;
    first_ = false;
    return *this;
  }

  std::string out_;
  bool first_ = true;  // nothing before the next item that needs a comma
};

}  // namespace wf
