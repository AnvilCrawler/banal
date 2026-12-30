// banal/rhi/RendererPass.cpp — the fixed pass list (spec 06).
#include <banal/renderer/RendererPass.hpp>

namespace banal::rhi {
namespace {

// The engine's fixed pass sequence. Views are null here: they are bound per-frame
// by the renderer (or the test) to concrete render targets. Only the structure —
// names and clear values — lives in the static description, so every frame shares
// one PassList without mutating shared state.
PassList BuildDefault() {
    PassList list;

    Pass prepass;
    prepass.name = "DepthNormalPrepass";
    prepass.clearDepth = 1.0f;
    list.Add(std::move(prepass));

    Pass forward;
    forward.name = "ForwardPlus";
    forward.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
    list.Add(std::move(forward));

    Pass post;
    post.name = "PostHDR";
    post.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
    list.Add(std::move(post));

    return list;
}

} // namespace

const PassList& GetDefaultPassList() {
    static const PassList kDefault = BuildDefault();
    return kDefault;
}

} // namespace banal::rhi
