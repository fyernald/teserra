#pragma once

// The machine the program runs on (docs/architecture/platform-abstraction.md#system-information, #575): the
// OS, the CPU and the memory, for the log header, crash reports and bug reports; and the memory the program
// uses now, for the editor's counters.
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

/// The memory the program uses now, in bytes: its resident set on Linux (the pages of /proc/self/statm in
/// memory), its working set on Windows. 0 where the OS does not tell. Reads the OS on each call (a file on
/// Linux), so a counter calls it a few times a second rather than every frame. Thread-safe.
[[nodiscard]] u64 processMemoryBytes();

/// One line for logs: "<OS>, <CPU>, <n> logical cores, <n> GB RAM", leaving out what is unknown.
[[nodiscard]] std::string describeSystem(const SystemInfo& info);

} // namespace teserra::platform
