#pragma once
// banal/asset/AssetHandle.hpp — opaque handle identifying an asset by UUID.
// Spec 04 (UUID handles). Handles are cheap, copyable, and stable across
// renames as long as the sidecar .meta travels with the asset.
#include <banal/asset/UUID.hpp>

namespace banal {

class AssetHandle {
public:
    AssetHandle() = default;
    explicit AssetHandle(UUID uuid) : m_uuid(uuid) {}

    const UUID& GetUUID() const { return m_uuid; }

    // A default-constructed handle is invalid (null UUID).
    bool IsValid() const { return m_uuid.IsValid(); }

    bool operator==(const AssetHandle& o) const { return m_uuid == o.m_uuid; }
    bool operator!=(const AssetHandle& o) const { return m_uuid != o.m_uuid; }
    bool operator<(const AssetHandle& o) const { return m_uuid < o.m_uuid; }

private:
    UUID m_uuid;
};

} // namespace banal

namespace std {
template<> struct hash<banal::AssetHandle> {
    size_t operator()(const banal::AssetHandle& h) const {
        return std::hash<banal::UUID>()(h.GetUUID());
    }
};
} // namespace std