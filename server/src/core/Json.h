// Json.h - small JSON value, parser and writer (no external dependency). Used
// by the player portal: HTTP API bodies, the file backend and reward settings.
// Object members keep their insertion order. Parsing is strict (RFC 8259) and
// rejects invalid UTF-8, so a parsed string can always be stored in utf8mb4.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace arena {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Member = std::pair<std::string, Json>;

    Json() = default;
    Json(bool v) : type_(Type::Bool), bool_(v) {}
    Json(int v) : Json((int64_t)v) {}
    Json(unsigned v) : Json((int64_t)v) {}
    Json(int64_t v) : type_(Type::Number), isInt_(true), int_(v) {}
    Json(uint64_t v) : Json((int64_t)v) {}
    Json(double v) : type_(Type::Number), dbl_(v) {}
    Json(const char* v) : type_(Type::String), str_(v) {}
    Json(std::string v) : type_(Type::String), str_(std::move(v)) {}

    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    // A whole number that fits int64 (3 and 3.0 qualify, 3.5 does not).
    bool isInteger() const;
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    // Lenient accessors: the default is returned when the type does not match.
    bool asBool(bool def = false) const { return isBool() ? bool_ : def; }
    int64_t asInt(int64_t def = 0) const;
    double asDouble(double def = 0) const;
    const std::string& asString() const;                      // "" when not a string

    // ---- arrays
    size_t size() const { return type_ == Type::Object ? members_.size() : items_.size(); }
    const std::vector<Json>& items() const { return items_; }
    Json& push(Json v) { type_ = Type::Array; items_.push_back(std::move(v)); return *this; }

    // ---- objects
    const std::vector<Member>& members() const { return members_; }
    const Json* find(const std::string& key) const;           // nullptr when absent
    const Json& operator[](const std::string& key) const;     // null value when absent
    bool has(const std::string& key) const { return find(key) != nullptr; }
    Json& set(const std::string& key, Json v);                // replaces an existing member; chainable

    std::string dump() const;

    // Returns false with a message (including the byte offset) on malformed input.
    static bool parse(const std::string& text, Json& out, std::string* err = nullptr);

private:
    void write(std::string& out) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    bool isInt_ = false;
    int64_t int_ = 0;
    double dbl_ = 0;
    std::string str_;
    std::vector<Json> items_;
    std::vector<Member> members_;
};

bool validUtf8(const std::string& s);
// Number of code points in a valid UTF-8 string.
size_t utf8Length(const std::string& s);

} // namespace arena
