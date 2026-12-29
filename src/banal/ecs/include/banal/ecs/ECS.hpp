#pragma once
// banal/ecs/ECS.hpp — umbrella include for gameplay and engine code (spec 05).
//
// Include this rather than the individual headers when you want the whole ECS.
// Nothing here exposes EnTT: only Scene.hpp includes <entt/entt.hpp>, and the
// only way to reach the raw registry is Scene::GetRegistry(), which engine
// subsystems (renderer, physics, scripting) may use and gameplay code must not.
#include <banal/ecs/ComponentRegistry.hpp>
#include <banal/ecs/Components.hpp>
#include <banal/ecs/Entity.hpp>
#include <banal/ecs/FileUtil.hpp>
#include <banal/ecs/Math.hpp>
#include <banal/ecs/Prefab.hpp>
#include <banal/ecs/Scene.hpp>
#include <banal/ecs/SceneSerializer.hpp>
#include <banal/ecs/System.hpp>
