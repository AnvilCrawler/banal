#pragma once
// banal/scripting (private) — the Lua side of the scripting runtime (spec 09).
//
// Kept as a raw string instead of a .lua asset because it is engine code: it
// must be present before any script is loaded, it is versioned with the C++
// that resumes it, and hot reload of *game* scripts must never be able to
// remove the driver that runs them. Engine-visible names use the `__banal_`
// prefix and are dropped from the sandbox once the engine has grabbed them, so
// script code can neither call nor replace them.
namespace banal::scripting {

inline constexpr const char* kScriptRuntimeSource = R"LUASRC(
-- banal script runtime (spec 09)

-- wait(seconds): parks this entity's coroutine and resumes it once the time has
-- elapsed (spec 09 coroutines). Legal inside update() only, because it yields:
-- outside a coroutine Lua rejects the yield and the engine reports it like any
-- other script error. The engine resumes a coroutine with the frame's delta,
-- and the value lands in whichever yield is pending — the driver's or this
-- one's — so the delta accumulates here without the script tracking time.
function banal.wait(seconds)
    local remaining = tonumber(seconds) or 0.0
    while remaining > 0.0 do
        local dt = coroutine.yield()
        if type(dt) == "number" then
            remaining = remaining - dt
        end
    end
    return true
end

-- The per-entity coroutine driver. One coroutine per entity runs this: it pulls
-- the frame delta from the engine, calls the entity's update *through the class
-- table* and reports script errors instead of dying.
--
-- Looking update up on `self` every frame is what makes hot reload work: the
-- engine swaps the class table behind the shared metatable and the very next
-- frame calls the new function, with the coroutine and the entity's state
-- untouched.
function __banal_driver(self)
    local pendingError = nil
    while true do
        -- The frame boundary is the only yield point, and it carries the previous
        -- frame's error with it. Reporting from a second yield inside the loop body
        -- would cost the entity its next frame: the resume that delivers the report
        -- returns into the loop body instead of into update.
        local dt = coroutine.yield(pendingError)
        pendingError = nil
        if type(dt) ~= "number" then
            dt = 0.0
        end
        local update = self.update
        if update ~= nil then
            local ok, err = pcall(update, self, dt)
            if not ok then
                -- One bad frame must not end the entity: report and keep going.
                pendingError = { __banalError = tostring(err) }
            end
        end
    end
end

-- Wraps every function reachable from the `banal` table so the engine can count
-- what the loaded scripts actually call (spec 09 coverage gate). Entries whose
-- name starts with "__" are runtime internals and stay unwrapped.
function __banal_instrument_api()
    local cover = __banal_cover
    local seen = {}
    local wrapped = 0
    local function walk(t, prefix)
        for key, value in pairs(t) do
            if type(key) == "string" and string.sub(key, 1, 2) ~= "__" then
                local name = prefix .. "." .. key
                if type(value) == "function" then
                    t[key] = function(...)
                        cover(name)
                        return value(...)
                    end
                    wrapped = wrapped + 1
                elseif type(value) == "table" and not seen[value] then
                    seen[value] = true
                    walk(value, name)
                end
            end
        end
    end
    seen[banal] = true
    walk(banal, "banal")
    return wrapped
end
)LUASRC";

} // namespace banal::scripting
