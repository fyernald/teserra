#pragma once

// How a log level is named and colored, the same in the Log and Console windows. Private to the debug UI
// module.

#include <teserra/core/log.hpp>

#include <imgui.h>

namespace teserra::debugui::detail {

[[nodiscard]] inline const char* levelName(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace:
            return "trace";
        case LogLevel::Debug:
            return "debug";
        case LogLevel::Info:
            return "info";
        case LogLevel::Warn:
            return "warn";
        case LogLevel::Error:
            return "error";
        case LogLevel::Critical:
            return "critical";
        case LogLevel::Off:
            break;
    }
    return "off";
}

[[nodiscard]] inline ImVec4 levelColor(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace:
            return {0.55F, 0.55F, 0.55F, 1.0F};
        case LogLevel::Debug:
            return {0.55F, 0.75F, 0.95F, 1.0F};
        case LogLevel::Info:
            return {0.9F, 0.9F, 0.9F, 1.0F};
        case LogLevel::Warn:
            return {1.0F, 0.85F, 0.3F, 1.0F};
        case LogLevel::Error:
            return {1.0F, 0.4F, 0.35F, 1.0F};
        case LogLevel::Critical:
        case LogLevel::Off:
            break;
    }
    return {1.0F, 0.35F, 0.9F, 1.0F};
}

} // namespace teserra::debugui::detail
