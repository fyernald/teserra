#pragma once

// The machine the program runs on (docs/architecture/platform-abstraction.md#system-information, #575): the
// OS, the CPU and the memory, for the log header, crash reports and bug reports.
//
//   TESERRA_LOG_INFO(LogCategory::App, "Machine: {}", platform::describeSystem(platform::systemInfo()));

#include <teserra/core/types.hpp>

#include <string>

namespace teserra::platform {

/// Facts about the machine. A fact the OS does not tell is an empty string or 0, never an error.
struct SystemInfo {
    /// The OS and its version, e.g. "Windows 11 Home (10.0.26300)" or "Ubuntu 24.04.1 LTS".
    std::string osName;
    /// The processor's marketing name, e.g. "13th Gen Intel(R) Core(TM) i5-13420H", with single spaces.
    std::string cpuName;
    /// Logical processors available to the program (hardware threads).
    u32 logicalCores = 0;
    /// Installed physical memory in bytes.
    u64 memoryBytes = 0;
};

/// The facts of this machine, read from the OS on the first call. Thread-safe.
[[nodiscard]] const SystemInfo& systemInfo();

/// One line for logs: "<OS>, <CPU>, <n> logical cores, <n> GB RAM", leaving out what is unknown.
[[nodiscard]] std::string describeSystem(const SystemInfo& info);

} // namespace teserra::platform
