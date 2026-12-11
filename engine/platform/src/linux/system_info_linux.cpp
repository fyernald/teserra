// The Linux part of systemInfo() (#575): the files /etc/os-release, /proc/cpuinfo and /proc/meminfo.

#include "common/system_info_os.hpp"
#include <unistd.h>

#include <fstream>
#include <iterator>
#include <string>

namespace teserra::platform::detail {

namespace {

// The text of a file, empty if it cannot be read.
std::string readText(const char* path) {
    std::ifstream file(path);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

} // namespace

SystemInfo readSystemInfo() {
    SystemInfo info;
    // /etc/os-release, and /usr/lib/os-release where a distribution keeps it only there.
    info.osName = parseOsRelease(readText("/etc/os-release"));
    if (info.osName.empty()) {
        info.osName = parseOsRelease(readText("/usr/lib/os-release"));
    }
    if (info.osName.empty()) {
        info.osName = "Linux";
    }
    info.cpuName = parseCpuModel(readText("/proc/cpuinfo"));
    info.memoryBytes = parseMemTotalBytes(readText("/proc/meminfo"));
    const long cores = sysconf(_SC_NPROCESSORS_ONLN);
    info.logicalCores = cores > 0 ? static_cast<u32>(cores) : 0;
    return info;
}

} // namespace teserra::platform::detail
