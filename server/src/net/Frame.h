#pragma once
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>

namespace vc::net {

enum MsgType : uint16_t {
    PING = 1, PONG = 2, CPING = 3, CPONG = 4,
    REQUEST = 10, RESPONSE = 11, EVENT = 12,
    MOVE = 20, SNAPSHOT = 21,
};

// Little-endian writer
class ByteWriter {
public:
    explicit ByteWriter(size_t reserve = 64) { buf_.reserve(reserve); }
    void u8(uint8_t v) { buf_.push_back(static_cast<char>(v)); }
    void u16(uint16_t v) { raw(&v, 2); }
    void u32(uint32_t v) { raw(&v, 4); }
    void u64(uint64_t v) { raw(&v, 8); }
    void f32(float v) { raw(&v, 4); }
    void bytes(std::string_view s) { buf_.append(s.data(), s.size()); }
    void patchU16(size_t off, uint16_t v) { std::memcpy(buf_.data() + off, &v, 2); }
    size_t size() const { return buf_.size(); }
    std::string take() { return std::move(buf_); }
    const std::string& str() const { return buf_; }
private:
    void raw(const void* p, size_t n) {
        // all supported targets (x86-64, ARM64) are little-endian
        buf_.append(static_cast<const char*>(p), n);
    }
    std::string buf_;
};

class ByteReader {
public:
    explicit ByteReader(std::string_view d) : d_(d) {}
    uint8_t u8() { uint8_t v; raw(&v, 1); return v; }
    uint16_t u16() { uint16_t v; raw(&v, 2); return v; }
    uint32_t u32() { uint32_t v; raw(&v, 4); return v; }
    uint64_t u64() { uint64_t v; raw(&v, 8); return v; }
    float f32() { float v; raw(&v, 4); return v; }
    size_t remaining() const { return d_.size() - pos_; }
private:
    void raw(void* p, size_t n) {
        if (pos_ + n > d_.size()) throw std::out_of_range("frame too short");
        std::memcpy(p, d_.data() + pos_, n);
        pos_ += n;
    }
    std::string_view d_;
    size_t pos_ = 0;
};

// Builds a complete frame: u32 len, u16 type, payload
inline std::string makeFrame(uint16_t type, std::string_view payload) {
    std::string f;
    f.resize(6 + payload.size());
    uint32_t len = static_cast<uint32_t>(2 + payload.size());
    std::memcpy(f.data(), &len, 4);
    std::memcpy(f.data() + 4, &type, 2);
    if (!payload.empty()) std::memcpy(f.data() + 6, payload.data(), payload.size());
    return f;
}

} // namespace vc::net
