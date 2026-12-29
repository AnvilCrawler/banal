// banal/ecs/src/Reflection.cpp — the single BS_REFLECT translation unit for the
// ECS layer (spec 03: registration happens in exactly one TU per type).
//
// These 24 registrations plus Transform (registered by the core, since the
// struct lives there) make up the 25 components of spec 05. Every one of them
// is picked up by ComponentRegistry.cpp, which turns the reflection data into
// the string-addressable operations the scene file, inspector, RPC and Lua use.
//
// Scene-level types are registered here too: SceneSettings is stored in the
// scene file and shown in the inspector, so it round-trips through the same
// machinery as a component.
//
// Field types must be ones the core reflection/JSON layer can round-trip:
// arithmetic, bool, enum, std::string, or a nested reflected type
// (Vec2/Vec3/Vec4/Color/Transform). Adding a std::vector field would serialize
// as null, so an array-valued property needs a reflected element type first.
#include <banal/core/Reflection.hpp>
#include <banal/ecs/Components.hpp>
#include <banal/ecs/Scene.hpp>

namespace banal::ecs {

// Identity and lifecycle
BS_REFLECT(Name, value)
BS_REFLECT(Tag, label, layer)
BS_REFLECT(Active, enabled)
BS_REFLECT(PrefabInstance, assetPath, assetUuid, instanceId, isVariant)

// Rendering
BS_REFLECT(Camera, projection, fieldOfViewDegrees, orthographicHalfHeight, nearPlane,
           farPlane, clearColor, clearDepth, hdr, priority)
BS_REFLECT(MeshRenderer, meshUuid, materialUuid, castShadow, receiveShadow, visible, sortingOrder)
BS_REFLECT(SpriteRenderer, textureUuid, color, pixelsPerUnit, flipX, flipY, billboard, sortingOrder)
BS_REFLECT(DirectionalLight, color, intensity, shadowType, cascadeCount, shadowMapSize,
           shadowBias, shadowNormalBias, affectsScene)
BS_REFLECT(PointLight, color, intensity, range, shadowType, shadowMapSize, shadowBias, affectsScene)
BS_REFLECT(SpotLight, color, intensity, range, innerConeDegrees, outerConeDegrees, shadowType,
           shadowMapSize, shadowBias, affectsScene)
BS_REFLECT(Skybox, hdriUuid, intensity, rotationRadians, generateAmbient, drawnAsBackground)
BS_REFLECT(PostProcess, enabled, toneMap, exposure, autoExposure, bloomThreshold, bloomIntensity,
           fxaa, depthOfField, motionBlur, vignette)

// UI
BS_REFLECT(UiCanvas, mode, referenceWidth, referenceHeight, scaleFactor, matchWidthOrHeight,
           sortOrder)
BS_REFLECT(Text, content, fontUuid, pointSize, color, anchor, position, lineSpacing, wordWrap,
           sortIndex)

// Physics
BS_REFLECT(RigidBody, bodyType, mass, linearDamping, angularDamping, useGravity, detectCollisions,
           initialVelocity, initialAngularVelocity, collisionLayer, collisionMask)
BS_REFLECT(Collider, shape, center, size, radius, height, isTrigger, isConvex, friction,
           restitution)
BS_REFLECT(Joint, jointType, connectedBodyUuid, connectedAnchor, autoConfigureConnectedAnchor,
           axis, enableProjection, breakable, breakForce, breakTorque)
BS_REFLECT(CharacterController, radius, height, center, stepHeight, slopeLimitDegrees, skinWidth,
           minMoveDistance, maxDepenetrationSpeed, dropToGround)
BS_REFLECT(TriggerVolume, shape, size, radius, layerMask, oneShot, started)

// Audio
BS_REFLECT(AudioSource, soundUuid, volume, pitch, loop, playOnAwake, minDistance, maxDistance,
           dopplerFactor, groupName)
BS_REFLECT(AudioListener, enabled, volume)
BS_REFLECT(AudioGroup, name, volume, mute, solo, sendVolume, parentGroup)

// Scripting
BS_REFLECT(ScriptComponent, scriptPath, enabled)
BS_REFLECT(ScriptVariables, variablesJson)

// Scene-level
BS_REFLECT(SceneSettings, name, ambientColor, gravity, fixedTimestep, fogDensity, fogEnabled)

// BS_REFLECT registration happens in the static initializers of this file, and a
// static library only contributes the object files whose symbols someone names.
// Nothing outside here references these registrations by symbol, so an unreferenced
// Reflection.cpp would be dropped at link time and every ECS component would
// silently lose its reflection (which is to say: its serialization, inspector
// fields and RPC schema). Naming this function from ComponentRegistry's
// constructor keeps the TU in the link, whatever the linker's dead-code rules are.
void BanalEcsReflectionAnchor() {}

} // namespace banal::ecs
