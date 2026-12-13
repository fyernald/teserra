#pragma once

#include <teserra/platform/opengl_context.hpp>
#include <teserra/platform/window.hpp>

struct GLFWwindow;
struct GLFWcursor;

namespace teserra::platform {

class GlfwPlatform;

/// Window backed by GLFW. Implements OpenGlContext too, but only exposes it when created with
/// GraphicsApi::OpenGL.
class GlfwWindow final : public Window, public OpenGlContext {
public:
    /// Takes ownership of `window`, a window GLFW just created, and starts forwarding its events.
    GlfwWindow(GlfwPlatform& platform, GLFWwindow* window, bool hasOpenGlContext);
    ~GlfwWindow() override;

    GlfwWindow(const GlfwWindow&) = delete;
    GlfwWindow& operator=(const GlfwWindow&) = delete;
    GlfwWindow(GlfwWindow&&) = delete;
    GlfwWindow& operator=(GlfwWindow&&) = delete;

    // Window
    [[nodiscard]] UVec2 windowSize() const override;
    [[nodiscard]] UVec2 framebufferSize() const override;
    [[nodiscard]] Vec2 contentScale() const override;
    void setSize(UVec2 size) override;
    void setTitle(std::string_view title) override;
    [[nodiscard]] WindowMode mode() const override;
    [[nodiscard]] u32 monitorIndex() const override;
    void setMode(WindowMode mode, const WindowModeOptions& options) override;
    using Window::setMode;
    [[nodiscard]] IVec2 position() const override;
    void setPosition(IVec2 position) override;
    void setSizeLimits(std::optional<UVec2> minimum, std::optional<UVec2> maximum) override;
    void setAlwaysOnTop(bool onTop) override;
    [[nodiscard]] bool isAlwaysOnTop() const override;
    [[nodiscard]] std::string clipboardText() const override;
    void setClipboardText(std::string_view text) override;
    void maximize() override;
    void minimize() override;
    void restore() override;
    [[nodiscard]] bool isMaximized() const override;
    [[nodiscard]] bool isMinimized() const override;
    void setIcon(std::span<const WindowImage> images) override;
    void setCursorMode(CursorMode mode) override;
    [[nodiscard]] CursorMode cursorMode() const override;
    void setCursorShape(CursorShape shape) override;
    void setCursorImage(const WindowImage& image, IVec2 hotspot) override;
    [[nodiscard]] bool shouldClose() const override;
    [[nodiscard]] bool isFocused() const override;
    [[nodiscard]] NativeWindowHandle nativeHandle() const override;
    [[nodiscard]] OpenGlContext* openGlContext() override;

    // OpenGlContext
    void makeCurrent() override;
    void swapBuffers() override;
    void setSwapInterval(int interval) override;
    [[nodiscard]] GlProc getProcAddress(const char* name) override;

private:
    static void onFramebufferSize(GLFWwindow* window, int width, int height);
    static void onClose(GLFWwindow* window);
    static void onFocus(GLFWwindow* window, int focused);
    static void onKey(GLFWwindow* window, int key, int scancode, int action, int mods);
    static void onChar(GLFWwindow* window, unsigned int codepoint);
    static void onMouseButton(GLFWwindow* window, int button, int action, int mods);
    static void onCursorPos(GLFWwindow* window, double x, double y);
    static void onScroll(GLFWwindow* window, double x, double y);

    void assertMainThread() const;
    // Shows `cursor` (null: the default) and destroys the previous one.
    void replaceCursor(GLFWcursor* cursor);

    GlfwPlatform& m_platform;
    GLFWwindow* m_window;
    bool m_hasOpenGlContext;
    WindowMode m_mode = WindowMode::Windowed;
    u32 m_monitor = 0;           // the monitor a fullscreen window covers
    IVec2 m_windowedPosition{0}; // where the window was before it went fullscreen
    UVec2 m_windowedSize{0U};
    CursorMode m_cursorMode = CursorMode::Normal;
    GLFWcursor* m_cursor = nullptr; // the cursor picture the window shows, if not the default
};

} // namespace teserra::platform
