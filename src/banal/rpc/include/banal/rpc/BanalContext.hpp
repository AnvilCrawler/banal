#pragma once
// banal/rpc/BanalContext.hpp — the shared, headless-capable engine state the
// agent-control commands operate on (spec 11).
//
// A single BanalContext is created once and shared by the JSON-RPC server, the
// CLI and the MCP stdio front-ends. It owns the scene, the play-mode state, the
// log sink, the screenshot store, the injected-input state and the test
// registry. It deliberately does NOT own a renderer or a window: play mode runs
// the ECS update loop, screenshots are captured from whatever backend is
// attached (null under test), and the context is fully usable headless.
#include <banal/rpc/Base.hpp>

#include <banal/asset/AssetManager.hpp>
#include <banal/audio/AudioEngine.hpp>
#include <banal/ecs/Scene.hpp>
#include <banal/export/Export.hpp>
#include <banal/rpc/SceneStore.hpp>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace banal::rpc {

class BanalContext {
public:
    explicit BanalContext(std::string projectName = "banal");

    // --- scene (active scene of the store) ----------------------------------
    ecs::Scene& Scene() { return m_scenes.ActiveScene(); }
    const ecs::Scene& Scene() const { return m_scenes.ActiveScene(); }
    const std::string& SceneName() const { return m_scenes.Active(); }
    SceneStore& Scenes() { return m_scenes; }
    const SceneStore& Scenes() const { return m_scenes; }

    // --- project ------------------------------------------------------------
    const std::string& ProjectName() const { return m_projectName; }
    const std::string& ProjectPath() const { return m_projectPath; }
    void SetProjectPath(const std::string& path) { m_projectPath = path; }
    // Project-level settings (name, version, start scene, ...). Free-form Json
    // owned by the control plane; project.settings_get/set read and merge it.
    Json& ProjectSettings() { return m_projectSettings; }
    const Json& ProjectSettings() const { return m_projectSettings; }
    // Dirty flag: set by mutating commands, cleared by project.save/load.
    void MarkDirty() { m_dirty = true; }
    void SetDirty(bool dirty) { m_dirty = dirty; }
    bool IsDirty() const { return m_dirty; }

    // --- subsystems -----------------------------------------------------------
    // The project's asset manager, rooted at <projectPath>/Assets (derived
    // data lands under <projectPath>/Assets/Derived). Created on first use;
    // the project path must be set first.
    AssetManager& Assets();
    // The audio engine, created on first use with the null backend so no real
    // device is ever opened under test/headless.
    audio::AudioEngine& Audio();
    // Attach the scripting, physics and audio systems to a scene if missing.
    // The default scene gets them at construction; scenes created through
    // CreateScene and scenes loaded over an existing one get them here too.
    void EnsureSceneSystems(ecs::Scene& scene);
    // Create a named scene in the store and wire its subsystem systems.
    ecs::Scene& CreateScene(const std::string& name);

    // --- play mode (spec 10: play works on a scene copy; here we drive the
    //     live scene's update loop so the control plane is deterministic and
    //     testable without a renderer) --------------------------------------
    struct PlayState {
        bool running = false;
        bool paused = false;
        u64 frame = 0;
        f32 speed = 1.0f;
        f32 fixedTimestep = 1.0f / 60.0f;
    };
    PlayState& Play() { return m_play; }
    const PlayState& Play() const { return m_play; }
    bool IsPlaying() const { return m_play.running; }
    void PlayStart();
    void PlayStop();
    void PlayStep();          // one frame when running & not paused
    void PlayPause();
    void PlayResume();
    void PlaySetSpeed(f32 speed);

    // --- injected input (spec 11 input injection) ---------------------------
    // Records the last injected state so play mode / scripts can read it.
    struct InputState {
        std::vector<std::string> keysDown;   // key names currently held
        f32 mouseX = 0.0f;
        f32 mouseY = 0.0f;
        u8 mouseButtons = 0; // bit0 left, bit1 right, bit2 middle
        u64 events = 0;
        std::map<std::string, f32> axes;     // injected analog axis values
    };
    InputState& Input() { return m_input; }
    const InputState& Input() const { return m_input; }
    void InjectKey(const std::string& key, bool down);
    void InjectMouse(f32 x, f32 y, u8 button, bool down);
    void InjectAxis(const std::string& axis, f32 value);
    // Action bindings: an action maps to at most one key and one axis.
    struct ActionBinding {
        std::string key;
        std::string axis;
    };
    void BindAction(const std::string& action, const std::string& key,
                    const std::string& axis);
    void UnbindAction(const std::string& action);
    const std::map<std::string, ActionBinding>& Actions() const { return m_actions; }

    // --- screenshots --------------------------------------------------------
    struct Screenshot {
        std::string name;
        std::string format = "png";
        i32 width = 0;
        i32 height = 0;
        std::string path;   // file written to (null backend: a solid buffer)
        u64 timestamp = 0;
    };
    void AddScreenshot(const Screenshot& shot);
    std::vector<Screenshot> Screenshots() const;
    const Screenshot* FindScreenshot(const std::string& name) const;
    bool RemoveScreenshot(const std::string& name);
    void ClearScreenshots();

    // --- export ---------------------------------------------------------------
    // Export configuration (persisted across commands) and the result of the
    // last export.project run.
    struct ExportConfig {
        std::string outputDir;               // empty = <projectPath>/Export
        std::string gameName = "banalGame";
        std::string engineVersion = "0.0.1";
        std::string runtimePath;             // empty = do not copy a runtime
        bool runSmokeTest = false;
    };
    ExportConfig& Export() { return m_exportConfig; }
    const ExportConfig& Export() const { return m_exportConfig; }
    export_::ExportResult& LastExport() { return m_lastExport; }
    const export_::ExportResult* TryLastExport() const {
        return m_hasLastExport ? &m_lastExport : nullptr;
    }
    void SetHasLastExport(bool has) { m_hasLastExport = has; }

    // --- logs (spec 11 logs) ------------------------------------------------
    // The log sink captures every message into a ring buffer so `logs.get`
    // can replay history over RPC. SetSink routes the global logger here.
    void EnableLogCapture(bool enable);
    struct LogEntry {
        LogLevel level;
        std::string message;
        u64 seq;
    };
    std::vector<LogEntry> Logs(LogLevel from = LogLevel::Trace, size_t limit = 256) const;
    void ClearLogs();
    size_t LogCount() const { return m_logRing.size(); }

    // Public log-injection hook: routes a message through the capture ring so
    // `logs.get` can replay it over RPC. Used by tests and external telemetry.
    void Log(LogLevel level, const std::string& message) { RouteLog(level, message); }

    // --- tests (spec 11 tests) ----------------------------------------------
    using TestFn = std::function<CommandResult()>;
    void RegisterTest(const std::string& name, TestFn fn);
    struct TestOutcome {
        std::string name;
        bool passed;
        std::string message;
        u64 durationMicros = 0;
    };
    TestOutcome RunTest(const std::string& name);
    std::vector<std::string> TestNames() const;

private:
    void RouteLog(LogLevel level, const std::string& message);

    std::string m_projectName;
    std::string m_projectPath;
    // Declared before the scene store so they outlive every scene: scenes hold
    // an AudioSystem that references the engine by pointer.
    std::unique_ptr<AssetManager> m_assets;
    std::unique_ptr<audio::AudioEngine> m_audioEngine;
    SceneStore m_scenes;

    Json m_projectSettings;
    bool m_dirty = false;
    ExportConfig m_exportConfig;
    export_::ExportResult m_lastExport;
    bool m_hasLastExport = false;

    PlayState m_play;
    InputState m_input;
    std::map<std::string, ActionBinding> m_actions;

    // Screenshots, keyed by name (last write wins for a given name).
    mutable std::mutex m_mutex;
    std::map<std::string, Screenshot> m_screenshots;

    // Log ring buffer (bounded).
    mutable std::mutex m_logMutex;
    std::vector<LogEntry> m_logRing;
    static constexpr size_t kLogRing = 4096;
    u64 m_logSeq = 0;
    bool m_logCapture = false;
    std::function<void(LogLevel, const std::string&)> m_prevSink;

    // Test registry.
    mutable std::mutex m_testMutex;
    std::unordered_map<std::string, TestFn> m_tests;
};

} // namespace banal::rpc
