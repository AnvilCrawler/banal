#pragma once
// banal/ecs/Math.hpp — quaternion + transform composition for the scene graph.
// Spec 05 (hierarchy: a child's world transform is its parent's world transform
// composed with its local transform). Kept here rather than in the core so the
// core stays a dependency-free foundation and the ECS owns scene-graph math.
//
// Quaternion convention: banal::Transform::rotation is a banal::Vec4 stored as
// (x, y, z, w) — identity is (0, 0, 0, 1), which is the value Transform
// default-constructs to and the value every scene file round-trips. The comment
// in core/Transform.hpp says "w-first" while its initializer says (x, y, z, w);
// the initializer wins because it is the observable behaviour, and this file is
// where that choice is written down. If the core flips to w-first, only
// QuaternionFromVec4/QuaternionToVec4 below need to change.
#include <banal/core/Base.hpp>

#include <cmath>

namespace banal::ecs {

inline constexpr f32 kPi = 3.14159265358979323846f;
inline constexpr f32 kHalfPi = kPi * 0.5f;
inline constexpr f32 kTwoPi = kPi * 2.0f;

// Component-wise multiply (Base.hpp has no Vec3 * Vec3).
inline Vec3 Mul(const Vec3& a, const Vec3& b) {
    return {a.x * b.x, a.y * b.y, a.z * b.z};
}

inline f32 Length(const Vec4& q) { return std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); }

inline Vec4 QuaternionIdentity() { return {0.0f, 0.0f, 0.0f, 1.0f}; }

inline Vec4 QuaternionNormalize(const Vec4& q) {
    const f32 len = Length(q);
    if (len <= 0.0f) {
        return QuaternionIdentity();
    }
    const f32 inv = 1.0f / len;
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

// Hamilton product, (x, y, z, w). Rotate(a, b) applies b first, then a.
inline Vec4 QuaternionMultiply(const Vec4& a, const Vec4& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

// Rotate `v` by unit quaternion `q`: v' = v + 2w(q.xyz × v) + 2(q.xyz × (q.xyz × v)).
inline Vec3 QuaternionRotate(const Vec3& v, const Vec4& q) {
    const Vec4 qv = QuaternionNormalize(q);
    const Vec3 t = {qv.x, qv.y, qv.z};
    const Vec3 cross = t.Cross(v);
    const Vec3 twice = {2.0f * cross.x, 2.0f * cross.y, 2.0f * cross.z};
    const Vec3 twice2 = {2.0f * t.Cross(cross).x, 2.0f * t.Cross(cross).y, 2.0f * t.Cross(cross).z};
    return v + twice * qv.w + twice2;
}

// Axis-angle constructor (radians), used by tests and the editor gizmos.
inline Vec4 QuaternionFromAxisAngle(const Vec3& axis, f32 radians) {
    const f32 len = axis.Length();
    if (len <= 0.0f) {
        return QuaternionIdentity();
    }
    const f32 half = radians * 0.5f;
    const f32 s = std::sin(half) / len;
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(half)};
}

// parent * local: the child's local transform expressed in the parent's space.
// Scale is applied to the child's position (a scaled parent scales its
// children's offsets, the convention every node-based scene graph uses).
inline Transform TransformCompose(const Transform& parent, const Transform& local) {
    Transform out;
    const Vec3 scaledPos = Mul(local.position, parent.scale);
    out.position = parent.position + QuaternionRotate(scaledPos, parent.rotation);
    out.rotation = QuaternionNormalize(QuaternionMultiply(parent.rotation, local.rotation));
    out.scale = Mul(parent.scale, local.scale);
    return out;
}

} // namespace banal::ecs
