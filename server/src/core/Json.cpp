#include "core/Json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace arena {

namespace {

const Json kNull;
const std::string kEmpty;
constexpr int kMaxDepth = 32;

void writeString(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20 || c == 0x7F) {
                    char b[8];
                    std::snprintf(b, sizeof(b), "\\u%04x", c);
                    out += b;
                } else {
                    out.push_back((char)c);
                }
        }
    }
    out.push_back('"');
}

void appendUtf8(uint32_t cp, std::string& out) {
    if (cp < 0x80) out.push_back((char)cp);
    else if (cp < 0x800) { out.push_back((char)(0xC0 | (cp >> 6))); out.push_back((char)(0x80 | (cp & 0x3F))); }
    else if (cp < 0x10000) {
        out.push_back((char)(0xE0 | (cp >> 12))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (cp >> 18))); out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

class Parser {
public:
    explicit Parser(const std::string& t) : s_(t) {}

    bool run(Json& out, std::string* err) {
        bool ok = value(out, 0);
        if (ok) { ws(); if (i_ != s_.size()) ok = fail("trailing characters"); }
        if (!ok && err) *err = err_ + " at offset " + std::to_string(i_);
        return ok;
    }

private:
    bool fail(const char* what) { if (err_.empty()) err_ = what; return false; }
    void ws() { while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_; }
    bool lit(const char* w) {
        size_t n = std::char_traits<char>::length(w);
        if (s_.compare(i_, n, w) != 0) return fail("invalid literal");
        i_ += n;
        return true;
    }

    bool value(Json& out, int depth) {
        if (depth > kMaxDepth) return fail("nested too deeply");
        ws();
        if (i_ >= s_.size()) return fail("unexpected end");
        switch (s_[i_]) {
            case '{': return object(out, depth);
            case '[': return array(out, depth);
            case '"': { std::string v; if (!string(v)) return false; out = Json(std::move(v)); return true; }
            case 't': if (!lit("true")) return false; out = Json(true); return true;
            case 'f': if (!lit("false")) return false; out = Json(false); return true;
            case 'n': if (!lit("null")) return false; out = Json(); return true;
            default:  return number(out);
        }
    }

    bool object(Json& out, int depth) {
        out = Json::object();
        ++i_;
        ws();
        if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
        for (;;) {
            ws();
            if (i_ >= s_.size() || s_[i_] != '"') return fail("expected a member name");
            std::string key;
            if (!string(key)) return false;
            ws();
            if (i_ >= s_.size() || s_[i_] != ':') return fail("expected ':'");
            ++i_;
            Json v;
            if (!value(v, depth + 1)) return false;
            out.set(key, std::move(v));
            ws();
            if (i_ >= s_.size()) return fail("unexpected end");
            if (s_[i_] == ',') { ++i_; continue; }
            if (s_[i_] == '}') { ++i_; return true; }
            return fail("expected ',' or '}'");
        }
    }

    bool array(Json& out, int depth) {
        out = Json::array();
        ++i_;
        ws();
        if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
        for (;;) {
            Json v;
            if (!value(v, depth + 1)) return false;
            out.push(std::move(v));
            ws();
            if (i_ >= s_.size()) return fail("unexpected end");
            if (s_[i_] == ',') { ++i_; continue; }
            if (s_[i_] == ']') { ++i_; return true; }
            return fail("expected ',' or ']'");
        }
    }

    bool hex4(uint32_t& v) {
        if (i_ + 4 > s_.size()) return fail("bad \\u escape");
        v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s_[i_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
            else return fail("bad \\u escape");
        }
        return true;
    }

    bool string(std::string& out) {
        ++i_;   // opening quote
        for (;;) {
            if (i_ >= s_.size()) return fail("unterminated string");
            unsigned char c = (unsigned char)s_[i_++];
            if (c == '"') break;
            if (c < 0x20) return fail("control character in string");
            if (c != '\\') { out.push_back((char)c); continue; }
            if (i_ >= s_.size()) return fail("unterminated string");
            char e = s_[i_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        uint32_t lo;
                        if (s_.compare(i_, 2, "\\u") != 0) return fail("unpaired surrogate");
                        i_ += 2;
                        if (!hex4(lo)) return false;
                        if (lo < 0xDC00 || lo > 0xDFFF) return fail("unpaired surrogate");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return fail("unpaired surrogate");
                    }
                    appendUtf8(cp, out);
                    break;
                }
                default: return fail("bad escape");
            }
        }
        if (!validUtf8(out)) return fail("invalid UTF-8");
        return true;
    }

    bool number(Json& out) {
        size_t a = i_;
        bool integral = true;
        auto digits = [&] { size_t b = i_; while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_; return i_ > b; };
        if (i_ < s_.size() && s_[i_] == '-') ++i_;
        if (i_ < s_.size() && s_[i_] == '0') ++i_;
        else if (!digits()) return fail("unexpected character");
        if (i_ < s_.size() && s_[i_] == '.') { integral = false; ++i_; if (!digits()) return fail("bad number"); }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            integral = false; ++i_;
            if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) ++i_;
            if (!digits()) return fail("bad number");
        }
        std::string t = s_.substr(a, i_ - a);
        if (integral) {
            try { out = Json((int64_t)std::stoll(t)); return true; } catch (...) { /* out of range: keep it as a double */ }
        }
        double d = std::strtod(t.c_str(), nullptr);
        if (!std::isfinite(d)) return fail("number out of range");
        out = Json(d);
        return true;
    }

    const std::string& s_;
    size_t i_ = 0;
    std::string err_;
};

} // namespace

bool Json::isInteger() const {
    if (type_ != Type::Number) return false;
    return isInt_ || (std::floor(dbl_) == dbl_ && std::fabs(dbl_) < 9.0e15);
}
int64_t Json::asInt(int64_t def) const {
    if (type_ != Type::Number) return def;
    if (isInt_) return int_;
    return std::fabs(dbl_) < 9.0e15 ? (int64_t)dbl_ : def;
}
double Json::asDouble(double def) const {
    if (type_ != Type::Number) return def;
    return isInt_ ? (double)int_ : dbl_;
}
const std::string& Json::asString() const { return type_ == Type::String ? str_ : kEmpty; }

const Json* Json::find(const std::string& key) const {
    for (const auto& m : members_) if (m.first == key) return &m.second;
    return nullptr;
}
const Json& Json::operator[](const std::string& key) const {
    const Json* j = find(key);
    return j ? *j : kNull;
}
Json& Json::set(const std::string& key, Json v) {
    type_ = Type::Object;
    for (auto& m : members_) if (m.first == key) { m.second = std::move(v); return *this; }
    members_.emplace_back(key, std::move(v));
    return *this;
}

void Json::write(std::string& out) const {
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += bool_ ? "true" : "false"; break;
        case Type::Number:
            if (isInt_) out += std::to_string(int_);
            else if (!std::isfinite(dbl_)) out += "null";
            else { char b[40]; std::snprintf(b, sizeof(b), "%.15g", dbl_); out += b; }
            break;
        case Type::String: writeString(str_, out); break;
        case Type::Array: {
            out.push_back('[');
            bool first = true;
            for (const auto& i : items_) { if (!first) out.push_back(','); first = false; i.write(out); }
            out.push_back(']');
            break;
        }
        case Type::Object: {
            out.push_back('{');
            bool first = true;
            for (const auto& m : members_) {
                if (!first) out.push_back(',');
                first = false;
                writeString(m.first, out);
                out.push_back(':');
                m.second.write(out);
            }
            out.push_back('}');
            break;
        }
    }
}

std::string Json::dump() const {
    std::string s;
    write(s);
    return s;
}

bool Json::parse(const std::string& text, Json& out, std::string* err) { return Parser(text).run(out, err); }

bool validUtf8(const std::string& s) {
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        size_t len;
        uint32_t cp;
        if (c < 0x80) { ++i; continue; }
        if (c >= 0xC2 && c <= 0xDF) { len = 2; cp = c & 0x1Fu; }
        else if (c >= 0xE0 && c <= 0xEF) { len = 3; cp = c & 0x0Fu; }
        else if (c >= 0xF0 && c <= 0xF4) { len = 4; cp = c & 0x07u; }
        else return false;
        if (i + len > n) return false;
        for (size_t k = 1; k < len; ++k) {
            unsigned char d = (unsigned char)s[i + k];
            if ((d & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (d & 0x3Fu);
        }
        if ((len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += len;
    }
    return true;
}

size_t utf8Length(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
    return n;
}

} // namespace arena
