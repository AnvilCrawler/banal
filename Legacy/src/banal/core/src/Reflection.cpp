#include <banal/core/Reflection.hpp>
#include <banal/core/Transform.hpp>
#include <banal/core/Logging.hpp>

namespace banal {

ReflectionRegistry& ReflectionRegistry::Get() {
    static ReflectionRegistry instance;
    return instance;
}

void ReflectionRegistry::Register(const TypeReflection& type) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_types.find(type.name) != m_types.end()) {
        bs_warn("Reflection: duplicate registration for '" + type.name + "' ignored");
        return;
    }
    m_types[type.name] = type;
}

const TypeReflection* ReflectionRegistry::Find(const std::string& name) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_types.find(name);
    return it == m_types.end() ? nullptr : &it->second;
}

} // namespace banal

// ---------------------------------------------------------------------------
// Reflection registrations. Per the design, registration happens in exactly
// one translation unit. These cover the core math types plus a Transform,
// which the serialization tests exercise (including a nested reflected type).
// ---------------------------------------------------------------------------
namespace banal {

BS_REFLECT(Vec2, x, y)
BS_REFLECT(Vec3, x, y, z)
BS_REFLECT(Vec4, x, y, z, w)
BS_REFLECT(IntVec2, x, y)
BS_REFLECT(Color, r, g, b, a)

// Transform is declared in Transform.hpp (shared with the ECS layer) and
// registered here, in the single registration TU.
BS_REFLECT(Transform, position, rotation, scale)

} // namespace banal
