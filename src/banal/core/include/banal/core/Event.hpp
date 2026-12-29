#pragma once
// banal/core/Event.hpp — event types + a minimal thread-safe queue.
// Spec 03 (app/layer/event).
#include <string>
#include <vector>
#include <queue>
#include <any>
#include <mutex>

namespace banal {

enum class EventType {
    WindowClose,
    WindowResize,
    KeyDown,
    KeyUp,
    MouseDown,
    MouseUp,
    Tick,
    Custom
};

struct Event {
    EventType type;
    std::string name;
    std::any data;
    Event() : type(EventType::Custom), name("custom") {}
    Event(EventType t, std::string n = "", std::any d = {})
        : type(t), name(std::move(n)), data(std::move(d)) {}
};

// Minimal thread-safe event queue. The platform layer pushes window/input
// events; the app loop drains them each frame.
class EventQueue {
public:
    void Push(Event e) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.push(std::move(e));
    }
    bool Pop(Event& out) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_queue.empty()) return false;
        out = std::move(m_queue.front());
        m_queue.pop();
        return true;
    }
    size_t Size() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_queue.size();
    }
    void Clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        while (!m_queue.empty()) m_queue.pop();
    }

private:
    mutable std::mutex m_mutex;
    std::queue<Event> m_queue;
};

} // namespace banal
