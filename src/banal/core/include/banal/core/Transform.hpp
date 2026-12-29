#pragma once
// banal/core/Transform.hpp — the scene node transform.
// Spec 03 (core types) / 05 (ECS). Declared in the core so the reflection
// registration (Reflection.cpp), the inspector and the tests all agree on one
// definition; the ECS layer (M2) consumes it rather than redefining it.
#include <banal/core/Base.hpp>

namespace banal {

struct Transform {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f}; // quaternion (w-first)
    Vec3 scale{1.0f, 1.0f, 1.0f};

    constexpr bool operator==(const Transform& o) const {
        return position == o.position && rotation == o.rotation && scale == o.scale;
    }
};

} // namespace banal
