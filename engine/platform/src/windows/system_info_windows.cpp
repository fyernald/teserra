// The Windows part of systemInfo() (#575): the version from RtlGetVersion, the names from the registry, the
// memory from GlobalMemoryStatusEx; processMemoryBytes() from K32GetProcessMemoryInfo. Wide strings stay in
// this file; the API sees UTF-8 (ADR-0015).

#include "common/system_info_os.hpp"

#define WIN32_LEAN_AND_MEAN // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#define NOMINMAX            // NOLINT(readability-identifier-naming): Windows SDK configuration macro
#include <windows.h>
// After windows.h, which it needs.
#include <psapi.h>

#include <cwchar>
#include <format>
#include <string>

namespace teserra::platform::detail {

namespace {

std::string toUtf8String(const std::wstring& wide) {
    if (wide.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                                         nullptr, nullptr);
    std::string result(static_cast<usize>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), size, nullptr,
                        nullptr);
    return result;
}

// A REG_SZ value of HKEY_LOCAL_MACHINE, empty if it is missing.
std::string registryString(const wchar_t* subKey, const wchar_t* value) {
    DWORD bytes = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, subKey, value, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) !=
            ERROR_SUCCESS ||
        bytes < sizeof(wchar_t)) {
        return {};
    }
    std::wstring buffer(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_LOCAL_MACHINE, subKey, value, RRF_RT_REG_SZ, nullptr, buffer.data(), &bytes) !=
        ERROR_SUCCESS) {
        return {};
    }
    buffer.resize(wcsnlen(buffer.c_str(), buffer.size())); // drop the terminator the value carries
    return toUtf8String(buffer);
}

struct WindowsVersion {
    DWORD major = 0;
    DWORD minor = 0;
    DWORD build = 0;
};

// GetVersionEx tells the version of the program's manifest, not of Windows; ntdll's RtlGetVersion tells the
// truth.
WindowsVersion windowsVersion() {
    using RtlGetVersionFunction = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const FARPROC address = ntdll != nullptr ? GetProcAddress(ntdll, "RtlGetVersion") : nullptr;
    if (address == nullptr) {
        return {};
    }
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (reinterpret_cast<RtlGetVersionFunction>(address)(&info) != 0) {
        return {};
    }
    return {.major = info.dwMajorVersion, .minor = info.dwMinorVersion, .build = info.dwBuildNumber};
}

std::string osName() {
    const WindowsVersion version = windowsVersion();
    std::string product = registryString(L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductName");
    // Windows 11 still says "Windows 10" in this value.
    constexpr std::string_view kWindows10 = "Windows 10";
    if (version.build >= 22000 && product.starts_with(kWindows10)) {
        product.replace(0, kWindows10.size(), "Windows 11");
    }
    if (product.empty()) {
        product = "Windows";
    }
    if (version.major == 0) {
        return product;
    }
    return std::format("{} ({}.{}.{})", product, version.major, version.minor, version.build);
}

} // namespace

SystemInfo readSystemInfo() {
    SystemInfo info;
    info.osName = osName();
    info.cpuName = collapseSpaces(
        registryString(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString"));
    // The count of every processor group, which std::thread::hardware_concurrency() does not cover.
    info.logicalCores = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory) != FALSE) {
        info.memoryBytes = memory.ullTotalPhys;
    }
    return info;
}

u64 readProcessMemoryBytes() {
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    // K32GetProcessMemoryInfo is in kernel32, so nothing more is linked.
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) == FALSE) {
        return 0;
    }
    return counters.WorkingSetSize;
}

} // namespace teserra::platform::detail
