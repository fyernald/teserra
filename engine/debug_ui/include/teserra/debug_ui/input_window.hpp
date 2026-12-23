#pragma once

// The debug UI's input window (#621): the input actions of a game with their sources and their live values,
// so a rebind or a gamepad that is not picked up can be seen at a glance.
//
//   InputWindow window;
//   debugUi.addWindow("Input", [&] { window.draw(app.actions()); });

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/input_actions.hpp>

#include <string>
#include <vector>

namespace teserra::debugui {

/// A row of the input window: one action.
struct ActionRow {
    /// The action's name.
    std::string name;
    /// "button", "axis" or "2D axis".
    std::string kind;
    /// The sources as prompts read them, such as "Space, South" for a button, "A / D" for an axis (negative
    /// first) and "A D S W" or "stick Left" for a direction; "none" without any.
    std::string sources;
    /// The sources are not the ones the game defined: the player rebound the action.
    bool rebound = false;
    /// Whether the action is down.
    bool down = false;
    /// A button: 0 to 1. An axis: -1 to 1. A 2D axis: the length of `vector`.
    f32 value = 0.0F;
    /// A 2D axis: the direction, +Y up.
    Vec2 vector{0.0F};
};

/// The rows of `actions`, in the order they were defined, into `rows` (whose memory is reused).
void listActions(const platform::InputActions& actions, std::vector<ActionRow>& rows);

/// The sources of `definition` as one line (ActionRow::sources).
[[nodiscard]] std::string describeSources(const platform::ActionDefinition& definition);

/// The input window's state: its rows.
class InputWindow {
public:
    /// Draws into the current ImGui window which device the player used last and which gamepad the actions
    /// read, then a table of the actions: name, kind, sources (rebound ones marked), a bar for the live value
    /// and the numbers.
    void draw(const platform::InputActions& actions);

private:
    std::vector<ActionRow> m_rows;
};

} // namespace teserra::debugui
