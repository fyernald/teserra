#include <teserra/core/log_buffer.hpp>

#include <algorithm>
#include <cctype>
#include <string_view>

namespace teserra::log {

namespace {

[[nodiscard]] bool containsIgnoringCase(std::string_view text, std::string_view part) noexcept {
    if (part.empty()) {
        return true;
    }
    const auto lower = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
    return std::ranges::search(text, part, {}, lower, lower).begin() != text.end();
}

} // namespace

LogBuffer::LogBuffer(usize capacity)
    : m_ring(std::max(capacity, usize{1})) {
}

void LogBuffer::push(const LogRecord& record) {
    const f64 seconds = std::chrono::duration<f64>(std::chrono::steady_clock::now() - m_start).count();
    const std::lock_guard lock(m_mutex);
    LogEntry& entry = m_ring[m_next % m_ring.size()];
    entry.sequence = m_next;
    entry.level = record.level;
    entry.category = record.category;
    entry.message.assign(record.message);
    entry.seconds = seconds;
    ++m_next;
}

u64 LogBuffer::copyFrom(u64 first, std::deque<LogEntry>& out) const {
    const std::lock_guard lock(m_mutex);
    const u64 kept = std::min<u64>(m_next, m_ring.size());
    for (u64 sequence = std::max(first, m_next - kept); sequence < m_next; ++sequence) {
        out.push_back(m_ring[sequence % m_ring.size()]);
    }
    return m_next;
}

bool LogFilter::passes(const LogEntry& entry) const {
    if (entry.level < minimumLevel) {
        return false;
    }
    const auto category = static_cast<usize>(entry.category);
    if (category < hiddenCategories.size() && hiddenCategories.test(category)) {
        return false;
    }
    return containsIgnoringCase(entry.message, text) ||
           containsIgnoringCase(categoryName(entry.category), text);
}

} // namespace teserra::log
