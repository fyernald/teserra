#pragma once

// The debug UI's Dialogue window (#682): the conversation that is running, node by node, and the variables
// (flags, quest steps, counters) that it and the game share, so a branch that is never taken or a flag that
// is never set shows at a glance.
//
//   DialogueWindow window;
//   debugUi.addWindow("Dialogue", [&] { window.draw(&runner, variables); });

#include <teserra/core/types.hpp>
#include <teserra/scene/dialogue.hpp>
#include <teserra/scene/variables.hpp>

#include <string>
#include <vector>

namespace teserra::debugui {

/// A row of the variables table: one variable.
struct VariableRow {
    /// The variable's name.
    std::string name;
    /// "flag", "int", "float" or "text".
    std::string kind;
    /// The value as the game reads it: true or false, a number, or the text in quotes.
    std::string value;
};

/// A value as one line (VariableRow::value): `true`, `12`, `0.5` or `"text"`.
[[nodiscard]] std::string describeValue(const scene::Variables::Value& value);

/// The rows of `variables`, sorted by name, into `rows` (whose memory is reused).
void listVariables(const scene::Variables& variables, std::vector<VariableRow>& rows);

/// The conversation of `runner` as lines of text, for the window: its node (by id) and kind, the speaker and
/// the text of a line, or the choices a player sees with the node each leads to. A null runner, or one that
/// was not started or has ended, gives one line that says so.
[[nodiscard]] std::vector<std::string> describeConversation(const scene::DialogueRunner* runner);

/// The Dialogue window's state: its rows.
class DialogueWindow {
public:
    /// Draws into the current ImGui window the running conversation (`runner` may be null), then a table of
    /// the variables.
    void draw(const scene::DialogueRunner* runner, const scene::Variables& variables);

private:
    std::vector<VariableRow> m_rows;
};

} // namespace teserra::debugui
