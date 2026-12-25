#include <teserra/editor/panels/console.hpp>

#include <teserra/debug_ui/log_console.hpp>
#include <teserra/engine/app.hpp>

#include <imgui.h>

namespace teserra::editor {

void ConsolePanel::draw(EditorContext& context) {
    if (context.app == nullptr) {
        ImGui::TextDisabled("The log shows here while the editor runs.");
        return;
    }
    context.app->logConsole().draw();
}

} // namespace teserra::editor
