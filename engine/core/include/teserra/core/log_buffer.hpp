#pragma once

// The last messages of the log, kept for a console to show (#299): the debug UI's log window and the editor's
// console read the same buffer, and filter it the same way.
//
//   log::LogBuffer buffer(1000);
//   log::CallbackSink sink([&](const LogRecord& record) { buffer.push(record); });
//   next = buffer.copyFrom(next, shown); // the messages since the last call

#include <teserra/core/log.hpp>
#include <teserra/core/types.hpp>

#include <bitset>
#include <chrono>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace teserra::log {

/// A message of the log as the console keeps it.
struct LogEntry {
    /// Counts the messages the buffer received, from 0.
    u64 sequence = 0;
    /// The severity.
    LogLevel level = LogLevel::Info;
    /// The category it was logged under.
    LogCategory category = LogCategory::Core;
    /// The formatted text.
    std::string message;
    /// When it was received, in seconds since the buffer was created.
    f64 seconds = 0.0;
};

/// The last `capacity` messages, oldest dropped first. push() may be called from any thread (the log's
/// callback sink runs on the thread that logs); copyFrom() copies under the same lock.
class LogBuffer {
public:
    /// A buffer that keeps the last `capacity` messages.
    explicit LogBuffer(usize capacity);

    LogBuffer(const LogBuffer&) = delete;
    LogBuffer& operator=(const LogBuffer&) = delete;
    LogBuffer(LogBuffer&&) = delete;
    LogBuffer& operator=(LogBuffer&&) = delete;

    /// Adds a message, dropping the oldest when the buffer is full.
    void push(const LogRecord& record);
    /// Appends to `out` the kept messages whose sequence is at least `first`, oldest first, and returns the
    /// sequence of the next message: pass it as `first` next time to get only newer ones.
    u64 copyFrom(u64 first, std::deque<LogEntry>& out) const;
    /// How many messages the buffer keeps.
    [[nodiscard]] usize capacity() const noexcept { return m_ring.size(); }

private:
    mutable std::mutex m_mutex;
    std::vector<LogEntry> m_ring; // m_ring[sequence % capacity]; strings keep their memory when reused
    u64 m_next = 0;
    std::chrono::steady_clock::time_point m_start = std::chrono::steady_clock::now();
};

/// Which messages the console shows: all three conditions must hold.
struct LogFilter {
    /// Messages below this level are hidden.
    LogLevel minimumLevel = LogLevel::Trace;
    /// Categories whose messages are hidden, by their value.
    std::bitset<kMaxCategories> hiddenCategories{};
    /// Shown messages contain this text, ignoring case, in the message or the category's name; empty
    /// shows all.
    std::string text{};

    /// Whether `entry` is shown.
    [[nodiscard]] bool passes(const LogEntry& entry) const;
};

} // namespace teserra::log
