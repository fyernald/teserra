#include "glfw/glfw_window.hpp"

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>

#include "common/window_mode.hpp"
#include "glfw/glfw_key_table.hpp"
#include "glfw/glfw_monitors.hpp"
#include "glfw/glfw_native.hpp"
#include "glfw/glfw_platform.hpp"
#include <GLFW/glfw3.h>

#include <optional>
#include <string>
#include <vector>

namespace teserra::platform {

namespace {

GlfwWindow& windowOf(GLFWwindow* window) noexcept {
    return *static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
}

UVec2 toSize(int width, int height) noexcept {
    return {static_cast<u32>(width > 0 ? width : 0), static_cast<u32>(height > 0 ? height : 0)};
}

// The image as GLFW takes it; GLFW only reads the pixels.
GLFWimage toGlfwImage(const WindowImage& image) {
    TESERRA_ASSERT(image.size.x > 0 && image.size.y > 0 &&
                       image.rgba.size() == usize{image.size.x} * image.size.y * 4U,
                   "A {}x{} window image needs {} bytes of RGBA, got {}", image.size.x, image.size.y,
                   usize{image.size.x} * image.size.y * 4U, image.rgba.size());
    return {.width = static_cast<int>(image.size.x),
            .height = static_cast<int>(image.size.y),
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast): GLFW's struct is not const-correct
            .pixels = const_cast<unsigned char*>(image.rgba.data())};
}

// The index into `monitors` of the one `window` is mostly on.
usize monitorBelow(GLFWwindow* window, GLFWmonitor** monitors, int count) {
    std::vector<ScreenRect> rects;
    for (int index = 0; index < count; ++index) {
        ScreenRect rect;
        glfwGetMonitorPos(monitors[index], &rect.position.x, &rect.position.y);
        if (const GLFWvidmode* mode = glfwGetVideoMode(monitors[index]); mode != nullptr) {
            rect.size = toSize(mode->width, mode->height);
        }
        rects.push_back(rect);
    }
    ScreenRect area;
    glfwGetWindowPos(window, &area.position.x, &area.position.y);
    int width = 0;
    int height = 0;
    glfwGetWindowSize(window, &width, &height);
    area.size = toSize(width, height);
    return monitorWithLargestOverlap(rects, area);
}

} // namespace

GlfwWindow::GlfwWindow(GlfwPlatform& platform, GLFWwindow* window, bool hasOpenGlContext)
    : m_platform(platform), m_window(window), m_hasOpenGlContext(hasOpenGlContext) {
    glfwSetWindowUserPointer(m_window, this);
    glfwSetFramebufferSizeCallback(m_window, &GlfwWindow::onFramebufferSize);
    glfwSetWindowCloseCallback(m_window, &GlfwWindow::onClose);
    glfwSetWindowFocusCallback(m_window, &GlfwWindow::onFocus);
    glfwSetKeyCallback(m_window, &GlfwWindow::onKey);
    glfwSetCharCallback(m_window, &GlfwWindow::onChar);
    glfwSetMouseButtonCallback(m_window, &GlfwWindow::onMouseButton);
    glfwSetCursorPosCallback(m_window, &GlfwWindow::onCursorPos);
    glfwSetScrollCallback(m_window, &GlfwWindow::onScroll);
}

GlfwWindow::~GlfwWindow() {
    assertMainThread();
    if (m_cursor != nullptr) {
        glfwSetCursor(m_window, nullptr);
        glfwDestroyCursor(m_cursor);
    }
    glfwDestroyWindow(m_window);
    m_platform.windowDestroyed();
}

UVec2 GlfwWindow::windowSize() const {
    assertMainThread();
    int width = 0;
    int height = 0;
    glfwGetWindowSize(m_window, &width, &height);
    return toSize(width, height);
}

UVec2 GlfwWindow::framebufferSize() const {
    assertMainThread();
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(m_window, &width, &height);
    return toSize(width, height);
}

Vec2 GlfwWindow::contentScale() const {
    assertMainThread();
    Vec2 scale{1.0F};
    glfwGetWindowContentScale(m_window, &scale.x, &scale.y);
    return scale;
}

void GlfwWindow::setSize(UVec2 size) {
    assertMainThread();
    TESERRA_ASSERT(size.x > 0 && size.y > 0, "Window size {}x{} is empty", size.x, size.y);
    glfwSetWindowSize(m_window, static_cast<int>(size.x), static_cast<int>(size.y));
}

void GlfwWindow::setTitle(std::string_view title) {
    assertMainThread();
    const std::string terminated(title); // GLFW needs a null-terminated string
    glfwSetWindowTitle(m_window, terminated.c_str());
}

WindowMode GlfwWindow::mode() const {
    assertMainThread();
    return m_mode;
}

u32 GlfwWindow::monitorIndex() const {
    assertMainThread();
    if (m_mode != WindowMode::Windowed) {
        return m_monitor;
    }
    int count = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&count);
    if (count <= 1) {
        return 0;
    }
    return static_cast<u32>(monitorBelow(m_window, monitors, count));
}

void GlfwWindow::setMode(WindowMode mode, const WindowModeOptions& options) {
    assertMainThread();
    int count = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&count);
    if (count == 0) {
        TESERRA_LOG_WARN(LogCategory::Platform, "Cannot change the window mode to {}: no monitor",
                         windowModeName(mode));
        return;
    }
    if (mode == WindowMode::Windowed) {
        if (m_mode != WindowMode::Windowed) {
            glfwSetWindowMonitor(m_window, nullptr, m_windowedPosition.x, m_windowedPosition.y,
                                 static_cast<int>(m_windowedSize.x), static_cast<int>(m_windowedSize.y),
                                 GLFW_DONT_CARE);
            m_mode = WindowMode::Windowed;
            TESERRA_LOG_INFO(LogCategory::Platform, "Window mode: windowed, {} x {}", m_windowedSize.x,
                             m_windowedSize.y);
        }
        return;
    }

    // The way back, and the monitor, are known before the window leaves its place.
    const usize index =
        options.monitor ? static_cast<usize>(*options.monitor) : monitorBelow(m_window, monitors, count);
    TESERRA_ASSERT(index < static_cast<usize>(count), "Monitor {} does not exist, there are {}", index,
                   count);
    if (m_mode == WindowMode::Windowed) {
        int x = 0;
        int y = 0;
        glfwGetWindowPos(m_window, &x, &y);
        m_windowedPosition = {x, y};
        m_windowedSize = windowSize();
    }

    const MonitorInfo monitor = monitorInfoOf(monitors[index], monitors[index] == glfwGetPrimaryMonitor());
    VideoMode target = monitor.videoMode;
    if (mode == WindowMode::ExclusiveFullscreen && options.videoMode.size.x != 0 &&
        options.videoMode.size.y != 0) {
        target = closestVideoMode(monitor.videoModes, options.videoMode).value_or(monitor.videoMode);
    }
    glfwSetWindowMonitor(m_window, monitors[index], 0, 0, static_cast<int>(target.size.x),
                         static_cast<int>(target.size.y), static_cast<int>(target.refreshRate));
    m_mode = mode;
    m_monitor = static_cast<u32>(index);
    TESERRA_LOG_INFO(LogCategory::Platform, "Window mode: {} on monitor {} ({}), {} x {} at {} Hz",
                     windowModeName(mode), index, monitor.name, target.size.x, target.size.y,
                     target.refreshRate);
}

IVec2 GlfwWindow::position() const {
    assertMainThread();
    int x = 0;
    int y = 0;
    glfwGetWindowPos(m_window, &x, &y);
    return {x, y};
}

void GlfwWindow::setPosition(IVec2 position) {
    assertMainThread();
    glfwSetWindowPos(m_window, position.x, position.y);
}

void GlfwWindow::setSizeLimits(std::optional<UVec2> minimum, std::optional<UVec2> maximum) {
    assertMainThread();
    const auto part = [](const std::optional<UVec2>& size, bool width) {
        return size ? static_cast<int>(width ? size->x : size->y) : GLFW_DONT_CARE;
    };
    glfwSetWindowSizeLimits(m_window, part(minimum, true), part(minimum, false), part(maximum, true),
                            part(maximum, false));
}

void GlfwWindow::setAlwaysOnTop(bool onTop) {
    assertMainThread();
    glfwSetWindowAttrib(m_window, GLFW_FLOATING, onTop ? GLFW_TRUE : GLFW_FALSE);
}

bool GlfwWindow::isAlwaysOnTop() const {
    assertMainThread();
    return glfwGetWindowAttrib(m_window, GLFW_FLOATING) == GLFW_TRUE;
}

std::string GlfwWindow::clipboardText() const {
    assertMainThread();
    const char* text = glfwGetClipboardString(m_window); // null when the clipboard holds no text
    return text != nullptr ? std::string(text) : std::string{};
}

void GlfwWindow::setClipboardText(std::string_view text) {
    assertMainThread();
    glfwSetClipboardString(m_window, std::string(text).c_str());
}

void GlfwWindow::maximize() {
    assertMainThread();
    glfwMaximizeWindow(m_window);
}

void GlfwWindow::minimize() {
    assertMainThread();
    glfwIconifyWindow(m_window);
}

void GlfwWindow::restore() {
    assertMainThread();
    glfwRestoreWindow(m_window);
}

bool GlfwWindow::isMaximized() const {
    assertMainThread();
    return glfwGetWindowAttrib(m_window, GLFW_MAXIMIZED) == GLFW_TRUE;
}

bool GlfwWindow::isMinimized() const {
    assertMainThread();
    return glfwGetWindowAttrib(m_window, GLFW_ICONIFIED) == GLFW_TRUE;
}

void GlfwWindow::setIcon(std::span<const WindowImage> images) {
    assertMainThread();
    std::vector<GLFWimage> glfwImages;
    glfwImages.reserve(images.size());
    for (const WindowImage& image : images) {
        glfwImages.push_back(toGlfwImage(image));
    }
    glfwSetWindowIcon(m_window, static_cast<int>(glfwImages.size()), glfwImages.data());
}

void GlfwWindow::setCursorMode(CursorMode mode) {
    assertMainThread();
    if (m_cursorMode == CursorMode::Captured && glfwRawMouseMotionSupported() == GLFW_TRUE) {
        glfwSetInputMode(m_window, GLFW_RAW_MOUSE_MOTION, GLFW_FALSE);
    }
    int glfwMode = GLFW_CURSOR_NORMAL;
    switch (mode) {
        case CursorMode::Normal:
            break;
        case CursorMode::Hidden:
            glfwMode = GLFW_CURSOR_HIDDEN;
            break;
        case CursorMode::Captured:
            glfwMode = GLFW_CURSOR_DISABLED;
            break;
        case CursorMode::Confined:
            glfwMode = GLFW_CURSOR_CAPTURED;
            break;
    }
    glfwSetInputMode(m_window, GLFW_CURSOR, glfwMode);
    if (mode == CursorMode::Captured && glfwRawMouseMotionSupported() == GLFW_TRUE) {
        glfwSetInputMode(m_window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
    }
    m_cursorMode = mode;
}

CursorMode GlfwWindow::cursorMode() const {
    assertMainThread();
    return m_cursorMode;
}

void GlfwWindow::setCursorShape(CursorShape shape) {
    assertMainThread();
    int glfwShape = GLFW_ARROW_CURSOR;
    switch (shape) {
        case CursorShape::Arrow:
            break;
        case CursorShape::Text:
            glfwShape = GLFW_IBEAM_CURSOR;
            break;
        case CursorShape::Crosshair:
            glfwShape = GLFW_CROSSHAIR_CURSOR;
            break;
        case CursorShape::Hand:
            glfwShape = GLFW_POINTING_HAND_CURSOR;
            break;
        case CursorShape::ResizeHorizontal:
            glfwShape = GLFW_RESIZE_EW_CURSOR;
            break;
        case CursorShape::ResizeVertical:
            glfwShape = GLFW_RESIZE_NS_CURSOR;
            break;
        case CursorShape::ResizeAll:
            glfwShape = GLFW_RESIZE_ALL_CURSOR;
            break;
        case CursorShape::NotAllowed:
            glfwShape = GLFW_NOT_ALLOWED_CURSOR;
            break;
    }
    replaceCursor(glfwCreateStandardCursor(glfwShape)); // null where the system lacks the shape: the default
}

void GlfwWindow::setCursorImage(const WindowImage& image, IVec2 hotspot) {
    assertMainThread();
    const GLFWimage glfwImage = toGlfwImage(image);
    replaceCursor(glfwCreateCursor(&glfwImage, hotspot.x, hotspot.y));
}

void GlfwWindow::replaceCursor(GLFWcursor* cursor) {
    glfwSetCursor(m_window, cursor);
    if (m_cursor != nullptr) {
        glfwDestroyCursor(m_cursor);
    }
    m_cursor = cursor;
}

bool GlfwWindow::shouldClose() const {
    assertMainThread();
    return glfwWindowShouldClose(m_window) == GLFW_TRUE;
}

bool GlfwWindow::isFocused() const {
    assertMainThread();
    return glfwGetWindowAttrib(m_window, GLFW_FOCUSED) == GLFW_TRUE;
}

NativeWindowHandle GlfwWindow::nativeHandle() const {
    assertMainThread();
    return nativeHandleOf(m_window);
}

OpenGlContext* GlfwWindow::openGlContext() {
    assertMainThread();
    return m_hasOpenGlContext ? this : nullptr;
}

void GlfwWindow::makeCurrent() {
    assertMainThread();
    glfwMakeContextCurrent(m_window);
}

void GlfwWindow::swapBuffers() {
    assertMainThread();
    glfwSwapBuffers(m_window);
}

void GlfwWindow::setSwapInterval(int interval) {
    assertMainThread();
    TESERRA_ASSERT(glfwGetCurrentContext() == m_window,
                   "setSwapInterval() needs this window's context current");
    glfwSwapInterval(interval);
}

GlProc GlfwWindow::getProcAddress(const char* name) {
    TESERRA_ASSERT(glfwGetCurrentContext() == m_window,
                   "getProcAddress() needs this window's context current");
    return glfwGetProcAddress(name);
}

void GlfwWindow::onFramebufferSize(GLFWwindow* window, int width, int height) {
    int windowWidth = 0;
    int windowHeight = 0;
    glfwGetWindowSize(window, &windowWidth, &windowHeight);
    GlfwPlatform& platform = windowOf(window).m_platform;
    platform.enqueue(WindowResized{toSize(windowWidth, windowHeight), toSize(width, height)});
    platform.framebufferResized(toSize(width, height));
}

void GlfwWindow::onClose(GLFWwindow* window) {
    windowOf(window).m_platform.enqueue(WindowCloseRequested{});
}

void GlfwWindow::onFocus(GLFWwindow* window, int focused) {
    windowOf(window).m_platform.enqueue(FocusChanged{focused == GLFW_TRUE});
}

void GlfwWindow::onKey(GLFWwindow* window, int key, int /*scancode*/, int action, int /*mods*/) {
    const Key engineKey = keyFromGlfw(key);
    if (engineKey == Key::Unknown) {
        return;
    }
    windowOf(window).m_platform.enqueue(
        KeyChanged{.key = engineKey, .down = action != GLFW_RELEASE, .repeat = action == GLFW_REPEAT});
}

void GlfwWindow::onChar(GLFWwindow* window, unsigned int codepoint) {
    windowOf(window).m_platform.enqueue(TextEntered{static_cast<char32_t>(codepoint)});
}

void GlfwWindow::onMouseButton(GLFWwindow* window, int button, int action, int /*mods*/) {
    if (const std::optional<MouseButton> engineButton = mouseButtonFromGlfw(button)) {
        windowOf(window).m_platform.enqueue(MouseButtonChanged{*engineButton, action == GLFW_PRESS});
    }
}

void GlfwWindow::onCursorPos(GLFWwindow* window, double x, double y) {
    windowOf(window).m_platform.enqueue(MouseMoved{Vec2{static_cast<f32>(x), static_cast<f32>(y)}});
}

void GlfwWindow::onScroll(GLFWwindow* window, double x, double y) {
    windowOf(window).m_platform.enqueue(MouseScrolled{Vec2{static_cast<f32>(x), static_cast<f32>(y)}});
}

void GlfwWindow::assertMainThread() const {
    TESERRA_ASSERT(m_platform.mainThread().isCurrent(), "Window functions must be called on the main thread");
}

} // namespace teserra::platform
