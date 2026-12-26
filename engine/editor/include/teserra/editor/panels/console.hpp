#pragma once

// The console of the editor (#1022): the messages of the log since the editor started, newest at the bottom,
// colored by level, with a filter of the text and a button that clears them. It reads the log itself, with or
// without an App.

#include <teserra/core/log.hpp>
#include <teserra/core/log_buffer.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/panel.hpp>

#include <deque>
#include <string>
#include <string_view>

namespace teserra::editor {

/// The console panel.
class ConsolePanel final : public Panel {
public:
    /// How many messages it shows at most: older ones go.
    static constexpr usize kMaxLines = 500;

    /// A console that receives every message logged from now on.
    ConsolePanel();

    [[nodiscard]] std::string_view title() const noexcept override { return "Console"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Bottom; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The lines it shows, oldest first: a Text each.
    [[nodiscard]] const std::deque<ecs::Entity>& lines() const noexcept { return m_lines; }
    /// The filter field.
    [[nodiscard]] ecs::Entity filterField() const noexcept { return m_filter; }
    /// The button that clears the lines.
    [[nodiscard]] ecs::Entity clearButton() const noexcept { return m_clear; }

private:
    void show(EditorContext& context, const log::LogEntry& entry);
    // Shows only the lines that pass the filter.
    void refilter(EditorContext& context);

    log::LogBuffer m_buffer{kMaxLines};
    log::CallbackSink m_sink;
    u64 m_next = 0;
    std::deque<log::LogEntry> m_entries;
    std::deque<ecs::Entity> m_lines;
    ecs::Entity m_filter{};
    ecs::Entity m_clear{};
    ecs::Entity m_list{};
    std::string m_shownFilter;
    ecs::EventCursor m_clickCursor;
};

} // namespace teserra::editor
