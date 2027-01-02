#pragma once
// banal/core/App.hpp — app / layer / event loop.
// Spec 03 (app/layer/event) + 01 (main loop and threads, headless capable).
#include <banal/core/Event.hpp>
#include <banal/core/Time.hpp>
#include <memory>
#include <vector>
#include <string>

namespace banal {

// A unit of behaviour that reacts to events and updates each frame.
class Layer {
public:
    explicit Layer(std::string name) : m_name(std::move(name)) {}
    virtual ~Layer() = default;
    virtual void OnEvent(const Event&) {}
    virtual void Update(f32) {}
    const std::string& Name() const { return m_name; }

private:
    std::string m_name;
};

// FIFO layer stack, updated bottom-to-top, events top-to-bottom (Hazel style).
class LayerStack {
public:
    void Push(Layer* layer) { m_layers.push_back(layer); }
    void PushBefore(Layer* layer) { m_layers.insert(m_layers.begin(), layer); }
    void Pop(Layer* layer);
    void OnEvent(const Event& event);
    void Update(f32 dt);
    const std::vector<Layer*>& Layers() const { return m_layers; }

private:
    std::vector<Layer*> m_layers;
};

// The application. Drives the clock, dispatches events to layers, and updates.
// Step() runs one frame and is what tests drive; Run() loops until ShouldQuit().
class Application {
public:
    explicit Application(std::string name);
    ~Application();

    void PushLayer(Layer* layer) { m_layers.Push(layer); }
    void PushEvent(Event e) { m_events.Push(std::move(e)); }

    bool ShouldQuit() const { return m_quit; }
    void Quit() { m_quit = true; }

    // One frame: drain events through the layer stack, then update. Returns the
    // frame's delta time.
    f32 Step(f32 dt);

    // Main loop. In a headless build the loop is driven by an external clock;
    // here it sleeps to the target frame rate until Quit() is called.
    void Run();

private:
    std::string m_name;
    LayerStack m_layers;
    EventQueue m_events;
    bool m_quit = false;
};

} // namespace banal
