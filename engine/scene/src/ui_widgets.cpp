#include <teserra/scene/ui_widgets.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_images.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/ui.hpp>

#include "markup_layout.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <system_error>

namespace teserra::scene {

namespace {

// Whether `point` is inside `rect`, its low edges included.
bool within(const Rect& rect, Vec2 point) noexcept {
    return point.x >= rect.position.x && point.y >= rect.position.y &&
           point.x < rect.position.x + rect.size.x && point.y < rect.position.y + rect.size.y;
}

// The candidate nearest to `from` in direction `direction`: straight ahead counts less than sideways.
ecs::Entity focusNeighbor(const std::vector<UiWidgetState::Candidate>& candidates, ecs::Entity from,
                          Vec2 center, Vec2 direction) noexcept {
    ecs::Entity best{};
    f32 bestScore = std::numeric_limits<f32>::max();
    for (const UiWidgetState::Candidate& candidate : candidates) {
        if (candidate.entity == from) {
            continue;
        }
        const Vec2 offset = candidate.center - center;
        const f32 ahead = math::dot(offset, direction);
        if (ahead <= 0.5F) {
            continue;
        }
        const f32 aside = math::length(offset - (direction * ahead));
        const f32 score = ahead + (2.0F * aside);
        if (score < bestScore) {
            bestScore = score;
            best = candidate.entity;
        }
    }
    return best;
}

// The topmost candidate, then the leftmost: where focus starts.
ecs::Entity first(const std::vector<UiWidgetState::Candidate>& candidates) noexcept {
    const auto found = std::ranges::min_element(
        candidates, [](const UiWidgetState::Candidate& a, const UiWidgetState::Candidate& b) {
            return a.center.y != b.center.y ? a.center.y > b.center.y : a.center.x < b.center.x;
        });
    return found != candidates.end() ? found->entity : ecs::Entity{};
}

const UiWidgetState::Candidate* findCandidate(const std::vector<UiWidgetState::Candidate>& candidates,
                                              ecs::Entity entity) noexcept {
    const auto found = std::ranges::find(candidates, entity, &UiWidgetState::Candidate::entity);
    return found != candidates.end() ? &*found : nullptr;
}

void setSlider(ecs::SystemContext& context, ecs::Entity entity, UiSlider& slider, f32 value) {
    const f32 next = std::clamp(value, 0.0F, 1.0F);
    if (next != slider.value) {
        slider.value = next;
        context.resource<ecs::Events<UiValueChanged>>().send({.entity = entity, .value = next});
    }
}

// A click or confirm on a toggle: it flips, and turning one of a group on turns the others of the group off.
// A click on the one that is on in a group does nothing (a radio button stays on).
void flipToggle(ecs::SystemContext& context, ecs::Entity entity) {
    UiToggle* toggle = context.tryGet<UiToggle>(entity);
    if (toggle == nullptr) {
        return;
    }
    const UiToggleGroup* group = context.tryGet<const UiToggleGroup>(entity);
    const u32 groupId = group != nullptr ? group->group : 0U;
    if (groupId != 0U && toggle->on) {
        return;
    }
    toggle->on = !toggle->on;
    auto& toggled = context.resource<ecs::Events<UiToggled>>();
    toggled.send({.entity = entity, .on = toggle->on});
    if (groupId != 0U && toggle->on) {
        for (auto [other, otherToggle, otherGroup] : context.view<UiToggle, const UiToggleGroup>()) {
            if (other != entity && otherGroup.group == groupId && otherToggle.on) {
                otherToggle.on = false;
                toggled.send({.entity = other, .on = false});
            }
        }
    }
}

// Whether `entity` is an option of the dropdown or an item of the menu `popup`.
bool isOptionOf(ecs::SystemContext& context, ecs::Entity entity, ecs::Entity popup) {
    const UiDropdownOption* option = context.tryGet<const UiDropdownOption>(entity);
    const UiMenuItem* item = context.tryGet<const UiMenuItem>(entity);
    return (option != nullptr && option->dropdown == popup) || (item != nullptr && item->menu == popup);
}

// The dropdown or menu whose list is open, or null: while one is, the keyboard and gamepad stay among its
// options, and its presses and cancel are its own.
ecs::Entity openPopup(ecs::SystemContext& context) {
    for (const auto& [entity, dropdown] : context.view<const UiDropdown>()) {
        if (dropdown.open) {
            return entity;
        }
    }
    for (const auto& [entity, menu] : context.view<const UiMenu>()) {
        if (menu.open) {
            return entity;
        }
    }
    return {};
}

// Whether the UI point `point` is on `entity` as it was laid out: inside its rect and the part its clip
// shows.
bool isOn(ecs::SystemContext& context, ecs::Entity entity, Vec2 point) {
    const UiResolved* resolved = context.tryGet<const UiResolved>(entity);
    if (resolved == nullptr || !resolved->visible ||
        (resolved->clipped && !math::contains(resolved->clip, point))) {
        return false;
    }
    return math::contains(resolved->rect, Vec2{math::inverse(resolved->visual) * Vec4{point, 0.0F, 1.0F}});
}

// Whether `entity` is `ancestor` or one of its descendants.
bool isInside(ecs::SystemContext& context, ecs::Entity entity, ecs::Entity ancestor) {
    ecs::Entity current = entity;
    for (u32 level = 0; level <= kMaxHierarchyDepth; ++level) {
        if (current == ancestor) {
            return true;
        }
        const Parent* parent = context.tryGet<const Parent>(current);
        if (parent == nullptr) {
            return false;
        }
        current = parent->entity;
    }
    return false; // a cycle: the transform system asserts it
}

// Whether the UiModal on `entity` is open: its rect is set visible and was laid out visible.
bool isOpen(ecs::SystemContext& context, ecs::Entity entity) {
    const UiRect* rect = context.tryGet<const UiRect>(entity);
    const UiResolved* resolved = context.tryGet<const UiResolved>(entity);
    return rect != nullptr && rect->visible && resolved != nullptr && resolved->visible;
}

// The open UiModal in use: the highest layer, then the deepest. A null entity if none is open.
ecs::Entity activeModal(ecs::SystemContext& context) {
    ecs::Entity found{};
    i16 foundLayer = 0;
    u16 foundDepth = 0;
    for (const auto& [entity, modal, resolved] : context.view<const UiModal, const UiResolved>()) {
        const bool above = found.isNull() || resolved.layer > foundLayer ||
                           (resolved.layer == foundLayer && resolved.depth >= foundDepth);
        if (above && isOpen(context, entity)) {
            found = entity;
            foundLayer = resolved.layer;
            foundDepth = resolved.depth;
        }
    }
    return found;
}

// Whether the player can reach `entity` while `modal` is in use: always when none is.
bool reachable(ecs::SystemContext& context, ecs::Entity entity, ecs::Entity modal) {
    return modal.isNull() || isInside(context, entity, modal);
}

// The topmost visible rect with a `Component` under the UI point `point` that the player can reach while
// `modal` is in use and that `accept(entity, component)` takes: the highest layer, then the deepest, as for
// buttons. A null entity if there is none.
template <typename Component, typename Accept>
ecs::Entity topmostUnder(ecs::SystemContext& context, Vec2 point, ecs::Entity modal, Accept accept) {
    ecs::Entity found{};
    i16 foundLayer = 0;
    u16 foundDepth = 0;
    for (const auto& [entity, component, resolved] : context.view<const Component, const UiResolved>()) {
        const bool above = found.isNull() || resolved.layer > foundLayer ||
                           (resolved.layer == foundLayer && resolved.depth >= foundDepth);
        if (above && accept(entity, component) && reachable(context, entity, modal) &&
            isOn(context, entity, point)) {
            found = entity;
            foundLayer = resolved.layer;
            foundDepth = resolved.depth;
        }
    }
    return found;
}

// The topmost rect with a UiTooltip under the UI point `point` that the player can reach.
ecs::Entity tooltipUnder(ecs::SystemContext& context, Vec2 point, ecs::Entity modal) {
    return topmostUnder<UiTooltip>(context, point, modal, [](ecs::Entity, const UiTooltip&) { return true; });
}

// `entity` if it has a `Component`, else its nearest ancestor that has one; a null entity if none has.
template <typename Component>
ecs::Entity selfOrAncestorWith(ecs::SystemContext& context, ecs::Entity entity) {
    ecs::Entity current = entity;
    for (u32 level = 0; level <= kMaxHierarchyDepth && !current.isNull(); ++level) {
        if (context.has<Component>(current)) {
            return current;
        }
        const Parent* parent = context.tryGet<const Parent>(current);
        current = parent != nullptr ? parent->entity : ecs::Entity{};
    }
    return {};
}

// Where a laid-out rect is on the screen: the bounds of its corners after its visual transform.
Rect screenBounds(const UiResolved& resolved) noexcept {
    const Vec2 low = resolved.rect.position;
    const Vec2 high = low + resolved.rect.size;
    Vec2 lowest{std::numeric_limits<f32>::max()};
    Vec2 highest{std::numeric_limits<f32>::lowest()};
    for (const Vec2 corner : {low, Vec2{high.x, low.y}, high, Vec2{low.x, high.y}}) {
        const Vec2 moved = Vec2{resolved.visual * Vec4{corner, 0.0F, 1.0F}};
        lowest = Vec2{std::min(lowest.x, moved.x), std::min(lowest.y, moved.y)};
        highest = Vec2{std::max(highest.x, moved.x), std::max(highest.y, moved.y)};
    }
    return {.position = lowest, .size = highest - lowest};
}

// The rect of `entity`'s nearest ancestor with a UiRect as it was laid out, or the screen when it has none:
// what its position is measured from.
Rect parentArea(ecs::SystemContext& context, ecs::Entity entity, Vec2 screenSize) {
    for (const Parent* parent = context.tryGet<const Parent>(entity); parent != nullptr;
         parent = context.tryGet<const Parent>(parent->entity)) {
        if (const UiResolved* resolved = context.tryGet<const UiResolved>(parent->entity)) {
            return resolved->rect;
        }
    }
    return {.position = Vec2{0.0F}, .size = screenSize};
}

// Puts `entity`'s rect with its bottom-left corner at the screen point `corner`, whatever its parent rect.
void placeCorner(ecs::SystemContext& context, ecs::Entity entity, UiRect& rect, Vec2 corner,
                 Vec2 screenSize) {
    rect.anchorMin = rect.anchorMax = rect.pivot = Vec2{0.0F};
    rect.position = corner - parentArea(context, entity, screenSize).position;
}

// Puts the tip under `target` (screen bounds), centered, or over it when there is no room under, and keeps
// it inside the screen.
void placeTip(ecs::SystemContext& context, ecs::Entity tip, const Rect& target, f32 gap, Vec2 screenSize) {
    UiRect* rect = context.tryGet<UiRect>(tip);
    if (rect == nullptr) {
        return;
    }
    const Vec2 size = rect->size;
    Vec2 corner{target.position.x + ((target.size.x - size.x) * 0.5F), target.position.y - gap - size.y};
    if (corner.y < 0.0F) {
        corner.y = target.position.y + target.size.y + gap;
    }
    corner.x = std::clamp(corner.x, 0.0F, std::max(screenSize.x - size.x, 0.0F));
    corner.y = std::clamp(corner.y, 0.0F, std::max(screenSize.y - size.y, 0.0F));
    placeCorner(context, tip, *rect, corner, screenSize);
}

// Opens `entity`'s list and puts the focus on its selected option; any other open dropdown closes.
// What shows of the dropdowns: each list while its dropdown is open, and on each field the label of its
// selected option.
void showDropdowns(ecs::SystemContext& context) {
    for (auto [entity, list, rect] : context.view<const UiDropdownList, UiRect>()) {
        const UiDropdown* dropdown = context.tryGet<const UiDropdown>(list.dropdown);
        rect.visible = dropdown != nullptr && dropdown->open;
    }
    for (auto [entity, dropdown, label] : context.view<const UiDropdown, Text>()) {
        for (const auto& [option, choice] : context.view<const UiDropdownOption>()) {
            const Text* shown = choice.dropdown == entity && choice.index == dropdown.selected
                                    ? context.tryGet<const Text>(option)
                                    : nullptr;
            if (shown != nullptr) {
                if (label.text != shown->text) {
                    label.text = shown->text;
                }
                break;
            }
        }
    }
}

void openList(ecs::SystemContext& context, ecs::Entity entity, UiDropdown& dropdown, UiFocus& focus) {
    for (auto [other, otherDropdown] : context.view<UiDropdown>()) {
        otherDropdown.open = other == entity;
    }
    focus.focused = {};
    for (const auto& [option, choice] : context.view<const UiDropdownOption>()) {
        if (choice.dropdown == entity && choice.index == dropdown.selected) {
            focus.focused = option;
            break;
        }
    }
}

// Whether the player can pick up `entity` now: laid out visible, in reach, and not a disabled button.
bool canPickUp(ecs::SystemContext& context, ecs::Entity entity, ecs::Entity modal) {
    const UiResolved* resolved = context.tryGet<const UiResolved>(entity);
    const UiButton* button = context.tryGet<const UiButton>(entity);
    return resolved != nullptr && resolved->visible && (button == nullptr || !button->disabled) &&
           reachable(context, entity, modal);
}

// Whether the UiDropTarget `drop` on `target` takes the UiDraggable `draggable` on `source`: their kinds
// meet, and the target is neither the source nor inside it.
bool takes(ecs::SystemContext& context, ecs::Entity target, const UiDropTarget& drop, ecs::Entity source,
           const UiDraggable& draggable) {
    return (drop.accepts & draggable.kinds) != 0U && !isInside(context, target, source);
}

// Where the keyboard and gamepad focus is on the screen: the center of `focused`, or `otherwise` when it is
// not laid out.
Vec2 focusPoint(ecs::SystemContext& context, ecs::Entity focused, Vec2 otherwise) {
    const UiResolved* resolved = focused.isNull() ? nullptr : context.tryGet<const UiResolved>(focused);
    if (resolved == nullptr) {
        return otherwise;
    }
    const Rect bounds = screenBounds(*resolved);
    return bounds.position + (bounds.size * 0.5F);
}

// Picks up `entity`, dragged from the UI point `start` by the mouse or the keyboard and gamepad.
void pickUp(ecs::SystemContext& context, UiDragState& state, ecs::Entity entity, Vec2 start, bool keyboard) {
    const UiResolved* resolved = context.tryGet<const UiResolved>(entity);
    const UiRect* rect = context.tryGet<const UiRect>(entity);
    const UiDraggable* draggable = context.tryGet<const UiDraggable>(entity);
    state.pressed = {};
    state.source = entity;
    state.target = {};
    state.keyboard = keyboard;
    state.start = start;
    state.from = resolved != nullptr ? screenBounds(*resolved).position : start;
    state.origin = rect != nullptr ? rect->position : Vec2{0.0F};
    state.ghost = draggable != nullptr ? draggable->ghost : ecs::Entity{};
    // The release that drops it is not a click.
    context.resource<UiWidgetState>().armed = {};
    context.sendEvent(UiDragStarted{.entity = entity});
}

// Moves what shows the drag by how far `point` (UI units) is from the start: the ghost, or the source itself
// under the mouse. Without a ghost a keyboard or gamepad drag leaves the source in place, since moving a
// button would move what the navigation goes by; the focus shows where it would land.
void follow(ecs::SystemContext& context, const UiDragState& state, Vec2 point, Vec2 screenSize) {
    const Vec2 moved = point - state.start;
    if (state.ghost.isNull()) {
        if (UiRect* rect = state.keyboard ? nullptr : context.tryGet<UiRect>(state.source)) {
            rect->position = state.origin + moved;
        }
    } else if (UiRect* rect = context.tryGet<UiRect>(state.ghost)) {
        placeCorner(context, state.ghost, *rect, state.from + moved, screenSize);
    }
}

// Ends the drag: the source goes back to its place, and UiDropped is sent when `target` is not null, else
// UiDragCancelled.
void endDrag(ecs::SystemContext& context, UiDragState& state, ecs::Entity target) {
    if (state.ghost.isNull() && context.isAlive(state.source)) {
        if (UiRect* rect = context.tryGet<UiRect>(state.source)) {
            rect->position = state.origin;
        }
    }
    if (target.isNull()) {
        context.sendEvent(UiDragCancelled{.entity = state.source});
    } else {
        context.sendEvent(UiDropped{.entity = state.source, .target = target});
    }
    state.source = {};
    state.target = {};
    state.ghost = {};
    state.keyboard = false;
}

} // namespace

UiNineSlice uiNineSliceOf(const renderer::SpriteRegion& region, f32 unitsPerTexel) noexcept {
    const auto& [left, top, right, bottom] = region.border;
    return {.border = {static_cast<f32>(left), static_cast<f32>(top), static_cast<f32>(right),
                       static_cast<f32>(bottom)},
            .unitsPerTexel = unitsPerTexel};
}

Color uiButtonTint(const UiButton& button, const UiToggle* toggle) noexcept {
    const Color* state = &button.normal;
    switch (button.state) {
        case UiButtonState::Normal:
            break;
        case UiButtonState::Hovered:
            state = &button.hovered;
            break;
        case UiButtonState::Pressed:
            state = &button.pressed;
            break;
        case UiButtonState::Focused:
            state = &button.focused;
            break;
        case UiButtonState::Disabled:
            state = &button.disabledColor;
            break;
    }
    if (toggle == nullptr || !toggle->on) {
        return *state;
    }
    if (toggle->onReplaces) {
        // The color of a selected item, whatever the mouse does; greyed out when disabled.
        return button.state == UiButtonState::Disabled ? *state : toggle->onColor;
    }
    return Color{.r = state->r * toggle->onColor.r,
                 .g = state->g * toggle->onColor.g,
                 .b = state->b * toggle->onColor.b,
                 .a = state->a * toggle->onColor.a};
}

namespace {

// Every button's sprite in the color of its state and toggle, and every label in that of its button's state:
// the button on its entity, or the nearest one above it.
void showButtonStates(ecs::SystemContext& context) {
    for (auto [entity, button] : context.view<UiButton>()) {
        // A button greyed out or back during Update is in its new state in this frame; the mouse's states
        // come with the next one.
        if (button.disabled) {
            button.state = UiButtonState::Disabled;
        } else if (button.state == UiButtonState::Disabled) {
            button.state = UiButtonState::Normal;
        }
        if (SpriteRenderer* sprite = context.tryGet<SpriteRenderer>(entity)) {
            sprite->tint = uiButtonTint(button, context.tryGet<const UiToggle>(entity));
        }
    }
    for (auto [entity, states, text] : context.view<const UiTextStates, Text>()) {
        const ecs::Entity owner = selfOrAncestorWith<UiButton>(context, entity);
        const UiButton* button = owner.isNull() ? nullptr : context.tryGet<const UiButton>(owner);
        if (button != nullptr) {
            text.color = states.color(button->state);
        }
    }
}

// The mark of a checkbox shows while its toggle is on.
void showToggleMarks(ecs::SystemContext& context) {
    for (auto [entity, mark, rect] : context.view<const UiToggleMark, UiRect>()) {
        const UiToggle* toggle =
            context.isAlive(mark.toggle) ? context.tryGet<const UiToggle>(mark.toggle) : nullptr;
        rect.visible = toggle != nullptr && toggle->on;
    }
}

} // namespace

void uiWidgetSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    UiFocus& focus = context.resource<UiFocus>();
    UiWidgetState& state = context.resource<UiWidgetState>();
    UiPointer& pointer = context.resource<UiPointer>();
    auto& clicks = context.resource<ecs::Events<UiClicked>>();

    // The buttons that can be used, and the one under the mouse: buttons take the mouse by themselves. Only
    // the options of an open dropdown or menu can take the focus from the keyboard and gamepad, and only the
    // buttons of an open modal are used at all, with the options of a dropdown or menu open in it.
    const ecs::Entity dropdown = openPopup(context);
    const ecs::Entity modal = activeModal(context);
    state.candidates.clear();
    ecs::Entity hovered{};
    i16 hoveredLayer = 0;
    u16 hoveredDepth = 0;
    for (const auto& [entity, resolved, button] : context.view<const UiResolved, const UiButton>()) {
        const bool option = !dropdown.isNull() && isOptionOf(context, entity, dropdown);
        if (!resolved.visible || button.disabled || (!option && !reachable(context, entity, modal))) {
            continue;
        }
        if (dropdown.isNull() || option) {
            const Vec2 center = resolved.rect.position + (resolved.rect.size * 0.5F);
            state.candidates.push_back(
                {.entity = entity, .center = Vec2{resolved.visual * Vec4{center, 0.0F, 1.0F}}});
        }
        const Vec2 local = Vec2{math::inverse(resolved.visual) * Vec4{pointer.position, 0.0F, 1.0F}};
        // A button scrolled or cut out of its container's view is not under the mouse.
        const bool inClip = !resolved.clipped || within(resolved.clip, pointer.position);
        const bool inside = inClip && within(resolved.rect, local);
        const bool above = hovered.isNull() || resolved.layer > hoveredLayer ||
                           (resolved.layer == hoveredLayer && resolved.depth >= hoveredDepth);
        if (inside && above) {
            hovered = entity;
            hoveredLayer = resolved.layer;
            hoveredDepth = resolved.depth;
        }
    }
    // While the mouse drags a list's content, the buttons it passes over are neither hovered nor focused.
    if (context.resource<const UiScrollDrag>().dragging) {
        hovered = {};
    }
    if (!hovered.isNull()) {
        pointer.overUi = true;
        pointer.hovered = hovered;
    }
    // The mouse takes the focus when it enters a button, not while it rests there; or, in a tool's window,
    // when it presses one.
    if (context.resource<const UiSettings>().focusOnPress) {
        if (screen.mousePressed) {
            focus.focused = hovered;
        }
    } else if (!hovered.isNull() && hovered != state.hovered) {
        focus.focused = hovered;
    }
    state.hovered = hovered;

    const UiWidgetState::Candidate* current = findCandidate(state.candidates, focus.focused);
    if (current == nullptr) {
        focus.focused = {};
    }
    const bool sideways = screen.navLeft || screen.navRight;
    if (screen.navUp || screen.navDown || sideways) {
        UiSlider* slider = current != nullptr ? context.tryGet<UiSlider>(focus.focused) : nullptr;
        // Left and right move the caret of a focused text input, not the focus.
        const bool typing = current != nullptr && context.has<UiTextInput>(focus.focused);
        if (current == nullptr) {
            focus.focused = first(state.candidates);
            if (!focus.focused.isNull()) {
                uiScrollIntoView(context, focus.focused);
            }
        } else if (typing && sideways) {
            // the text input system takes them
        } else if (slider != nullptr && sideways) {
            setSlider(context, focus.focused, *slider,
                      slider->value + (screen.navRight ? slider->step : -slider->step));
        } else {
            const Vec2 direction = screen.navUp     ? Vec2{0.0F, 1.0F}
                                   : screen.navDown ? Vec2{0.0F, -1.0F}
                                   : screen.navLeft ? Vec2{-1.0F, 0.0F}
                                                    : Vec2{1.0F, 0.0F};
            const ecs::Entity next =
                focusNeighbor(state.candidates, focus.focused, current->center, direction);
            if (!next.isNull()) {
                focus.focused = next;
                uiScrollIntoView(context, next); // a list follows the focus
            }
        }
    }

    // A click is a press and a release on the same button.
    if (screen.mousePressed) {
        state.armed = hovered;
    }
    ecs::Entity clicked{};
    bool mouseClick = false;
    if (!state.armed.isNull() && !hovered.isNull() && screen.mouseReleased && hovered == state.armed) {
        clicked = hovered;
        mouseClick = true;
    }
    if (screen.mouseDown && !state.armed.isNull()) {
        if (UiSlider* slider = context.tryGet<UiSlider>(state.armed)) {
            if (const UiResolved* resolved = context.tryGet<const UiResolved>(state.armed);
                resolved != nullptr && resolved->rect.size.x > 0.0F) {
                const Vec2 local = Vec2{math::inverse(resolved->visual) * Vec4{pointer.position, 0.0F, 1.0F}};
                setSlider(context, state.armed, *slider,
                          (local.x - resolved->rect.position.x) / resolved->rect.size.x);
            }
        }
    }
    // Confirm on a draggable picks it up, and while a drag is on it drops or puts it back: the drag system's,
    // so it clicks nothing.
    if (clicked.isNull() && screen.confirm && !focus.focused.isNull() &&
        context.resource<const UiDragState>().source.isNull() && !context.has<UiDraggable>(focus.focused)) {
        clicked = focus.focused;
    }
    // A click of the mouse on the button it clicked a moment ago is the next of a run: a double click is two.
    if (const Time* time = context.tryResource<const Time>()) {
        state.sinceClick += time->unscaledDeltaSeconds();
    }
    if (!clicked.isNull()) {
        const bool again = mouseClick && clicked == state.lastClicked &&
                           state.sinceClick <= context.resource<const UiSettings>().doubleClickSeconds;
        state.clickCount = again ? state.clickCount + 1U : 1U;
        state.lastClicked = mouseClick ? clicked : ecs::Entity{};
        state.sinceClick = 0.0F;
        clicks.send({.entity = clicked, .count = state.clickCount});
        flipToggle(context, clicked);
    }

    for (auto [entity, button] : context.view<UiButton>()) {
        if (button.disabled) {
            button.state = UiButtonState::Disabled;
        } else if (entity == clicked || (entity == state.armed && entity == hovered && screen.mouseDown)) {
            button.state = UiButtonState::Pressed;
        } else if (entity == hovered) {
            button.state = UiButtonState::Hovered;
        } else if (entity == focus.focused) {
            button.state = UiButtonState::Focused;
        } else {
            button.state = UiButtonState::Normal;
        }
    }
    showButtonStates(context);
    if (screen.mouseReleased) {
        state.armed = {};
    }
}

usize previousCodePoint(std::string_view text, usize index) noexcept {
    index = std::min(index, text.size());
    if (index == 0) {
        return 0;
    }
    --index;
    // Back over the continuation bytes (10xxxxxx) of a multi-byte sequence, but never over more than three.
    for (int back = 0; back < 3 && index > 0 && (static_cast<u8>(text[index]) & 0xC0U) == 0x80U; ++back) {
        --index;
    }
    return index;
}

usize nextCodePoint(std::string_view text, usize index) noexcept {
    if (index >= text.size()) {
        return text.size();
    }
    ++index;
    for (int forward = 0;
         forward < 3 && index < text.size() && (static_cast<u8>(text[index]) & 0xC0U) == 0x80U; ++forward) {
        ++index;
    }
    return index;
}

usize codePointCount(std::string_view text) noexcept {
    usize count = 0;
    for (usize index = 0; index < text.size(); index = nextCodePoint(text, index)) {
        ++count;
    }
    return count;
}

namespace {

// The part of the edit that `shift` and the selection decide: the caret moved to `to`, the anchor following
// unless the selection grows.
void moveCaret(UiTextInput& input, usize to, bool extend) {
    input.cursor = to;
    if (!extend) {
        input.anchor = to;
    }
}

// Removes the selection, and puts the caret where it was; true if there was one.
bool removeSelection(UiTextInput& input) {
    if (input.cursor == input.anchor) {
        return false;
    }
    const usize low = std::min(input.cursor, input.anchor);
    const usize high = std::max(input.cursor, input.anchor);
    input.text.erase(low, high - low);
    input.cursor = input.anchor = low;
    return true;
}

// Inserts `text` at the caret in place of the selection, as much of it as `maxChars` allows (whole code
// points).
bool insertText(UiTextInput& input, std::string_view text) {
    bool changed = removeSelection(input);
    usize take = 0;
    usize room =
        input.maxChars == 0
            ? std::numeric_limits<usize>::max()
            : (input.maxChars > codePointCount(input.text) ? input.maxChars - codePointCount(input.text) : 0);
    while (take < text.size() && room > 0) {
        take = nextCodePoint(text, take);
        --room;
    }
    if (take > 0) {
        input.text.insert(input.cursor, text.substr(0, take));
        input.cursor += take;
        input.anchor = input.cursor;
        changed = true;
    }
    return changed;
}

// The selected text.
std::string_view selected(const UiTextInput& input) {
    const usize low = std::min(input.cursor, input.anchor);
    const usize high = std::max(input.cursor, input.anchor);
    return std::string_view(input.text).substr(low, high - low);
}

// Applies one frame of editing to the focused input; true if its text changed.
bool applyEdit(UiTextInput& input, UiScreen& screen) {
    const UiTextEdit& edit = screen.edit;
    input.cursor = std::min(input.cursor, input.text.size());
    input.anchor = std::min(input.anchor, input.text.size());
    bool changed = false;
    if (edit.selectAll) {
        input.anchor = 0;
        input.cursor = input.text.size();
    }
    if ((edit.copy || edit.cut) && input.cursor != input.anchor) {
        screen.copied = std::string(selected(input));
    }
    if (edit.cut) {
        changed = removeSelection(input) || changed;
    }
    if (edit.backspace) {
        if (!removeSelection(input) && input.cursor > 0) {
            const usize from = previousCodePoint(input.text, input.cursor);
            input.text.erase(from, input.cursor - from);
            input.cursor = input.anchor = from;
        }
        changed = true;
    }
    if (edit.del) {
        if (!removeSelection(input) && input.cursor < input.text.size()) {
            input.text.erase(input.cursor, nextCodePoint(input.text, input.cursor) - input.cursor);
        }
        changed = true;
    }
    if (edit.left) {
        // Without shift a selection collapses to its low end, as in any text field.
        moveCaret(input,
                  !edit.shift && input.cursor != input.anchor ? std::min(input.cursor, input.anchor)
                                                              : previousCodePoint(input.text, input.cursor),
                  edit.shift);
    }
    if (edit.right) {
        moveCaret(input,
                  !edit.shift && input.cursor != input.anchor ? std::max(input.cursor, input.anchor)
                                                              : nextCodePoint(input.text, input.cursor),
                  edit.shift);
    }
    if (edit.home) {
        moveCaret(input, 0, edit.shift);
    }
    if (edit.end) {
        moveCaret(input, input.text.size(), edit.shift);
    }
    if (!edit.typed.empty()) {
        changed = insertText(input, edit.typed) || changed;
    }
    if (edit.paste && !edit.pasteText.empty()) {
        changed = insertText(input, edit.pasteText) || changed;
    }
    return changed;
}

} // namespace

void uiTabSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    // Which panel each tab bar shows: the index of the tab that is on, found for every panel of the bar.
    for (auto [entity, panel, rect] : context.view<const UiTabPanel, UiRect>()) {
        bool shown = false;
        for (const auto& [tab, toggle, group, index] :
             context.view<const UiToggle, const UiToggleGroup, const UiTabIndex>()) {
            if (toggle.on && group.group == panel.group && index.index == panel.index) {
                shown = true;
                break;
            }
        }
        rect.visible = shown;
    }
    showToggleMarks(context);
}

void uiDropdownSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    UiFocus& focus = context.resource<UiFocus>();

    // A click on a field opens or closes its list; a click on an option of an open list picks it.
    context.readEvents<UiClicked>([&](const UiClicked& click) {
        if (UiDropdown* dropdown = context.tryGet<UiDropdown>(click.entity)) {
            if (dropdown->open) {
                dropdown->open = false;
            } else {
                openList(context, click.entity, *dropdown, focus);
            }
            return;
        }
        const UiDropdownOption* option = context.tryGet<const UiDropdownOption>(click.entity);
        UiDropdown* owner = option != nullptr ? context.tryGet<UiDropdown>(option->dropdown) : nullptr;
        if (owner == nullptr || !owner->open) {
            return;
        }
        if (owner->selected != option->index) {
            owner->selected = option->index;
            context.sendEvent(UiDropdownChanged{.entity = option->dropdown, .selected = option->index});
        }
        owner->open = false;
        focus.focused = option->dropdown;
    });

    // Cancel closes the list and gives the focus back to its field; a press outside the field and the list
    // closes it and leaves the focus where the mouse put it.
    if (screen.cancel || screen.mousePressed) {
        const Vec2 point = context.resource<const UiPointer>().position;
        for (auto [entity, dropdown] : context.view<UiDropdown>()) {
            if (!dropdown.open) {
                continue;
            }
            if (screen.cancel) {
                dropdown.open = false;
                focus.focused = entity;
                continue;
            }
            bool inside = isOn(context, entity, point);
            for (const auto& [list, of] : context.view<const UiDropdownList>()) {
                inside = inside || (of.dropdown == entity && isOn(context, list, point));
            }
            dropdown.open = inside;
        }
    }

    showDropdowns(context);
}

void uiTooltipSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    UiTooltipState& state = context.resource<UiTooltipState>();

    // Whichever moved last picks the rect: the mouse the one under it, the keyboard or gamepad the focus.
    if (screen.mousePosition != state.lastMouse || screen.mousePressed) {
        state.keyboard = false;
    }
    if (screen.navUp || screen.navDown || screen.navLeft || screen.navRight) {
        state.keyboard = true;
    }
    state.lastMouse = screen.mousePosition;
    // Nothing shows a tip while a drag is on.
    const bool dragging = !context.resource<const UiDragState>().source.isNull();
    ecs::Entity target{};
    if (!dragging && state.keyboard) {
        const ecs::Entity focused = context.resource<const UiFocus>().focused;
        if (!focused.isNull() && context.has<UiTooltip>(focused)) {
            target = focused;
        }
    } else if (!dragging) {
        target = tooltipUnder(context, context.resource<const UiPointer>().position, activeModal(context));
    }
    if (target != state.target) {
        state.target = target;
        state.rested = 0.0F;
        state.dismissed = false;
    } else {
        state.rested += context.resource<const Time>().unscaledDeltaSeconds();
    }
    // A press or confirm uses the rect: its tip goes away until another rect is picked.
    if (!target.isNull() && (screen.mousePressed || screen.confirm)) {
        state.dismissed = true;
    }

    ecs::Entity shown{};
    const UiTooltip* tooltip = target.isNull() ? nullptr : context.tryGet<const UiTooltip>(target);
    const UiResolved* resolved = target.isNull() ? nullptr : context.tryGet<const UiResolved>(target);
    if (tooltip != nullptr && resolved != nullptr && !state.dismissed && state.rested >= tooltip->delay) {
        shown = tooltip->tip;
        placeTip(context, shown, screenBounds(*resolved), tooltip->gap,
                 uiScreenSize(context.resource<const UiSettings>(), screen.outputSize));
    }
    for (const auto& [entity, each] : context.view<const UiTooltip>()) {
        if (UiRect* rect = context.tryGet<UiRect>(each.tip)) {
            rect->visible = !shown.isNull() && each.tip == shown;
        }
    }
}

void uiModalSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    UiFocus& focus = context.resource<UiFocus>();
    UiPointer& pointer = context.resource<UiPointer>();

    // A modal the player dismisses closes before the others are looked at, and gives back the focus below.
    // While a dropdown or menu is open, cancel and presses belong to it, and while a drag is on, cancel puts
    // back what is dragged.
    const ecs::Entity active = activeModal(context);
    const UiModal* modal = active.isNull() ? nullptr : context.tryGet<const UiModal>(active);
    UiRect* rect = active.isNull() ? nullptr : context.tryGet<UiRect>(active);
    if (modal != nullptr && rect != nullptr && openPopup(context).isNull() &&
        context.resource<const UiDragState>().source.isNull()) {
        const bool cancelled = screen.cancel && modal->closeOnCancel;
        const bool pressedOutside =
            screen.mousePressed && modal->closeOnOutsidePress && !isOn(context, active, pointer.position);
        if (cancelled || pressedOutside) {
            rect->visible = false;
            context.sendEvent(UiModalDismissed{.entity = active});
        }
    }

    // The focus moves into a modal that opened and back out of one that closed.
    for (auto [entity, each] : context.view<UiModal>()) {
        const bool open = isOpen(context, entity);
        if (open && !each.shown) {
            each.returnFocus = focus.focused;
            focus.focused = each.firstFocus;
        } else if (!open && each.shown) {
            if (!each.returnFocus.isNull() && context.isAlive(each.returnFocus)) {
                focus.focused = each.returnFocus;
            }
            each.returnFocus = {};
        }
        each.shown = open;
    }

    if (!activeModal(context).isNull()) {
        pointer.overUi = true;
    }
}

void uiDragSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    UiDragState& state = context.resource<UiDragState>();
    UiPointer& pointer = context.resource<UiPointer>();
    const ecs::Entity focused = context.resource<const UiFocus>().focused;
    const ecs::Entity modal = activeModal(context);

    // A drag starts when the mouse moves far enough with the button held after a press on a draggable (or on
    // a rect inside one), or on confirm while a draggable has the focus.
    bool pickedUpNow = false;
    if (state.source.isNull()) {
        if (screen.mousePressed) {
            const ecs::Entity under = selfOrAncestorWith<UiDraggable>(context, pointer.hovered);
            state.pressed = !under.isNull() && canPickUp(context, under, modal) ? under : ecs::Entity{};
            state.start = pointer.position;
        }
        const UiDraggable* pressed =
            state.pressed.isNull() ? nullptr : context.tryGet<const UiDraggable>(state.pressed);
        if (!screen.mouseDown || pressed == nullptr) {
            state.pressed = {};
        } else if (math::length(pointer.position - state.start) >= pressed->threshold) {
            pickUp(context, state, state.pressed, state.start, false);
            pickedUpNow = true;
        }
        if (!pickedUpNow && screen.confirm && !focused.isNull() && context.has<UiDraggable>(focused) &&
            canPickUp(context, focused, modal)) {
            pickUp(context, state, focused, focusPoint(context, focused, Vec2{0.0F}), true);
            pickedUpNow = true;
        }
    }

    if (!state.source.isNull()) {
        const UiDraggable* draggable =
            context.isAlive(state.source) ? context.tryGet<const UiDraggable>(state.source) : nullptr;
        if (draggable == nullptr || !reachable(context, state.source, modal)) {
            endDrag(context, state, {});
        } else {
            // The mouse drags to the target under it; the keyboard and gamepad to the target they focus.
            const ecs::Entity source = state.source;
            Vec2 point = pointer.position;
            ecs::Entity target{};
            if (state.keyboard) {
                point = focusPoint(context, focused, state.start);
                const UiDropTarget* drop =
                    focused.isNull() ? nullptr : context.tryGet<const UiDropTarget>(focused);
                if (drop != nullptr && takes(context, focused, *drop, source, *draggable) &&
                    reachable(context, focused, modal)) {
                    target = focused;
                }
            } else {
                target = topmostUnder<UiDropTarget>(
                    context, pointer.position, modal, [&](ecs::Entity entity, const UiDropTarget& drop) {
                        return takes(context, entity, drop, source, *draggable);
                    });
            }
            state.target = target;
            follow(context, state, point,
                   uiScreenSize(context.resource<const UiSettings>(), screen.outputSize));
            // The mouse lets go; the keyboard and gamepad confirm on a target that takes it, or on the source
            // to put it back. The input that picked it up does not drop it.
            const bool letGo = state.keyboard ? screen.confirm && (!target.isNull() || focused == source)
                                              : !screen.mouseDown;
            if (!pickedUpNow && screen.cancel) {
                endDrag(context, state, {});
            } else if (!pickedUpNow && letGo) {
                endDrag(context, state, target);
            }
        }
    }

    // Only the ghost of the drag shows; several draggables can share it.
    for (const auto& [entity, each] : context.view<const UiDraggable>()) {
        if (UiRect* rect = context.tryGet<UiRect>(each.ghost)) {
            rect->visible = !state.source.isNull() && each.ghost == state.ghost;
        }
    }
    if (!state.source.isNull()) {
        pointer.overUi = true;
    }
}

void uiScrollDragSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    UiPointer& pointer = context.resource<UiPointer>();
    UiScrollDrag& drag = context.resource<UiScrollDrag>();

    // A press picks the topmost scroll under it that can move, unless what it pressed drags by itself: a
    // slider, a scroll bar or a draggable (which the drag system took note of this frame).
    const UiDragState& items = context.resource<const UiDragState>();
    if (screen.mousePressed) {
        drag = {};
        const ecs::Entity armed = context.resource<const UiWidgetState>().armed;
        const bool dragsItself =
            !items.pressed.isNull() ||
            (!armed.isNull() && (context.has<UiSlider>(armed) || context.has<UiScrollBar>(armed)));
        const ecs::Entity pressed =
            dragsItself
                ? ecs::Entity{}
                : topmostUnder<UiScroll>(context, pointer.position, activeModal(context),
                                         [](ecs::Entity, const UiScroll& scroll) {
                                             return scroll.dragContent && scroll.maxOffset() != Vec2{0.0F};
                                         });
        if (const UiScroll* scroll = pressed.isNull() ? nullptr : context.tryGet<const UiScroll>(pressed)) {
            drag = {.scroll = pressed,
                    .start = pointer.position,
                    .startOffset = scroll->offset,
                    .dragging = false};
        }
    }
    if (drag.scroll.isNull()) {
        return;
    }
    UiScroll* const scroll = context.isAlive(drag.scroll) ? context.tryGet<UiScroll>(drag.scroll) : nullptr;
    if (!screen.mouseDown || scroll == nullptr || !items.source.isNull()) {
        drag = {}; // let go, or gone, or a draggable picked up by the keyboard meanwhile
        return;
    }
    const Vec2 moved = pointer.position - drag.start;
    const Vec2 along{scroll->horizontal ? moved.x : 0.0F, scroll->vertical ? moved.y : 0.0F};
    if (!drag.dragging) {
        if (math::length(along) < scroll->dragThreshold) {
            return; // still a press: a release clicks the button under it
        }
        drag.dragging = true;
        context.resource<UiWidgetState>().armed = {};
    }
    // The content follows the mouse: up in UI units moves it up, which is a larger offset down.
    const Vec2 most = scroll->maxOffset();
    const Vec2 wanted = drag.startOffset + Vec2{-along.x, along.y};
    scroll->offset = {std::clamp(wanted.x, 0.0F, most.x), std::clamp(wanted.y, 0.0F, most.y)};
    pointer.overUi = true;
}

namespace {

// What each input shows: its text, or its placeholder while it is empty and not `focused`.
void showTextInputs(ecs::SystemContext& context, ecs::Entity focused) {
    for (auto [entity, input, text] : context.view<const UiTextInput, Text>()) {
        const std::string& shown = input.text.empty() && entity != focused ? input.placeholder : input.text;
        if (text.text != shown) {
            text.text = shown;
        }
    }
}

} // namespace

void uiTextInputSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    UiScreen& screen = context.resource<UiScreen>();
    const ecs::Entity focused = context.resource<const UiFocus>().focused;
    auto& changed = context.resource<ecs::Events<UiTextChanged>>();
    auto& submitted = context.resource<ecs::Events<UiTextSubmitted>>();
    screen.copied.clear();
    if (!focused.isNull()) {
        if (UiTextInput* input = context.tryGet<UiTextInput>(focused)) {
            if (applyEdit(*input, screen)) {
                changed.send({.entity = focused});
            }
            if (screen.confirm) {
                submitted.send({.entity = focused});
            }
        }
    }
    showTextInputs(context, focused);
}

void uiProgressSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().unscaledDeltaSeconds();
    for (auto [entity, bar] : context.view<UiProgressBar>()) {
        bar.value = std::clamp(bar.value, 0.0F, 1.0F);
        if (bar.value >= bar.trail) {
            bar.trail = bar.value;
            bar.hold = bar.trailDelay;
        } else if (bar.hold > 0.0F) {
            bar.hold -= dt;
        } else {
            bar.trail = std::max(bar.value, bar.trail - (bar.trailSpeed * dt));
        }
    }
}

// ---- scroll bars (#592) -----------------------------------------------------------------------------------

namespace {

// The length of a scroll bar's thumb for a track of `track` units, and how far along the track it sits.
struct ThumbPlace {
    f32 length = 0.0F;
    f32 start = 0.0F;
    f32 room = 0.0F; // the track less the thumb: how far the thumb can move
};

ThumbPlace thumbPlace(const UiScrollBar& bar, const UiScroll& scroll, f32 track) {
    const f32 content = bar.vertical ? scroll.contentSize.y : scroll.contentSize.x;
    const f32 view = bar.vertical ? scroll.viewSize.y : scroll.viewSize.x;
    const f32 range = bar.vertical ? scroll.maxOffset().y : scroll.maxOffset().x;
    const f32 offset = bar.vertical ? scroll.offset.y : scroll.offset.x;
    ThumbPlace place;
    place.length = content > view && content > 0.0F
                       ? std::clamp(track * view / content, std::min(bar.minThumb, track), track)
                       : track;
    place.room = std::max(track - place.length, 0.0F);
    place.start = range > 0.0F ? place.room * std::clamp(offset / range, 0.0F, 1.0F) : 0.0F;
    return place;
}

} // namespace

void uiScrollBarSystem(ecs::SystemContext& context) {
    const UiScreen& screen = context.resource<const UiScreen>();
    const UiPointer& pointer = context.resource<const UiPointer>();
    const UiWidgetState& state = context.resource<const UiWidgetState>();
    for (auto [entity, bar] : context.view<UiScrollBar>()) {
        UiScroll* scroll = context.tryGet<UiScroll>(bar.scroll);
        const UiResolved* track = context.tryGet<const UiResolved>(entity);
        if (scroll == nullptr || track == nullptr) {
            continue;
        }
        const Vec2 range = scroll->maxOffset();
        if (bar.hideWhenFits) {
            if (UiRect* rect = context.tryGet<UiRect>(entity)) {
                rect->visible = (bar.vertical ? range.y : range.x) > 0.0F;
            }
        }
        const f32 length = bar.vertical ? track->rect.size.y : track->rect.size.x;
        if (length <= 0.0F) {
            continue;
        }

        // Where the pointer is along the track, from its start (the top of a vertical one).
        const Vec2 local = Vec2{math::inverse(track->visual) * Vec4{pointer.position, 0.0F, 1.0F}};
        const f32 along = bar.vertical ? (track->rect.position.y + track->rect.size.y) - local.y
                                       : local.x - track->rect.position.x;
        ThumbPlace place = thumbPlace(bar, *scroll, length);
        if (screen.mousePressed && state.armed == entity) {
            bar.dragging = true;
            const bool onThumb = along >= place.start && along <= place.start + place.length;
            bar.grab = onThumb ? along - place.start : place.length * 0.5F;
        }
        if (!screen.mouseDown) {
            bar.dragging = false;
        }
        if (bar.dragging && place.room > 0.0F) {
            const f32 share = std::clamp((along - bar.grab) / place.room, 0.0F, 1.0F);
            f32& offset = bar.vertical ? scroll->offset.y : scroll->offset.x;
            offset = share * (bar.vertical ? range.y : range.x);
            place = thumbPlace(bar, *scroll, length);
        }

        if (UiRect* thumb = context.tryGet<UiRect>(bar.thumb)) {
            if (bar.vertical) {
                thumb->anchorMin = thumb->anchorMax = thumb->pivot = {0.5F, 1.0F};
                thumb->position = {0.0F, -place.start};
                thumb->size.y = place.length;
            } else {
                thumb->anchorMin = thumb->anchorMax = thumb->pivot = {0.0F, 0.5F};
                thumb->position = {place.start, 0.0F};
                thumb->size.x = place.length;
            }
        }
    }
}

// ---- number fields (#1038) -------------------------------------------------------------------------------

namespace {

// `value` within the field's limits, rounded to its step.
f64 limited(const UiNumberField& field, f64 value) {
    if (field.step > 0.0) {
        value = std::round(value / field.step) * field.step;
    }
    return std::clamp(value, std::min(field.min, field.max), field.max);
}

// The number `text` holds, spaces around it allowed; nothing for any other text.
std::optional<f64> parsedNumber(std::string_view text) {
    const usize begin = text.find_first_not_of(" \t");
    if (begin == std::string_view::npos) {
        return std::nullopt;
    }
    text = text.substr(begin, text.find_last_not_of(" \t") - begin + 1);
    if (text.starts_with('+')) {
        text.remove_prefix(1);
    }
    f64 value = 0.0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

void setNumber(ecs::SystemContext& context, ecs::Entity entity, UiNumberField& field, f64 value) {
    const f64 next = limited(field, value);
    if (next != field.value) {
        field.value = next;
        context.resource<ecs::Events<UiValueChanged>>().send(
            {.entity = entity, .value = static_cast<f32>(next)});
    }
}

// A number field's text: `value` with `decimals`, without the minus of a value that rounds to zero.
std::string numberText(f64 value, u32 decimals) {
    std::string text = std::format("{:.{}f}", value, decimals);
    if (text.starts_with('-') && text.find_first_not_of("0.", 1) == std::string::npos) {
        text.erase(0, 1);
    }
    return text;
}

} // namespace

namespace {

// The number of `field` in its input and on its Text, unless it is being typed in, which shows what is typed.
void showNumber(const UiNumberField& field, UiTextInput& input, Text* text) {
    if (!field.editing) {
        std::string shown = numberText(field.value, field.decimals);
        if (input.text != shown) {
            input.text = std::move(shown);
        }
        input.anchor = input.cursor = input.text.size();
    }
    if (text != nullptr && text->text != input.text) {
        text->text = input.text;
    }
}

} // namespace

void uiNumberFieldSystem(ecs::SystemContext& context) {
    const UiScreen& screen = context.resource<const UiScreen>();
    const UiPointer& pointer = context.resource<const UiPointer>();
    const UiWidgetState& state = context.resource<const UiWidgetState>();
    const bool focusOnPress = context.resource<const UiSettings>().focusOnPress;
    UiFocus& focus = context.resource<UiFocus>();
    for (auto [entity, field, input] : context.view<UiNumberField, UiTextInput>()) {
        // A press and a move sideways past the threshold drag the value; a press without one is a click.
        if (screen.mousePressed && state.armed == entity && !field.editing) {
            field.pressed = true;
            field.dragging = false;
            field.pressX = pointer.position.x;
            field.startValue = field.value;
        }
        if (field.pressed && screen.mouseDown) {
            const f32 moved = pointer.position.x - field.pressX;
            if (!field.dragging && std::abs(moved) > field.threshold) {
                field.dragging = true;
            }
            if (field.dragging) {
                setNumber(context, entity, field, field.startValue + (moved * field.dragSpeed));
            }
        }
        if (field.pressed && !screen.mouseDown) {
            field.pressed = false;
            // A drag leaves nothing to type: the keys go back to the window.
            if (field.dragging && focus.focused == entity) {
                focus.focused = {};
            }
            field.dragging = false;
        }

        // Typing starts when the field has the focus and no press is on it, with all of its text selected.
        const bool focused = focus.focused == entity;
        if (focused && !field.editing && !field.pressed) {
            field.editing = true;
            field.startValue = field.value;
            input.text = numberText(field.value, field.decimals);
            input.anchor = 0;
            input.cursor = input.text.size();
        } else if (field.editing) {
            const bool cancel = focused && screen.cancel;
            if (cancel || !focused || screen.confirm) {
                field.editing = false;
                if (!cancel) {
                    if (const std::optional<f64> typed = parsedNumber(input.text)) {
                        setNumber(context, entity, field, *typed);
                    }
                }
                if (focused && focusOnPress) {
                    focus.focused = {};
                }
            }
        }
        // The text input system ran before this one: the Text shows the number this frame, not the next.
        showNumber(field, input, context.tryGet<Text>(entity));
    }
}

// ---- splitters (#1038) -----------------------------------------------------------------------------------

void uiSplitterSystem(ecs::SystemContext& context) {
    const UiScreen& screen = context.resource<const UiScreen>();
    const UiPointer& pointer = context.resource<const UiPointer>();
    const UiWidgetState& state = context.resource<const UiWidgetState>();
    for (auto [entity, splitter] : context.view<UiSplitter>()) {
        const Parent* parent = context.tryGet<const Parent>(entity);
        const UiContainer* container =
            parent != nullptr ? context.tryGet<const UiContainer>(parent->entity) : nullptr;
        const UiResolved* box =
            parent != nullptr ? context.tryGet<const UiResolved>(parent->entity) : nullptr;
        const UiRect* barRect = context.tryGet<const UiRect>(entity);
        UiRect* first = context.tryGet<UiRect>(splitter.first);
        UiRect* second = context.tryGet<UiRect>(splitter.second);
        if (container == nullptr || box == nullptr || barRect == nullptr || first == nullptr ||
            second == nullptr) {
            continue;
        }
        const bool horizontal = container->kind == UiLayoutKind::Horizontal;
        if (!horizontal && container->kind != UiLayoutKind::Vertical) {
            continue;
        }
        // The room along the container, inside its padding, less the bar and the spacing on both sides of it.
        const Vec4& padding = container->padding;
        const f32 inside =
            horizontal ? box->rect.size.x - padding.x - padding.z : box->rect.size.y - padding.y - padding.w;
        const f32 bar = horizontal ? barRect->size.x : barRect->size.y;
        const f32 room = inside - bar - 2.0F * container->spacing;
        if (room <= 0.0F) {
            continue;
        }

        // Where the pointer is along the container, from the start of its room (its left, or its top).
        const Vec2 local = Vec2{math::inverse(box->visual) * Vec4{pointer.position, 0.0F, 1.0F}};
        const f32 along = horizontal ? local.x - (box->rect.position.x + padding.x)
                                     : (box->rect.position.y + box->rect.size.y - padding.w) - local.y;
        const f32 barStart = splitter.fraction * room + container->spacing;
        if (screen.mousePressed && state.armed == entity) {
            splitter.dragging = true;
            splitter.grab = along - barStart;
        }
        if (!screen.mouseDown) {
            splitter.dragging = false;
        }
        if (splitter.dragging) {
            splitter.fraction = (along - splitter.grab - container->spacing) / room;
        }
        const f32 limit = std::max(room - splitter.minSecond, 0.0F);
        const f32 firstSize =
            std::max(std::min(std::clamp(splitter.fraction, 0.0F, 1.0F) * room, limit), splitter.minFirst);
        splitter.fraction = std::clamp(firstSize / room, 0.0F, 1.0F);
        const f32 secondSize = std::max(room - firstSize, 0.0F);
        if (horizontal) {
            first->size.x = firstSize;
            second->size.x = secondSize;
        } else {
            first->size.y = firstSize;
            second->size.y = secondSize;
        }
    }
}

// ---- trees (#1038) ---------------------------------------------------------------------------------------

namespace {

// Every row the tree systems walk has a UiTreeRow: they found them by it.
UiTreeRow& rowAt(ecs::SystemContext& context, ecs::Entity entity) {
    return *context.tryGet<UiTreeRow>(entity);
}

// The row of item `id` among `state.rowOf`, sorted by id, or null.
ecs::Entity findRow(const UiTreeState& state, u64 id) {
    const auto found = std::ranges::lower_bound(state.rowOf, id, {}, &std::pair<u64, ecs::Entity>::first);
    return found != state.rowOf.end() && found->first == id ? found->second : ecs::Entity{};
}

// The rows of the tree `treeEntity` in `state.rows`, in the order they show, and the row of each item in
// `state.rowOf`, with whether each row has children. False for a tree without children.
bool gatherRows(ecs::SystemContext& context, ecs::Entity treeEntity, UiTreeState& state) {
    const Children* children = context.tryGet<const Children>(treeEntity);
    if (children == nullptr) {
        return false;
    }
    std::vector<ecs::Entity>& rows = state.rows;
    std::vector<std::pair<u64, ecs::Entity>>& rowOf = state.rowOf;
    rows.clear();
    rowOf.clear();
    for (const ecs::Entity child : children->entities) {
        if (const UiTreeRow* row = context.tryGet<const UiTreeRow>(child);
            row != nullptr && row->tree == treeEntity) {
            rows.push_back(child);
            rowOf.emplace_back(row->id, child);
        }
    }
    // Sorted in place, as a stable sort takes a buffer; of two rows of one item, the entity of the lower
    // index is its row.
    std::ranges::sort(rowOf, [](const std::pair<u64, ecs::Entity>& a, const std::pair<u64, ecs::Entity>& b) {
        return a.first != b.first ? a.first < b.first : a.second.index() < b.second.index();
    });
    const auto [duplicates, end] = std::ranges::unique(rowOf, {}, &std::pair<u64, ecs::Entity>::first);
    rowOf.erase(duplicates, end);
    for (const ecs::Entity entity : rows) {
        rowAt(context, entity).hasChildren = false;
    }
    for (const ecs::Entity entity : rows) {
        const u64 parent = rowAt(context, entity).parent;
        if (const ecs::Entity above = findRow(state, parent); !above.isNull()) {
            rowAt(context, above).hasChildren = true;
        }
    }
    return true;
}

// The depth and indent of each row gathered in `state`, whether it shows (a row under a closed one is hidden)
// and whether it is selected in `tree`.
void showRows(ecs::SystemContext& context, const UiTree& tree, const UiTreeState& state) {
    for (const ecs::Entity entity : state.rows) {
        UiTreeRow& row = rowAt(context, entity);
        u32 depth = 0;
        bool shown = true;
        u64 parent = row.parent;
        while (parent != 0 &&
               depth < state.rows.size()) { // a loop of parents ends after as many steps as rows
            const ecs::Entity aboveRow = findRow(state, parent);
            if (aboveRow.isNull()) {
                break;
            }
            const UiTreeRow& above = rowAt(context, aboveRow);
            shown = shown && above.expanded;
            parent = above.parent;
            ++depth;
        }
        row.depth = depth;
        if (UiRect* rect = context.tryGet<UiRect>(entity)) {
            rect->visible = shown;
        }
        if (UiContainer* container = context.tryGet<UiContainer>(entity)) {
            container->padding.x = static_cast<f32>(depth) * tree.indent;
        }
        if (UiToggle* toggle = context.tryGet<UiToggle>(entity)) {
            toggle->on = std::ranges::find(tree.selected, row.id) != tree.selected.end();
        }
    }
}

// Each arrow shows on a row with children, on when the row is open.
void showArrows(ecs::SystemContext& context) {
    for (auto [entity, arrow, rect] : context.view<const UiTreeArrow, UiRect>()) {
        if (const UiTreeRow* row = context.tryGet<const UiTreeRow>(arrow.row)) {
            rect.visible = row->hasChildren;
            if (UiToggle* toggle = context.tryGet<UiToggle>(entity)) {
                toggle->on = row->expanded;
            }
        }
    }
}

// The rows and arrows of every tree as the trees say, with no input: for rows made after the tree system ran.
void showTrees(ecs::SystemContext& context) {
    UiTreeState& state = context.resource<UiTreeState>();
    for (auto [treeEntity, tree] : context.view<const UiTree>()) {
        if (gatherRows(context, treeEntity, state)) {
            showRows(context, tree, state);
        }
    }
    showArrows(context);
}

} // namespace

void uiTreeSystem(ecs::SystemContext& context) {
    const UiScreen& screen = context.resource<const UiScreen>();
    const UiPointer& pointer = context.resource<const UiPointer>();
    auto& selectedEvents = context.resource<ecs::Events<UiTreeSelected>>();
    auto& droppedEvents = context.resource<ecs::Events<UiTreeDropped>>();
    // Lists kept from frame to frame, so a steady frame allocates nothing.
    UiTreeState& state = context.resource<UiTreeState>();
    std::vector<ecs::Entity>& clicked = state.clicked;
    const std::vector<ecs::Entity>& rows = state.rows;

    // The clicks and drops of the frame on rows and arrows.
    clicked.clear();
    context.readEvents<UiClicked>([&](const UiClicked& click) { clicked.push_back(click.entity); });
    context.readEvents<UiDropped>([&](const UiDropped& drop) {
        const UiTreeRow* row = context.tryGet<const UiTreeRow>(drop.entity);
        if (row == nullptr) {
            return;
        }
        if (drop.target == row->tree) {
            droppedEvents.send({.tree = row->tree, .item = row->id, .target = 0, .place = UiTreePlace::Into});
            return;
        }
        const UiTreeRow* onto = context.tryGet<const UiTreeRow>(drop.target);
        const UiResolved* rect = context.tryGet<const UiResolved>(drop.target);
        if (onto == nullptr || onto->tree != row->tree || onto->id == row->id || rect == nullptr) {
            return;
        }
        // Its top quarter puts it before the row, its bottom quarter after, its middle into it.
        const Vec2 local = Vec2{math::inverse(rect->visual) * Vec4{pointer.position, 0.0F, 1.0F}};
        const f32 fromTop = rect->rect.position.y + rect->rect.size.y - local.y;
        const f32 quarter = rect->rect.size.y * 0.25F;
        const UiTreePlace place = fromTop < quarter                       ? UiTreePlace::Before
                                  : fromTop > rect->rect.size.y - quarter ? UiTreePlace::After
                                                                          : UiTreePlace::Into;
        droppedEvents.send({.tree = row->tree, .item = row->id, .target = onto->id, .place = place});
    });

    const auto shows = [&context](ecs::Entity entity) {
        const UiRect* rect = context.tryGet<const UiRect>(entity);
        return rect == nullptr || rect->visible;
    };
    for (auto [treeEntity, tree] : context.view<UiTree>()) {
        if (!gatherRows(context, treeEntity, state)) {
            continue;
        }

        // Arrows open and close their rows; a click on a row selects.
        bool changed = false;
        for (const ecs::Entity entity : clicked) {
            if (const UiTreeArrow* arrow = context.tryGet<const UiTreeArrow>(entity)) {
                if (UiTreeRow* row = context.tryGet<UiTreeRow>(arrow->row);
                    row != nullptr && row->tree == treeEntity) {
                    row->expanded = !row->expanded;
                }
                continue;
            }
            const UiTreeRow* row = context.tryGet<const UiTreeRow>(entity);
            if (row == nullptr || row->tree != treeEntity) {
                continue;
            }
            const usize countBefore = tree.selected.size();
            const u64 firstBefore = countBefore == 1 ? tree.selected.front() : 0;
            bool edited = true;
            if (tree.multiple && screen.control) {
                if (const auto found = std::ranges::find(tree.selected, row->id);
                    found != tree.selected.end()) {
                    tree.selected.erase(found);
                } else {
                    tree.selected.push_back(row->id);
                }
                tree.anchor = row->id;
            } else if (tree.multiple && screen.shift && !findRow(state, tree.anchor).isNull()) {
                // Every shown row from the anchor to this one, both included.
                const auto indexOf = [&](u64 id) {
                    return static_cast<usize>(std::ranges::find(rows, findRow(state, id)) - rows.begin());
                };
                const usize from = std::min(indexOf(tree.anchor), indexOf(row->id));
                const usize to = std::max(indexOf(tree.anchor), indexOf(row->id));
                tree.selected.clear();
                for (usize index = from; index <= to; ++index) {
                    if (index == from || index == to || shows(rows[index])) {
                        tree.selected.push_back(rowAt(context, rows[index]).id);
                    }
                }
            } else {
                // A click on the one row selected changes nothing.
                edited = countBefore != 1 || firstBefore != row->id;
                tree.selected.assign(1, row->id);
                tree.anchor = row->id;
            }
            changed = changed || edited;
        }
        // Items that have no row any more are no longer selected.
        const usize was = tree.selected.size();
        std::erase_if(tree.selected, [&](u64 id) { return findRow(state, id).isNull(); });
        changed = changed || tree.selected.size() != was;
        if (changed) {
            selectedEvents.send({.tree = treeEntity});
        }

        showRows(context, tree, state);
    }
    showArrows(context);
}

// ---- what Update changed ---------------------------------------------------------------------------------

void uiWidgetLateSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    showTrees(context); // first: it turns the toggles of rows on and off
    for (auto [entity, field, input] : context.view<const UiNumberField, UiTextInput>()) {
        showNumber(field, input, context.tryGet<Text>(entity));
    }
    showTextInputs(context, context.resource<const UiFocus>().focused);
    showToggleMarks(context);
    showDropdowns(context);
    showButtonStates(context);
}

// ---- menus (#1038)

namespace {

// The first item of `menu`'s list that can take the focus, in the order the list holds its items, or null.
ecs::Entity firstItem(ecs::SystemContext& context, ecs::Entity menu) {
    for (const auto& [list, of] : context.view<const UiMenuList>()) {
        const Children* children = of.menu == menu ? context.tryGet<const Children>(list) : nullptr;
        if (children == nullptr) {
            continue;
        }
        for (const ecs::Entity child : children->entities) {
            const UiButton* button = context.tryGet<const UiButton>(child);
            const UiMenuItem* item = context.tryGet<const UiMenuItem>(child);
            if (item != nullptr && item->menu == menu && button != nullptr && !button->disabled) {
                return child;
            }
        }
    }
    return {};
}

// Opens `entity` from `source` (null for its title or the game) and closes every other menu; the focus goes
// to its first item.
void openMenu(ecs::SystemContext& context, ecs::Entity entity, ecs::Entity source, UiFocus& focus) {
    for (auto [other, menu] : context.view<UiMenu>()) {
        menu.open = other == entity;
        if (other == entity) {
            menu.source = source;
        }
    }
    focus.focused = firstItem(context, entity);
}

// Closes `entity` and gives the focus back to its title, or to the button that opened it as a context menu.
void closeMenu(ecs::SystemContext& context, ecs::Entity entity, UiMenu& menu, UiFocus& focus) {
    menu.open = false;
    if (context.has<UiButton>(entity)) {
        focus.focused = entity;
    } else if (!menu.source.isNull() && context.has<UiButton>(menu.source)) {
        focus.focused = menu.source;
    } else {
        focus.focused = {};
    }
}

// Whether `point` is on `entity`'s title or on its list.
bool onMenu(ecs::SystemContext& context, ecs::Entity entity, Vec2 point) {
    bool on = context.has<UiButton>(entity) && isOn(context, entity, point);
    for (const auto& [list, of] : context.view<const UiMenuList>()) {
        on = on || (of.menu == entity && isOn(context, list, point));
    }
    return on;
}

// The rect under `point` whose UiContextMenu takes a right press there: the topmost rect, or the nearest of
// its ancestors with one. Null if there is none, or it is out of the open modal's reach.
ecs::Entity contextTarget(ecs::SystemContext& context, ecs::Entity under, ecs::Entity modal) {
    ecs::Entity current = under;
    for (u32 level = 0; !current.isNull() && level <= kMaxHierarchyDepth; ++level) {
        if (context.has<UiContextMenu>(current)) {
            return reachable(context, current, modal) ? current : ecs::Entity{};
        }
        const Parent* parent = context.tryGet<const Parent>(current);
        current = parent != nullptr ? parent->entity : ecs::Entity{};
    }
    return {};
}

} // namespace

void uiMenuSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    const UiPointer& pointer = context.resource<const UiPointer>();
    UiFocus& focus = context.resource<UiFocus>();
    const Vec2 screenSize = uiScreenSize(context.resource<const UiSettings>(), screen.outputSize);
    // Only a mouse that moves opens a title under it, so left and right can leave the one it rests on.
    UiMenuState& state = context.resource<UiMenuState>();
    const bool moved = screen.mousePosition != state.lastMouse;
    state.lastMouse = screen.mousePosition;

    // A right press opens the context menu of the rect under the mouse, at the mouse, and closes any other;
    // on an open list it does nothing.
    if (screen.mouseSecondaryPressed) {
        bool onOpenList = false;
        for (const auto& [list, of] : context.view<const UiMenuList>()) {
            const UiMenu* menu = context.tryGet<const UiMenu>(of.menu);
            onOpenList =
                onOpenList || (menu != nullptr && menu->open && isOn(context, list, pointer.position));
        }
        const ecs::Entity target =
            onOpenList ? ecs::Entity{} : contextTarget(context, pointer.hovered, activeModal(context));
        const UiContextMenu* opener = target.isNull() ? nullptr : context.tryGet<const UiContextMenu>(target);
        if (!onOpenList) {
            for (auto [entity, menu] : context.view<UiMenu>()) {
                menu.open = false;
            }
        }
        if (opener != nullptr && context.has<UiMenu>(opener->menu)) {
            openMenu(context, opener->menu, target, focus);
            for (auto [list, of, rect] : context.view<const UiMenuList, UiRect>()) {
                if (of.menu != opener->menu) {
                    continue;
                }
                // Its top left corner at the mouse, flipped up or moved in where the screen ends.
                Vec2 corner{pointer.position.x, pointer.position.y - rect.size.y};
                if (corner.y < 0.0F) {
                    corner.y = pointer.position.y;
                }
                corner.x = std::clamp(corner.x, 0.0F, std::max(screenSize.x - rect.size.x, 0.0F));
                corner.y = std::clamp(corner.y, 0.0F, std::max(screenSize.y - rect.size.y, 0.0F));
                placeCorner(context, list, rect, corner, screenSize);
            }
        }
    }

    // A click on a title opens or closes its menu; a click on an item of an open menu chooses it.
    context.readEvents<UiClicked>([&](const UiClicked& click) {
        if (UiMenu* menu = context.tryGet<UiMenu>(click.entity)) {
            if (menu->open) {
                closeMenu(context, click.entity, *menu, focus);
            } else {
                openMenu(context, click.entity, {}, focus);
            }
            return;
        }
        const UiMenuItem* item = context.tryGet<const UiMenuItem>(click.entity);
        UiMenu* owner = item != nullptr ? context.tryGet<UiMenu>(item->menu) : nullptr;
        if (owner == nullptr || !owner->open) {
            return;
        }
        context.sendEvent(
            UiMenuChosen{.menu = item->menu, .command = item->command, .source = owner->source});
        closeMenu(context, item->menu, *owner, focus);
    });

    // Cancel and a press outside the title and the list close an open menu. On a bar, the mouse on another
    // title, or left and right, open the menu beside it.
    ecs::Entity next{};
    for (auto [entity, menu] : context.view<UiMenu>()) {
        if (!menu.open) {
            continue;
        }
        if (screen.cancel) {
            closeMenu(context, entity, menu, focus);
            continue;
        }
        if (screen.mousePressed && !onMenu(context, entity, pointer.position)) {
            menu.open = false;
            continue;
        }
        if (menu.bar.isNull()) {
            continue;
        }
        // The titles of the bar, left to right, in a list kept from frame to frame.
        std::vector<std::pair<f32, ecs::Entity>>& titles = state.titles;
        titles.clear();
        for (const auto& [other, each, resolved] : context.view<const UiMenu, const UiResolved>()) {
            if (each.bar == menu.bar && resolved.visible && context.has<UiButton>(other)) {
                titles.emplace_back(resolved.rect.position.x, other);
                if (other != entity && moved && isOn(context, other, pointer.position)) {
                    next = other;
                }
            }
        }
        std::ranges::sort(titles);
        const auto at = std::ranges::find(titles, entity, &std::pair<f32, ecs::Entity>::second);
        if (next.isNull() && at != titles.end() && (screen.navLeft || screen.navRight) && titles.size() > 1) {
            const auto index = static_cast<usize>(at - titles.begin());
            const usize count = titles.size();
            next = titles[screen.navRight ? (index + 1) % count : (index + count - 1) % count].second;
        }
    }
    if (!next.isNull()) {
        openMenu(context, next, {}, focus);
    }

    // What shows: each list while its menu is open, and a title's toggle while its menu is.
    for (auto [entity, list, rect] : context.view<const UiMenuList, UiRect>()) {
        const UiMenu* menu = context.tryGet<const UiMenu>(list.menu);
        rect.visible = menu != nullptr && menu->open;
    }
    for (auto [entity, menu, toggle] : context.view<const UiMenu, UiToggle>()) {
        toggle.on = menu.open;
    }
}

// ---- text that sets its rect's size (#844) ---------------------------------------------------------------

namespace {

// The font `text` is drawn in; null while it is not ready.
const renderer::Font* fontOf(const Text& text, const DefaultFont* fallback) {
    const assets::Asset<renderer::Font>& asset =
        !text.font.isNull() ? text.font : (fallback != nullptr ? fallback->font : text.font);
    return asset.isReady() ? &asset.get() : nullptr;
}

// Fills `scratch` with what the layout of `text` needs, and gives the string to lay out: the one the
// extraction draws, so a rect is as large as the words and a link is where they are.
std::string_view prepareText(const renderer::Font& font, const Text& text, const TextImages* images,
                             UiTextFitScratch& scratch) {
    if (text.markup) {
        parseMarkup(text.text, scratch.markup);
    }
    prepareTextLayout(font, text.markup ? &scratch.markup : nullptr, text.text, images, scratch.fonts,
                      scratch.data, scratch.runs);
    return text.markup ? std::string_view(scratch.markup.plain) : std::string_view(text.text);
}

renderer::TextLayoutOptions layoutOptions(const Text& text) noexcept {
    return {
        .size = text.size, .align = text.align, .wrapWidth = text.wrapWidth, .lineSpacing = text.lineSpacing};
}

// Whether `above`, which has the mouse on it, takes it before `entity` does: in the order of uiHitTest().
bool covers(ecs::SystemContext& context, ecs::Entity above, ecs::Entity entity, const UiResolved& resolved) {
    const UiResolved* const other = above.isNull() ? nullptr : context.tryGet<const UiResolved>(above);
    if (above == entity || other == nullptr) {
        return false;
    }
    if (other->layer != resolved.layer) {
        return other->layer > resolved.layer;
    }
    return other->depth != resolved.depth ? other->depth > resolved.depth : above.index() > entity.index();
}

// The link of `text`, laid out in `state`, at the UI point `point`; 0 for none.
u32 linkUnder(const renderer::Font& font, const Text& text, const TextImages* images,
              const UiTextPadding* padding, const UiResolved& resolved, Vec2 point, UiLinkState& state) {
    const std::string_view shown = prepareText(font, text, images, state.scratch);
    if (state.scratch.markup.links.empty()) {
        return 0;
    }
    renderer::layoutText(state.scratch.data, shown, layoutOptions(text), state.scratch.runs, state.layout);
    const Vec2 local{math::inverse(resolved.visual) * Vec4{point, 0.0F, 1.0F}};
    return linkAt(state.layout, state.scratch.markup.runs,
                  local - uiTextOrigin(resolved.rect, text, state.layout.size,
                                       padding != nullptr ? padding->padding : Vec4{0.0F}));
}

} // namespace

void uiLinkSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    const DefaultFont* const fallback = context.tryResource<const DefaultFont>();
    UiPointer& pointer = context.resource<UiPointer>();
    UiLinkState& state = context.resource<UiLinkState>();
    // An open list and a drag, of an item or of a list's content, keep the mouse.
    const bool free = openPopup(context).isNull() && context.resource<const UiDragState>().source.isNull() &&
                      !context.resource<const UiScrollDrag>().dragging;
    const ecs::Entity modal = activeModal(context);
    ecs::Entity found{};
    u32 foundLink = 0;
    UiResolved foundAt;
    for (auto [entity, links, text, resolved] : context.view<UiLinks, const Text, const UiResolved>()) {
        links.hovered = 0;
        const bool above = found.isNull() || resolved.layer > foundAt.layer ||
                           (resolved.layer == foundAt.layer && resolved.depth >= foundAt.depth);
        if (!free || !above || !text.visible || !text.markup || !isOn(context, entity, pointer.position) ||
            !reachable(context, entity, modal) || covers(context, pointer.hovered, entity, resolved)) {
            continue;
        }
        const renderer::Font* const font = fontOf(text, fallback);
        const u32 link = font != nullptr ? linkUnder(*font, text, context.tryGet<const TextImages>(entity),
                                                     context.tryGet<const UiTextPadding>(entity), resolved,
                                                     pointer.position, state)
                                         : 0;
        if (link != 0) {
            found = entity;
            foundLink = link;
            foundAt = resolved;
        }
    }
    if (!found.isNull()) {
        context.tryGet<UiLinks>(found)->hovered = foundLink;
        pointer.hovered = found;
        pointer.overUi = true;
    }
    if (screen.mousePressed || !free) {
        state.pressed = found;
        state.pressedLink = foundLink;
    }
    if (screen.mouseReleased) {
        if (!found.isNull() && found == state.pressed && foundLink == state.pressedLink) {
            const std::string_view source = context.tryGet<const Text>(found)->text;
            parseMarkup(source, state.scratch.markup);
            const MarkupLink& link = state.scratch.markup.links[foundLink - 1];
            context.resource<ecs::Events<UiLinkClicked>>().send(
                {.entity = found, .id = std::string(source.substr(link.begin, link.end - link.begin))});
        }
        state.pressed = {};
        state.pressedLink = 0;
    }
}

void uiTextFitSystem(ecs::SystemContext& context) {
    const DefaultFont* const fallback = context.tryResource<const DefaultFont>();
    UiTextFitScratch& scratch = context.resource<UiTextFitScratch>();
    for (auto [entity, fit, text, rect] : context.view<const UiTextFit, Text, UiRect>()) {
        const renderer::Font* const font = fontOf(text, fallback);
        if (font == nullptr) {
            continue;
        }
        if (fit.maxWidth > 0.0F) {
            text.wrapWidth = fit.maxWidth;
        }
        const std::string_view shown =
            prepareText(*font, text, context.tryGet<const TextImages>(entity), scratch);
        rect.size = renderer::measureText(scratch.data, shown, layoutOptions(text), scratch.runs);
    }
}

} // namespace teserra::scene
