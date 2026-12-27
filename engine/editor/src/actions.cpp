#include <teserra/editor/actions.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/platform/input.hpp>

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

namespace {

bool held(const platform::Input& input, platform::Key left, platform::Key right) {
    return input.isDown(left) || input.isDown(right);
}

} // namespace

void Actions::runShortcuts(const platform::Input& input) const {
    const bool ctrl = held(input, platform::Key::LeftControl, platform::Key::RightControl) ||
                      held(input, platform::Key::LeftSuper, platform::Key::RightSuper);
    const bool shift = held(input, platform::Key::LeftShift, platform::Key::RightShift);
    const bool alt = held(input, platform::Key::LeftAlt, platform::Key::RightAlt);
    for (const Action& action : m_actions) {
        const Shortcut& shortcut = action.shortcut;
        if (shortcut.key == platform::Key::Unknown || !input.wasPressed(shortcut.key)) {
            continue;
        }
        if (ctrl == shortcut.ctrl && shift == shortcut.shift && alt == shortcut.alt) {
            static_cast<void>(run(action.id));
        }
    }
}

std::string shortcutText(const Shortcut& shortcut) {
    if (shortcut.key == platform::Key::Unknown) {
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
    text += platform::keyName(shortcut.key);
    return text;
}

} // namespace teserra::editor
