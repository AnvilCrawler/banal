#pragma once
// banal/asset/UUID.hpp — 128-bit UUID (random v4) used for asset handles.
// Spec 04 (UUID handles). Style: Hazel (PascalCase types, m_ members, Allman).
#include <banal/core/Base.hpp>
#include <array>
#include <string>
#include <functional>

namespace banal {

class UUID {
public:
    UUID() { m_data.fill(0); }

    // Random (v4) UUID from std::random_device.
    static UUID CreateRandom();

    // Parse the canonical 8-4-4-4-12 hex form. Throws std::runtime_error
    // on malformed input.
    static UUID FromString(const std::string& str);

    std::string ToString() const;

    // True unless every byte is zero (the default-constructed "null" UUID).
    bool IsValid() const;

    const u8* Data() const { return m_data.data(); }
    const std::array<u8, 16>& Bytes() const { return m_data; }

    bool operator==(const UUID& o) const { return m_data == o.m_data; }
    bool operator!=(const UUID& o) const { return !(*this == o); }
    bool operator<(const UUID& o) const { return m_data < o.m_data; }

private:
    std::array<u8, 16> m_data{};
};

} // namespace banal

namespace std {
template<> struct hash<banal::UUID> {
    size_t operator()(const banal::UUID& uuid) const;
};
} // namespace std