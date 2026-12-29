// banal/asset/src/UUID.cpp — random v4 UUID generation and hex formatting.
#include <banal/asset/UUID.hpp>
#include <random>
#include <stdexcept>
#include <sstream>
#include <cstdio>

namespace banal {

namespace {

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    throw std::runtime_error(std::string("UUID: bad hex character '") + c + "'");
}

} // namespace

UUID UUID::CreateRandom() {
    static thread_local std::mt19937_64 rng(std::random_device{}());
    std::uniform_int_distribution<u64> dist;
    UUID uuid;
    u64 a = dist(rng), b = dist(rng);
    for (int i = 0; i < 8; ++i) uuid.m_data[i] = static_cast<u8>(a >> (i * 8));
    for (int i = 0; i < 8; ++i) uuid.m_data[8 + i] = static_cast<u8>(b >> (i * 8));
    // Version 4 + variant 10xx per RFC 4122.
    uuid.m_data[6] = static_cast<u8>((uuid.m_data[6] & 0x0F) | 0x40);
    uuid.m_data[8] = static_cast<u8>((uuid.m_data[8] & 0x3F) | 0x80);
    return uuid;
}

UUID UUID::FromString(const std::string& str) {
    // Accept canonical 8-4-4-4-12 with or without dashes; 32 hex digits.
    std::string hex;
    hex.reserve(32);
    for (char c : str) {
        if (c == '-') continue;
        hex += c;
    }
    if (hex.size() != 32)
        throw std::runtime_error("UUID: expected 32 hex digits, got '" + str + "'");
    UUID uuid;
    for (int i = 0; i < 16; ++i)
        uuid.m_data[i] = static_cast<u8>((HexVal(hex[i * 2]) << 4) | HexVal(hex[i * 2 + 1]));
    return uuid;
}

std::string UUID::ToString() const {
    // 8-4-4-4-12 lowercase hex.
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out += '-';
        out += kHex[m_data[i] >> 4];
        out += kHex[m_data[i] & 0x0F];
    }
    return out;
}

bool UUID::IsValid() const {
    for (u8 b : m_data)
        if (b != 0) return true;
    return false;
}

} // namespace banal

namespace std {

size_t hash<banal::UUID>::operator()(const banal::UUID& uuid) const {
    // FNV-1a over the 16 bytes.
    size_t h = 1469598103934665603ULL;
    for (banal::u8 b : uuid.Bytes()) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

} // namespace std