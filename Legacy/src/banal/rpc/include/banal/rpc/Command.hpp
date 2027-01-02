#pragma once
// banal/rpc/Command.hpp — the command registry (spec 11).
//
// A Command is a named, categorized, documented handler over the BanalContext.
// Commands are registered by category source file (ProjectCommands.cpp,
// SceneCommands.cpp, ...) at server construction, so adding a command is a
// one-line registration plus a new source file — no central table to keep in
// sync. The registry is the single source of truth for `tools/list` (MCP),
// `commands.list` (RPC) and `banalctl --list`.
#include <banal/rpc/BanalContext.hpp>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace banal::rpc {

// Handler signature: (context, JSON params) -> result. Throwing propagates as a
// JSON-RPC internal error; commands should return CommandResult::Fail instead.
using CommandHandler = std::function<CommandResult(BanalContext&, const banal::Json&)>;

class Command {
public:
    Command(std::string name, Category category, std::string description, CommandHandler handler)
        : m_name(std::move(name)), m_category(category),
          m_description(std::move(description)), m_handler(std::move(handler)) {}

    const std::string& Name() const { return m_name; }
    Category GetCategory() const { return m_category; }
    const std::string& Description() const { return m_description; }

    CommandResult Invoke(BanalContext& ctx, const banal::Json& params) const {
        return m_handler(ctx, params);
    }

    // JSON for tools/list (MCP) and commands.list (RPC).
    banal::Json Meta() const;

private:
    std::string m_name;
    Category m_category;
    std::string m_description;
    CommandHandler m_handler;
};

class CommandRegistry {
public:
    void Register(const Command& command) {
        m_commands.emplace(command.Name(), command);
    }
    void RegisterAll(std::initializer_list<Command> commands) {
        for (const Command& c : commands) {
            Register(c);
        }
    }
    bool Has(const std::string& name) const {
        return m_commands.find(name) != m_commands.end();
    }
    const Command* Get(const std::string& name) const {
        auto it = m_commands.find(name);
        return it == m_commands.end() ? nullptr : &it->second;
    }
    std::size_t Size() const { return m_commands.size(); }

    // Invokes a command by name; throws std::runtime_error if unknown so the
    // RPC layer can emit a proper JSON-RPC method-not-found error.
    CommandResult Invoke(BanalContext& ctx, const std::string& name,
                         const banal::Json& params) const;

    std::vector<Command> All() const;
    std::vector<Command> ByCategory(Category category) const;
    std::vector<std::string> Categories() const;

private:
    std::map<std::string, Command> m_commands;
};

} // namespace banal::rpc
