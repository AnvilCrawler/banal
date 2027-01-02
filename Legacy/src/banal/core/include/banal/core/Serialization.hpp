#pragma once
// banal/core/Serialization.hpp — reflect-based JSON (de)serialization.
// Spec 03 "Serialization: JSON everywhere (scenes, prefabs, materials, .meta,
// project, RPC), versioned with migrations."
//
// Driven entirely by the reflection registry: any BS_REFLECT type serializes
// without per-type code, recursing into nested reflected types.
#include <banal/core/Json.hpp>
#include <banal/core/Reflection.hpp>
#include <string>

namespace banal {

// Serialize a reflected type instance to a JSON object (recursing into nested
// reflected types). Returns null Json if the type isn't registered.
Json Serialize(const void* obj, const TypeReflection& type);

// Deserialize a JSON object into an existing default-constructed instance.
// Unknown fields are skipped; missing fields keep their default values.
void DeserializeInto(void* obj, const TypeReflection& type, const Json& json);

// Serialize to a compact, deterministic string (object keys sorted).
std::string SerializeToString(const void* obj, const TypeReflection& type);

// Create a new instance of the named type and fill it from json. Falls back to
// a default-constructed instance if the type is unknown or json isn't an object.
template<typename T>
T Deserialize(const std::string& typeName, const Json& json) {
    const TypeReflection* rt = ReflectionRegistry::Get().Find(typeName);
    T instance;
    if (rt && rt->size == sizeof(T) && json.isObject()) {
        DeserializeInto(&instance, *rt, json);
    }
    return instance;
}

} // namespace banal
