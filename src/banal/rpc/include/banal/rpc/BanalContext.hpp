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

#include <banal/ecs/Scene.hpp>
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
    };
    InputState& Input() { return m_input; }
    const InputState& Input() const { return m_input; }
    void InjectKey(const std::string& key, bool down);
    void InjectMouse(f32 x, f32 y, u8 button, bool down);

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
    SceneStore m_scenes;

    PlayState m_play;
    InputState m_input;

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
