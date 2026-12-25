#include <teserra/editor/actions.hpp>

#include <teserra/core/assert.hpp>

#include <imgui.h>

#include <algorithm>
#include <utility>

namespace teserra::editor {

void Actions::add(Action action) {
    TESERRA_ASSERT(find(action.id) == nullptr, "The editor has an action '{}' already", action.id);
    m_actions.push_back(std::move(action));
}

const Action* Actions::find(std::string_view id) const noexcept {
    const auto found = std::ranges::find(m_actions, id, &Action::id);
    return found != m_actions.end() ? &*found : nullptr;
}

bool Actions::canRun(std::string_view id) const {
    const Action* action = find(id);
    return action != nullptr && action->run && (!action->enabled || action->enabled());
}

bool Actions::run(std::string_view id) const {
    if (!canRun(id)) {
        return false;
    }
    find(id)->run();
    return true;
}

void Actions::runShortcuts() const {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) {
        return; // typing in a field: the keys are its
    }
    for (const Action& action : m_actions) {
        const Shortcut& shortcut = action.shortcut;
        if (shortcut.key == 0 || !ImGui::IsKeyPressed(static_cast<ImGuiKey>(shortcut.key), false)) {
            continue;
        }
        if (io.KeyCtrl == shortcut.ctrl && io.KeyShift == shortcut.shift && io.KeyAlt == shortcut.alt) {
            static_cast<void>(run(action.id));
        }
    }
}

std::string shortcutText(const Shortcut& shortcut) {
    if (shortcut.key == 0) {
        return {};
    }
    std::string text;
    if (shortcut.ctrl) {
        text += "Ctrl+";
    }
    if (shortcut.shift) {
        text += "Shift+";
    }
    if (shortcut.alt) {
        text += "Alt+";
    }
    text += ImGui::GetKeyName(static_cast<ImGuiKey>(shortcut.key));
    return text;
}

} // namespace teserra::editor
