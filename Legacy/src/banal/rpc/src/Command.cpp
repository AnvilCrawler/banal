#include <banal/rpc/Command.hpp>

#include <banal/rpc/Base.hpp>

namespace banal::rpc {

banal::Json Command::Meta() const {
    banal::Json m;
    m.set("name", banal::Json(m_name));
    m.set("category", banal::Json(std::string(CategoryName(m_category))));
    m.set("description", banal::Json(m_description));
    return m;
}

CommandResult CommandRegistry::Invoke(BanalContext& ctx, const std::string& name,
                                      const banal::Json& params) const {
    const Command* cmd = Get(name);
    if (cmd == nullptr) {
        throw std::runtime_error("unknown command: " + name);
    }
    return cmd->Invoke(ctx, params);
}

std::vector<Command> CommandRegistry::All() const {
    std::vector<Command> out;
    out.reserve(m_commands.size());
    for (const auto& [key, cmd] : m_commands) {
        (void)key;
        out.push_back(cmd);
    }
    return out;
}

std::vector<Command> CommandRegistry::ByCategory(Category category) const {
    std::vector<Command> out;
    for (const auto& [key, cmd] : m_commands) {
        (void)key;
        if (cmd.GetCategory() == category) {
            out.push_back(cmd);
        }
    }
    return out;
}

std::vector<std::string> CommandRegistry::Categories() const {
    std::vector<std::string> out;
    for (int i = 0; i < static_cast<int>(Category::Count); ++i) {
        Category category = static_cast<Category>(i);
        bool found = false;
        for (const auto& [key, cmd] : m_commands) {
            (void)key;
            if (cmd.GetCategory() == category) {
                found = true;
                break;
            }
        }
        if (found) {
            out.push_back(std::string(CategoryName(category)));
        }
    }
    return out;
}

} // namespace banal::rpc
