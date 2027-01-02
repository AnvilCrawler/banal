#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace banal::rpc {
namespace fs = std::filesystem;

// Screenshot commands (spec 11): captured headlessly, without a renderer. The
// writer produces a binary PPM (P6): the frame is filled with the scene's
// ambient colour and every entity with a Transform is plotted as a bright
// pixel at its world position projected onto the XZ plane. The format is
// reported honestly as "ppm" — no PNG claim without a PNG writer.
namespace {

std::string ScreenshotDir(BanalContext& ctx) {
    if (ctx.ProjectPath().empty()) {
        throw std::runtime_error("project path is not set");
    }
    return (fs::path(ctx.ProjectPath()) / "Screenshots").generic_string();
}

u64 NowMicros() {
    return static_cast<u64>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

// Renders the scene into an RGB buffer: ambient background, one bright pixel
// per entity with a Transform (world XZ position mapped into the frame).
std::vector<u8> RenderScene(const ecs::Scene& scene, i32 width, i32 height) {
    std::vector<u8> pixels(static_cast<size_t>(width) * height * 3);
    const Color ambient = scene.GetSettings().ambientColor;
    const u8 r = static_cast<u8>(ambient.r * 255.0f);
    const u8 g = static_cast<u8>(ambient.g * 255.0f);
    const u8 b = static_cast<u8>(ambient.b * 255.0f);
    for (size_t i = 0; i < pixels.size(); i += 3) {
        pixels[i] = r;
        pixels[i + 1] = g;
        pixels[i + 2] = b;
    }
    scene.UpdateWorldTransforms();
    // Plot every entity that has a Transform (world position via the scene cache).
    for (const ecs::Entity& entity : scene.GetEntities()) {
        const ecs::Transform* transform = scene.GetComponent<ecs::Transform>(entity);
        if (transform == nullptr) {
            continue;
        }
        const Vec3 position = scene.GetWorldTransform(entity).position;
        // Map the XZ plane [-10, 10] onto the frame; anything outside is clipped.
        const f32 u = (position.x + 10.0f) / 20.0f;
        const f32 v = (position.z + 10.0f) / 20.0f;
        if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) {
            continue;
        }
        const i32 px = static_cast<i32>(u * (width - 1));
        const i32 py = static_cast<i32>(v * (height - 1));
        const size_t index = (static_cast<size_t>(py) * width + px) * 3;
        pixels[index] = 255;
        pixels[index + 1] = 255;
        pixels[index + 2] = 255;
    }
    return pixels;
}

bool WritePpm(const std::string& path, i32 width, i32 height,
              const std::vector<u8>& pixels) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << "P6\n" << width << " " << height << "\n255\n";
    out.write(reinterpret_cast<const char*>(pixels.data()),
              static_cast<std::streamsize>(pixels.size()));
    return out.good();
}

Json ScreenshotToJson(const BanalContext::Screenshot& shot) {
    Json data;
    data.set("name", Json(shot.name));
    data.set("format", Json(shot.format));
    data.set("width", Json(static_cast<i64>(shot.width)));
    data.set("height", Json(static_cast<i64>(shot.height)));
    data.set("path", Json(shot.path));
    data.set("timestamp", Json(static_cast<i64>(shot.timestamp)));
    return data;
}

} // namespace

void RegisterScreenshotCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "screenshot.capture", Category::Screenshot,
        "Capture the scene headlessly into a PPM under <project>/Screenshots.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                i32 width = 64;
                i32 height = 64;
                if (params.contains("width") && params["width"].isInt()) {
                    width = static_cast<i32>(params["width"].asInt());
                }
                if (params.contains("height") && params["height"].isInt()) {
                    height = static_cast<i32>(params["height"].asInt());
                }
                if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
                    return CommandResult::Fail("invalid screenshot dimensions");
                }
                const std::string dir = ScreenshotDir(ctx);
                std::error_code ec;
                fs::create_directories(dir, ec);
                const std::string path = (fs::path(dir) / (name + ".ppm")).generic_string();
                const std::vector<u8> pixels = RenderScene(ctx.Scene(), width, height);
                if (!WritePpm(path, width, height, pixels)) {
                    return CommandResult::Fail("cannot write " + path);
                }
                BanalContext::Screenshot shot;
                shot.name = name;
                shot.format = "ppm";
                shot.width = width;
                shot.height = height;
                shot.path = path;
                shot.timestamp = NowMicros();
                ctx.AddScreenshot(shot);
                return CommandResult::Ok(ScreenshotToJson(shot));
            });
        }));

    registry.Register(Command(
        "screenshot.list", Category::Screenshot,
        "List every captured screenshot.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::vector<BanalContext::Screenshot> shots = ctx.Screenshots();
                Json list = Json(std::vector<Json>{});
                for (const BanalContext::Screenshot& shot : shots) {
                    list.push_back(ScreenshotToJson(shot));
                }
                Json data;
                data.set("screenshots", std::move(list));
                data.set("count", Json(static_cast<i64>(shots.size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "screenshot.get", Category::Screenshot,
        "Get one screenshot's metadata.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                const BanalContext::Screenshot* shot = ctx.FindScreenshot(name);
                if (shot == nullptr) {
                    return CommandResult::Fail("screenshot not found: " + name);
                }
                return CommandResult::Ok(ScreenshotToJson(*shot));
            });
        }));

    registry.Register(Command(
        "screenshot.delete", Category::Screenshot,
        "Delete one screenshot (record and file).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                const BanalContext::Screenshot* shot = ctx.FindScreenshot(name);
                if (shot == nullptr) {
                    return CommandResult::Fail("screenshot not found: " + name);
                }
                const std::string path = shot->path;
                ctx.RemoveScreenshot(name);
                std::error_code ec;
                fs::remove(path, ec);
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"deleted", Json(true)},
                                                     {"name", Json(name)}}));
            });
        }));

    registry.Register(Command(
        "screenshot.clear", Category::Screenshot,
        "Delete every captured screenshot.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const size_t count = ctx.Screenshots().size();
                ctx.ClearScreenshots();
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"cleared", Json(static_cast<i64>(count))}}));
            });
        }));

    registry.Register(Command(
        "screenshot.save_to_file", Category::Screenshot,
        "Copy a captured screenshot to an arbitrary path.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                const std::string target = cmd::RequireString(params, "path");
                const BanalContext::Screenshot* shot = ctx.FindScreenshot(name);
                if (shot == nullptr) {
                    return CommandResult::Fail("screenshot not found: " + name);
                }
                std::ifstream in(shot->path, std::ios::binary);
                if (!in) {
                    return CommandResult::Fail("screenshot file missing: " + shot->path);
                }
                std::ofstream out(target, std::ios::binary);
                if (!out) {
                    return CommandResult::Fail("cannot write " + target);
                }
                out << in.rdbuf();
                if (!out.good()) {
                    return CommandResult::Fail("write failed for " + target);
                }
                Json data;
                data.set("name", Json(name));
                data.set("path", Json(target));
                data.set("format", Json(shot->format));
                return CommandResult::Ok(std::move(data));
            });
        }));
}

} // namespace banal::rpc