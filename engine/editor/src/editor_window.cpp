#include <teserra/editor/editor_window.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/core/assert.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/panels/console.hpp>
#include <teserra/editor/panels/inspector.hpp>
#include <teserra/editor/panels/outliner.hpp>
#include <teserra/editor/panels/viewport.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <string>
#include <utility>

namespace teserra::editor {

namespace {

ImVec4 imgui(Color color) noexcept {
    return {color.r, color.g, color.b, color.a};
}

// The file name of `path`: what follows its last '/'.
std::string_view fileName(std::string_view path) noexcept {
    const usize slash = path.find_last_of('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// The flags of the bars around the dock space: fixed, without a title, never in front of a panel.
constexpr ImGuiWindowFlags kBarFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking;

} // namespace

EditorWindow::EditorWindow(Theme theme)
    : m_theme(std::move(theme)) {
}

void EditorWindow::addPanel(std::unique_ptr<Panel> panel) {
    TESERRA_ASSERT(panel != nullptr && findPanel(panel->title()) == nullptr,
                   "The editor has a panel '{}' already", panel != nullptr ? panel->title() : "");
    m_panels.push_back(std::move(panel));
}

Panel* EditorWindow::findPanel(std::string_view title) noexcept {
    const auto found = std::ranges::find_if(
        m_panels, [&](const std::unique_ptr<Panel>& panel) { return panel->title() == title; });
    return found != m_panels.end() ? found->get() : nullptr;
}

Result<void> EditorWindow::prepare(const assets::MountTable* mounts) {
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    if (mounts == nullptr || m_theme.font.empty()) {
        return {};
    }
    TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, mounts->readFile(m_theme.font));
    // The atlas keeps the font's bytes and frees them with ImGui's allocator.
    void* owned = IM_ALLOC(bytes.size());
    std::memcpy(owned, bytes.data(), bytes.size());
    ImFontConfig config;
    config.FontDataOwnedByAtlas = true;
    ImFont* font = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(owned, static_cast<int>(bytes.size()),
                                                              m_theme.metrics.fontSize, &config);
    if (font == nullptr) {
        return fail(ErrorCode::InvalidData, Module::Editor, "'{}' is not a font ImGui can read",
                    m_theme.font);
    }
    ImGui::GetIO().FontDefault = font;
    return {};
}

void EditorWindow::setTheme(Theme theme) {
    m_theme = std::move(theme);
    m_themeApplied = false;
}

std::string EditorWindow::saveLayout() const {
    usize size = 0;
    const char* text = ImGui::SaveIniSettingsToMemory(&size);
    return {text, size};
}

void EditorWindow::loadLayout(std::string_view layout) {
    ImGui::LoadIniSettingsFromMemory(layout.data(), layout.size());
    m_layoutBuilt = !layout.empty();
}

std::string EditorWindow::documentStatus(const Document& document) {
    const std::string_view name =
        document.path().empty() ? std::string_view("Untitled") : fileName(document.path());
    return document.modified() ? std::format("{}, not saved", name) : std::format("{} saved", name);
}

void EditorWindow::addOverlay(std::function<void(EditorContext&)> draw) {
    m_overlays.push_back(std::move(draw));
}

void EditorWindow::draw(Document& document, engine::App* app) {
    ImGuiStyle& style = ImGui::GetStyle();
    if (!m_themeApplied) {
        applyTheme(m_theme, style, style.FontScaleDpi);
        m_themeApplied = true;
    }
    EditorContext context{.document = document, .theme = m_theme, .actions = m_actions, .app = app};

    drawMenuBar(context);
    for (const Toolbar& toolbar : m_toolbars) {
        drawToolbar(toolbar, context);
    }
    drawStatusBar(context);

    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, imgui(m_theme.colors.window));
    const ImGuiID dockSpace = ImGui::GetID("EditorDockSpace");
    if (!m_layoutBuilt) {
        buildDefaultLayout(dockSpace);
        m_layoutBuilt = true;
    }
    ImGui::DockSpaceOverViewport(dockSpace, viewport, ImGuiDockNodeFlags_None);
    ImGui::PopStyleColor();

    for (const std::unique_ptr<Panel>& panel : m_panels) {
        if (!panel->isOpen()) {
            continue;
        }
        const std::string title(panel->title());
        // ImGui::End() goes with every Begin(), also when the window is hidden behind another tab.
        if (ImGui::Begin(title.c_str(), panel->openFlag(), panel->windowFlags())) {
            panel->draw(context);
        }
        ImGui::End();
    }
    for (const std::function<void(EditorContext&)>& overlay : m_overlays) {
        overlay(context);
    }
    m_actions.runShortcuts();
    // A drag of a value or in the viewport is one edit until the user lets go.
    if (!ImGui::IsAnyItemActive() && !ImGui::IsAnyMouseDown()) {
        document.closeGesture();
    }
}

void EditorWindow::buildDefaultLayout(unsigned int dockSpace) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(dockSpace);
    ImGui::DockBuilderAddNode(dockSpace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockSpace, viewport->WorkSize);
    // As the first design has it: tall columns left and right, the bottom area under the viewport only.
    ImGuiID center = dockSpace;
    ImGuiID leftTop = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.17F, nullptr, &center);
    const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.24F, nullptr, &center);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.26F, nullptr, &center);
    const ImGuiID leftBottom = ImGui::DockBuilderSplitNode(leftTop, ImGuiDir_Down, 0.24F, nullptr, &leftTop);
    for (const std::unique_ptr<Panel>& panel : m_panels) {
        ImGuiID node = center;
        switch (panel->area()) {
            case DockArea::LeftTop:
                node = leftTop;
                break;
            case DockArea::LeftBottom:
                node = leftBottom;
                break;
            case DockArea::Center:
                node = center;
                break;
            case DockArea::Right:
                node = right;
                break;
            case DockArea::Bottom:
                node = bottom;
                break;
        }
        ImGui::DockBuilderDockWindow(std::string(panel->title()).c_str(), node);
    }
    ImGui::DockBuilderFinish(dockSpace);
}

void EditorWindow::drawMenuBar(EditorContext& context) {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    for (const Menu& menu : m_menus) {
        if (!ImGui::BeginMenu(menu.title.c_str())) {
            continue;
        }
        for (const std::string& id : menu.items) {
            const Action* action = m_actions.find(id);
            if (id.empty() || action == nullptr) {
                ImGui::Separator();
                continue;
            }
            const std::string keys = shortcutText(action->shortcut);
            const bool checked = action->checked && action->checked();
            if (ImGui::MenuItem(action->label.c_str(), keys.empty() ? nullptr : keys.c_str(), checked,
                                context.actions.canRun(id))) {
                static_cast<void>(context.actions.run(id));
            }
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        for (const std::unique_ptr<Panel>& panel : m_panels) {
            ImGui::MenuItem(std::string(panel->title()).c_str(), nullptr, panel->openFlag());
        }
        if (const Action* reset = m_actions.find("window.resetLayout")) {
            ImGui::Separator();
            if (ImGui::MenuItem(reset->label.c_str())) {
                static_cast<void>(context.actions.run(reset->id));
            }
        }
        ImGui::EndMenu();
    }
    // The name of the scene, in the middle of the bar, as the first design shows it.
    const std::string status = documentStatus(context.document);
    const f32 width = ImGui::CalcTextSize(status.c_str()).x;
    const f32 middle = (ImGui::GetWindowWidth() - width) * 0.5F;
    if (middle > ImGui::GetCursorPosX()) {
        ImGui::SetCursorPosX(middle);
        ImGui::TextDisabled("%s", status.c_str());
    }
    ImGui::EndMainMenuBar();
}

void EditorWindow::drawButton(const Action& action) {
    const std::string_view icon = iconText(action.icon);
    const std::string text =
        std::format("{}##{}", icon.empty() ? action.label : std::string(icon), action.id);
    const bool checked = action.checked && action.checked();
    const bool enabled = m_actions.canRun(action.id);
    if (checked) {
        ImGui::PushStyleColor(ImGuiCol_Button, imgui(m_theme.colors.accent));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, imgui(m_theme.colors.accentHovered));
        ImGui::PushStyleColor(ImGuiCol_Text, imgui(m_theme.colors.window));
    }
    ImGui::BeginDisabled(!enabled);
    if (ImGui::Button(text.c_str())) {
        static_cast<void>(m_actions.run(action.id));
    }
    ImGui::EndDisabled();
    if (checked) {
        ImGui::PopStyleColor(3);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        const std::string keys = shortcutText(action.shortcut);
        ImGui::SetTooltip("%s", keys.empty() ? action.label.c_str()
                                             : std::format("{} ({})", action.label, keys).c_str());
    }
}

void EditorWindow::drawToolbar(const Toolbar& toolbar, EditorContext& context) {
    static_cast<void>(context);
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const f32 height = m_theme.metrics.toolbarHeight * ImGui::GetStyle().FontScaleDpi;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, imgui(m_theme.colors.bar));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    if (ImGui::BeginViewportSideBar(std::format("##toolbar.{}", toolbar.id).c_str(), viewport, ImGuiDir_Up,
                                    height, kBarFlags)) {
        const f32 middle = (height - ImGui::GetFrameHeight()) * 0.5F;
        ImGui::SetCursorPosY(middle);
        const auto split = std::ranges::find(toolbar.items, std::string("|"));
        const auto drawItems = [&](auto first, auto last) {
            for (auto item = first; item != last; ++item) {
                if (item != first) {
                    ImGui::SameLine();
                }
                const Action* action = m_actions.find(*item);
                if (item->empty() || action == nullptr) {
                    ImGui::TextDisabled("|");
                    continue;
                }
                drawButton(*action);
            }
        };
        drawItems(toolbar.items.begin(), split);
        if (split != toolbar.items.end()) {
            // The rest at the right end: measured from their labels.
            f32 width = 0.0F;
            for (auto item = std::next(split); item != toolbar.items.end(); ++item) {
                const Action* action = m_actions.find(*item);
                const std::string_view icon =
                    action != nullptr ? iconText(action->icon) : std::string_view("|");
                const std::string text =
                    action != nullptr && icon.empty() ? action->label : std::string(icon);
                width += ImGui::CalcTextSize(text.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0F +
                         ImGui::GetStyle().ItemSpacing.x;
            }
            ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - width));
            ImGui::SetCursorPosY(middle);
            drawItems(std::next(split), toolbar.items.end());
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void EditorWindow::drawStatusBar(EditorContext& context) {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const f32 height = m_theme.metrics.statusBarHeight * ImGui::GetStyle().FontScaleDpi;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, imgui(m_theme.colors.window));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    if (ImGui::BeginViewportSideBar("##statusbar", viewport, ImGuiDir_Down, height, kBarFlags)) {
        ImGui::SetCursorPosY((height - ImGui::GetTextLineHeight()) * 0.5F);
        ImGui::TextUnformatted(documentStatus(context.document).c_str());
        const usize selected = context.document.selection().size();
        if (selected > 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", std::format("{} selected", selected).c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void addStandardActions(EditorWindow& window, Document& document) {
    Actions& actions = window.actions();
    const auto hasSelection = [&document] { return !document.selection().empty(); };
    actions.add({.id = "edit.undo",
                 .label = "Undo",
                 .icon = Icon::Undo,
                 .shortcut = {.key = ImGuiKey_Z, .ctrl = true},
                 .run = [&document] { static_cast<void>(document.undo()); },
                 .enabled = [&document] { return document.canUndo(); }});
    actions.add({.id = "edit.redo",
                 .label = "Redo",
                 .icon = Icon::Redo,
                 .shortcut = {.key = ImGuiKey_Y, .ctrl = true},
                 .run = [&document] { static_cast<void>(document.redo()); },
                 .enabled = [&document] { return document.canRedo(); }});
    actions.add({.id = "edit.copy",
                 .label = "Copy",
                 .shortcut = {.key = ImGuiKey_C, .ctrl = true},
                 .run =
                     [&document] {
                         const Result<std::string> text = copyEntities(document, document.selectedEntities());
                         if (text) {
                             ImGui::SetClipboardText(text->c_str());
                         }
                     },
                 .enabled = hasSelection});
    actions.add({.id = "edit.paste",
                 .label = "Paste",
                 .shortcut = {.key = ImGuiKey_V, .ctrl = true},
                 .run = [&document] {
                     const char* text = ImGui::GetClipboardText();
                     if (text != nullptr) {
                         static_cast<void>(pasteEntities(document, text));
                     }
                 }});
    actions.add(
        {.id = "edit.duplicate",
         .label = "Duplicate",
         .shortcut = {.key = ImGuiKey_D, .ctrl = true},
         .run = [&document] { static_cast<void>(duplicateEntities(document, document.selectedEntities())); },
         .enabled = hasSelection});
    actions.add(
        {.id = "edit.delete",
         .label = "Delete",
         .shortcut = {.key = ImGuiKey_Delete},
         .run = [&document] { static_cast<void>(deleteEntities(document, document.selectedEntities())); },
         .enabled = hasSelection});
    actions.add({.id = "edit.selectAll",
                 .label = "Select all",
                 .shortcut = {.key = ImGuiKey_A, .ctrl = true},
                 .run = [&document] {
                     std::vector<u64> ids;
                     for (const OutlinerRow& row : outlinerRows(document)) {
                         ids.push_back(row.id);
                     }
                     document.select(std::span<const u64>(ids));
                 }});
    actions.add({.id = "create.entity",
                 .label = "Entity",
                 .icon = Icon::Add,
                 .shortcut = {.key = ImGuiKey_N, .ctrl = true, .shift = true},
                 .run = [&document] {
                     const std::vector<ecs::Entity> selected = document.selectedEntities();
                     static_cast<void>(createEntity(document, "Entity",
                                                    selected.size() == 1 ? selected[0] : ecs::Entity{}));
                 }});
    actions.add(
        {.id = "window.resetLayout", .label = "Reset layout", .run = [&window] { window.resetLayout(); }});

    std::vector<Menu>& menus = window.menus();
    menus.push_back({.title = "Edit",
                     .items = {"edit.undo", "edit.redo", "", "edit.copy", "edit.paste", "edit.duplicate",
                               "edit.delete", "", "edit.selectAll"}});
    menus.push_back({.title = "Create", .items = {"create.entity"}});
    window.toolbars().push_back({.id = "main", .items = {"edit.undo", "edit.redo", "", "create.entity"}});
}

void addStandardPanels(EditorWindow& window) {
    window.addPanel(std::make_unique<OutlinerPanel>());
    auto viewport = std::make_unique<ViewportPanel>();
    addViewportActions(window, *viewport);
    window.addPanel(std::move(viewport));
    window.addPanel(std::make_unique<InspectorPanel>());
    window.addPanel(std::make_unique<ConsolePanel>());
}

} // namespace teserra::editor
