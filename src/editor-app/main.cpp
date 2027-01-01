// banal/editor-app — the headless editor driver (spec 10, M8).
//
// The real editor renders ImGui panels; this headless build drives the same
// EditorCommandSurface without a display so the command/undo/play-mode surface
// is exercised end to end and can be CI-tested. It returns 0 only when every
// check passes, so a non-zero exit is a real failure, not a swallowed one.
#include <banal/core/Logging.hpp>
#include <banal/core/Memory.hpp>
#include <banal/ecs/ECS.hpp>

#include <banal/editor/Editor.hpp>

#include <cstdio>
#include <map>
#include <string>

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

int main() {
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
    Entity enemy = surface.Scene().GetEntities().back();
    BS_CHECK(surface.Scene().IsAlive(enemy), "Enemy exists");

    BS_CHECK(surface.CanUndo(), "undo available");
    error = surface.Undo();
    BS_CHECK(error == CommandError::None, "undo create Enemy");
    BS_CHECK(!surface.Scene().IsAlive(enemy), "Enemy removed by undo");
    BS_CHECK(surface.CanRedo(), "redo available");
    error = surface.Redo();
    BS_CHECK(error == CommandError::None, "redo create Enemy");
    // Entity handles go stale across destroy/recreate (the engine drops the
    // enitty generation), so re-query the scene and verify the restored entity
    // by name instead of the pre-undo handle.
    bool enemyRestored = false;
    for (Entity e : surface.Scene().GetEntities()) {
        if (const auto* name = surface.Scene().GetComponent<Name>(e);
            name != nullptr && name->value == "Enemy") {
            enemyRestored = true;
            break;
        }
    }
    BS_CHECK(enemyRestored, "Enemy restored by redo");

    // Undo the camera parent change, then redo it. The redone Enemy creation
    // sits on top of the undo stack, so reverse it first to expose SetParent.
    BS_CHECK(surface.Undo() == CommandError::None, "undo redone Enemy");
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

    bs_info("editor-app checks: " + std::to_string(g_checks - g_failures) + "/" +
            std::to_string(g_checks) + " passed");
    if (g_failures == 0) {
        bs_info("editor-app: OK");
        return 0;
    }
    bs_error("editor-app: " + std::to_string(g_failures) + " check(s) failed");
    return 1;
}
