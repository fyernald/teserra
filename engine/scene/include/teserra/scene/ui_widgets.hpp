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
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/text_markup.hpp>

#include <limits>
#include <string>
#include <string_view>
#include <utility>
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
    /// Whether the button ignores the mouse and confirm; it shows `disabledColor`.
    bool disabled = false;
    /// The tint of the sprite while the button is idle.
    Color normal{.r = 0.75F, .g = 0.75F, .b = 0.75F, .a = 1.0F};
    /// The tint while the mouse is over the button.
    Color hovered{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The tint while the button is pressed.
    Color pressed{.r = 0.5F, .g = 0.5F, .b = 0.5F, .a = 1.0F};
    /// The tint while the button has the focus.
    Color focused{.r = 1.0F, .g = 0.92F, .b = 0.7F, .a = 1.0F};
    /// The tint of a disabled button.
    Color disabledColor{.r = 0.35F, .g = 0.35F, .b = 0.35F, .a = 1.0F};
    /// Set by the widget system.
    UiButtonState state = UiButtonState::Normal;
};

/// The color of a Text by the state of a button (part of #592, docs/architecture/ecs.md#ui-containers): the
/// button on the same entity, or else the nearest ancestor with a UiButton, so a label inside a button lights
/// up with it. Needs a Text; the widget system sets Text::color from the button's state every frame, and a
/// text with no button anywhere above it keeps its color. A theme writes it from the `text` of each state.
struct UiTextStates {
    /// The color while the button is idle.
    Color normal{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The color while the mouse is over the button.
    Color hovered{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The color while the button is pressed.
    Color pressed{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The color while the button has the focus.
    Color focused{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The color while the button is disabled.
    Color disabledColor{.r = 0.6F, .g = 0.6F, .b = 0.6F, .a = 1.0F};

    /// The color of `state`.
    [[nodiscard]] const Color& color(UiButtonState state) const noexcept {
        switch (state) {
            case UiButtonState::Hovered:
                return hovered;
            case UiButtonState::Pressed:
                return pressed;
            case UiButtonState::Focused:
                return focused;
            case UiButtonState::Disabled:
                return disabledColor;
            case UiButtonState::Normal:
                break;
        }
        return normal;
    }
};

/// A switch that each click or confirm of its button flips (#710, docs/architecture/ecs.md#ui-toggles): a
/// checkbox, a toggle, an option of a group. Needs a UiButton on the same entity. While on, its sprite is
/// also tinted by `onColor` (multiplied with the button's state color), which a checkbox shows as a mark, or,
/// with `onReplaces`, tinted `onColor` itself: a selected tab, row or tool in a color of its own.
struct UiToggle {
    /// Whether the switch is on.
    bool on = false;
    /// The tint the sprite is multiplied with while the switch is on, or its tint with `onReplaces`.
    Color onColor{.r = 0.6F, .g = 1.0F, .b = 0.6F, .a = 1.0F};
    /// Whether `onColor` is the sprite's tint while the switch is on and its button is not disabled, in place
    /// of the button's state color, rather than multiplied with it.
    bool onReplaces = false;
};

/// Toggles of the same non-zero group id act as radio buttons: turning one on turns the others of the group
/// off, and a click on the one that is on does nothing, so exactly one stays on.
struct UiToggleGroup {
    /// The group id; 0 is no group.
    u32 group = 0;
};

/// A part shown only while a toggle is on (docs/architecture/ecs.md#ui-containers): the mark inside a
/// checkbox. Its UiRect is visible while the UiToggle of `toggle` is on and hidden otherwise, with its
/// children; a mark whose toggle is gone is hidden. Needs a UiRect.
struct UiToggleMark {
    /// The entity with the UiToggle.
    ecs::Entity toggle{};
};

/// The index of a tab, on the toggle that is its button (with a UiToggle and a UiToggleGroup: the group id is
/// the tab bar's, so exactly one tab is on).
struct UiTabIndex {
    /// The tab's index, which a UiTabPanel of the same group names.
    u32 index = 0;
};

/// A page of a tab bar (docs/architecture/ecs.md#ui-tabs, #716): its UiRect is visible only while the tab
/// button of the same group whose UiTabIndex is `index` is on, and hidden otherwise, with its children. Needs
/// a UiRect.
struct UiTabPanel {
    /// The UiToggleGroup id of the tab bar.
    u32 group = 0;
    /// The UiTabIndex of the tab that shows this page.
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

/// A UI rect the player can pick up and drop on a UiDropTarget (docs/architecture/ecs.md#ui-containers,
/// #592): an item of an inventory, a card, an entry of a list to reorder. With the mouse, a press on it (or
/// on a rect inside it) and a move of `threshold` units with the button held pick it up, and the release
/// drops it on the target under the mouse. With the keyboard or gamepad, confirm on it while it has the focus
/// picks it up (instead of clicking it), the navigation moves the focus to a target, confirm there drops it,
/// and cancel, or confirm on it again, puts it back. It has to take the mouse: give it a UiButton or
/// UiRect::blocksInput, or put it inside a rect that does. While it is dragged its `ghost` follows the mouse
/// or the focus, or the rect itself follows the mouse when there is none (a keyboard or gamepad drag without
/// a ghost leaves it in place, and the focus shows where it would land); either way it is back in its place
/// when the drag ends, and the game moves what it stands for on UiDropped.
struct UiDraggable {
    /// What it is, as bits: a target takes it when they share one with UiDropTarget::accepts.
    u32 kinds = 1U;
    /// UI units the mouse moves with the button held before the drag starts, so that a click stays a click.
    f32 threshold = 4.0F;
    /// A UI rect shown while this one is dragged and hidden the rest of the time, placed where this one was
    /// and moved with the mouse or the focus (the drag system sets its anchors, pivot and position, and
    /// leaves its size). Several draggables can share one; the game gives it the look of the dragged one on
    /// UiDragStarted. Its parent rect, if it has one, should not move or clip it, and its layer should be
    /// over the rest of the UI. Null moves this rect itself, which suits a rect that no parent clips.
    ecs::Entity ghost{};
};

/// A UI rect that UiDraggables are dropped on (docs/architecture/ecs.md#ui-containers, #592). Needs a
/// UiRect; give it a UiButton too so that the keyboard and gamepad can reach it.
struct UiDropTarget {
    /// The kinds it takes, as bits (UiDraggable::kinds): all of them by default.
    u32 accepts = ~0U;
};

/// Sent when the player picked up a UiDraggable.
struct UiDragStarted {
    /// The draggable.
    ecs::Entity entity{};
};

/// Sent when the player dropped a UiDraggable on a UiDropTarget that takes it.
struct UiDropped {
    /// The draggable.
    ecs::Entity entity{};
    /// Where it was dropped.
    ecs::Entity target{};
};

/// Sent when a drag ended without a drop: the player let go where no target takes it, put it back with the
/// cancel input or a confirm on it, or the draggable went out of reach (destroyed, no longer a UiDraggable,
/// or behind a modal that opened).
struct UiDragCancelled {
    /// The draggable.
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
    /// The text the player typed.
    std::string text{};
    /// The caret, and the other end of the selection (equal when nothing is selected).
    usize cursor = 0;
    /// The other end of the selection.
    usize anchor = 0;
    /// The most code points `text` may hold; 0 for no limit.
    u32 maxChars = 0;
    /// What the Text shows while `text` is empty and the field has no focus.
    std::string placeholder{};
};

/// A scroll bar for a UiScroll (docs/architecture/ecs.md#ui-containers, #592): a UiButton, its track, with a
/// child rect, the thumb, that shows where the view is on the content. The thumb is as long as the share of
/// the content the view shows (at least `minThumb`) and sits where the offset is; pressing on it and moving
/// the mouse scrolls, and a press on the track elsewhere puts the middle of the thumb there and goes on
/// dragging. The scroll bar system sets the thumb's anchors, pivot and position and its size along the bar,
/// and leaves its size across. The thumb must not be a button (a button would take the press). The wheel
/// over the content still scrolls it.
struct UiScrollBar {
    /// The container with a UiScroll that this bar follows and moves.
    ecs::Entity scroll{};
    /// The thumb: a UiRect that is a child of the track.
    ecs::Entity thumb{};
    /// Whether the bar follows the vertical scroll (the track runs up and down) or the horizontal one.
    bool vertical = true;
    /// The shortest the thumb gets, in UI units, however much content there is.
    f32 minThumb = 16.0F;
    /// Hides the track (its UiRect::visible) while the content fits the view, and shows it when it does
    /// not; the scroll bar system owns `visible` while this is set.
    bool hideWhenFits = false;
    /// Set by the system: the thumb is being dragged.
    bool dragging = false;
    /// Set by the system: where in the thumb the mouse took hold, in UI units from its start.
    f32 grab = 0.0F;
};

/// A bar between two panes that shares the room of their container between them (docs/architecture/ecs.md#ui-
/// splitters, #1038): an editor's panels side by side, a list over its details. Needs a UiButton on the same
/// entity, which is a child of a horizontal or vertical UiContainer between `first` and `second`. Each frame,
/// before the layout, the splitter system sets the size of the two panes along the container from `fraction`
/// and the room the container had in the last layout, so the bar stays where it is when the container grows;
/// pressing on the bar and moving the mouse moves it. The panes' sizes across are left as they are, and the
/// first frame, before any layout, keeps the sizes they were given.
struct UiSplitter {
    /// The pane before the bar: the one on its left, or above it.
    ecs::Entity first{};
    /// The pane after the bar.
    ecs::Entity second{};
    /// The share of the room the first pane takes: the container's room along its direction, inside its
    /// padding, less the bar and the spacing around it.
    f32 fraction = 0.5F;
    /// The smallest size of the first pane along the container, in UI units.
    f32 minFirst = 0.0F;
    /// The smallest size of the second pane; when the two do not fit, the first gets its smallest size.
    f32 minSecond = 0.0F;
    /// Set by the system: the bar is being dragged.
    bool dragging = false;
    /// Set by the system: where on the bar the mouse took hold, in UI units from its start.
    f32 grab = 0.0F;
};

/// A list of rows that nest, as an outliner's entities or a project's folders (docs/architecture/ecs.md#ui-
/// containers, #1038). Put it on a vertical UiContainer (inside a UiScroll for a long one) whose UI children
/// are the rows, each a UiTreeRow, in the order they show: an item, then its children, then its next sibling.
/// The tree system works out each row's depth from its parent, indents it by `indent` a level through the
/// left padding of the row's own UiContainer, hides the rows under a closed one, and opens and closes a row
/// when its UiTreeArrow is clicked. A click on a row selects it alone, with Control (UiScreen::control) adds
/// it or takes it out, and with Shift selects every shown row from the last one clicked; each row's UiToggle
/// shows whether it is selected. Rows that are UiDraggables of kind kUiTreeRowKind and UiDropTargets of that
/// kind move by drag and drop: the tree sends UiTreeDropped and the program moves the item, then the rows. A
/// tree is not saved in scene files: its program builds its rows from what it shows.
struct UiTree {
    /// UI units a level of depth indents a row.
    f32 indent = 16.0F;
    /// The ids of the selected items, in the order they were selected.
    std::vector<u64> selected{};
    /// The item a Shift click selects from: the last one clicked.
    u64 anchor = 0;
    /// Whether more than one item can be selected.
    bool multiple = true;
};

/// A row of a UiTree. Needs a UiRect, a UiButton and a UiContainer (a row: the arrow, then the label).
struct UiTreeRow {
    /// The tree it belongs to.
    ecs::Entity tree{};
    /// The item it shows, as the program names it; not 0.
    u64 id = 0;
    /// The item's parent; 0 for one at the top.
    u64 parent = 0;
    /// Whether the item's children show.
    bool expanded = true;
    /// Written by the tree system: how deep the item is, 0 at the top.
    u32 depth = 0;
    /// Written by the tree system: whether any row's parent is this one.
    bool hasChildren = false;
};

/// The button inside a row that opens and closes it: a UiButton, with a UiToggle that shows whether the row
/// is open. The tree system hides it on a row without children.
struct UiTreeArrow {
    /// The row.
    ecs::Entity row{};
};

/// Where a dragged row was dropped on another.
enum class UiTreePlace : u8 {
    /// Before the row, under the same parent: dropped on its top quarter.
    Before,
    /// Inside it, as its last child: dropped on its middle.
    Into,
    /// After the row, under the same parent: dropped on its bottom quarter.
    After
};

/// Sent when the player changed which items of a tree are selected.
struct UiTreeSelected {
    /// The tree.
    ecs::Entity tree{};
};

/// Sent when the player dropped a row of a tree on another row, or on the tree itself (target 0: at the top,
/// last). The program moves the item if it can, never into itself or its own children.
struct UiTreeDropped {
    /// The tree.
    ecs::Entity tree{};
    /// The item dragged.
    u64 item = 0;
    /// The item it was dropped on; 0 for the tree itself.
    u64 target = 0;
    /// Where, next to or into the target.
    UiTreePlace place = UiTreePlace::Into;
};

/// What the tree system keeps from frame to frame, a resource: its lists, so that a steady frame allocates
/// nothing.
struct UiTreeState {
    /// The buttons clicked this frame.
    std::vector<ecs::Entity> clicked;
    /// The rows of the tree being updated, in the order they show.
    std::vector<ecs::Entity> rows;
    /// The row of each item of that tree, by id.
    std::vector<std::pair<u64, ecs::Entity>> rowOf;
};

/// The bit of UiDraggable::kinds and UiDropTarget::accepts of a tree's rows.
inline constexpr u32 kUiTreeRowKind = 1U << 29U;

/// A menu of commands (docs/architecture/ecs.md#ui-containers, #1038): on a UiButton it is a title, on a menu
/// bar or on its own, whose click or confirm opens its UiMenuList and moves the focus to the first item
/// there, and closes it when it is open. Without a UiButton it opens only from a UiContextMenu or from the
/// game. A click or confirm on an item sends UiMenuChosen and closes the menu; the cancel input, a press
/// anywhere outside the title and the list, and the opening of another menu close it too. While a menu is
/// open the keyboard and gamepad move the focus only among its items. A UiToggle on the title is on while it
/// is open.
struct UiMenu {
    /// The menu bar it is on, any entity the menus of one bar share (usually their row): while one of them is
    /// open, moving the mouse onto another's title opens that one, and left and right open the one beside it
    /// (by where their titles were laid out), wrapping. Null for a menu of its own.
    ecs::Entity bar{};
    /// Whether its list shows. Set by the menu system; set it to open or close the menu from the game.
    bool open = false;
    /// The rect whose UiContextMenu opened it, or null when it opened from its title or the game. Set by the
    /// menu system and passed on in UiMenuChosen, so one menu serves every row of a list.
    ecs::Entity source{};
};

/// The list of a UiMenu: its UiRect is visible only while the menu is open, with its children. Needs a
/// UiRect. The game places the list of a title (under it, usually); the menu system places the list of a menu
/// opened from a UiContextMenu with its top left corner at the mouse, or as near as fits the screen. Give it
/// a higher UiRect::layer than what it covers and no gaps between its items, as for a UiDropdownList.
struct UiMenuList {
    /// The menu whose list this is.
    ecs::Entity menu{};
};

/// An item of a UiMenu, on a UiButton in its list, usually with a Text and a second Text for its keys. A
/// disabled button cannot be chosen. The keys are the game's to read: the menu only shows them.
struct UiMenuItem {
    /// The menu it is an item of.
    ecs::Entity menu{};
    /// What UiMenuChosen::command is when it is chosen; the game picks the numbers.
    u32 command = 0;
};

/// Opens a UiMenu at the mouse when this rect is pressed with the secondary mouse button (the right one) and
/// is the topmost rect there, or holds that rect. Needs a UiRect.
struct UiContextMenu {
    /// The menu opened.
    ecs::Entity menu{};
};

/// What the menu system keeps from frame to frame, a resource.
struct UiMenuState {
    /// UiScreen::mousePosition last frame.
    Vec2 lastMouse{0.0F};
    /// The titles of an open menu's bar, by where they are from the left, kept so that a frame with a menu
    /// open allocates nothing.
    std::vector<std::pair<f32, ecs::Entity>> titles;
};

/// Sent when the player chooses an item of a menu.
struct UiMenuChosen {
    /// The menu.
    ecs::Entity menu{};
    /// The UiMenuItem::command chosen.
    u32 command = 0;
    /// The rect whose UiContextMenu opened the menu, or null.
    ecs::Entity source{};
};

/// Makes a UI element take the size of its Text (docs/architecture/ecs.md#ui-containers, #844, part of
/// #592): before the layout, the UiRect's size becomes the size of the laid-out text, in its font and the
/// fonts it falls back to, so a container that fits its content, or a row that centers it, sees the size of
/// the words. A text whose font is not ready keeps the rect as it is.
struct UiTextFit {
    /// Wraps the text at this width in UI units, which the system writes to Text::wrapWidth; 0 leaves the
    /// Text's own wrapWidth, and 0 there is one line per '\n'.
    f32 maxWidth = 0.0F;
};

/// The fonts of the text being measured, kept between frames so the text fit system allocates nothing in a
/// steady state. A resource of every Scene.
struct UiTextFitScratch {
    /// The text being measured without its tags, when it has Text::markup.
    MarkupResult markup;
    /// The font of the text, its fallbacks and the variants its markup uses.
    std::vector<const renderer::Font*> fonts;
    /// Their data, in the same order.
    std::vector<const renderer::FontData*> data;
    /// The sizes and fonts of the parts of a text with markup.
    std::vector<renderer::TextRun> runs;
};

/// Makes the links of the element's Text clickable (docs/architecture/ecs.md#ui-containers, #959): the parts
/// in `[url=id]...[/url]` of a text with markup. A press and release of the mouse on the same link sends
/// UiLinkClicked. The rect must cover the text, which UiTextFit takes care of. The keyboard and a gamepad do
/// not reach a link, so offer a button too for what it does.
struct UiLinks {
    /// What the link under the mouse is drawn in, times Text::color, instead of its own color.
    Color hoverColor{.r = 1.0F, .g = 0.8F, .b = 0.25F, .a = 1.0F};
    /// Written by the system: the link under the mouse, 1 for the first of the text; 0 for none.
    u32 hovered = 0;
};

/// Sent when a link of a text with UiLinks was clicked. What the id means is up to the game: the engine opens
/// nothing.
struct UiLinkClicked {
    /// The element with the Text.
    ecs::Entity entity{};
    /// The link's id, the `shop` of `[url=shop]`.
    std::string id;
};

/// What the link system keeps: the link being pressed, and memory that is reused. A resource of every Scene.
struct UiLinkState {
    /// The element with the link the mouse went down on, or a null entity.
    ecs::Entity pressed{};
    /// That link, counted as in UiLinks::hovered.
    u32 pressedLink = 0;
    /// What the text under the mouse is laid out with.
    UiTextFitScratch scratch;
    /// The layout of the text under the mouse.
    renderer::TextLayout layout;
};

/// Sent when the text of an input changed.
struct UiTextChanged {
    /// The input.
    ecs::Entity entity{};
};

/// Sent when Enter is pressed in a focused input (the UiScreen's confirm).
struct UiTextSubmitted {
    /// The input.
    ecs::Entity entity{};
};

/// Sent when a toggle changes: by a click or confirm, or because another of its group was turned on.
struct UiToggled {
    /// The toggle.
    ecs::Entity entity{};
    /// Whether it is on now.
    bool on = false;
};

/// Sent when a button was clicked: pressed and released on it, or confirmed while it had the focus.
struct UiClicked {
    /// The button.
    ecs::Entity entity{};
    /// Which click of a run it is: 1, or 2 for a double click, when the mouse clicks the same button again
    /// within UiSettings::doubleClickSeconds of real time; a confirm is always 1.
    u32 count = 1;
};

/// A value from 0 to 1 set with the mouse (drag) or, while focused, with left and right. Needs a UiButton on
/// the same entity for focus. Its filled part is drawn with the SpriteRenderer's texture tinted `fill`.
struct UiSlider {
    /// The value, from 0 to 1.
    f32 value = 0.5F;
    /// What one press of left or right changes.
    f32 step = 0.1F;
    /// The tint of the filled part.
    Color fill{.r = 1.0F, .g = 0.75F, .b = 0.3F, .a = 1.0F};
};

/// A number the player drags with the mouse or types (docs/architecture/ecs.md#ui-containers, #1038): the
/// fields of an inspector, a setting with no fixed range. Needs a UiButton and a UiTextInput on the same
/// entity, whose Text shows the number. A press and a move sideways of more than `threshold` UI units drags
/// the value, by `dragSpeed` for each unit the mouse moves; a click without a drag leaves the field focused
/// to type in, with its text selected. The typed number is taken when Enter is pressed or the focus leaves
/// the field, and Escape puts the value back; text that is not a number is dropped. Either way the value is
/// kept within `min` and `max`, rounded to `step`, and sends UiValueChanged when it changes. Use it with
/// UiSettings::focusOnPress, so the mouse resting on a field does not give it the keys. Its numbers are f64,
/// so every 32-bit whole number, a mask or a seed, is shown and kept exactly; UiValueChanged::value is an
/// f32, so read `value` for the exact number.
struct UiNumberField {
    /// The number.
    f64 value = 0.0;
    /// The value is rounded to whole steps of this; 0 for no rounding.
    f64 step = 0.0;
    /// The smallest value.
    f64 min = std::numeric_limits<f64>::lowest();
    /// The largest value.
    f64 max = std::numeric_limits<f64>::max();
    /// What the value changes by for each UI unit the mouse moves while it drags.
    f32 dragSpeed = 0.1F;
    /// UI units the mouse moves with the button held before the press becomes a drag.
    f32 threshold = 3.0F;
    /// Digits shown after the decimal point.
    u32 decimals = 2;
    /// Set by the system: the press that may become a drag, and the drag.
    bool pressed = false;
    /// Set by the system: the value is being dragged.
    bool dragging = false;
    /// Set by the system: the field has the focus and its text is being typed.
    bool editing = false;
    /// Set by the system: where the press was, in UI units along x, and the value then.
    f32 pressX = 0.0F;
    /// Set by the system: the value when the press or the typing started.
    f64 startValue = 0.0;
};

/// A slider's or a number field's value changed.
struct UiValueChanged {
    /// The slider or the number field.
    ecs::Entity entity{};
    /// The new value.
    f32 value = 0.0F;
};

/// The direction a UiProgressBar fills in.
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
    /// The color of the filled part.
    Color fill{.r = 0.9F, .g = 0.2F, .b = 0.2F, .a = 1.0F};
    /// The color of the trail.
    Color trailColor{.r = 1.0F, .g = 0.85F, .b = 0.6F, .a = 1.0F};
    /// The direction the bar fills in.
    UiFillDirection direction = UiFillDirection::LeftToRight;
    /// Seconds the trail holds after a drop, and how much of the bar it then loses per second.
    f32 trailDelay = 0.35F;
    /// How much of the bar the trail loses per second, once it moves.
    f32 trailSpeed = 0.8F;
    /// Set by the widget system.
    f32 trail = 1.0F;
    /// The seconds left before the trail starts to move.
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

/// What the drag-and-drop system remembers between frames, a resource of every Scene. Read `source` and
/// `target` to show what is dragged and where a drop would land; the drag system writes it.
struct UiDragState {
    /// The UiDraggable pressed with the mouse and not yet moved far enough to drag, or null.
    ecs::Entity pressed{};
    /// The UiDraggable being dragged, or null when no drag is on.
    ecs::Entity source{};
    /// The UiDropTarget that would take `source` if it were dropped now, or null.
    ecs::Entity target{};
    /// The drag follows the keyboard and gamepad focus, not the mouse.
    bool keyboard = false;
    /// UI units: where the mouse was pressed, or the center of `source` when the keyboard picked it up.
    Vec2 start{0.0F};
    /// UI units: the bottom-left corner of `source` on the screen when it was picked up.
    Vec2 from{0.0F};
    /// The UiRect::position of `source` when it was picked up, given back when the drag ends.
    Vec2 origin{0.0F};
    /// The UiDraggable::ghost of `source` when it was picked up; null when `source` moves itself.
    ecs::Entity ghost{};
};

/// A drag of the content of a UiScroll with `dragContent`, a resource of every Scene; the scroll drag system
/// writes it.
struct UiScrollDrag {
    /// The UiScroll pressed on, or null.
    ecs::Entity scroll{};
    /// UI units: where the mouse was pressed.
    Vec2 start{0.0F};
    /// The scroll's offset when the mouse was pressed.
    Vec2 startOffset{0.0F};
    /// The mouse moved far enough: the content follows it, and the press clicks no button.
    bool dragging = false;
};

/// The button the keyboard and gamepad act on, a resource of every Scene. Moved by navigation and by the
/// mouse entering a button; set it to choose where a menu starts.
struct UiFocus {
    /// The focused button, or a null entity.
    ecs::Entity focused{};
};

/// What the widget system remembers between frames, a resource.
struct UiWidgetState {
    ecs::Entity armed{};       ///< pressed with the mouse and not yet released
    ecs::Entity hovered{};     ///< what the mouse was over last frame
    ecs::Entity lastClicked{}; ///< the button the mouse clicked last, for a double click
    f32 sinceClick = 0.0F;     ///< seconds of real time since that click
    u32 clickCount = 0;        ///< which click of a run that was
    /// This frame's buttons that can take the focus, for navigation.
    struct Candidate {
        /// The button.
        ecs::Entity entity{};
        /// The center of its rect, in UI units.
        Vec2 center{0.0F};
    };
    /// The candidates, for navigation.
    std::vector<Candidate> candidates;
};

/// The name the widget system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiWidgetSystemName = "teserra.ui_widgets";
/// The name the progress system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiProgressSystemName = "teserra.ui_progress";
/// The name the text input system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiTextInputSystemName = "teserra.ui_text_input";
/// The name the tab system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiTabSystemName = "teserra.ui_tabs";
/// The name the dropdown system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiDropdownSystemName = "teserra.ui_dropdowns";
/// The name the tooltip system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiTooltipSystemName = "teserra.ui_tooltips";
/// The name the modal system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiModalSystemName = "teserra.ui_modals";
/// The name the drag-and-drop system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiDragSystemName = "teserra.ui_drag";
/// The name the scroll drag system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiScrollDragSystemName = "teserra.ui_scroll_drag";
/// The name the text fit system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiTextFitSystemName = "teserra.ui_text_fit";
/// The name the scroll bar system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiScrollBarSystemName = "teserra.ui_scroll_bars";

/// The name the number field system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiNumberFieldSystemName = "teserra.ui_number_fields";
/// The name the splitter system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiSplitterSystemName = "teserra.ui_splitters";
/// The name the tree system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiTreeSystemName = "teserra.ui_trees";
/// The name the late widget system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiWidgetLateSystemName = "teserra.ui_widgets.late";
/// The name the menu system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiMenuSystemName = "teserra.ui_menus";

/// The name the link system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiLinkSystemName = "teserra.ui_links";

/// Button states, clicks, sliders and focus navigation. Registered by Scene in PreUpdate after the pointer.
void uiWidgetSystem(ecs::SystemContext& context);

/// The tint the sprite of `button` has in its state, with `toggle` (its UiToggle, or nullptr) on or off:
/// what uiWidgetSystem() gives it each frame, and the theme as soon as it styles it.
[[nodiscard]] Color uiButtonTint(const UiButton& button, const UiToggle* toggle) noexcept;
/// Eases progress bars' trails on real time. Registered by Scene in PostUpdate.
void uiProgressSystem(ecs::SystemContext& context);
/// Edits the UiTextInput that has the focus with the keyboard of the frame (UiScreen::edit), and shows the
/// text of every input on its Text. Registered by Scene in PreUpdate, after the widget system.
void uiTextInputSystem(ecs::SystemContext& context);

/// Shows the UiTabPanel whose tab is on and hides the others, and every UiToggleMark while its toggle is on.
/// Registered by Scene in PreUpdate, after the widget system.
void uiTabSystem(ecs::SystemContext& context);

/// Opens and closes dropdowns, selects the option picked and sends UiDropdownChanged, shows each list while
/// its dropdown is open and the selected option's Text on each field. Registered by Scene in PreUpdate,
/// after the widget system.
void uiDropdownSystem(ecs::SystemContext& context);

/// Places the thumb of every UiScrollBar by the offset of its UiScroll, and scrolls it when the thumb or the
/// track is pressed and dragged. Registered by Scene in PreUpdate, after the widget system.
void uiScrollBarSystem(ecs::SystemContext& context);

/// Drags, takes the typed text of and shows every UiNumberField. Registered by Scene in PreUpdate, after the
/// text input system.
void uiNumberFieldSystem(ecs::SystemContext& context);
/// Sizes the two panes of every UiSplitter from its fraction, and moves the bar while it is pressed and
/// dragged. Registered by Scene in PreUpdate, after the widget system.
void uiSplitterSystem(ecs::SystemContext& context);
/// Indents, hides, opens and closes the rows of every UiTree, selects them on clicks, and sends UiTreeDropped
/// for rows dropped. Registered by Scene in PreUpdate, after the drag system.
void uiTreeSystem(ecs::SystemContext& context);
/// Shows in the frame what the program changed in Update, which the systems of PreUpdate showed only in the
/// next one: the indent, the arrows, the hidden rows and the selection of every UiTree, the number of every
/// UiNumberField and the text of every UiTextInput not being typed in, every UiToggleMark, and the tint of
/// every button and the color of its labels by its state and toggle. It takes no input. Registered by Scene
/// in PostUpdate, after the theme's second pass and before the text fit and the layout.
void uiWidgetLateSystem(ecs::SystemContext& context);

/// Opens and closes every UiMenu on clicks, the mouse and the keys, shows its UiMenuList while it is open,
/// places a context menu's list, and sends UiMenuChosen. Registered by Scene in PreUpdate, after the widget
/// system.
void uiMenuSystem(ecs::SystemContext& context);

/// Sets the UiRect size of every UiTextFit to the size of its Text. Registered by Scene in PostUpdate,
/// before the layout.
void uiTextFitSystem(ecs::SystemContext& context);

/// Shows the tip of the UiTooltip rect the mouse has rested on, or the focus has stayed on, for its delay,
/// and hides every other tip. Registered by Scene in PreUpdate, after the widget system.
void uiTooltipSystem(ecs::SystemContext& context);

/// Gives the focus to a UiModal that opened and back when it closes, closes the modal in use on the cancel
/// input or a press outside it as it asks, sending UiModalDismissed, and keeps UiPointer::overUi set while
/// one is open. Registered by Scene in PreUpdate, after the pointer and before the widget system.
void uiModalSystem(ecs::SystemContext& context);

/// Picks up, moves and drops UiDraggables with the mouse, the keyboard and the gamepad, sending UiDragStarted
/// and then UiDropped or UiDragCancelled, shows the ghost of the one dragged and hides every other ghost.
/// Registered by Scene in PreUpdate, after the widget system.
void uiDragSystem(ecs::SystemContext& context);

/// Finds the link under the mouse in the texts with UiLinks and sends UiLinkClicked. Registered by Scene in
/// PreUpdate, between the widget and the dropdown systems.
void uiLinkSystem(ecs::SystemContext& context);

/// Drags the content of the topmost UiScroll with `dragContent` that the mouse pressed on, once the mouse has
/// moved its `dragThreshold` along an axis that scrolls; the press then clicks nothing. A press on a slider
/// or a scroll bar, or a UiDraggable picked up, leaves the content alone. Registered by Scene in PreUpdate,
/// after the drag-and-drop system.
void uiScrollDragSystem(ecs::SystemContext& context);

/// The byte offset of the code point boundary before `index` in `text` (0 at the start) and the one after it
/// (the size at the end): what the caret moves by. Bytes that are not UTF-8 count as one code point each.
[[nodiscard]] usize previousCodePoint(std::string_view text, usize index) noexcept;
/// The offset of the next code point boundary after `index`; see previousCodePoint().
[[nodiscard]] usize nextCodePoint(std::string_view text, usize index) noexcept;
/// How many code points `text` holds.
[[nodiscard]] usize codePointCount(std::string_view text) noexcept;

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::UiButton, "UiButton");
TESERRA_COMPONENT(teserra::scene::UiClicked, "UiClicked");
TESERRA_COMPONENT(teserra::scene::UiTextStates, "UiTextStates");
TESERRA_COMPONENT(teserra::scene::UiToggle, "UiToggle");
TESERRA_COMPONENT(teserra::scene::UiToggleGroup, "UiToggleGroup");
TESERRA_COMPONENT(teserra::scene::UiTabIndex, "UiTabIndex");
TESERRA_COMPONENT(teserra::scene::UiTabPanel, "UiTabPanel");
TESERRA_COMPONENT(teserra::scene::UiToggleMark, "UiToggleMark");
TESERRA_COMPONENT(teserra::scene::UiScrollBar, "UiScrollBar");
TESERRA_COMPONENT(teserra::scene::UiNumberField, "UiNumberField");
TESERRA_COMPONENT(teserra::scene::UiSplitter, "UiSplitter");
TESERRA_COMPONENT(teserra::scene::UiTree, "UiTree");
TESERRA_COMPONENT(teserra::scene::UiTreeRow, "UiTreeRow");
TESERRA_COMPONENT(teserra::scene::UiTreeArrow, "UiTreeArrow");
TESERRA_COMPONENT(teserra::scene::UiTreeSelected, "UiTreeSelected");
TESERRA_COMPONENT(teserra::scene::UiTreeDropped, "UiTreeDropped");
TESERRA_COMPONENT(teserra::scene::UiMenu, "UiMenu");
TESERRA_COMPONENT(teserra::scene::UiMenuList, "UiMenuList");
TESERRA_COMPONENT(teserra::scene::UiMenuItem, "UiMenuItem");
TESERRA_COMPONENT(teserra::scene::UiContextMenu, "UiContextMenu");
TESERRA_COMPONENT(teserra::scene::UiMenuChosen, "UiMenuChosen");
TESERRA_COMPONENT(teserra::scene::UiTextFit, "UiTextFit");
TESERRA_COMPONENT(teserra::scene::UiLinks, "UiLinks");
TESERRA_COMPONENT(teserra::scene::UiLinkClicked, "UiLinkClicked");
TESERRA_COMPONENT(teserra::scene::UiLinkState, "UiLinkState");
TESERRA_COMPONENT(teserra::scene::UiTooltip, "UiTooltip");
TESERRA_COMPONENT(teserra::scene::UiModal, "UiModal");
TESERRA_COMPONENT(teserra::scene::UiModalDismissed, "UiModalDismissed");
TESERRA_COMPONENT(teserra::scene::UiDraggable, "UiDraggable");
TESERRA_COMPONENT(teserra::scene::UiDropTarget, "UiDropTarget");
TESERRA_COMPONENT(teserra::scene::UiDragStarted, "UiDragStarted");
TESERRA_COMPONENT(teserra::scene::UiDropped, "UiDropped");
TESERRA_COMPONENT(teserra::scene::UiDragCancelled, "UiDragCancelled");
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
TESERRA_COMPONENT(teserra::scene::UiDragState, "UiDragState");
TESERRA_COMPONENT(teserra::scene::UiScrollDrag, "UiScrollDrag");

// What a scene file saves of the widgets: what a designer sets. The state they move through while the game
// runs (UiButton::state, the trail and hold of a progress bar) is not saved.
TESERRA_ENUM(teserra::scene::UiFillDirection, LeftToRight, RightToLeft, BottomToTop);
TESERRA_FIELDS(teserra::scene::UiButton, disabled, normal, hovered, pressed, focused, disabledColor);
TESERRA_FIELDS(teserra::scene::UiTextStates, normal, hovered, pressed, focused, disabledColor);
TESERRA_FIELDS(teserra::scene::UiSlider, value, step, fill);
TESERRA_FIELDS(teserra::scene::UiToggle, on, onColor, onReplaces);
TESERRA_FIELDS(teserra::scene::UiToggleGroup, group);
TESERRA_FIELDS(teserra::scene::UiTextInput, text, maxChars, placeholder);
TESERRA_FIELDS(teserra::scene::UiTabIndex, index);
TESERRA_FIELDS(teserra::scene::UiTabPanel, group, index);
TESERRA_FIELDS(teserra::scene::UiToggleMark, toggle);
TESERRA_FIELDS(teserra::scene::UiTextFit, maxWidth);
// What a scene file saves of a UiLinks: not the link under the mouse.
TESERRA_FIELDS(teserra::scene::UiLinks, hoverColor);
TESERRA_FIELDS(teserra::scene::UiTooltip, tip, delay, gap);
// What a scene file saves of a scroll bar: not the drag.
TESERRA_FIELDS(teserra::scene::UiScrollBar, scroll, thumb, vertical, minThumb, hideWhenFits);
// What a scene file saves of a number field: not the drag or the typing.
TESERRA_FIELDS(teserra::scene::UiNumberField, value, step, min, max, dragSpeed, threshold, decimals);
// What a scene file saves of a splitter: not the drag.
TESERRA_FIELDS(teserra::scene::UiSplitter, first, second, fraction, minFirst, minSecond);
// What a scene file saves of a UiModal: not what the modal system writes.
TESERRA_FIELDS(teserra::scene::UiModal, firstFocus, closeOnCancel, closeOnOutsidePress);
TESERRA_FIELDS(teserra::scene::UiDraggable, kinds, threshold, ghost);
TESERRA_FIELDS(teserra::scene::UiDropTarget, accepts);
// A dropdown is saved closed.
TESERRA_FIELDS(teserra::scene::UiDropdown, selected);
TESERRA_FIELDS(teserra::scene::UiDropdownList, dropdown);
TESERRA_FIELDS(teserra::scene::UiDropdownOption, dropdown, index);
// A menu is saved closed.
TESERRA_FIELDS(teserra::scene::UiMenu, bar);
TESERRA_FIELDS(teserra::scene::UiMenuList, menu);
TESERRA_FIELDS(teserra::scene::UiMenuItem, menu, command);
TESERRA_FIELDS(teserra::scene::UiContextMenu, menu);
TESERRA_FIELDS(teserra::scene::UiProgressBar, value, fill, trailColor, direction, trailDelay, trailSpeed);
TESERRA_FIELDS(teserra::scene::UiNineSlice, border, unitsPerTexel);
