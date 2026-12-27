#pragma once

// The editor's window in a scene of its own, without a window or a GPU, used the way a person uses it: the
// mouse moves, presses and lets go, keys go down and up, and each frame runs the scene's UI and the window as
// the App does (its PreUpdate and Update, the window's update(), then its PostUpdate, and the edited
// scene's).

#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/platform/event.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

namespace teserra::editor::test {

/// A window 1600 by 900 points, a point to a pixel, with the mouse and keyboard of `input`.
struct WindowFrames {
    static constexpr UVec2 kSize{1600U, 900U};

    /// Builds `window` for `document` with `options` and runs frames until its UI is laid out.
    void build(EditorWindow& built, Document& edited, const WindowOptions& options = {}) {
        window = &built;
        document = &edited;
        built.build(scene, edited, options);
        settle();
    }

    /// One frame of the App: what the person did reaches the UI, the window acts on it, the UI lays out.
    void frame() {
        scene::UiScreen& screen = scene.world().resource<scene::UiScreen>();
        screen.outputSize = kSize;
        screen.windowSize = kSize;
        screen.mousePosition = input.mousePosition();
        screen.mouseDown = input.isDown(platform::MouseButton::Left);
        screen.mousePressed = input.wasPressed(platform::MouseButton::Left);
        screen.mouseReleased = input.wasReleased(platform::MouseButton::Left);
        screen.mouseSecondaryPressed = input.wasPressed(platform::MouseButton::Right);
        screen.scroll = input.scrollDelta();
        screen.shift = input.isDown(platform::Key::LeftShift);
        screen.control = input.isDown(platform::Key::LeftControl);
        screen.confirm = input.wasPressed(platform::Key::Enter);
        screen.cancel = input.wasPressed(platform::Key::Escape);
        screen.edit.reset();
        screen.edit.typed = input.text();
        screen.edit.backspace = input.wasPressed(platform::Key::Backspace);
        screen.edit.selectAll = screen.control && input.wasPressed(platform::Key::A);
        scene.run(ecs::Phase::PreUpdate);
        scene.run(ecs::Phase::Update);
        window->update(*document, input);
        scene.run(ecs::Phase::PostUpdate);
        // The edited scene stands still, but its transforms follow its edits, as in a tool's view.
        document->scene().run(ecs::Phase::PostUpdate);
        input.beginFrame();
    }
    /// Frames until what changed is built and laid out.
    void settle() {
        for (int step = 0; step < 4; ++step) {
            frame();
        }
    }

    /// Where `entity` is on the screen, in UI units (y up); it must be laid out.
    [[nodiscard]] Rect rectOf(ecs::Entity entity) {
        REQUIRE_FALSE(entity.isNull());
        const scene::UiResolved* resolved = scene.world().tryGet<scene::UiResolved>(entity);
        REQUIRE(resolved != nullptr);
        return resolved->rect;
    }
    /// Whether `entity` shows: laid out, visible, and inside its parents.
    [[nodiscard]] bool shows(ecs::Entity entity) {
        const scene::UiResolved* resolved = scene.world().tryGet<scene::UiResolved>(entity);
        return resolved != nullptr && resolved->visible;
    }
    /// Turns the mouse wheel `notches` away from the person, where the mouse is.
    void scroll(f32 notches) {
        input.processEvent(platform::MouseScrolled{.offset = {0.0F, notches}});
        frame();
    }
    /// Whether all of `entity` is in view: not cut by a list that scrolls.
    [[nodiscard]] bool inView(ecs::Entity entity) {
        if (!shows(entity)) {
            return false;
        }
        const scene::UiResolved& resolved = scene.world().get<scene::UiResolved>(entity);
        const Rect& rect = resolved.rect;
        const Rect& clip = resolved.clip;
        return !resolved.clipped || (rect.position.y >= clip.position.y - 0.5F &&
                                     rect.position.y + rect.size.y <= clip.position.y + clip.size.y + 0.5F);
    }
    /// Turns the wheel over the list that `entity` is in until it is all in view, as a person scrolls to it.
    void scrollTo(ecs::Entity entity) {
        const scene::Parent* list = scene.world().tryGet<scene::Parent>(entity);
        REQUIRE(list != nullptr);
        for (int notch = 0; notch < 100 && !inView(entity); ++notch) {
            const Rect clip = scene.world().get<scene::UiResolved>(entity).clip;
            mouse(clip.position + (clip.size * 0.5F));
            const bool below = rectOf(entity).position.y < clip.position.y;
            scroll(below ? -1.0F : 1.0F);
        }
        REQUIRE(inView(entity));
    }
    /// The window position of the UI point `ui`.
    [[nodiscard]] static Vec2 toWindow(Vec2 ui) { return {ui.x, static_cast<f32>(kSize.y) - ui.y}; }

    /// Moves the mouse to the UI point `ui`, for a frame.
    void mouse(Vec2 ui) {
        input.processEvent(platform::MouseMoved{.position = toWindow(ui)});
        frame();
    }
    /// Moves the mouse over the middle of `entity`, for a frame.
    void hover(ecs::Entity entity) {
        const Rect rect = rectOf(entity);
        mouse(rect.position + (rect.size * 0.5F));
    }
    /// Presses and lets go of `button` where the mouse is, a frame each.
    void press(platform::MouseButton button = platform::MouseButton::Left) {
        input.processEvent(platform::MouseButtonChanged{.button = button, .down = true});
        frame();
        input.processEvent(platform::MouseButtonChanged{.button = button, .down = false});
        frame();
    }
    /// A click in the middle of `entity`, which then settles.
    void click(ecs::Entity entity, platform::MouseButton button = platform::MouseButton::Left) {
        REQUIRE(shows(entity));
        scrollTo(entity);
        hover(entity);
        press(button);
        settle();
    }
    /// Holds `key` down while `then` runs, a frame after it went down.
    template <typename Then>
    void holding(platform::Key key, Then&& then) {
        input.processEvent(platform::KeyChanged{.key = key, .down = true, .repeat = false});
        frame();
        then();
        input.processEvent(platform::KeyChanged{.key = key, .down = false, .repeat = false});
        frame();
    }
    /// Presses and lets go of `key`, a frame each.
    void key(platform::Key pressed) {
        input.processEvent(platform::KeyChanged{.key = pressed, .down = true, .repeat = false});
        frame();
        input.processEvent(platform::KeyChanged{.key = pressed, .down = false, .repeat = false});
        frame();
    }
    /// Ctrl+A, then `text` typed over what was selected, then Enter: a field given a new value.
    void retype(std::string_view text) {
        holding(platform::Key::LeftControl, [&] { key(platform::Key::A); });
        type(text);
        key(platform::Key::Enter);
        settle();
    }
    /// Types `text` into what has the keyboard, in one frame.
    void type(std::string_view text) {
        for (const char character : text) {
            input.processEvent(platform::TextEntered{
                .codepoint = static_cast<char32_t>(static_cast<unsigned char>(character))});
        }
        frame();
    }
    /// Drags from the middle of `from` to the UI point `to` and lets go there, past the drag threshold.
    void drag(ecs::Entity from, Vec2 to, platform::MouseButton button = platform::MouseButton::Left) {
        hover(from);
        input.processEvent(platform::MouseButtonChanged{.button = button, .down = true});
        frame();
        const Rect start = rectOf(from);
        mouse(start.position + (start.size * 0.5F) + Vec2{12.0F, -12.0F});
        mouse(to);
        input.processEvent(platform::MouseButtonChanged{.button = button, .down = false});
        frame();
        settle();
    }

    /// The text that `entity` shows.
    [[nodiscard]] const std::string& textOf(ecs::Entity entity) {
        REQUIRE(scene.world().has<scene::Text>(entity));
        return scene.world().get<scene::Text>(entity).text;
    }

    scene::Scene scene{"Editor"};
    platform::Input input;
    EditorWindow* window = nullptr;
    Document* document = nullptr;
};

} // namespace teserra::editor::test
