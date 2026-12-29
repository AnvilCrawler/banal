// banalRuntime entry point (spec 01 + M1).
//
// A full runtime creates a window, Vulkan device, scene and game loop. This
// wires the dependency-free core plus the ECS so the libraries link and run
// headless, and serves as the export smoke test target.
#include <banal/core/Core.hpp>
#include <banal/ecs/ECS.hpp>
#include <cstdio>

using namespace banal;

namespace {

// Build a tiny scene, update it once and save it, so the smoke test exercises
// the same create → update → serialize path a real frame uses (spec 05).
bool SceneSmokeTest() {
    ecs::Scene scene("RuntimeSmoke");
    const ecs::Entity camera = scene.CreateEntity("MainCamera");
    scene.AddComponent<ecs::Camera>(camera);
    const ecs::Entity light = scene.CreateEntity("Sun");
    scene.AddComponent<ecs::DirectionalLight>(light).intensity = 2.0f;
    scene.SetParent(scene.CreateEntity("Child"), camera);
    scene.Update(1.0f / 60.0f);

    const std::string saved = ecs::SceneSerializer::SaveToString(scene);
    std::string error;
    Ref<ecs::Scene> reloaded = ecs::SceneSerializer::LoadFromString(saved, &error);
    const bool ok = reloaded != nullptr && reloaded->GetEntityCount() == 3 &&
                    ecs::SceneSerializer::SaveToString(*reloaded) == saved;
    if (!ok) {
        bs_error("banalRuntime scene smoke test FAILED: " +
                 (error.empty() ? "scene did not round-trip" : error));
    }
    return ok;
}

} // namespace

int main(int /*argc*/, char** /*argv*/) {
    bs_info("banalRuntime starting");

    Application app("banalRuntime");

    // Headless smoke test: run a few frames through the core loop and confirm
    // the clock advances. M4+ attaches the window/renderer/physics here.
    const f32 dt = 1.0f / 60.0f;
    for (int i = 0; i < 3; ++i) {
        app.Step(dt);
    }

    u64 frames = Clock::Get().FrameCount();
    bs_info("banalRuntime smoke test: " + std::to_string(frames) + " frames advanced");

    if (frames != 3) {
        bs_error("banalRuntime smoke test FAILED");
        return 1;
    }

    if (!SceneSmokeTest()) {
        return 1;
    }

    bs_info("banalRuntime smoke test passed");
    return 0;
}
