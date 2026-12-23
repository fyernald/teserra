#pragma once

#include <teserra/core/config.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::platform {

class OpenGlContext;

/// Graphics API a window is created for.
enum class GraphicsApi : u8 {
    None,   ///< No context: for Vulkan (future) or windows that are never rendered to.
    OpenGL, ///< An OpenGL 4.5 core context, available through Window::openGlContext().
};

/// How a window occupies the screen (docs/architecture/platform-abstraction.md#window-modes).
enum class WindowMode : u8 {
    Windowed,
    /// Covers a monitor at the monitor's current video mode, without switching it: what players call
    /// borderless fullscreen. Switching to and from it is quick, and the desktop stays as it is.
    Fullscreen,
    /// Covers a monitor after switching it to a requested VideoMode, for a lower resolution or another
    /// refresh rate than the desktop's.
    ExclusiveFullscreen,
};

/// The name of `mode`, for logs.
[[nodiscard]] constexpr std::string_view windowModeName(WindowMode mode) noexcept {
    switch (mode) {
        case WindowMode::Windowed:
            return "windowed";
        case WindowMode::Fullscreen:
            return "fullscreen";
        case WindowMode::ExclusiveFullscreen:
            return "exclusive fullscreen";
    }
    return "unknown";
}

/// A video mode of a monitor: the size of its screen in screen coordinates and how often it refreshes.
struct VideoMode {
    /// The size of the screen in screen coordinates.
    UVec2 size{0U};
    /// In hertz; 0 when the window system does not say.
    u32 refreshRate = 0;

    /// Whether the size and the refresh rate are equal.
    friend bool operator==(const VideoMode&, const VideoMode&) = default;
};

/// A monitor, from Platform::monitors().
struct MonitorInfo {
    /// The name the window system gives it (UTF-8), which is not unique.
    std::string name;
    /// The top-left corner on the virtual desktop, in screen coordinates.
    IVec2 position{0};
    /// The mode it runs in now.
    VideoMode videoMode;
    /// The modes it can run in, without repeats: ascending by size, then by refresh rate.
    std::vector<VideoMode> videoModes;
    /// Ratio between pixels and screen coordinates (1.0 at 96 DPI on Windows).
    Vec2 contentScale{1.0F};
    /// Whether it is the primary monitor of the window system.
    bool primary = false;
};

/// What Window::setMode() takes besides the mode.
struct WindowModeOptions {
    /// The monitor to cover, an index into Platform::monitors(). Without one, the monitor the window is on
    /// (the one it overlaps most). Used by the fullscreen modes only.
    std::optional<u32> monitor{};
    /// The mode of ExclusiveFullscreen: the available one closest to it, comparing size first and then
    /// refresh rate. A size of 0 x 0 takes the monitor's current mode.
    VideoMode videoMode{};
};

/// An image for a window icon or a cursor: 8-bit RGBA pixels, rows from top to bottom, without padding, so
/// `rgba` holds `size.x * size.y * 4` bytes.
struct WindowImage {
    /// The width and height in pixels.
    UVec2 size{0U};
    /// The pixels, which must stay valid while the image is used.
    std::span<const u8> rgba;
};

/// How the mouse cursor behaves over a window.
enum class CursorMode : u8 {
    Normal,   ///< Visible and free.
    Hidden,   ///< Invisible over the window, otherwise free.
    Captured, ///< Invisible and locked to the window: MouseMoved keeps reporting movement, so the difference
              ///< of positions is the relative movement (raw, without acceleration, where the system has it).
    Confined, ///< Visible but unable to leave the window.
};

/// A standard cursor picture.
enum class CursorShape : u8 {
    Arrow,
    Text,
    Crosshair,
    Hand,
    ResizeHorizontal,
    ResizeVertical,
    ResizeAll,
    NotAllowed,
};

/// Creation parameters of a window.
struct WindowDesc {
    /// The title (UTF-8).
    std::string title = "Teserra";
    /// Size in screen coordinates. On HiDPI displays the window is scaled by the monitor's content scale.
    UVec2 size{1280, 720};
    /// Whether the user can change the size of the window.
    bool resizable = true;
    /// False creates a hidden window, e.g. for tests and headless runs.
    bool visible = true;
    /// The graphics API the window is made for: it decides what context the window has.
    GraphicsApi graphicsApi = GraphicsApi::OpenGL;
    /// Requests an OpenGL debug context (KHR_debug output). Defaults to on in Debug builds.
    bool debugContext = TESERRA_DEBUG_BUILD != 0;
    /// The mode the window starts in; a fullscreen one is entered after the window exists, so leaving it
    /// goes back to `size`.
    WindowMode mode = WindowMode::Windowed;
    /// The monitor and the video mode that `mode` uses when it is a fullscreen mode.
    WindowModeOptions modeOptions{};
};

/// The operating system's handles of a window, for code that must talk to the OS or a graphics API
/// directly (a future Vulkan backend creating a surface). Opaque pointers, so no OS header is needed.
struct NativeWindowHandle {
    /// Which window system the handles belong to.
    enum class Kind : u8 {
        None,
        Win32,   ///< window: HWND, display: HINSTANCE
        X11,     ///< window: Window (as an integer in the pointer), display: Display*
        Wayland, ///< window: wl_surface*, display: wl_display*
    };

    /// The window system of the handles; None for a window that has none (a test window).
    Kind kind = Kind::None;
    /// The window handle, by the meaning of `kind`.
    void* window = nullptr;
    /// The display or instance handle, by the meaning of `kind`.
    void* display = nullptr;
};

/// A top-level window created by Platform::createWindow(). Destroy every window before its Platform.
/// Main thread only (asserted).
class Window {
public:
    virtual ~Window() = default;

    /// Size in screen coordinates.
    [[nodiscard]] virtual UVec2 windowSize() const = 0;
    /// Size of the drawable area in pixels; what rendering uses. 0 x 0 while minimized.
    [[nodiscard]] virtual UVec2 framebufferSize() const = 0;
    /// Ratio between pixels and screen coordinates for the window's monitor (1.0 at 96 DPI on Windows).
    [[nodiscard]] virtual Vec2 contentScale() const = 0;

    /// Resizes the window (screen coordinates). A WindowResized event follows.
    virtual void setSize(UVec2 size) = 0;
    /// Sets the title (UTF-8).
    virtual void setTitle(std::string_view title) = 0;

    /// The mode the window is in. A window that cannot change its mode (a test window) is Windowed.
    [[nodiscard]] virtual WindowMode mode() const { return WindowMode::Windowed; }
    /// The index into Platform::monitors() of the monitor a fullscreen window covers, or of the one a
    /// windowed window is mostly on.
    [[nodiscard]] virtual u32 monitorIndex() const { return 0; }
    /// Changes how the window occupies the screen. Leaving a fullscreen mode puts the window back where
    /// and as large as it was before. A WindowResized event follows when the size changes. Nothing happens
    /// without a monitor, and on a window that cannot change its mode. Fullscreen modes use `options`;
    /// Windowed ignores it.
    virtual void setMode(WindowMode mode, const WindowModeOptions& options) {
        static_cast<void>(mode);
        static_cast<void>(options);
    }
    /// setMode() on the monitor the window is on, with the monitor's current video mode.
    void setMode(WindowMode mode) { setMode(mode, WindowModeOptions{}); }

    // Properties (#614). A window system that cannot do one of these ignores it (and logs once at debug
    // level); a window that cannot change anything, such as a test window, ignores all of them.

    /// The window's top-left corner on the virtual desktop, in screen coordinates; {0, 0} where the window
    /// system does not tell (Wayland).
    [[nodiscard]] virtual IVec2 position() const { return {}; }
    /// Moves the window's top-left corner on the virtual desktop, in screen coordinates. A window system that
    /// cannot place windows (Wayland) ignores it.
    virtual void setPosition(IVec2 position) { static_cast<void>(position); }
    /// The smallest and largest size the user can give a resizable window, in screen coordinates; nothing
    /// removes a limit.
    virtual void setSizeLimits(std::optional<UVec2> minimum, std::optional<UVec2> maximum) {
        static_cast<void>(minimum);
        static_cast<void>(maximum);
    }
    /// Keeps the window above the others.
    virtual void setAlwaysOnTop(bool onTop) { static_cast<void>(onTop); }
    /// The text on the system clipboard, UTF-8 (#621, for the paste of a text field); empty when it holds no
    /// text, the window system has no clipboard, or the window cannot reach it (a test window).
    [[nodiscard]] virtual std::string clipboardText() const { return {}; }
    /// Puts `text` (UTF-8) on the system clipboard; nothing happens where there is none.
    virtual void setClipboardText(std::string_view text) { static_cast<void>(text); }
    /// Whether the window is kept above the others.
    [[nodiscard]] virtual bool isAlwaysOnTop() const { return false; }
    /// Makes the window as large as the monitor allows while keeping its frame.
    virtual void maximize() {}
    /// Minimizes the window to the task bar or the dock.
    virtual void minimize() {}
    /// Undoes maximize() or minimize().
    virtual void restore() {}
    /// Whether the window is maximized.
    [[nodiscard]] virtual bool isMaximized() const { return false; }
    /// Whether the window is minimized.
    [[nodiscard]] virtual bool isMinimized() const { return false; }
    /// The icon of the window, in the sizes given (the system picks the closest, 16 to 256 pixels are
    /// useful); an empty list brings back the default icon. Each image must have `size.x * size.y * 4`
    /// bytes (asserted).
    virtual void setIcon(std::span<const WindowImage> images) { static_cast<void>(images); }

    /// How the cursor behaves over the window; see CursorMode.
    virtual void setCursorMode(CursorMode mode) { static_cast<void>(mode); }
    /// The mode the cursor is in.
    [[nodiscard]] virtual CursorMode cursorMode() const { return CursorMode::Normal; }
    /// Shows a standard picture over the window.
    virtual void setCursorShape(CursorShape shape) { static_cast<void>(shape); }
    /// Shows `image` over the window, its pixel `hotspot` (from the top-left corner) on the pointed spot. It
    /// stays until the next setCursorShape() or setCursorImage().
    virtual void setCursorImage(const WindowImage& image, IVec2 hotspot) {
        static_cast<void>(image);
        static_cast<void>(hotspot);
    }

    /// True once the user asked to close the window; see WindowCloseRequested.
    [[nodiscard]] virtual bool shouldClose() const = 0;
    /// Whether the window has keyboard focus.
    [[nodiscard]] virtual bool isFocused() const = 0;

    /// The operating system's handles of the window.
    [[nodiscard]] virtual NativeWindowHandle nativeHandle() const = 0;

    /// The window's OpenGL context, or nullptr if it was created with GraphicsApi::None.
    [[nodiscard]] virtual OpenGlContext* openGlContext() = 0;

protected:
    Window() = default;
    /// Copies a window's base state; only the implementations of a window call it.
    Window(const Window&) = default;
    /// Copies a window's base state; only the implementations of a window call it.
    Window& operator=(const Window&) = default;
    /// Moves a window's base state; only the implementations of a window call it.
    Window(Window&&) = default;
    /// Moves a window's base state; only the implementations of a window call it.
    Window& operator=(Window&&) = default;
};

} // namespace teserra::platform
