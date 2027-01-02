#include <banal/core/Serialization.hpp>
#include <banal/core/Logging.hpp>

namespace banal {

Json Serialize(const void* obj, const TypeReflection& type) {
    std::map<std::string, Json> fields;
    for (const auto& field : type.fields) {
        fields[field.name] = field.serialize(obj);
    }
    return Json(std::move(fields));
}

void DeserializeInto(void* obj, const TypeReflection& type, const Json& json) {
    if (!json.isObject()) return;
    for (const auto& field : type.fields) {
        if (!json.contains(field.name)) continue;
        field.deserialize(obj, json[field.name]);
    }
}

std::string SerializeToString(const void* obj, const TypeReflection& type) {
    return Serialize(obj, type).dump();
}

} // namespace banal
