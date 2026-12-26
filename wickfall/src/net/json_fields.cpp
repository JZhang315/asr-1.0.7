#include "net/json_fields.hpp"

#include <cmath>

namespace wf {

std::optional<std::int64_t> getInt(const json::object& o, std::string_view key) {
  const json::value* v = o.if_contains(key);
  if (v == nullptr || !v->is_int64()) return std::nullopt;
  return v->get_int64();
}

std::optional<int> getInt(const json::object& o, std::string_view key, int min, int max) {
  const auto v = getInt(o, key);
  if (!v || *v < min || *v > max) return std::nullopt;
  return static_cast<int>(*v);
}

std::optional<std::string> getString(const json::object& o, std::string_view key, std::size_t maxLength) {
  const json::value* v = o.if_contains(key);
  if (v == nullptr || !v->is_string() || v->get_string().size() > maxLength) return std::nullopt;
  return std::string(v->get_string());
}

std::optional<double> getNumber(const json::object& o, std::string_view key) {
  const json::value* v = o.if_contains(key);
  if (v == nullptr || !v->is_number()) return std::nullopt;
  const double n = v->to_number<double>();
  return std::isfinite(n) && n >= 0 ? std::optional(n) : std::nullopt;
}

bool getBool(const json::object& o, std::string_view key, bool fallback) {
  const json::value* v = o.if_contains(key);
  return v != nullptr && v->is_bool() ? v->get_bool() : fallback;
}

}  // namespace wf
