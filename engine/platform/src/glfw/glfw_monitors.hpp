#pragma once

#include <teserra/platform/window.hpp>

#include <vector>

struct GLFWmonitor;

namespace teserra::platform {

/// What GLFW knows about `monitor`, as the engine's MonitorInfo.
[[nodiscard]] MonitorInfo monitorInfoOf(GLFWmonitor* monitor, bool primary);

/// The connected monitors, the primary one first, as Platform::monitors() lists them.
[[nodiscard]] std::vector<MonitorInfo> connectedMonitors();

} // namespace teserra::platform
