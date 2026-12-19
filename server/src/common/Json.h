#pragma once
#include <boost/json.hpp>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace vc {
namespace json = boost::json;

// Thrown by request handlers; converted to {"ok":false,"err":code,"msg":msg}.
struct ApiError : std::runtime_error {
    std::string code;
    ApiError(std::string c, const std::string& m = {}) : std::runtime_error(m.empty() ? c : m), code(std::move(c)) {}
};

namespace ju {
inline const json::value* find(const json::object& o, std::string_view k) {
    auto it = o.find(k);
    return it == o.end() ? nullptr : &it->value();
}
inline bool has(const json::object& o, std::string_view k) { auto v = find(o, k); return v && !v->is_null(); }

inline std::string str(const json::object& o, std::string_view k, std::string def = {}) {
    auto v = find(o, k);
    if (!v || !v->is_string()) return def;
    return std::string(v->as_string());
}
inline std::optional<std::string> optStr(const json::object& o, std::string_view k) {
    auto v = find(o, k);
    if (!v || !v->is_string()) return std::nullopt;
    return std::string(v->as_string());
}
inline std::optional<double> optNum(const json::object& o, std::string_view k) {
    auto v = find(o, k);
    if (!v) return std::nullopt;
    if (v->is_int64()) return static_cast<double>(v->as_int64());
    if (v->is_uint64()) return static_cast<double>(v->as_uint64());
    if (v->is_double()) return v->as_double();
    return std::nullopt;
}
inline double num(const json::object& o, std::string_view k, double def = 0) { return optNum(o, k).value_or(def); }
inline std::optional<int64_t> optInt(const json::object& o, std::string_view k) {
    auto v = find(o, k);
    if (!v) return std::nullopt;
    if (v->is_int64()) return v->as_int64();
    if (v->is_uint64()) return static_cast<int64_t>(v->as_uint64());
    if (v->is_double()) return static_cast<int64_t>(v->as_double());
    return std::nullopt;
}
inline int64_t i64(const json::object& o, std::string_view k, int64_t def = 0) { return optInt(o, k).value_or(def); }
inline bool boolean(const json::object& o, std::string_view k, bool def = false) {
    auto v = find(o, k);
    if (!v || !v->is_bool()) return def;
    return v->as_bool();
}
inline const json::object* obj(const json::object& o, std::string_view k) {
    auto v = find(o, k);
    return (v && v->is_object()) ? &v->as_object() : nullptr;
}
inline const json::array* arr(const json::object& o, std::string_view k) {
    auto v = find(o, k);
    return (v && v->is_array()) ? &v->as_array() : nullptr;
}
// Required accessors that throw BAD_REQUEST
inline std::string reqStr(const json::object& o, std::string_view k, size_t minLen = 1, size_t maxLen = 1024) {
    auto v = optStr(o, k);
    if (!v) throw ApiError("BAD_REQUEST", std::string("missing string field '") + std::string(k) + "'");
    if (v->size() < minLen || v->size() > maxLen)
        throw ApiError("BAD_REQUEST", std::string("field '") + std::string(k) + "' has invalid length");
    return *v;
}
inline int64_t reqInt(const json::object& o, std::string_view k, int64_t minV, int64_t maxV) {
    auto v = optInt(o, k);
    if (!v) throw ApiError("BAD_REQUEST", std::string("missing integer field '") + std::string(k) + "'");
    if (*v < minV || *v > maxV) throw ApiError("BAD_REQUEST", std::string("field '") + std::string(k) + "' out of range");
    return *v;
}
inline double reqNum(const json::object& o, std::string_view k) {
    auto v = optNum(o, k);
    if (!v) throw ApiError("BAD_REQUEST", std::string("missing number field '") + std::string(k) + "'");
    return *v;
}
inline bool reqBool(const json::object& o, std::string_view k) {
    auto v = find(o, k);
    if (!v || !v->is_bool()) throw ApiError("BAD_REQUEST", std::string("missing bool field '") + std::string(k) + "'");
    return v->as_bool();
}
inline json::value nullable(const std::string& s) { return s.empty() ? json::value(nullptr) : json::value(s); }
} // namespace ju
} // namespace vc
