#pragma once

// The debug UI's console window (#624): an input line with history and Tab completion over a Console
// (<teserra/core/console.hpp>), and the scrollback of what was run. With followLog() (#611), the log's
// messages come into the same scrollback, colored by level, between the commands.
//
//   Console console;
//   debugui::ConsoleWindow window;
//   window.followLog(&logConsole.buffer());
//   debugUi.addWindow("Console", [&] { window.draw(console); }, /*open=*/false);

#include <teserra/core/console.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/types.hpp>
#include <teserra/debug_ui/log_console.hpp>

#include <array>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::debugui {

/// The lines typed so far, and the walk through them with the up and down keys. The line being typed when
/// the walk starts is kept, and comes back after the newest one.
class ConsoleHistory {
public:
    /// How many lines the history keeps.
    static constexpr usize kCapacity = 100;

    /// Remembers a line that was run. Empty lines, and a line equal to the newest one, are not kept; the
    /// walk starts over.
    void push(std::string_view line);
    /// The up key: the line before the one shown, starting from the newest; `current` is what is being typed,
    /// kept for next(). Nothing at the oldest line.
    [[nodiscard]] std::optional<std::string> previous(std::string_view current);
    /// The down key: the line after the one shown, and past the newest the line that was being typed. Nothing
    /// when the walk has not started.
    [[nodiscard]] std::optional<std::string> next();
    /// Ends a walk, when the player types or runs a line.
    void stopWalking() noexcept;

    /// The remembered lines, oldest first.
    [[nodiscard]] const std::deque<std::string>& lines() const noexcept { return m_lines; }

private:
    std::deque<std::string> m_lines;
    std::optional<usize> m_position; // the line shown; nothing while typing
    std::string m_draft;             // what was being typed when the walk started
};

/// What Tab does to `input`.
struct ConsoleCompletion {
    /// The text to put in the line: `input` itself when there is nothing to add.
    std::string text;
    /// The names that match, when more than one does, for the window to list.
    std::vector<std::string> candidates;
};

/// Completes the command or variable name at the start of `input`: a single match, or the longest text the
/// matches share. A name that is complete and unique gets a space after it. Once the line has a space, the
/// word being typed completes to the values the console knows for that argument
/// (Console::completeArguments(): variable names for `get` and `set`, true and false for a boolean, what a
/// game gave with Console::setArgumentValues()); a word it knows nothing for is left alone.
[[nodiscard]] ConsoleCompletion completeConsoleInput(const Console& console, std::string_view input);

/// A line of the scrollback.
struct ConsoleLine {
    /// The text of the line.
    std::string text;
    /// An echoed command and output are shown plain, a refused line in red.
    bool ok = true;
    /// A message of the log: its level, which colors the line. Nothing for the console's own lines.
    std::optional<LogLevel> level;
};

/// The window: draws the scrollback and the input line, and runs what is typed on a Console. Main thread.
class ConsoleWindow {
public:
    /// How many lines the scrollback keeps.
    static constexpr usize kMaxLines = 500;

    /// Draws into the current ImGui window and runs the line the player enters on `console`. Takes the log's
    /// new messages first (update()).
    void draw(Console& console);

    /// Shows the messages of `log` in the scrollback, from the oldest it still keeps, each line as
    /// `level [category] message`; nothing stops following. `log` must outlive the window or be unfollowed.
    void followLog(const LogBuffer* log);
    /// Which log messages are taken: Info and above by default. A change applies to messages taken after it.
    [[nodiscard]] LogFilter& logFilter() noexcept { return m_logFilter; }
    /// Adds the messages the followed log received since the last update() that pass logFilter(), dropping
    /// the oldest lines past kMaxLines. draw() calls it.
    void update();

    /// Adds lines to the scrollback (one per line break), dropping the oldest past kMaxLines.
    void print(std::string_view text, bool ok = true);
    /// Empties the scrollback.
    void clear() noexcept { m_lines.clear(); }
    /// Echoes `line` like the window does, runs it, and prints the result: what Enter does.
    ConsoleResult run(Console& console, std::string_view line);

    /// The scrollback, oldest first.
    [[nodiscard]] const std::deque<ConsoleLine>& lines() const noexcept { return m_lines; }
    /// The lines that were run, which the arrow keys walk through.
    [[nodiscard]] ConsoleHistory& history() noexcept { return m_history; }

private:
    void push(ConsoleLine line);

    std::deque<ConsoleLine> m_lines;
    ConsoleHistory m_history;
    const LogBuffer* m_log = nullptr;
    u64 m_nextLogSequence = 0;
    LogFilter m_logFilter{.minimumLevel = LogLevel::Info};
    std::deque<LogEntry> m_received; // reused by update()
    std::array<char, 512> m_input{};
    bool m_scrollToEnd = true;
    bool m_logArrived = false; // since the last draw
    bool m_focusInput = false;
};

} // namespace teserra::debugui
