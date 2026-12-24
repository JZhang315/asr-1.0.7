// ByteStream.h - little-endian binary writer/reader shared by every message.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace arena::proto {

class ByteWriter {
public:
    ByteWriter() { buf_.reserve(256); }
    explicit ByteWriter(size_t reserve) { buf_.reserve(reserve); }

    void u8(uint8_t v)   { buf_.push_back(v); }
    void u16(uint16_t v) { buf_.push_back((uint8_t)v); buf_.push_back((uint8_t)(v >> 8)); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) buf_.push_back((uint8_t)(v >> (8 * i))); }
    void u64(uint64_t v) { for (int i = 0; i < 8; ++i) buf_.push_back((uint8_t)(v >> (8 * i))); }
    void i32(int32_t v)  { u32((uint32_t)v); }
    void f32(float v)    { uint32_t u; std::memcpy(&u, &v, 4); u32(u); }
    void str(const std::string& s) {
        size_t n = s.size() > 65535 ? 65535 : s.size();
        u16((uint16_t)n);
        buf_.insert(buf_.end(), s.begin(), s.begin() + (std::ptrdiff_t)n);
    }
    void bytes(const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        buf_.insert(buf_.end(), b, b + n);
    }
    // Patch helpers for length-prefixed sections.
    size_t size() const { return buf_.size(); }
    void patchU16(size_t at, uint16_t v) { buf_[at] = (uint8_t)v; buf_[at + 1] = (uint8_t)(v >> 8); }

    std::vector<uint8_t>& data() { return buf_; }
    const std::vector<uint8_t>& data() const { return buf_; }
    std::vector<uint8_t> take() { return std::move(buf_); }

private:
    std::vector<uint8_t> buf_;
};

class ByteReader {
public:
    ByteReader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    explicit ByteReader(const std::vector<uint8_t>& v) : p_(v.data()), n_(v.size()) {}

    bool ok() const { return ok_; }
    size_t remaining() const { return n_ - pos_; }
    size_t position() const { return pos_; }

    uint8_t  u8()  { uint8_t v = 0; if (need(1)) { v = p_[pos_]; pos_ += 1; } return v; }
    uint16_t u16() { uint16_t v = 0; if (need(2)) { v = (uint16_t)(p_[pos_] | (p_[pos_ + 1] << 8)); pos_ += 2; } return v; }
    uint32_t u32() {
        uint32_t v = 0;
        if (need(4)) { for (int i = 0; i < 4; ++i) v |= (uint32_t)p_[pos_ + i] << (8 * i); pos_ += 4; }
        return v;
    }
    uint64_t u64() {
        uint64_t v = 0;
        if (need(8)) { for (int i = 0; i < 8; ++i) v |= (uint64_t)p_[pos_ + i] << (8 * i); pos_ += 8; }
        return v;
    }
    int32_t i32() { return (int32_t)u32(); }
    float   f32() { uint32_t u = u32(); float f; std::memcpy(&f, &u, 4); return f; }
    std::string str() {
        uint16_t n = u16();
        if (!need(n)) return std::string();
        std::string s((const char*)p_ + pos_, n);
        pos_ += n;
        return s;
    }

private:
    bool need(size_t n) {
        if (!ok_) return false;
        if (pos_ + n > n_) { ok_ = false; return false; }
        return true;
    }
    const uint8_t* p_;
    size_t n_;
    size_t pos_ = 0;
    bool ok_ = true;
};

} // namespace arena::proto
