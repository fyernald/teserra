#include "glfw/glfw_monitors.hpp"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <tuple>

namespace teserra::platform {

namespace {

VideoMode toVideoMode(const GLFWvidmode& mode) noexcept {
    return {.size = {static_cast<u32>(mode.width), static_cast<u32>(mode.height)},
            .refreshRate = static_cast<u32>(mode.refreshRate)};
}

} // namespace

MonitorInfo monitorInfoOf(GLFWmonitor* monitor, bool primary) {
    MonitorInfo info;
    const char* name = glfwGetMonitorName(monitor);
    info.name = name != nullptr ? name : "unknown monitor";
    int x = 0;
    int y = 0;
    glfwGetMonitorPos(monitor, &x, &y);
    info.position = {x, y};
    if (const GLFWvidmode* current = glfwGetVideoMode(monitor); current != nullptr) {
        info.videoMode = toVideoMode(*current);
    }
    glfwGetMonitorContentScale(monitor, &info.contentScale.x, &info.contentScale.y);
    info.primary = primary;

    // GLFW lists a mode once for each color depth, which the engine does not choose.
    int count = 0;
    const GLFWvidmode* modes = glfwGetVideoModes(monitor, &count);
    for (int index = 0; index < count; ++index) {
        info.videoModes.push_back(toVideoMode(modes[index]));
    }
    std::ranges::sort(info.videoModes, [](const VideoMode& a, const VideoMode& b) {
        return std::tie(a.size.x, a.size.y, a.refreshRate) < std::tie(b.size.x, b.size.y, b.refreshRate);
    });
    const auto repeats = std::ranges::unique(info.videoModes);
    info.videoModes.erase(repeats.begin(), repeats.end());
    return info;
}

std::vector<MonitorInfo> connectedMonitors() {
    int count = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&count);
    GLFWmonitor* primary = glfwGetPrimaryMonitor();
    std::vector<MonitorInfo> result;
    result.reserve(static_cast<usize>(count));
    for (int index = 0; index < count; ++index) {
        result.push_back(monitorInfoOf(monitors[index], monitors[index] == primary));
    }
    return result;
}

} // namespace teserra::platform
