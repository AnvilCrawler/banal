#include <banal/rpc/BanalContext.hpp>

#include <banal/core/Core.hpp>
#include <banal/audio/AudioSystem.hpp>
#include <banal/physics/PhysicsSystem.hpp>
#include <banal/scripting/ScriptSystem.hpp>

#include <algorithm>
#include <chrono>

namespace banal::rpc {

BanalContext::BanalContext(std::string projectName)
    : m_projectName(std::move(projectName)) {
    m_scenes.Create("Scene");
    // The default scene gets the subsystem systems up front so play mode,
    // physics stepping and script attachment work without extra wiring.
    EnsureSceneSystems(m_scenes.ActiveScene());
    // A self-check test so `tests.run` has a baseline to execute headlessly.
    RegisterTest("smoke", [this]() -> CommandResult {
        if (m_scenes.TryActiveScene() == nullptr) {
            return CommandResult::Fail("no active scene");
        }
        return CommandResult::Ok(Json(std::map<std::string, Json>{{"scene", Json(SceneName())}}));
    });
}

// --- subsystems -------------------------------------------------------------
AssetManager& BanalContext::Assets() {
    if (m_assets == nullptr) {
        if (m_projectPath.empty()) {
            throw std::runtime_error("project path is not set");
        }
        m_assets = std::make_unique<AssetManager>(m_projectPath + "/Assets");
    }
    return *m_assets;
}

audio::AudioEngine& BanalContext::Audio() {
    if (m_audioEngine == nullptr) {
        m_audioEngine = std::make_unique<audio::AudioEngine>();
        audio::AudioEngineConfig config;
        config.nullBackend = true; // never open a real device under test/headless
        m_audioEngine->Init(config);
    }
    return *m_audioEngine;
}

void BanalContext::EnsureSceneSystems(ecs::Scene& scene) {
    if (scene.GetSystem<scripting::ScriptSystem>() == nullptr) {
        scene.AddSystem<scripting::ScriptSystem>();
    }
    if (scene.GetSystem<PhysicsSystem>() == nullptr) {
        scene.AddSystem<PhysicsSystem>();
    }
    if (scene.GetSystem<audio::AudioSystem>() == nullptr) {
        scene.AddSystem<audio::AudioSystem>(Audio());
    }
}

ecs::Scene& BanalContext::CreateScene(const std::string& name) {
    ecs::Scene& scene = m_scenes.Create(name);
    EnsureSceneSystems(scene);
    return scene;
}

// --- play mode ------------------------------------------------------------
void BanalContext::PlayStart() {
    m_play.running = true;
    m_play.paused = false;
    m_play.frame = 0;
    Scene().FlushDeferred();
}
void BanalContext::PlayStop() {
    m_play.running = false;
    m_play.paused = false;
    Scene().FlushDeferred();
}
void BanalContext::PlayStep() {
    if (!m_play.running || m_play.paused) {
        return;
    }
    Scene().Update(m_play.fixedTimestep * m_play.speed);
    ++m_play.frame;
}
void BanalContext::PlayPause() {
    if (m_play.running) {
        m_play.paused = true;
    }
}
void BanalContext::PlayResume() {
    if (m_play.running) {
        m_play.paused = false;
    }
}
void BanalContext::PlaySetSpeed(f32 speed) {
    if (speed < 0.0f) {
        speed = 0.0f;
    }
    m_play.speed = speed;
}

// --- injected input -------------------------------------------------------
void BanalContext::InjectKey(const std::string& key, bool down) {
    ++m_input.events;
    if (down) {
        if (std::find(m_input.keysDown.begin(), m_input.keysDown.end(), key) == m_input.keysDown.end()) {
            m_input.keysDown.push_back(key);
        }
    } else {
        m_input.keysDown.erase(
            std::remove(m_input.keysDown.begin(), m_input.keysDown.end(), key),
            m_input.keysDown.end());
    }
}
void BanalContext::InjectMouse(f32 x, f32 y, u8 button, bool down) {
    if (button == 0) {
        m_input.mouseButtons = down ? (m_input.mouseButtons | 1) : (m_input.mouseButtons & ~1u);
    } else if (button == 1) {
        m_input.mouseButtons = down ? (m_input.mouseButtons | 2) : (m_input.mouseButtons & ~2u);
    } else if (button == 2) {
        m_input.mouseButtons = down ? (m_input.mouseButtons | 4) : (m_input.mouseButtons & ~4u);
    }
    m_input.mouseX = x;
    m_input.mouseY = y;
    ++m_input.events;
}
void BanalContext::InjectAxis(const std::string& axis, f32 value) {
    m_input.axes[axis] = value;
    ++m_input.events;
}
void BanalContext::BindAction(const std::string& action, const std::string& key,
                              const std::string& axis) {
    ActionBinding& binding = m_actions[action];
    if (!key.empty()) {
        binding.key = key;
    }
    if (!axis.empty()) {
        binding.axis = axis;
    }
}
void BanalContext::UnbindAction(const std::string& action) {
    m_actions.erase(action);
}

// --- screenshots ----------------------------------------------------------
void BanalContext::AddScreenshot(const Screenshot& shot) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_screenshots[shot.name] = shot;
}
std::vector<BanalContext::Screenshot> BanalContext::Screenshots() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<Screenshot> out;
    out.reserve(m_screenshots.size());
    for (const auto& [name, shot] : m_screenshots) {
        out.push_back(shot);
    }
    return out;
}
const BanalContext::Screenshot* BanalContext::FindScreenshot(const std::string& name) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_screenshots.find(name);
    return it == m_screenshots.end() ? nullptr : &it->second;
}
bool BanalContext::RemoveScreenshot(const std::string& name) {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_screenshots.erase(name) > 0;
}
void BanalContext::ClearScreenshots() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_screenshots.clear();
}

// --- logs -----------------------------------------------------------------
void BanalContext::EnableLogCapture(bool enable) {
    Logger& logger = Logger::Get();
    std::lock_guard<std::mutex> lock(m_logMutex);
    if (enable && !m_logCapture) {
        m_prevSink = logger.GetSink();
        logger.SetSink([this](LogLevel level, const std::string& message) {
            this->RouteLog(level, message);
        });
        m_logCapture = true;
    } else if (!enable && m_logCapture) {
        logger.SetSink(m_prevSink);
        m_prevSink = nullptr;
        m_logCapture = false;
    }
}
void BanalContext::RouteLog(LogLevel level, const std::string& message) {
    std::lock_guard<std::mutex> lock(m_logMutex);
    if (m_logRing.size() >= kLogRing) {
        m_logRing.erase(m_logRing.begin());
    }
    m_logRing.push_back(LogEntry{level, message, m_logSeq++});
}
std::vector<BanalContext::LogEntry> BanalContext::Logs(LogLevel from, size_t limit) const {
    std::lock_guard<std::mutex> lock(m_logMutex);
    std::vector<LogEntry> out;
    size_t start = 0;
    if (m_logRing.size() > static_cast<size_t>(from) + limit) {
        start = m_logRing.size() - static_cast<size_t>(from) - limit;
    }
    for (size_t i = start; i < m_logRing.size(); ++i) {
        if (m_logRing[i].level >= from) {
            out.push_back(m_logRing[i]);
        }
    }
    return out;
}
void BanalContext::ClearLogs() {
    std::lock_guard<std::mutex> lock(m_logMutex);
    m_logRing.clear();
    m_logSeq = 0;
}

// --- tests ----------------------------------------------------------------
void BanalContext::RegisterTest(const std::string& name, TestFn fn) {
    std::lock_guard<std::mutex> lock(m_testMutex);
    m_tests[name] = std::move(fn);
}
BanalContext::TestOutcome BanalContext::RunTest(const std::string& name) {
    TestOutcome outcome;
    outcome.name = name;
    auto start = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(m_testMutex);
        auto it = m_tests.find(name);
        if (it == m_tests.end()) {
            outcome.passed = false;
            outcome.message = "unknown test: " + name;
            return outcome;
        }
        CommandResult result = it->second();
        outcome.passed = result.ok;
        outcome.message = result.message;
    }
    auto end = std::chrono::steady_clock::now();
    outcome.durationMicros =
        std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
    return outcome;
}
std::vector<std::string> BanalContext::TestNames() const {
    std::lock_guard<std::mutex> lock(m_testMutex);
    std::vector<std::string> out;
    out.reserve(m_tests.size());
    for (const auto& [name, fn] : m_tests) {
        (void)fn;
        out.push_back(name);
    }
    return out;
}

} // namespace banal::rpc
