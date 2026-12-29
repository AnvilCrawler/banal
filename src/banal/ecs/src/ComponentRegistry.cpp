// banal/ecs/src/ComponentRegistry.cpp — turns the BS_REFLECT registrations into
// name-addressable component operations, and is the one list of the engine's
// components (spec 05).
#include <banal/ecs/ComponentRegistry.hpp>

#include <banal/core/Logging.hpp>
#include <banal/core/Serialization.hpp>
#include <banal/ecs/Components.hpp>
#include <banal/ecs/Scene.hpp>

#include <utility>

namespace banal::ecs {

// Defined in Reflection.cpp; naming it from the constructor below is what forces
// that translation unit into the link (see the comment there).
void BanalEcsReflectionAnchor();

namespace {

// --- the type-erased operations, generated per component type ---------------
// Each helper only ever sees TComponent, which is exactly the knowledge the
// type-erased caller no longer has.

template<typename TComponent>
const TypeReflection* ReflectionOf() {
    // ::g_reflected<T> is set by BS_REFLECT's static initializer; read at call
    // time so cross-TU registration order cannot matter.
    return ::g_reflected<TComponent>;
}

// Registered name per type, so a warning reads "Camera" rather than a mangled
// typeid. MakeDescriptor fills it in when the table is built, which happens
// before anything can attach a component.
template<typename TComponent>
inline const char* s_readableName = "component";

template<typename TComponent>
void AttachDefault(Scene& scene, Entity entity) {
    scene.AddComponent<TComponent>(entity);
}

template<typename TComponent>
void AttachFromJson(Scene& scene, Entity entity, const Json& json) {
    TComponent instance{};
    const TypeReflection* reflection = ReflectionOf<TComponent>();
    if (reflection != nullptr && json.isObject()) {
        DeserializeInto(&instance, *reflection, json);
    } else if (!json.isNull()) {
        bs_warn(std::string("ComponentRegistry: '") + s_readableName<TComponent> +
                "' has no reflection or the JSON is not an object; using defaults");
    }
    scene.AddComponent<TComponent>(entity, instance);
}

template<typename TComponent>
bool Has(const Scene& scene, Entity entity) {
    return scene.HasComponent<TComponent>(entity);
}

template<typename TComponent>
void Remove(Scene& scene, Entity entity) {
    scene.RemoveComponent<TComponent>(entity);
}

template<typename TComponent>
void* GetRaw(Scene& scene, Entity entity) {
    return scene.GetComponent<TComponent>(entity);
}

template<typename TComponent>
const void* GetRawConst(const Scene& scene, Entity entity) {
    return scene.GetComponent<TComponent>(entity);
}

template<typename TComponent>
std::size_t SizeOf() {
    return sizeof(TComponent);
}

template<typename TComponent>
ComponentDescriptor MakeDescriptor(const char* name) {
    s_readableName<TComponent> = name;
    return {
        name,
        &ReflectionOf<TComponent>,
        &AttachDefault<TComponent>,
        &AttachFromJson<TComponent>,
        &Has<TComponent>,
        &Remove<TComponent>,
        &GetRaw<TComponent>,
        &GetRawConst<TComponent>,
        &SizeOf<TComponent>
    };
}

} // namespace

ComponentRegistry::ComponentRegistry() {
    // Forces Reflection.cpp into the link; without it the BS_REFLECT
    // registrations can be dropped and every component below loses its fields.
    BanalEcsReflectionAnchor();

    // Identity and lifecycle (5)
    Register(MakeDescriptor<Transform>("Transform"));
    Register(MakeDescriptor<Name>("Name"));
    Register(MakeDescriptor<Tag>("Tag"));
    Register(MakeDescriptor<Active>("Active"));
    Register(MakeDescriptor<PrefabInstance>("PrefabInstance"));

    // Rendering (8)
    Register(MakeDescriptor<Camera>("Camera"));
    Register(MakeDescriptor<MeshRenderer>("MeshRenderer"));
    Register(MakeDescriptor<SpriteRenderer>("SpriteRenderer"));
    Register(MakeDescriptor<DirectionalLight>("DirectionalLight"));
    Register(MakeDescriptor<PointLight>("PointLight"));
    Register(MakeDescriptor<SpotLight>("SpotLight"));
    Register(MakeDescriptor<Skybox>("Skybox"));
    Register(MakeDescriptor<PostProcess>("PostProcess"));

    // UI (2)
    Register(MakeDescriptor<UiCanvas>("UiCanvas"));
    Register(MakeDescriptor<Text>("Text"));

    // Physics (5)
    Register(MakeDescriptor<RigidBody>("RigidBody"));
    Register(MakeDescriptor<Collider>("Collider"));
    Register(MakeDescriptor<Joint>("Joint"));
    Register(MakeDescriptor<CharacterController>("CharacterController"));
    Register(MakeDescriptor<TriggerVolume>("TriggerVolume"));

    // Audio (3)
    Register(MakeDescriptor<AudioSource>("AudioSource"));
    Register(MakeDescriptor<AudioListener>("AudioListener"));
    Register(MakeDescriptor<AudioGroup>("AudioGroup"));

    // Scripting (2)
    Register(MakeDescriptor<ScriptComponent>("ScriptComponent"));
    Register(MakeDescriptor<ScriptVariables>("ScriptVariables"));

    // Spec 05 fixes the count; a mismatch here is a mistake in the table above,
    // not something to work around.
    if (m_descriptors.size() != kExpectedComponentCount) {
        bs_error("ComponentRegistry: registered " + std::to_string(m_descriptors.size()) +
                 " components, expected " + std::to_string(kExpectedComponentCount));
    }

    // Every component must be reflected: reflection is the single source of
    // serialization, inspector and RPC data (spec 03).
    for (const auto& [name, descriptor] : m_descriptors) {
        const TypeReflection* reflection = descriptor.reflection ? descriptor.reflection() : nullptr;
        if (reflection == nullptr) {
            bs_error("ComponentRegistry: '" + name + "' has no BS_REFLECT registration");
        } else if (reflection->name != name) {
            bs_error("ComponentRegistry: name mismatch for '" + name + "' (reflection says '" +
                     reflection->name + "')");
        } else if (reflection->size != descriptor.sizeOf()) {
            bs_error("ComponentRegistry: size mismatch for '" + name + "'");
        } else if (reflection->fields.empty()) {
            bs_warn("ComponentRegistry: '" + name + "' has no reflected fields");
        }
    }
}

void ComponentRegistry::Register(const ComponentDescriptor& descriptor) {
    if (m_descriptors.find(descriptor.name) != m_descriptors.end()) {
        bs_error("ComponentRegistry: duplicate registration for '" + descriptor.name + "'");
        return;
    }
    m_descriptors[descriptor.name] = descriptor;
}

ComponentRegistry& ComponentRegistry::Get() {
    static ComponentRegistry instance;
    return instance;
}

std::vector<std::string> ComponentRegistry::GetNames() const {
    std::vector<std::string> names;
    names.reserve(m_descriptors.size());
    for (const auto& [name, descriptor] : m_descriptors) {
        names.push_back(name);
    }
    return names;
}

const ComponentDescriptor* ComponentRegistry::Find(const std::string& name) const {
    auto it = m_descriptors.find(name);
    return it == m_descriptors.end() ? nullptr : &it->second;
}

bool ComponentRegistry::AttachDefault(Scene& scene, Entity entity, const std::string& name) const {
    const ComponentDescriptor* descriptor = Find(name);
    if (descriptor == nullptr) {
        bs_warn("ComponentRegistry::AttachDefault: unknown component '" + name + "'");
        return false;
    }
    descriptor->attachDefault(scene, entity);
    return true;
}

bool ComponentRegistry::AttachFromJson(Scene& scene, Entity entity, const std::string& name,
                                       const Json& json) const {
    const ComponentDescriptor* descriptor = Find(name);
    if (descriptor == nullptr) {
        bs_warn("ComponentRegistry::AttachFromJson: unknown component '" + name + "' ignored");
        return false;
    }
    descriptor->attachFromJson(scene, entity, json);
    return true;
}

bool ComponentRegistry::Has(const Scene& scene, Entity entity, const std::string& name) const {
    const ComponentDescriptor* descriptor = Find(name);
    return descriptor != nullptr && descriptor->has(scene, entity);
}

void ComponentRegistry::Remove(Scene& scene, Entity entity, const std::string& name) const {
    const ComponentDescriptor* descriptor = Find(name);
    if (descriptor != nullptr) {
        descriptor->remove(scene, entity);
    }
}

void* ComponentRegistry::GetRaw(Scene& scene, Entity entity, const std::string& name) const {
    const ComponentDescriptor* descriptor = Find(name);
    return descriptor != nullptr ? descriptor->getRaw(scene, entity) : nullptr;
}

Json ComponentRegistry::SerializeComponent(const Scene& scene, Entity entity,
                                           const std::string& name) const {
    const ComponentDescriptor* descriptor = Find(name);
    if (descriptor == nullptr) {
        return Json(nullptr);
    }
    const TypeReflection* reflection = descriptor->reflection();
    const void* instance = descriptor->getRawConst(scene, entity);
    if (reflection == nullptr || instance == nullptr) {
        return Json(nullptr);
    }
    return Serialize(instance, *reflection);
}

std::vector<std::string> ComponentRegistry::FilterAttached(const Scene& scene,
                                                            Entity entity) const {
    std::vector<std::string> attached;
    for (const auto& [name, descriptor] : m_descriptors) {
        if (descriptor.has(scene, entity)) {
            attached.push_back(name);
        }
    }
    return attached;
}

} // namespace banal::ecs
