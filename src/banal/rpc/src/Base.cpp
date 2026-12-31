#include <banal/rpc/Base.hpp>

namespace banal::rpc {

const char* CategoryName(Category category) {
    switch (category) {
        case Category::Project: return "project";
        case Category::Scene: return "scene";
        case Category::Entity: return "entity";
        case Category::Component: return "component";
        case Category::Asset: return "asset";
        case Category::Prefab: return "prefab";
        case Category::Script: return "script";
        case Category::Play: return "play";
        case Category::Input: return "input";
        case Category::Screenshot: return "screenshot";
        case Category::Log: return "log";
        case Category::Test: return "test";
        case Category::Export: return "export";
        case Category::Physics: return "physics";
        case Category::Audio: return "audio";
        case Category::Count: return "count";
    }
    return "unknown";
}

Category CategoryFromName(const std::string& name) {
    if (name == "project") return Category::Project;
    if (name == "scene") return Category::Scene;
    if (name == "entity") return Category::Entity;
    if (name == "component") return Category::Component;
    if (name == "asset") return Category::Asset;
    if (name == "prefab") return Category::Prefab;
    if (name == "script") return Category::Script;
    if (name == "play") return Category::Play;
    if (name == "input") return Category::Input;
    if (name == "screenshot") return Category::Screenshot;
    if (name == "log") return Category::Log;
    if (name == "test") return Category::Test;
    if (name == "export") return Category::Export;
    if (name == "physics") return Category::Physics;
    if (name == "audio") return Category::Audio;
    return Category::Count;
}

} // namespace banal::rpc
