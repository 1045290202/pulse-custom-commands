// Canonical built-in Fluent icon names accepted by pulse.icons.resolve_builtin.
// Keep in sync with PULSE_ICON_* (0..67) in the Pulse Native SDK.
#pragma once
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace cmdicons {

inline constexpr std::array<std::string_view, 68> kNames = {
    "default", "archive", "extract", "search", "box", "extract-to", "add-archive", "test",
    "hash", "gear", "folder", "file", "chevron-right", "chevron-down", "chevron-up", "more",
    "check", "shield", "badge", "lock", "eye", "copy", "cut", "rename", "trash", "properties",
    "open", "open-with", "path", "undo", "close", "plus", "minus", "square", "back", "forward",
    "up", "refresh", "image", "camera", "film", "text-search", "sparkle", "puzzle", "palette",
    "list-view", "tabs", "power", "duplicate", "cube", "lines", "keyboard", "info", "warn",
    "sidebar", "panes", "contrast", "download", "cloud-off", "drag", "sort", "filter", "new-folder",
    "star", "pc", "disk", "chevron-left", "key",
};

inline constexpr std::string_view kDefault = "refresh";

inline constexpr bool IsValid(std::string_view name) {
    for (const auto candidate : kNames) if (candidate == name) return true;
    return false;
}

inline constexpr std::string_view Normalize(std::string_view name) {
    return IsValid(name) ? name : kDefault;
}

inline constexpr int Index(std::string_view name) {
    const auto normalized = Normalize(name);
    for (size_t i = 0; i < kNames.size(); ++i) if (kNames[i] == normalized) return static_cast<int>(i);
    return 37;
}

inline std::vector<std::string> Options() {
    std::vector<std::string> out;
    out.reserve(kNames.size());
    for (const auto name : kNames) out.emplace_back(name);
    return out;
}

}  // namespace cmdicons