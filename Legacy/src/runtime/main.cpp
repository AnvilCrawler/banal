// banalRuntime entry point (spec 01 + M1).
//
// A full runtime creates a window, Vulkan device, scene and game loop. This
// wires the dependency-free core plus the ECS so the libraries link and run
// headless, and serves as the export smoke test target.
//
// `--pak <archive.bpak>` loads the first .banalscene entry cooked into an
// export archive instead of building the built-in demo scene. That is the
// executable's smoke-test path for the M10 export pipeline.
#include <banal/asset/PakPacker.hpp>
#include <banal/core/Core.hpp>
#include <banal/ecs/ECS.hpp>

#include <cstdio>
#include <string>
#include <string_view>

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

// Load the first scene entry cooked into an export archive and advance it.
bool PakSmokeTest(const std::string& pakPath) {
    try {
        const auto entries = PakPacker::Unpack(pakPath);
        constexpr std::string_view suffix = ".banalscene";
        for (const auto& entry : entries) {
            if (entry.name.size() < suffix.size() ||
                entry.name.compare(entry.name.size() - suffix.size(), suffix.size(), suffix) != 0) {
                continue;
            }
            const std::string text(entry.data.begin(), entry.data.end());
            std::string error;
            Ref<ecs::Scene> scene = ecs::SceneSerializer::LoadFromString(text, &error);
            if (!scene) {
                bs_error("banalRuntime pak smoke test FAILED: " + entry.name + ": " + error);
                return false;
            }
            scene->Update(1.0f / 60.0f);
            scene->Update(1.0f / 60.0f);
            bs_info("banalRuntime pak smoke test loaded '" + entry.name + "' with " +
                    std::to_string(scene->GetEntityCount()) + " entities");
            return true;
        }
        bs_error("banalRuntime pak smoke test FAILED: pak contains no .banalscene entry");
        return false;
    } catch (const std::exception& e) {
        bs_error(std::string{"banalRuntime pak smoke test FAILED: "} + e.what());
        return false;
    }
}

} // namespace

int main(int argc, char** argv) {
    std::string pakPath;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--pak") {
            if (i + 1 >= argc) {
                bs_error("banalRuntime: missing value for --pak");
                return 2;
            }
            pakPath = argv[++i];
        } else {
            bs_error("banalRuntime: unknown argument: " + arg);
            return 2;
        }
    }

    bs_info(pakPath.empty() ? "banalRuntime starting" : "banalRuntime starting (pak)");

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

    if (!pakPath.empty()) {
        if (!PakSmokeTest(pakPath)) {
            return 1;
        }
    } else if (!SceneSmokeTest()) {
        return 1;
    }

    bs_info("banalRuntime smoke test passed");
    return 0;
}
