#pragma once
// banal/ecs/ComponentRegistry.hpp — the string-addressable view of the ECS
// component set (spec 05 component list, spec 03 "one reflection registry").
//
// Every component is registered once with BS_REFLECT (see src/Reflection.cpp);
// this registry wraps that registration in type-erased operations, so anything
// that only knows a name — the scene file, the inspector, the RPC command set
// and Lua — can add, read, write and remove a component without a C++ type.
// Adding a component to the engine therefore means: define the struct, add one
// BS_REFLECT line, add one RegisterComponent line. No other switch statement
// anywhere.
#include <banal/core/Base.hpp>
#include <banal/core/Json.hpp>
#include <banal/core/Reflection.hpp>
#include <banal/ecs/Entity.hpp>

#include <map>
#include <string>
#include <vector>

namespace banal::ecs {

class Scene;

// Spec 05 fixes the component count at 25; the registry asserts it, so dropping
// or double-registering a component fails a test instead of quietly shipping.
inline constexpr std::size_t kExpectedComponentCount = 25;

// Type-erased operations for one component type. Function pointers rather than
// std::function: they are set once at registration and never rebound.
struct ComponentDescriptor {
    std::string name; // C++ type name == reflection name == scene JSON key

    // Resolved lazily so registration order cannot race the BS_REFLECT static
    // initializers in another translation unit.
    const TypeReflection* (*reflection)() = nullptr;
    void (*attachDefault)(Scene&, Entity) = nullptr;
    void (*attachFromJson)(Scene&, Entity, const Json&) = nullptr;
    bool (*has)(const Scene&, Entity) = nullptr;
    void (*remove)(Scene&, Entity) = nullptr;
    void* (*getRaw)(Scene&, Entity) = nullptr; // for reflection field writes
    const void* (*getRawConst)(const Scene&, Entity) = nullptr; // for display/serialize
    std::size_t (*sizeOf)() = nullptr;
};

class ComponentRegistry {
public:
    // Constructed on first use, which is always after static initialization.
    static ComponentRegistry& Get();

    std::size_t GetCount() const { return m_descriptors.size(); }
    // Sorted (std::map order), so panels and scene files list them identically.
    std::vector<std::string> GetNames() const;
    const ComponentDescriptor* Find(const std::string& name) const;

    bool AttachDefault(Scene& scene, Entity entity, const std::string& name) const;
    bool AttachFromJson(Scene& scene, Entity entity, const std::string& name, const Json& json) const;
    bool Has(const Scene& scene, Entity entity, const std::string& name) const;
    void Remove(Scene& scene, Entity entity, const std::string& name) const;
    void* GetRaw(Scene& scene, Entity entity, const std::string& name) const;
    // Null Json when the component or its reflection is missing.
    Json SerializeComponent(const Scene& scene, Entity entity, const std::string& name) const;
    // Registered names attached to `entity`, in registry (sorted) order.
    std::vector<std::string> FilterAttached(const Scene& scene, Entity entity) const;

private:
    ComponentRegistry();
    ComponentRegistry(const ComponentRegistry&) = delete;
    ComponentRegistry& operator=(const ComponentRegistry&) = delete;

    void Register(const ComponentDescriptor& descriptor);

    std::map<std::string, ComponentDescriptor> m_descriptors;
};

} // namespace banal::ecs
