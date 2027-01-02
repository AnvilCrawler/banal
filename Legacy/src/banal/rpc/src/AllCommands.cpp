#include <banal/rpc/commands/AllCommands.hpp>

namespace banal::rpc {

// Registers every command group in a single call.
void RegisterDefaultCommands(CommandRegistry& registry) {
    RegisterSystemCommands(registry);
    RegisterSceneCommands(registry);
    RegisterEntityCommands(registry);
    RegisterComponentCommands(registry);
    RegisterPlayCommands(registry);
    RegisterLogCommands(registry);
    RegisterTestCommands(registry);
    RegisterProjectCommands(registry);
    RegisterAssetCommands(registry);
    RegisterPrefabCommands(registry);
    RegisterScriptCommands(registry);
    RegisterPhysicsCommands(registry);
    RegisterAudioCommands(registry);
    RegisterInputCommands(registry);
    RegisterScreenshotCommands(registry);
    RegisterExportCommands(registry);
}

} // namespace banal::rpc
