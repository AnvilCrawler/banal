#pragma once
// banal/rpc/commands/AllCommands.hpp — declarations for the command-group
// registration functions. RpcServer.cpp includes this (not the .cpp files) so
// each group compiles as its own translation unit.
#include <banal/rpc/Command.hpp>

namespace banal::rpc {

void RegisterSystemCommands(CommandRegistry& registry);
void RegisterSceneCommands(CommandRegistry& registry);
void RegisterEntityCommands(CommandRegistry& registry);
void RegisterComponentCommands(CommandRegistry& registry);
void RegisterPlayCommands(CommandRegistry& registry);
void RegisterLogCommands(CommandRegistry& registry);
void RegisterTestCommands(CommandRegistry& registry);

// Registers every command group in a single call. Used by RpcServer and by the
// CLI/MCP front-ends (which build a bare CommandRegistry).
void RegisterDefaultCommands(CommandRegistry& registry);

} // namespace banal::rpc
