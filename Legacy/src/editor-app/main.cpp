// banal/editor-app — the editor driver (spec 10, M8 + M14).
//
// Without flags this is the headless editor driver: it drives the same
// EditorCommandSurface without a display so the command/undo/play-mode surface
// is exercised end to end and can be CI-tested. With --ui (builds where
// BS_EDITOR_IMGUI is ON) it additionally opens the ImGui editor host on a real
// GLFW window and renders frames through the ImGui Vulkan backend — M14's
// defect was that nothing ever connected EditorHost to this app, and the host
// forced the invisible null platform, so the editor never drew to a screen.
// It returns 0 only when every check passes, so a non-zero exit is a real
// failure, not a swallowed one.
#include <banal/core/Logging.hpp>
#include <banal/core/Memory.hpp>
#include <banal/ecs/ECS.hpp>

#include <banal/editor/Editor.hpp>

#ifdef BS_EDITOR_IMGUI
#include <banal/editor/EditorHost.hpp>
#include <banal/editor/EditorModel.hpp>
#include <banal/renderer/RendererDevice.hpp>
#endif

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace banal;

// A tiny assertion harness: counts failures and prints a one-line reason.
static int g_failures = 0;
static int g_checks = 0;

#define BS_CHECK(cond, msg)                                                                        \
    do {                                                                                           \
        ++g_checks;                                                                                \
        if (!(cond)) {                                                                             \
            ++g_failures;                                                                          \
            std::string reason = std::string("CHECK FAILED: ") + msg + " (" + __FILE__ + ":" +     \
                                   std::to_string(__LINE__) + ")";                                 \
            bs_error(reason);                                                                      \
        }                                                                                          \
    } while (0)

// Render `frames` ImGui frames through EditorHost (window + Vulkan backend)
// and prove each one lands on pixels. `visible` requests a real-platform
// GLFW window; the null platform is the display-less fallback.
static void RunUiMode(const Ref<banal::ecs::Scene>& scene, int frames, bool visible) {
#ifdef BS_EDITOR_IMGUI
    auto device = banal::rhi::CreateVulkanDevice();
    BS_CHECK(device != nullptr, "--ui requires a Vulkan device");
    if (device == nullptr) return;

    auto model = Ref<banal::editor::EditorModel>::Create(scene);
    banal::editor::EditorHost host(model, /*windowing=*/true, *device, /*visibleWindow=*/visible);
    BS_CHECK(host.Ready(), "editor host ready (" + host.Error() + ")");
    if (!host.Ready()) return;
    BS_CHECK(host.Window() != nullptr, "editor window exists");

    host.RunFrame(1.0 / 60.0);  // backend warm-up frame (font atlas upload)

    for (int frame = 0; frame < frames; ++frame) {
        BS_CHECK(host.RunFrame(1.0 / 60.0), "ImGui frame produces draw data");
        std::vector<std::uint8_t> rgba;
        double mean = 0.0;
        std::uint32_t peak = 0;
        BS_CHECK(host.RenderFrameToPixels(&rgba, &mean, &peak),
                 "frame rasterizes to pixels (" + host.Error() + ")");
        BS_CHECK(peak > 0u, "rendered frame is not black");
        bs_info("editor-app ui frame " + std::to_string(frame + 1) + ": " +
                std::to_string(rgba.size() / 4u) + " px, mean brightness " +
                std::to_string(static_cast<int>(mean)) + ", peak " + std::to_string(peak));
        host.PollEvents();
    }
    bs_info("editor-app ui: window \"" +
            (host.Window() != nullptr ? host.Window()->GetTitle() : std::string("<none>")) +
            "\" drew " + std::to_string(frames) + " frame(s)");
#else
    (void)scene;
    (void)frames;
    (void)visible;
    BS_CHECK(false, "--ui requested but this build has BS_EDITOR_IMGUI=OFF");
#endif
}

int main(int argc, char** argv) {
    int uiFrames = 0;
    bool uiVisible = true;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--ui") {
            uiFrames = 3;
        } else if (arg == "--ui-frames" && i + 1 < argc) {
            uiFrames = std::atoi(argv[++i]);
            if (uiFrames < 1) uiFrames = 1;
        } else if (arg == "--null-platform") {
            uiVisible = false;
        }
    }

    bs_info("banal editor-app: headless editor command/play-mode surface");

    using namespace banal::ecs;
    using namespace banal::editor;

    // --- build a scene and the command surface ------------------------------
    auto scene = Ref<Scene>::Create("EditorDemo");
    EditorCommandSurface surface(scene);

    // --- 1. create entities, components, fields, hierarchy ------------------
    CommandError error = surface.CreateEntity("Player");
    BS_CHECK(error == CommandError::None, "create Player");
    Entity player = surface.Scene().GetEntities()[0];

    error = surface.CreateEntity("Camera");
    BS_CHECK(error == CommandError::None, "create Camera");
    Entity camera = surface.Scene().GetEntities()[1];

    // MeshRenderer is not bundled with every entity, so adding it succeeds.
    error = surface.AddComponent(player, "MeshRenderer");
    BS_CHECK(error == CommandError::None, "add MeshRenderer to Player");

    // Set a Transform field (Transform is bundled with every entity).
    error = surface.SetComponentFieldValue(player, "Transform", "position",
        Json(std::map<std::string, Json>{{"x", Json(0.0f)}, {"y", Json(0.0f)}, {"z", Json(0.0f)}}));
    BS_CHECK(error == CommandError::None, "set Player position");

    // Parent the camera under the player.
    error = surface.SetParent(camera, player);
    BS_CHECK(error == CommandError::None, "parent Camera under Player");
    BS_CHECK(surface.Scene().GetParent(camera) == player, "Camera is child of Player");

    // --- 2. typed errors are reported, never swallowed ----------------------
    // Adding a component the scene does not know about fails with a typed error.
    error = surface.AddComponent(player, "NoSuchComponent");
    BS_CHECK(error == CommandError::ComponentNotFound, "unknown component -> ComponentNotFound");

    // Adding a component that is already present fails.
    error = surface.AddComponent(player, "MeshRenderer");
    BS_CHECK(error == CommandError::ComponentAlreadyPresent,
             "duplicate MeshRenderer -> ComponentAlreadyPresent");

    // Operating on a dead entity fails.
    Entity dead = Entity();
    error = surface.SetEntityName(dead, "Ghost");
    BS_CHECK(error == CommandError::EntityNotFound, "dead entity -> EntityNotFound");

    // The console panel recorded the failures.
    BS_CHECK(surface.Console().CountByLevel(LogLevel::Error) >= 3, "console recorded the typed errors");

    // --- 3. undo / redo -----------------------------------------------------
    error = surface.CreateEntity("Enemy");
    BS_CHECK(error == CommandError::None, "create Enemy");
    // GetEntities() is canonical (ascending id) order: the newest entity is
    // the last, not the first — grabbing [0] here used to grab Player.
    Entity enemy = surface.Scene().GetEntities().back();
    BS_CHECK(surface.Scene().IsAlive(enemy), "Enemy exists");

    BS_CHECK(surface.CanUndo(), "undo available");
    error = surface.Undo();
    BS_CHECK(error == CommandError::None, "undo create Enemy");
    BS_CHECK(!surface.Scene().IsAlive(enemy), "Enemy removed by undo");
    BS_CHECK(surface.CanRedo(), "redo available");
    error = surface.Redo();
    BS_CHECK(error == CommandError::None, "redo create Enemy");
    // Redo re-executes CreateEntity: it allocates a fresh handle, so the old
    // `enemy` handle is stale by design — re-grab the newest entity instead.
    Entity enemyRedone = surface.Scene().GetEntities().back();
    BS_CHECK(surface.Scene().IsAlive(enemyRedone), "redo re-created an entity");
    auto* redoneName = surface.Scene().GetComponent<banal::ecs::Name>(enemyRedone);
    BS_CHECK(redoneName != nullptr && redoneName->value == "Enemy", "redo re-created Enemy");
    // Roll that redo back so the next undo lands on the SetParent command.
    BS_CHECK(surface.Undo() == CommandError::None, "undo the re-created Enemy");

    // Undo the camera parent change, then redo it.
    BS_CHECK(surface.Scene().GetParent(camera) == player, "Camera still parented");
    BS_CHECK(surface.Undo() == CommandError::None, "undo SetParent");
    BS_CHECK(surface.Scene().IsRoot(camera), "Camera is root after undo");
    BS_CHECK(surface.Redo() == CommandError::None, "redo SetParent");
    BS_CHECK(surface.Scene().GetParent(camera) == player, "Camera re-parented after redo");

    // --- 4. selection -------------------------------------------------------
    BS_CHECK(surface.Select(player) == CommandError::None, "select Player");
    BS_CHECK(surface.Select(camera) == CommandError::None, "select Camera");
    BS_CHECK(surface.SelectionSize() == 2, "two entities selected");
    BS_CHECK(surface.IsSelected(player) && surface.IsSelected(camera), "both selected");
    BS_CHECK(surface.Deselect(player) == CommandError::None, "deselect Player");
    BS_CHECK(!surface.IsSelected(player) && surface.IsSelected(camera), "only Camera selected");

    // --- 5. play mode isolation ---------------------------------------------
    // Snapshot the edit scene, then play. Play runs on a clone; the edit scene
    // must be byte-identical afterwards.
    BS_CHECK(surface.StartPlay(), "play mode started");
    BS_CHECK(surface.IsPlaying(), "playing");
    // While playing, edit commands are rejected (not silently ignored).
    BS_CHECK(surface.CreateEntity("WhilePlaying") == CommandError::AlreadyInPlayMode,
             "edit rejected during play");
    // Advance the simulation on the clone.
    surface.PlayFrames(10, 1.0f / 60.0f);
    BS_CHECK(surface.PlayFrameCount() == 10, "play advanced 10 frames");
    surface.StopPlay();
    BS_CHECK(!surface.IsPlaying(), "playing stopped");
    BS_CHECK(surface.PlayIsolationIntact(), "edit scene untouched by play mode");

    // --- 6. panels reflect the edit scene -----------------------------------
    BS_CHECK(surface.Hierarchy().Scene() == &surface.Scene(), "hierarchy bound to scene");
    BS_CHECK(surface.Hierarchy().Roots().size() >= 1, "hierarchy has a root");
    surface.Inspector().Focus(player);
    BS_CHECK(surface.Inspector().HasFocus(), "inspector focused on Player");
    BS_CHECK(surface.Inspector().ComponentNames().size() >= 1, "inspector shows Player components");

    // --- 7. optional interactive UI pass (M14) -------------------------------
    if (uiFrames > 0) {
        if (uiVisible && std::getenv("DISPLAY") == nullptr &&
            std::getenv("WAYLAND_DISPLAY") == nullptr) {
            bs_info("editor-app --ui: no display detected; falling back to the GLFW null platform");
            uiVisible = false;
        }
        RunUiMode(scene, uiFrames, uiVisible);
    }

    bs_info("editor-app checks: " + std::to_string(g_checks - g_failures) + "/" +
            std::to_string(g_checks) + " passed");
    if (g_failures == 0) {
        bs_info("editor-app: OK");
        return 0;
    }
    bs_error("editor-app: " + std::to_string(g_failures) + " check(s) failed");
    return 1;
}
