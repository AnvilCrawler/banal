// banalRuntime entry point (spec 01 + M1).
//
// A full runtime creates a window, Vulkan device, scene and game loop. This
// wires the dependency-free core so the library links and runs headless, and
// serves as the export smoke test target.
#include <banal/core/Core.hpp>
#include <cstdio>

using namespace banal;

int main(int /*argc*/, char** /*argv*/) {
    bs_info("banalRuntime starting");

    Application app("banalRuntime");

    // Headless smoke test: run a few frames through the core loop and confirm
    // the clock advances. M2+ attaches the window/renderer/physics/scene here.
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

    bs_info("banalRuntime smoke test passed");
    return 0;
}
