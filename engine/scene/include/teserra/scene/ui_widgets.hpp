#pragma once

// UI widgets (docs/architecture/ui.md#widgets): components on UiRect entities. Images are SpriteRenderers and
// labels are Texts; these add buttons, sliders, progress bars, nine-slice panels and focus navigation, so
// every menu works with the mouse, the keyboard or a gamepad.
//
//   level.add<UiRect>(play, UiRect::anchored({0.5F, 0.5F}, {}, {240.0F, 56.0F}));
//   level.add<SpriteRenderer>(play, SpriteRenderer{.texture = panel});
//   level.add<UiButton>(play);
//   ...
//   for (const UiClicked& clicked : ctx.readEvents<UiClicked>()) { ... }

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/sprite_sheet.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
} // namespace teserra::ecs

namespace teserra::scene {

/// What a button shows.
enum class UiButtonState : u8 {
    Normal,
    Hovered,
    Pressed,
    Focused,
    Disabled
};

/// A clickable rect: the mouse (press and release on it) or confirm while it has the focus sends UiClicked
/// once. Its SpriteRenderer, if any, takes the tint of its state. It takes the mouse without
/// UiRect::blocksInput.
struct UiButton {
    bool disabled = false;
    Color normal{.r = 0.75F, .g = 0.75F, .b = 0.75F, .a = 1.0F};
    Color hovered{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    Color pressed{.r = 0.5F, .g = 0.5F, .b = 0.5F, .a = 1.0F};
    Color focused{.r = 1.0F, .g = 0.92F, .b = 0.7F, .a = 1.0F};
    Color disabledColor{.r = 0.35F, .g = 0.35F, .b = 0.35F, .a = 1.0F};
    /// Set by the widget system.
    UiButtonState state = UiButtonState::Normal;
};

/// A button was clicked.
/// A switch that each click or confirm of its button flips (#710, docs/architecture/ecs.md#ui-toggles): a
/// checkbox, a toggle, an option of a group. Needs a UiButton on the same entity. While on, its sprite is
/// also tinted by `onColor` (multiplied with the button's state color), which a checkbox shows as a mark.
struct UiToggle {
    bool on = false;
    Color onColor{.r = 0.6F, .g = 1.0F, .b = 0.6F, .a = 1.0F};
};

/// Toggles of the same non-zero group id act as radio buttons: turning one on turns the others of the group
/// off, and a click on the one that is on does nothing, so exactly one stays on.
struct UiToggleGroup {
    u32 group = 0;
};

/// The index of a tab, on the toggle that is its button (with a UiToggle and a UiToggleGroup: the group id is
/// the tab bar's, so exactly one tab is on).
struct UiTabIndex {
    u32 index = 0;
};

/// A page of a tab bar (docs/architecture/ecs.md#ui-tabs, #716): its UiRect is visible only while the tab
/// button of the same group whose UiTabIndex is `index` is on, and hidden otherwise, with its children. Needs
/// a UiRect.
struct UiTabPanel {
    /// The UiToggleGroup id of the tab bar.
    u32 group = 0;
    u32 index = 0;
};

/// A field that opens a list to pick one option from (docs/architecture/ecs.md#ui-containers, #592). Needs a
/// UiButton on the same entity: a click or confirm opens its UiDropdownList and moves the focus to the
/// selected option; a click or confirm on an option selects it, closes the list and gives the focus back.
/// The cancel input (UiScreen::cancel), a click on the field or a press anywhere outside the field and the
/// list also close it. While a list is open, the keyboard and gamepad move the focus only among its options.
/// The field's Text shows the Text of the selected option.
struct UiDropdown {
    /// The UiDropdownOption::index chosen.
    u32 selected = 0;
    /// Whether the list shows. Set by the dropdown system; set it to open or close the list from the game.
    bool open = false;
};

/// The list of a UiDropdown: its UiRect is visible only while the dropdown is open, with its children. Needs
/// a UiRect. Give it a higher UiRect::layer than what it covers, so it draws and takes the mouse over it, and
/// no gaps between its options, which the buttons under it would otherwise take.
struct UiDropdownList {
    /// The field whose list this is.
    ecs::Entity dropdown{};
};

/// An option of a UiDropdown, on a UiButton in its list, usually with a Text: the label the field shows.
struct UiDropdownOption {
    /// The field it is an option of.
    ecs::Entity dropdown{};
    /// What UiDropdown::selected becomes when it is picked; the options' indices are the game's to choose.
    u32 index = 0;
};

/// Sent when the player picks an option other than the selected one.
struct UiDropdownChanged {
    /// The field.
    ecs::Entity entity{};
    /// Its new UiDropdown::selected.
    u32 selected = 0;
};

/// Shows another UI rect, its tip, while the mouse rests on this rect or the keyboard or gamepad focus is on
/// it (docs/architecture/ecs.md#ui-containers, #592). Needs a UiRect; a rect that is not a button shows its
/// tip to the mouse only. The tooltip system keeps the tip hidden the rest of the time and, while it shows,
/// places it under this rect, or over it when there is no room under, inside the screen: it sets the tip's
/// anchors, pivot and position and leaves its size. Several rects can share one tip.
struct UiTooltip {
    /// The rect shown. Its parent rect, if it has one, should not move or clip it: give it none, or a full
    /// screen one, and a layer over the rest of the UI.
    ecs::Entity tip{};
    /// Seconds the mouse rests on the rect, or the focus stays on it, before the tip shows.
    f32 delay = 0.5F;
    /// UI units between the rect and its tip.
    f32 gap = 4.0F;
};

/// A dialog or a popup (docs/architecture/ecs.md#ui-containers, #592): while its UiRect shows, the player
/// uses only what is inside it. The mouse, the keyboard and the gamepad reach only its buttons (its
/// descendants), and UiPointer::overUi stays set so the game ignores the mouse. Show it by making its UiRect
/// visible and hide it the same way. When it opens, the focus goes to `firstFocus`; when it closes, back to
/// the button that had it. Of several open, the one on the highest layer, then the deepest, is the one in
/// use. Give it a layer over the rest of the UI.
struct UiModal {
    /// The button inside that has the focus when it opens. Null leaves the focus empty until the keyboard or
    /// gamepad moves it, so that a confirm held over from the button that opened it does nothing.
    ecs::Entity firstFocus{};
    /// Whether the cancel input (UiScreen::cancel) closes it, as for a dialog with a close button.
    bool closeOnCancel = true;
    /// Whether a mouse press outside its rect closes it, as for a popup menu. The press then goes on to what
    /// is under the mouse, as it does for an open dropdown.
    bool closeOnOutsidePress = false;
    /// Written by the modal system: whether it was open. Read it, do not write it.
    bool shown = false;
    /// Written by the modal system: what had the focus when it opened, given the focus back when it closes.
    ecs::Entity returnFocus{};
};

/// Sent when the player closed a UiModal, with the cancel input or a press outside it; not when the game
/// hides it.
struct UiModalDismissed {
    /// The modal.
    ecs::Entity entity{};
};

/// A line of text the player types (docs/architecture/ecs.md#ui-text-input, #714). Needs a UiButton on the
/// same entity for focus and the mouse. While it has the focus it edits with what the keyboard did
/// (UiScreen::edit): typed text replaces the selection, backspace and delete remove it or a code point, left
/// and right move the caret by a code point (shift extends the selection), home and end go to the ends,
/// select all, copy, cut and paste work through the UiScreen (`copied` out, `edit.pasteText` in). Indices are
/// byte offsets on code point boundaries. The entity's Text shows `text`, or `placeholder` while it is empty
/// and not focused.
struct UiTextInput {
    std::string text{};
    /// The caret, and the other end of the selection (equal when nothing is selected).
    usize cursor = 0;
    usize anchor = 0;
    /// The most code points `text` may hold; 0 for no limit.
    u32 maxChars = 0;
    std::string placeholder{};
};

/// Sent when the text of an input changed.
struct UiTextChanged {
    ecs::Entity entity{};
};

/// Sent when Enter is pressed in a focused input (the UiScreen's confirm).
struct UiTextSubmitted {
    ecs::Entity entity{};
};

/// Sent when a toggle changes: by a click or confirm, or because another of its group was turned on.
struct UiToggled {
    ecs::Entity entity{};
    bool on = false;
};

struct UiClicked {
    ecs::Entity entity{};
};

/// A value from 0 to 1 set with the mouse (drag) or, while focused, with left and right. Needs a UiButton on
/// the same entity for focus. Its filled part is drawn with the SpriteRenderer's texture tinted `fill`.
struct UiSlider {
    f32 value = 0.5F;
    /// What one press of left or right changes.
    f32 step = 0.1F;
    Color fill{.r = 1.0F, .g = 0.75F, .b = 0.3F, .a = 1.0F};
};

/// A slider's value changed.
struct UiValueChanged {
    ecs::Entity entity{};
    f32 value = 0.0F;
};

enum class UiFillDirection : u8 {
    LeftToRight,
    RightToLeft,
    BottomToTop
};

/// A bar over the entity's SpriteRenderer (its background, tinted by the sprite's tint): `value` filled in
/// `fill`, and behind it a trail in `trailColor` that eases down after the value drops, such as lost health.
struct UiProgressBar {
    /// 0 to 1.
    f32 value = 1.0F;
    Color fill{.r = 0.9F, .g = 0.2F, .b = 0.2F, .a = 1.0F};
    Color trailColor{.r = 1.0F, .g = 0.85F, .b = 0.6F, .a = 1.0F};
    UiFillDirection direction = UiFillDirection::LeftToRight;
    /// Seconds the trail holds after a drop, and how much of the bar it then loses per second.
    f32 trailDelay = 0.35F;
    f32 trailSpeed = 0.8F;
    /// Set by the widget system.
    f32 trail = 1.0F;
    f32 hold = 0.0F;
};

/// Draws the entity's sprite as nine pieces, so the borders keep their size however large the rect is:
/// corners as they are, edges stretched along one axis, the middle both ways.
struct UiNineSlice {
    /// The borders in texels of the sprite's region: left, top, right, bottom.
    Vec4 border{0.0F};
    /// UI units per texel of the borders.
    f32 unitsPerTexel = 1.0F;
};

/// The nine-slice of a sheet region with a "border" in its sheet file.
[[nodiscard]] UiNineSlice uiNineSliceOf(const renderer::SpriteRegion& region,
                                        f32 unitsPerTexel = 1.0F) noexcept;

/// What the tooltip system remembers between frames, a resource of every Scene.
struct UiTooltipState {
    /// The rect with a UiTooltip that the mouse or the focus is on, or null.
    ecs::Entity target{};
    /// Seconds `target` has had the mouse or the focus.
    f32 rested = 0.0F;
    /// A press or confirm on `target` hid its tip until the mouse or the focus moves to another rect.
    bool dismissed = false;
    /// The keyboard or gamepad moved last, not the mouse: the focus picks the target.
    bool keyboard = false;
    /// The mouse position of last frame, in window coordinates, to see the mouse move.
    Vec2 lastMouse{0.0F};
};

/// The button the keyboard and gamepad act on, a resource of every Scene. Moved by navigation and by the
/// mouse entering a button; set it to choose where a menu starts.
struct UiFocus {
    ecs::Entity focused{};
};

/// What the widget system remembers between frames, a resource.
struct UiWidgetState {
    ecs::Entity armed{};   ///< pressed with the mouse and not yet released
    ecs::Entity hovered{}; ///< what the mouse was over last frame
    /// This frame's buttons that can take the focus, for navigation.
    struct Candidate {
        ecs::Entity entity{};
        Vec2 center{0.0F};
    };
    std::vector<Candidate> candidates;
};

inline constexpr std::string_view kUiWidgetSystemName = "teserra.ui_widgets";
inline constexpr std::string_view kUiProgressSystemName = "teserra.ui_progress";
inline constexpr std::string_view kUiTextInputSystemName = "teserra.ui_text_input";
inline constexpr std::string_view kUiTabSystemName = "teserra.ui_tabs";
/// The name the dropdown system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiDropdownSystemName = "teserra.ui_dropdowns";
/// The name the tooltip system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiTooltipSystemName = "teserra.ui_tooltips";
/// The name the modal system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiModalSystemName = "teserra.ui_modals";

/// Button states, clicks, sliders and focus navigation. Registered by Scene in PreUpdate after the pointer.
void uiWidgetSystem(ecs::SystemContext& context);
/// Eases progress bars' trails on real time. Registered by Scene in PostUpdate.
void uiProgressSystem(ecs::SystemContext& context);
/// Edits the UiTextInput that has the focus with the keyboard of the frame (UiScreen::edit), and shows the
/// text of every input on its Text. Registered by Scene in PreUpdate, after the widget system.
void uiTextInputSystem(ecs::SystemContext& context);

/// Shows the UiTabPanel whose tab is on and hides the others. Registered by Scene in PreUpdate, after the
/// widget system.
void uiTabSystem(ecs::SystemContext& context);

/// Opens and closes dropdowns, selects the option picked and sends UiDropdownChanged, shows each list while
/// its dropdown is open and the selected option's Text on each field. Registered by Scene in PreUpdate,
/// after the widget system.
void uiDropdownSystem(ecs::SystemContext& context);

/// Shows the tip of the UiTooltip rect the mouse has rested on, or the focus has stayed on, for its delay,
/// and hides every other tip. Registered by Scene in PreUpdate, after the widget system.
void uiTooltipSystem(ecs::SystemContext& context);

/// Gives the focus to a UiModal that opened and back when it closes, closes the modal in use on the cancel
/// input or a press outside it as it asks, sending UiModalDismissed, and keeps UiPointer::overUi set while
/// one is open. Registered by Scene in PreUpdate, after the pointer and before the widget system.
void uiModalSystem(ecs::SystemContext& context);

/// The byte offset of the code point boundary before `index` in `text` (0 at the start) and the one after it
/// (the size at the end): what the caret moves by. Bytes that are not UTF-8 count as one code point each.
[[nodiscard]] usize previousCodePoint(std::string_view text, usize index) noexcept;
[[nodiscard]] usize nextCodePoint(std::string_view text, usize index) noexcept;
/// How many code points `text` holds.
[[nodiscard]] usize codePointCount(std::string_view text) noexcept;

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::UiButton, "UiButton");
TESERRA_COMPONENT(teserra::scene::UiClicked, "UiClicked");
TESERRA_COMPONENT(teserra::scene::UiToggle, "UiToggle");
TESERRA_COMPONENT(teserra::scene::UiToggleGroup, "UiToggleGroup");
TESERRA_COMPONENT(teserra::scene::UiTabIndex, "UiTabIndex");
TESERRA_COMPONENT(teserra::scene::UiTabPanel, "UiTabPanel");
TESERRA_COMPONENT(teserra::scene::UiTooltip, "UiTooltip");
TESERRA_COMPONENT(teserra::scene::UiModal, "UiModal");
TESERRA_COMPONENT(teserra::scene::UiModalDismissed, "UiModalDismissed");
TESERRA_COMPONENT(teserra::scene::UiToggled, "UiToggled");
TESERRA_COMPONENT(teserra::scene::UiDropdown, "UiDropdown");
TESERRA_COMPONENT(teserra::scene::UiDropdownList, "UiDropdownList");
TESERRA_COMPONENT(teserra::scene::UiDropdownOption, "UiDropdownOption");
TESERRA_COMPONENT(teserra::scene::UiDropdownChanged, "UiDropdownChanged");
TESERRA_COMPONENT(teserra::scene::UiTextInput, "UiTextInput");
TESERRA_COMPONENT(teserra::scene::UiTextChanged, "UiTextChanged");
TESERRA_COMPONENT(teserra::scene::UiTextSubmitted, "UiTextSubmitted");
TESERRA_COMPONENT(teserra::scene::UiSlider, "UiSlider");
TESERRA_COMPONENT(teserra::scene::UiValueChanged, "UiValueChanged");
TESERRA_COMPONENT(teserra::scene::UiProgressBar, "UiProgressBar");
TESERRA_COMPONENT(teserra::scene::UiNineSlice, "UiNineSlice");
TESERRA_COMPONENT(teserra::scene::UiFocus, "UiFocus");
TESERRA_COMPONENT(teserra::scene::UiWidgetState, "UiWidgetState");
TESERRA_COMPONENT(teserra::scene::UiTooltipState, "UiTooltipState");

// What a scene file saves of the widgets: what a designer sets. The state they move through while the game
// runs (UiButton::state, the trail and hold of a progress bar) is not saved.
TESERRA_ENUM(teserra::scene::UiFillDirection, LeftToRight, RightToLeft, BottomToTop);
TESERRA_FIELDS(teserra::scene::UiButton, disabled, normal, hovered, pressed, focused, disabledColor);
TESERRA_FIELDS(teserra::scene::UiSlider, value, step, fill);
TESERRA_FIELDS(teserra::scene::UiToggle, on, onColor);
TESERRA_FIELDS(teserra::scene::UiToggleGroup, group);
TESERRA_FIELDS(teserra::scene::UiTextInput, text, maxChars, placeholder);
TESERRA_FIELDS(teserra::scene::UiTabIndex, index);
TESERRA_FIELDS(teserra::scene::UiTabPanel, group, index);
TESERRA_FIELDS(teserra::scene::UiTooltip, tip, delay, gap);
// What a scene file saves of a UiModal: not what the modal system writes.
TESERRA_FIELDS(teserra::scene::UiModal, firstFocus, closeOnCancel, closeOnOutsidePress);
// A dropdown is saved closed.
TESERRA_FIELDS(teserra::scene::UiDropdown, selected);
TESERRA_FIELDS(teserra::scene::UiDropdownList, dropdown);
TESERRA_FIELDS(teserra::scene::UiDropdownOption, dropdown, index);
TESERRA_FIELDS(teserra::scene::UiProgressBar, value, fill, trailColor, direction, trailDelay, trailSpeed);
TESERRA_FIELDS(teserra::scene::UiNineSlice, border, unitsPerTexel);
