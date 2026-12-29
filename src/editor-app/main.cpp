// banalEditor entry point (spec 10 + M8).
//
// The full editor is an ImGui-docking standalone executable with ImGuizmo, an
// undoable command stack, and JSON-RPC agent control. It must NOT link runtime
// game code. This is a headless-capable stub for M8; the real editor replaces
// the body below.
#include <banal/core/Core.hpp>

using namespace banal;

int main(int /*argc*/, char** /*argv*/) {
    bs_info("banalEditor starting (M8 stub — ImGui/Vulkan editor not yet built)");
    bs_warn("Full editor viewport, inspector and RPC server are pending milestones");
    return 0;
}
