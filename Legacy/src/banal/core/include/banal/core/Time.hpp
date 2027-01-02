#pragma once
// banal/core/Time.hpp — fixed-step-friendly clock.
// Spec 03 (time).
#include <banal/core/Base.hpp>

namespace banal {

// Monotonic clock. The app loop calls Tick(dt) each frame; systems read
// DeltaTime / Time / FrameCount.
class Clock {
public:
    static Clock& Get();

    f32 DeltaTime() const { return m_delta; }
    f64 Time() const { return m_time; }
    u64 FrameCount() const { return m_frame; }

    // Advance the clock by dt seconds. Called once per frame by the app loop.
    void Tick(f32 dt) {
        m_delta = dt;
        m_time += static_cast<f64>(dt);
        ++m_frame;
    }

private:
    Clock() = default;
    f32 m_delta = 0.0f;
    f64 m_time = 0.0;
    u64 m_frame = 0;
};

} // namespace banal
