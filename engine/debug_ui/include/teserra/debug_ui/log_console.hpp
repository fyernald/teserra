#pragma once

// The debug UI's log console (#299): the last messages of the log, in the game, with level, category and
// text filters.
//
//   LogConsole console;                       // receives every message logged from here on
//   debugUi.addWindow("Log", [&] { console.draw(); });

#include <teserra/core/log.hpp>
#include <teserra/core/log_buffer.hpp>
#include <teserra/core/types.hpp>

#include <bitset>
#include <chrono>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace teserra::debugui {

// The buffer and filter of the log moved to core (`<teserra/core/log_buffer.hpp>`), for the editor's console
// too; the debug UI keeps their names.

/// A line of the log the console keeps (log::LogEntry).
using LogEntry = log::LogEntry;
/// The newest lines of the log (log::LogBuffer).
using LogBuffer = log::LogBuffer;
/// Which lines the console shows (log::LogFilter).
using LogFilter = log::LogFilter;

/// Receives every message logged while it is alive (through a log::CallbackSink into a LogBuffer) and
/// shows them in an ImGui window. Main thread, except for the sink.
class LogConsole {
public:
    /// How many messages the console keeps unless told otherwise.
    static constexpr usize kDefaultCapacity = 2000;

    /// A console that keeps the last `capacity` messages and follows the log until it is destroyed.
    explicit LogConsole(usize capacity = kDefaultCapacity);

    LogConsole(const LogConsole&) = delete;
    LogConsole& operator=(const LogConsole&) = delete;
    LogConsole(LogConsole&&) = delete;
    LogConsole& operator=(LogConsole&&) = delete;

    /// Takes the messages received since the last update(), dropping the oldest past the capacity. draw()
    /// calls it.
    void update();
    /// Draws the console's contents into the current ImGui window: filters, Clear, and the messages that
    /// pass the filter, colored by level, scrolled to the newest unless the user scrolled up.
    void draw();
    /// Forgets the messages taken so far; newer ones still come.
    void clear() noexcept { m_entries.clear(); }

    /// The messages taken so far, oldest first.
    [[nodiscard]] const std::deque<LogEntry>& entries() const noexcept { return m_entries; }
    /// Which messages are shown.
    [[nodiscard]] LogFilter& filter() noexcept { return m_filter; }
    /// The messages received, for another window to show them too (ConsoleWindow::followLog()).
    [[nodiscard]] const LogBuffer& buffer() const noexcept { return m_buffer; }

private:
    LogBuffer m_buffer; // before m_sink, which writes to it until it is destroyed
    log::CallbackSink m_sink;
    std::deque<LogEntry> m_entries;
    u64 m_nextSequence = 0;
    LogFilter m_filter;
    std::vector<u32> m_shown; // indices of the entries that pass the filter, reused every frame
    bool m_followNewest = true;
};

} // namespace teserra::debugui
