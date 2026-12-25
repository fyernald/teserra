#include <teserra/editor/panels/console.hpp>

#include <teserra/editor/ui_builder.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <format>
#include <limits>

namespace teserra::editor {

namespace {

// The look of a line of `level`.
std::string_view lineStyle(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace:
        case LogLevel::Debug:
            return styles::kTextMuted;
        case LogLevel::Info:
        case LogLevel::Off:
            return styles::kText;
        case LogLevel::Warn:
            return styles::kTextWarning;
        case LogLevel::Error:
        case LogLevel::Critical:
            return styles::kTextError;
    }
    return styles::kText;
}

} // namespace

ConsolePanel::ConsolePanel()
    : m_sink([this](const log::LogRecord& record) { m_buffer.push(record); }) {
}

void ConsolePanel::build(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    const f32 padding = metrics.padding;
    const ecs::Entity top = ui.row(root, {0.0F, metrics.rowHeight + (2.0F * padding)}, styles::kPanel, 0.0F,
                                   padding, Vec4{padding, padding, padding, padding});
    m_filter = ui.textField(top, std::string(), "Filter the messages");
    m_clear = ui.button(top, "Clear", styles::kButton, {56.0F, 0.0F});
    m_list = ui.scrolling(root, styles::kPanel);
    m_clickCursor = ui.scene().world().resource<ecs::Events<scene::UiClicked>>().latest();
}

void ConsolePanel::show(EditorContext& context, const log::LogEntry& entry) {
    UiBuilder& ui = context.ui;
    const ecs::Entity line =
        ui.text(m_list, std::format("[{}] {}", log::categoryName(entry.category), entry.message),
                lineStyle(entry.level), {0.0F, ui.metrics().rowHeight});
    log::LogFilter filter;
    filter.text = m_shownFilter;
    ui.scene().world().get<scene::UiRect>(line).visible = filter.passes(entry);
    m_lines.push_back(line);
}

void ConsolePanel::refilter(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    log::LogFilter filter;
    filter.text = m_shownFilter;
    for (usize index = 0; index < m_lines.size(); ++index) {
        world.get<scene::UiRect>(m_lines[index]).visible = filter.passes(m_entries[index]);
    }
}

void ConsolePanel::update(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    world.resource<ecs::Events<scene::UiClicked>>().read(m_clickCursor, [&](const scene::UiClicked& click) {
        if (click.entity == m_clear) {
            for (const ecs::Entity line : m_lines) {
                world.destroy(line);
            }
            m_lines.clear();
            m_entries.clear();
        }
    });
    if (const std::string& typed = world.get<scene::UiTextInput>(m_filter).text; typed != m_shownFilter) {
        m_shownFilter = typed;
        refilter(context);
    }
    // The messages since the last frame, at the bottom; the list follows them down.
    const usize before = m_entries.size();
    m_next = m_buffer.copyFrom(m_next, m_entries);
    for (usize index = before; index < m_entries.size(); ++index) {
        show(context, m_entries[index]);
    }
    while (m_lines.size() > kMaxLines) {
        world.destroy(m_lines.front());
        m_lines.pop_front();
        m_entries.pop_front();
    }
    if (m_entries.size() != before) {
        world.get<scene::UiScroll>(m_list).offset.y =
            std::numeric_limits<f32>::max(); // the layout keeps it in
    }
}

} // namespace teserra::editor
