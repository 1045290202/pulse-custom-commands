// Persistence and placeholder expansion for user-defined commands.
// One settings key per command keeps every value inside the host's 1024-byte cap.
#pragma once
#include <pulse/app.hpp>
#include "builtin_icons.h"
#include <string>
#include <vector>

namespace cmdstore {

constexpr size_t kMaxCommands = 32;      // pulse.commands per-attachment cap
constexpr size_t kMaxTitleBytes = 128;   // PulseCommandDescriptor title cap
constexpr size_t kMaxExeBytes = 300;
constexpr size_t kMaxArgsBytes = 560;
constexpr size_t kMaxValueBytes = 1024;  // pulse.resources settings value cap

struct CustomCommand {
    std::string id;
    std::string title;
    std::string exe;
    std::string args;
    bool toolbar = false;
    std::string icon = "refresh";
};

inline std::vector<std::string> Split(std::string_view text, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        const size_t at = text.find(sep, start);
        if (at == std::string_view::npos) {
            if (start < text.size()) out.emplace_back(text.substr(start));
            break;
        }
        if (at > start) out.emplace_back(text.substr(start, at - start));
        start = at + 1;
    }
    return out;
}

inline bool ValidId(std::string_view id) {
    if (id.empty() || id.size() > 32) return false;
    for (const char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

inline bool HasLineBreak(std::string_view text) {
    return text.find('\n') != std::string_view::npos || text.find('\r') != std::string_view::npos;
}

// title \n exe \n args \n toolbar \n icon
inline std::string Serialize(const CustomCommand& cmd) {
    return cmd.title + "\n" + cmd.exe + "\n" + cmd.args + "\n" + (cmd.toolbar ? "1" : "0") + "\n" + cmd.icon;
}

inline bool Deserialize(std::string_view value, CustomCommand& out) {
    const auto parts = Split(value, '\n');
    if (parts.size() < 3) return false;
    out.title = parts[0];
    out.exe = parts[1];
    out.args = parts[2];
    out.toolbar = parts.size() > 3 && parts[3] == "1";
    // Four-field values from older builds remain readable.
    out.icon = parts.size() > 4 ? std::string(cmdicons::Normalize(parts[4])) : std::string(cmdicons::kDefault);
    return !out.title.empty() && !out.exe.empty();
}

inline std::string KeyFor(std::string_view id) { return "cmd." + std::string(id); }

inline std::vector<CustomCommand> Load(const pulse::sdk::SettingsStore& settings) {
    std::vector<CustomCommand> out;
    for (const auto& id : Split(settings.Get("index"), ',')) {
        if (!ValidId(id)) continue;
        CustomCommand cmd;
        cmd.id = id;
        if (!Deserialize(settings.Get(KeyFor(id)), cmd)) continue;
        out.push_back(std::move(cmd));
        if (out.size() >= kMaxCommands) break;
    }
    return out;
}

inline std::string JoinIds(const std::vector<CustomCommand>& commands) {
    std::string joined;
    for (const auto& cmd : commands) {
        if (!joined.empty()) joined += ',';
        joined += cmd.id;
    }
    return joined;
}

inline void ReplaceAll(std::string& text, std::string_view token, std::string_view value) {
    if (token.empty()) return;
    size_t at = 0;
    while ((at = text.find(token, at)) != std::string::npos) {
        text.replace(at, token.size(), value);
        at += value.size();
    }
}

// {dir} current folder, {path} first selected entry (folder when nothing is
// selected), {name} its file name, {stem} the name without its last extension.
inline std::string Expand(std::string args, const pulse::sdk::Selection& selection) {
    const bool has_item = !selection.Empty();
    const std::string path = has_item ? selection.First().path : selection.directory;
    const std::string name = has_item ? selection.First().name : std::string();
    const std::string stem = has_item ? selection.First().Stem() : std::string();
    ReplaceAll(args, "{dir}", selection.directory);
    ReplaceAll(args, "{path}", path);
    ReplaceAll(args, "{name}", name);
    ReplaceAll(args, "{stem}", stem);
    return args;
}

}  // namespace cmdstore