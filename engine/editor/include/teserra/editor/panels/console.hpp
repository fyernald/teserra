#pragma once

// The console of the editor (#1022): the log of the App, filtered by level and text, as the debug UI's log
// console draws it.

#include <teserra/editor/panel.hpp>

namespace teserra::editor {

/// The console panel. Without an App it shows nothing.
class ConsolePanel final : public Panel {
public:
    [[nodiscard]] std::string_view title() const noexcept override { return "Console"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Bottom; }
    void draw(EditorContext& context) override;
};

} // namespace teserra::editor
