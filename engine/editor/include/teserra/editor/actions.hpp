#pragma once

// The commands of the editor (docs/architecture/editor.md#actions, #1022): Save, Undo, Delete, the tools of
// the viewport. Menus, toolbars and shortcuts name an action by its id instead of doing the work themselves,
// so a command is written once and can be put anywhere, and a game's editor adds its own.

#include <teserra/core/types.hpp>
#include <teserra/editor/theme.hpp>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::editor {

/// A key with the modifiers held, as a shortcut. The key is an ImGuiKey; 0 is none.
struct Shortcut {
    /// The ImGuiKey, such as ImGuiKey_S; 0 for an action without a shortcut.
    int key = 0;
    /// Ctrl (Cmd on macOS, as ImGui maps it).
    bool ctrl = false;
    /// Shift.
    bool shift = false;
    /// Alt.
    bool alt = false;
};

/// One command.
struct Action {
    /// Unique: what menus and toolbars name it by, such as "file.save".
    std::string id;
    /// What a menu shows.
    std::string label;
    /// What a toolbar button shows, with a tooltip of the label.
    Icon icon = Icon::None;
    /// The key that runs it while no text field has the keyboard.
    Shortcut shortcut{};
    /// Runs it.
    std::function<void()> run;
    /// Whether it can run now; empty is always. A menu or a button greys it out otherwise.
    std::function<bool()> enabled{};
    /// For an action that is on or off, such as a tool or a setting: whether it is on. Empty for a command.
    std::function<bool()> checked{};
};

/// The editor's actions, in the order they were added.
class Actions {
public:
    /// Adds `action`, whose id must be new (asserted).
    void add(Action action);
    /// The action `id`, or nullptr.
    [[nodiscard]] const Action* find(std::string_view id) const noexcept;
    /// Whether `id` exists and can run now.
    [[nodiscard]] bool canRun(std::string_view id) const;
    /// Runs `id` if it exists and can run; whether it ran.
    [[nodiscard]] bool run(std::string_view id) const;
    /// Every action, in the order they were added.
    [[nodiscard]] const std::vector<Action>& all() const noexcept { return m_actions; }

    /// Runs the actions whose shortcut was pressed this ImGui frame. Call it once a frame, inside a frame.
    void runShortcuts() const;

private:
    std::vector<Action> m_actions;
};

/// "Ctrl+Shift+S": how a menu shows `shortcut`; empty for none.
[[nodiscard]] std::string shortcutText(const Shortcut& shortcut);

} // namespace teserra::editor
