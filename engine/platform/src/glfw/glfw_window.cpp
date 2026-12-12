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
