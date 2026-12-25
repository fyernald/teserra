#pragma once

// Small ImGui widgets the panels share.

#include <teserra/core/math.hpp>

#include <imgui.h>

#include <string>

namespace teserra::editor::detail {

/// A text field that edits `text`, growing it as the user types; `hint` shows while it is empty. Returns what
/// ImGui::InputText() returns.
bool inputText(const char* label, std::string& text, const char* hint = nullptr,
               ImGuiInputTextFlags flags = 0);

/// A theme color as ImGui takes it.
[[nodiscard]] inline ImVec4 toImGui(Color color) noexcept {
    return {color.r, color.g, color.b, color.a};
}

/// A theme color packed for ImGui's draw lists.
[[nodiscard]] inline ImU32 packed(Color color) noexcept {
    return ImGui::ColorConvertFloat4ToU32(toImGui(color));
}

} // namespace teserra::editor::detail
