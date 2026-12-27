#pragma once

// The game UI (docs/adr/0032-game-ui.md, docs/architecture/ui.md): entities with a UiRect, anchored to the
// screen or to a parent rect, drawn after the scene in UI units with the origin at the bottom-left and +Y up.
//
//   const ecs::Entity panel = level.spawn();
//   level.add<UiRect>(panel, UiRect::anchored({0.0F, 1.0F}, {16.0F, -16.0F}, {240.0F, 64.0F}));  // top-left
//   level.add<SpriteRenderer>(panel, SpriteRenderer{.texture = white, .tint = dark});
//   level.add<Text>(panel, Text{.text = "Health", .size = 24.0F, .pivot = {0.5F, 0.5F}});
//
// An entity's Transform, if it has one, moves, scales and turns the rect after layout, around its pivot,
// with its children: tweens animate UI without touching the layout.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
class World;
} // namespace teserra::ecs

namespace teserra::scene {

/// A UI element's place on the screen, or inside the UiRect of its nearest ancestor (Parent) that has one.
struct UiRect {
    /// The anchored span of the parent, 0 to 1 from its bottom-left: equal values anchor to a point, {0, 0}
    /// and {1, 1} stretch with the parent.
    Vec2 anchorMin{0.5F};
    /// The far corner of the anchored span, as `anchorMin` is the near one.
    Vec2 anchorMax{0.5F};
    /// The point of this rect that position places, 0 to 1 from its bottom-left.
    Vec2 pivot{0.5F};
    /// UI units from the anchors (at the pivot) to the pivot.
    Vec2 position{0.0F};
    /// The size, added to the anchored span: with point anchors it is the size itself; with stretched
    /// anchors a negative size insets.
    Vec2 size{100.0F};
    /// Higher layers draw over lower ones and take the mouse first; children add theirs to their parent's.
    i16 layer = 0;
    /// Hidden rects and their children are not drawn or hit.
    bool visible = true;
    /// Takes the mouse: hit testing finds it, and UiPointer::overUi tells the game to ignore the click.
    bool blocksInput = false;
    /// Children are drawn and hit only inside this rect (rotated children are not cut).
    bool clipChildren = false;

    /// A rect of `size` whose pivot, at the same point as the anchor, sits `position` from it.
    [[nodiscard]] static UiRect anchored(Vec2 anchor, Vec2 position, Vec2 size) noexcept {
        return {
            .anchorMin = anchor, .anchorMax = anchor, .pivot = anchor, .position = position, .size = size};
    }
    /// A rect covering its parent, inset by `inset` on every side.
    [[nodiscard]] static UiRect filled(f32 inset = 0.0F) noexcept {
        return {.anchorMin = Vec2{0.0F}, .anchorMax = Vec2{1.0F}, .size = Vec2{-2.0F * inset}};
    }
};

/// How a UiContainer arranges its UI children.
enum class UiLayoutKind : u8 {
    Vertical,   ///< one column, the first child at the top
    Horizontal, ///< one row, the first child at the left
    Grid,       ///< rows of `columns` cells of equal width, the first child at the top left
    Wrap,       ///< rows from the left that wrap: a child that does not fit its row starts the next one
};

/// Where a child sits when it does not fill the room it has.
enum class UiAlign : u8 {
    Start,
    Center,
    End,
    Stretch
};

/// Places the UI children of its entity (the UiRects that are its children, in the order of its Children)
/// instead of their own anchors (docs/architecture/ecs.md#ui-containers, #592). A child keeps its `size` as
/// the size it wants; its `position` becomes a nudge from the place the container gives it.
struct UiContainer {
    /// How the children are arranged.
    UiLayoutKind kind = UiLayoutKind::Vertical;
    /// UI units between children (between cells, for a grid).
    f32 spacing = 0.0F;
    /// Room kept free inside the container: left, bottom, right, top.
    Vec4 padding{0.0F};
    /// Where the children sit along the layout direction when there is room left over and none of them grows
    /// (a grid ignores it; a wrap places each row in its width with it).
    UiAlign main = UiAlign::Start;
    /// Where a child sits across the layout direction: Stretch fills it. For a grid, in its cell.
    UiAlign cross = UiAlign::Stretch;
    /// A grid's columns, at least 1.
    u32 columns = 2;
    /// Takes its width from its children: the width they take side by side or in its columns, with the
    /// spacing and padding, replaces the UiRect's `size.x` (point anchors give exactly that width). Kept
    /// within the entity's own UiLayoutItem limits when it has one. A wrap fits one row.
    bool fitWidth = false;
    /// Takes its height from its children in the same way, replacing `size.y`. A wrap that does not fit its
    /// width breaks its rows at the UiRect's own `size.x`, so give it a fixed width.
    bool fitHeight = false;
};

/// Room kept free around the Text of a UI entity, inside its rect: the text is laid out in the rect inside
/// the padding, so the words of a field or a tab start a little in from its edges.
struct UiTextPadding {
    /// Left, bottom, right, top, in UI units, as UiContainer::padding.
    Vec4 padding{0.0F};
};

/// What a child of a container asks for.
struct UiLayoutItem {
    /// Takes this share of the room the children leave free along the layout direction (a child with 2 gets
    /// twice as much as one with 1); 0 keeps the size. A wrap container ignores it.
    f32 grow = 0.0F;
    /// The smallest size the container gives it, per axis, even when the container is smaller (the child
    /// then overflows); 0 for none.
    Vec2 minSize{0.0F};
    /// The largest size the container gives it, per axis, when it grows or stretches: the room a growing
    /// child cannot take goes to the others. 0 for no limit; minSize wins over it.
    Vec2 maxSize{0.0F};
};

/// Scrolls the UI children of its UiContainer when they need more room than it has
/// (docs/architecture/ecs.md#ui-containers, #592): the container lays them out as usual, then moves them
/// together by `offset` and cuts them to its rect, as if `clipChildren` were set. The mouse wheel over it
/// scrolls it, and the focus moved by the keyboard or a gamepad scrolls it to show the focused button; with
/// `dragContent` the mouse drags it too.
struct UiScroll {
    /// How far the content is scrolled from its top-left, in UI units: x to the right, y down. The layout
    /// keeps it between 0 and the content's size less the view's, and at 0 along an axis that does not
    /// scroll.
    Vec2 offset{0.0F};
    /// Whether the content scrolls sideways. Along an axis that does not scroll, children that do not fit
    /// stick out as in any container.
    bool horizontal = false;
    /// Whether the content scrolls up and down.
    bool vertical = true;
    /// UI units a notch of the mouse wheel scrolls.
    f32 wheelStep = 40.0F;
    /// Whether a press on the content and a move of the mouse drag the content along, as a finger does on a
    /// phone. A press on a UiDraggable, a slider or a scroll bar drags that instead.
    bool dragContent = false;
    /// UI units the mouse moves along a scrolling axis before a press becomes a drag of the content; until
    /// then a release still clicks the button it was pressed on.
    f32 dragThreshold = 8.0F;
    /// Written by the layout: the size of the children together, at least the view's. Read it, do not
    /// write it.
    Vec2 contentSize{0.0F};
    /// Written by the layout: the size of the view, the container's rect inside its padding. Read it, do
    /// not write it.
    Vec2 viewSize{0.0F};

    /// The largest offset along each axis: how far the content reaches past the view.
    [[nodiscard]] Vec2 maxOffset() const noexcept {
        return {horizontal ? std::max(contentSize.x - viewSize.x, 0.0F) : 0.0F,
                vertical ? std::max(contentSize.y - viewSize.y, 0.0F) : 0.0F};
    }
};

/// Where a UiRect landed this frame, written by the layout system. Read it, do not write it.
struct UiResolved {
    /// The rect in UI units, before the visual transform.
    Rect rect{};
    /// The visual transforms of this rect and its ancestors, applied around their pivots.
    Mat4 visual{1.0F};
    /// What this rect is cut to, when an ancestor clips its children.
    Rect clip{};
    /// Whether `clip` applies: an ancestor clips its children.
    bool clipped = false;
    /// This rect and every ancestor are visible.
    bool visible = true;
    /// The layer, with those of its ancestors added.
    i16 layer = 0;
    /// How many UI ancestors it has: children draw over parents of the same layer.
    u16 depth = 0;
};

/// What the keyboard did this frame for a text field that has the focus (UiTextInput), filled by the App each
/// frame: the text typed, the editing keys and what a paste brings. Nothing here when no text field is
/// focused (the App does not read the clipboard for a paste then).
struct UiTextEdit {
    /// UTF-8 typed this frame.
    std::string typed{};
    /// Backspace was pressed: delete the character before the caret.
    bool backspace = false;
    /// Delete was pressed: delete the character after the caret.
    bool del = false;
    /// Left was pressed: move the caret one character left.
    bool left = false;
    /// Right was pressed: move the caret one character right.
    bool right = false;
    /// Home was pressed: move the caret to the start.
    bool home = false;
    /// End was pressed: move the caret to the end.
    bool end = false;
    /// Shift is held: left, right, home and end extend the selection.
    bool shift = false;
    /// Select all was asked for.
    bool selectAll = false;
    /// Copy was asked for: the selection goes to the clipboard.
    bool copy = false;
    /// Cut was asked for: the selection goes to the clipboard and is deleted.
    bool cut = false;
    /// Paste was asked for; `pasteText` is the clipboard's text.
    bool paste = false;
    /// The clipboard's text, for a paste.
    std::string pasteText{};

    /// Clears everything in place, keeping the strings' memory: a fresh UiTextEdit would construct two
    /// strings, which allocates in some debug builds of the standard library, and the App does this every
    /// frame.
    void reset() noexcept {
        typed.clear();
        pasteText.clear();
        backspace = del = left = right = home = end = shift = selectAll = copy = cut = paste = false;
    }
};

/// The screen the UI is laid out on, a resource of every Scene that the App fills each frame.
struct UiScreen {
    /// The output's size in framebuffer pixels; zero lays nothing out.
    UVec2 outputSize{0U};
    /// The window's size in window coordinates, the units of the mouse position.
    UVec2 windowSize{0U};
    /// The mouse in window coordinates, origin at the top-left.
    Vec2 mousePosition{0.0F};
    /// The left mouse button.
    bool mouseDown = false;
    /// The left button went down this frame.
    bool mousePressed = false;
    /// The left button came up this frame.
    bool mouseReleased = false;
    /// The right button went down this frame: it opens context menus (UiContextMenu).
    bool mouseSecondaryPressed = false;
    /// Menu input of this frame: arrows, the d-pad and the left stick to move the focus (UiFocus), Enter and
    /// the gamepad's South button to confirm.
    bool navUp = false;
    /// Menu input moved the focus down.
    bool navDown = false;
    /// Menu input moved the focus left.
    bool navLeft = false;
    /// Menu input moved the focus right.
    bool navRight = false;
    /// Menu input confirmed the focused element.
    bool confirm = false;
    /// The mouse wheel this frame, in notches: +y away from the player (up), +x to the right.
    Vec2 scroll{0.0F};
    /// Escape and the gamepad's East button: closes an open UiDropdown.
    bool cancel = false;
    /// A Shift key is held: a click extends a selection to it, as in a list of files.
    bool shift = false;
    /// A Control key is held: a click adds to a selection or takes out of it.
    bool control = false;
    /// Text editing of this frame, for the focused UiTextInput.
    UiTextEdit edit{};
    /// What a copy or cut of a text field wants on the system clipboard this frame (the App writes it there);
    /// empty when there is none.
    std::string copied{};
};

/// How UI units map to pixels, a resource of every Scene.
struct UiSettings {
    /// The output height, in UI units, at which one unit is one pixel.
    f32 referenceHeight = 720.0F;
    /// Rounds the scale down to a whole number (at least 1), for pixel art.
    bool integerScale = false;
    /// The player's size setting (docs/architecture/ecs.md#accessibility): multiplies the pixels per UI unit,
    /// so 2 makes everything twice as big and the screen half as many UI units. Kept between kMinUiUserScale
    /// and kMaxUiUserScale.
    f32 userScale = 1.0F;
    /// The device's own size: multiplies userScale, so a handheld's small screen gets a larger UI than a
    /// monitor of the same pixels. The App sets it from ServicesSettings::handheldUiScale on a Steam Deck and
    /// to 1 elsewhere (docs/architecture/platform-abstraction.md#platform-services). At least
    /// kMinUiUserScale, and the product with userScale at most kMaxUiUserScale.
    f32 deviceScale = 1.0F;
    /// How the mouse moves the focus (UiFocus): false gives it to a button when the mouse enters it, as a
    /// game's menu does, so the keyboard and gamepad carry on from there; true gives it only to the button
    /// the mouse presses, and a press on no button takes it away, as a tool's window does, so keys reach a
    /// text field only after a click on it.
    bool focusOnPress = false;
    /// How long after a click of the mouse a second one on the same button makes a double click
    /// (UiClicked::count), in seconds of real time.
    f32 doubleClickSeconds = 0.4F;
};

/// The limits of UiSettings::userScale: small text stays readable and a layout still fits.
inline constexpr f32 kMinUiUserScale = 0.5F;
/// The largest UiSettings::userScale.
inline constexpr f32 kMaxUiUserScale = 3.0F;

/// Pixels per UI unit for an output of `outputSize`; 0 for an empty output.
[[nodiscard]] f32 uiScale(const UiSettings& settings, UVec2 outputSize) noexcept;
/// The screen in UI units: the output divided by uiScale().
[[nodiscard]] Vec2 uiScreenSize(const UiSettings& settings, UVec2 outputSize) noexcept;
/// A window position (top-left origin) in UI units (bottom-left origin).
[[nodiscard]] Vec2 windowToUi(const UiSettings& settings, const UiScreen& screen, Vec2 window) noexcept;
/// A point in UI units (bottom-left origin) as a window position (top-left origin): windowToUi() undone.
[[nodiscard]] Vec2 uiToWindow(const UiSettings& settings, const UiScreen& screen, Vec2 ui) noexcept;

/// Where the mouse points in the UI, a resource of every Scene updated in PreUpdate from last frame's layout.
struct UiPointer {
    /// UI units.
    Vec2 position{0.0F};
    /// The topmost visible input-blocking rect under the mouse, or a null entity.
    ecs::Entity hovered{};
    /// Whether the mouse is over such a rect: the game should ignore clicks then.
    bool overUi = false;
};

/// The topmost visible input-blocking rect containing `point` (UI units): the highest layer, then the
/// deepest, then the newest entity. A null entity if there is none.
[[nodiscard]] ecs::Entity uiHitTest(ecs::World& world, Vec2 point);

/// The layout system's working memory, a resource so a steady-state frame allocates nothing.
struct UiLayoutScratch {
    /// One UI element in the order the layout visits them: parents first.
    struct Node {
        /// How many UI ancestors it has.
        u32 depth = 0;
        /// The entity.
        ecs::Entity entity{};
        ecs::Entity parent{}; ///< the nearest ancestor with a UiRect, or null
    };
    /// The elements in the order the layout visits them.
    std::vector<Node> order;
    /// Per entity index: 1 + the position in `resolved` of this frame's layout of it, or 0.
    std::vector<u32> slots;
    /// This frame's layout of each element, indexed through `slots`.
    std::vector<UiResolved> resolved;
    /// Per entity index: 1 + the position in `cells` of the place a container gave it this frame, or 0.
    std::vector<u32> cellOf;
    /// The places that containers gave their children, indexed through `cellOf`.
    std::vector<Rect> cells;
    /// Per entity index: whether that container was laid out this frame.
    std::vector<u8> laidOut;
    /// Working memory of one container's layout.
    struct Item {
        /// The child.
        ecs::Entity entity{};
        /// The size the child asks for.
        Vec2 want{0.0F};
        /// The child's UiLayoutItem::grow.
        f32 grow = 0.0F;
        /// The child's UiLayoutItem::minSize: per axis, 0 for none.
        Vec2 minSize{0.0F};
        /// The child's UiLayoutItem::maxSize: per axis, 0 for none.
        Vec2 maxSize{0.0F};
        /// Along the layout direction of a row or column, while it is laid out.
        f32 size = 0.0F;
        /// Grown to its maximum: the rest of the room goes to the others.
        bool full = false;
    };
    /// The children of the container being laid out.
    std::vector<Item> items;
    /// The heights of a grid's rows or of a wrap container's rows.
    std::vector<f32> rowHeights;
    /// A wrap container's rows: the position in `items` of the first item of each.
    std::vector<usize> rowStarts;
    /// A wrap container's rows: the width of each, its items and the gaps between them.
    std::vector<f32> rowWidths;
    /// Per entity index: the size a container that fits its content takes this frame in place of its
    /// UiRect's size, on the axes `fitAxes` names.
    std::vector<Vec2> fitted;
    /// Per entity index: which axes of `fitted` apply this frame, 1 for x and 2 for y; 0 for none.
    std::vector<u8> fitAxes;
};

/// The name uiLayoutSystem is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiLayoutSystemName = "teserra.ui_layout";
/// The name uiPointerSystem is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiPointerSystemName = "teserra.ui_pointer";
/// The name the wheel scrolling system is registered under, to order a game's systems around it.
inline constexpr std::string_view kUiScrollSystemName = "teserra.ui_scroll";

/// Resolves every UiRect into its UiResolved, parents first; new elements get one through commands.
/// Registered by Scene in PostUpdate.
void uiLayoutSystem(ecs::SystemContext& context);
/// Updates UiPointer. Registered by Scene in PreUpdate.
void uiPointerSystem(ecs::SystemContext& context);
/// Scrolls the innermost UiScroll under the mouse that can still move the way the wheel turned
/// (UiScreen::scroll), by its wheelStep a notch. A wheel turned up and down scrolls a list that only scrolls
/// sideways. Registered by Scene in PreUpdate, after the pointer.
void uiScrollSystem(ecs::SystemContext& context);

/// Scrolls every UiScroll around `entity` just enough to show its rect, as of the last layout, inside the
/// view: a list follows the focus. Nothing for an entity in no scrolling container. The rects move at the
/// next layout.
void uiScrollIntoView(ecs::World& world, ecs::Entity entity);
/// The same from inside a system that writes UiScroll and reads Parent, UiContainer and UiResolved.
void uiScrollIntoView(ecs::SystemContext& context, ecs::Entity entity);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::UiRect, "UiRect");
TESERRA_COMPONENT(teserra::scene::UiContainer, "UiContainer");
TESERRA_COMPONENT(teserra::scene::UiLayoutItem, "UiLayoutItem");
TESERRA_COMPONENT(teserra::scene::UiTextPadding, "UiTextPadding");
TESERRA_COMPONENT(teserra::scene::UiScroll, "UiScroll");
TESERRA_COMPONENT(teserra::scene::UiResolved, "UiResolved");
TESERRA_COMPONENT(teserra::scene::UiScreen, "UiScreen");
TESERRA_COMPONENT(teserra::scene::UiSettings, "UiSettings");
TESERRA_COMPONENT(teserra::scene::UiPointer, "UiPointer");
TESERRA_COMPONENT(teserra::scene::UiLayoutScratch, "UiLayoutScratch");

TESERRA_ENUM(teserra::scene::UiLayoutKind, Vertical, Horizontal, Grid, Wrap);
TESERRA_ENUM(teserra::scene::UiAlign, Start, Center, End, Stretch);
TESERRA_FIELDS(teserra::scene::UiContainer, kind, spacing, padding, main, cross, columns, fitWidth,
               fitHeight);
TESERRA_FIELDS(teserra::scene::UiLayoutItem, grow, minSize, maxSize);
TESERRA_FIELDS(teserra::scene::UiTextPadding, padding);
// What a scene file saves of a UiScroll: not the sizes, which the layout writes.
TESERRA_FIELDS(teserra::scene::UiScroll, offset, horizontal, vertical, wheelStep, dragContent, dragThreshold);

// What a scene file saves of a UiRect: all of it (the resolved rectangle is the UiResolved component).
TESERRA_FIELDS(teserra::scene::UiRect, anchorMin, anchorMax, pivot, position, size, layer, visible,
               blocksInput, clipChildren);
