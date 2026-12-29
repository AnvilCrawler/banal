#include <banal/core/App.hpp>
#include <banal/core/Logging.hpp>
#include <thread>
#include <chrono>

namespace banal {

void LayerStack::Pop(Layer* layer) {
    for (auto it = m_layers.begin(); it != m_layers.end(); ++it) {
        if (*it == layer) {
            m_layers.erase(it);
            return;
        }
    }
}

void LayerStack::OnEvent(const Event& event) {
    // Top-to-bottom so the most recently added layer sees events first.
    for (auto it = m_layers.rbegin(); it != m_layers.rend(); ++it) {
        (*it)->OnEvent(event);
    }
}

void LayerStack::Update(f32 dt) {
    for (Layer* layer : m_layers) {
        layer->Update(dt);
    }
}

Application::Application(std::string name) : m_name(std::move(name)) {
    bs_info("Application '" + m_name + "' constructed");
}

Application::~Application() {
    bs_info("Application '" + m_name + "' destroyed");
}

f32 Application::Step(f32 dt) {
    Clock::Get().Tick(dt);

    Event event;
    while (m_events.Pop(event)) {
        m_layers.OnEvent(event);
    }

    m_layers.Update(dt);
    return dt;
}

void Application::Run() {
    using namespace std::chrono;
    const f32 frameTime = 1.0f / 60.0f; // 60 FPS target
    while (!m_quit) {
        Step(frameTime);
        std::this_thread::sleep_for(milliseconds(static_cast<long>(frameTime * 1000)));
    }
}

} // namespace banal
