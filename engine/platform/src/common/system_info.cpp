// systemInfo(), describeSystem() and the parsers of the Linux files (#575). The OS calls are in
// src/windows/system_info_windows.cpp and src/linux/system_info_linux.cpp.

#include "common/system_info_os.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace teserra::platform {

namespace {

constexpr std::string_view kWhitespace = " \t\r\n";

std::vector<std::string_view> splitLines(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const usize end = text.find('\n');
        lines.push_back(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    }
    return lines;
}

std::string_view trim(std::string_view text) {
    const usize first = text.find_first_not_of(kWhitespace);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(kWhitespace) - first + 1);
}

// The value of "key<separator>value" for the first line whose key is `key`, trimmed.
std::optional<std::string_view> valueOf(std::string_view text, std::string_view key, char separator) {
    for (const std::string_view line : splitLines(text)) {
        const usize at = line.find(separator);
        if (at != std::string_view::npos && trim(line.substr(0, at)) == key) {
            return trim(line.substr(at + 1));
        }
    }
    return std::nullopt;
}

std::string unquote(std::string_view value) {
    if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
        value.back() == value.front()) {
        value = value.substr(1, value.size() - 2);
    }
    return std::string(value);
}

} // namespace

namespace detail {

std::string collapseSpaces(std::string_view text) {
    std::string result;
    bool pendingSpace = false;
    for (const char c : text) {
        if (kWhitespace.find(c) != std::string_view::npos) {
            pendingSpace = !result.empty();
        } else {
            if (pendingSpace) {
                result += ' ';
                pendingSpace = false;
            }
            result += c;
        }
    }
    return result;
}

std::string parseOsRelease(std::string_view text) {
    if (const auto pretty = valueOf(text, "PRETTY_NAME", '='); pretty && !unquote(*pretty).empty()) {
        return unquote(*pretty);
    }
    const auto name = valueOf(text, "NAME", '=');
    const auto version = valueOf(text, "VERSION", '=');
    std::string result = name ? unquote(*name) : std::string{};
    if (version && !unquote(*version).empty()) {
        result += (result.empty() ? "" : " ") + unquote(*version);
    }
    return result;
}

std::string parseCpuModel(std::string_view text) {
    for (const std::string_view key : std::array<std::string_view, 3>{"model name", "Hardware", "Model"}) {
        if (const auto value = valueOf(text, key, ':'); value && !value->empty()) {
            return collapseSpaces(*value);
        }
    }
    return {};
}

u64 parseMemTotalBytes(std::string_view text) {
    const auto value = valueOf(text, "MemTotal", ':');
    if (!value) {
        return 0;
    }
    u64 kibibytes = 0;
    const auto [end, error] = std::from_chars(value->data(), value->data() + value->size(), kibibytes);
    if (error != std::errc{} ||
        trim(std::string_view(end, static_cast<usize>(value->data() + value->size() - end))) != "kB") {
        return 0;
    }
    return kibibytes * 1024;
}

u64 parseStatmResidentBytes(std::string_view text, u64 pageBytes) {
    // "size resident shared text lib data dt", counted in pages.
    const usize first = text.find_first_not_of(kWhitespace);
    if (first == std::string_view::npos) {
        return 0;
    }
    const usize gap = text.find_first_of(kWhitespace, first);
    if (gap == std::string_view::npos) {
        return 0;
    }
    const usize second = text.find_first_not_of(kWhitespace, gap);
    if (second == std::string_view::npos) {
        return 0;
    }
    u64 pages = 0;
    const auto [end, error] = std::from_chars(text.data() + second, text.data() + text.size(), pages);
    static_cast<void>(end);
    return error == std::errc{} ? pages * pageBytes : 0;
}

} // namespace detail

const SystemInfo& systemInfo() {
    static const SystemInfo kInfo = [] {
        SystemInfo read = detail::readSystemInfo();
        if (read.logicalCores == 0) {
            read.logicalCores = std::thread::hardware_concurrency();
        }
        return read;
    }();
    return kInfo;
}

u64 processMemoryBytes() {
    return detail::readProcessMemoryBytes();
}

std::string describeSystem(const SystemInfo& info) {
    std::vector<std::string> parts;
    if (!info.osName.empty()) {
        parts.push_back(info.osName);
    }
    if (!info.cpuName.empty()) {
        parts.push_back(info.cpuName);
    }
    if (info.logicalCores != 0) {
        parts.push_back(std::format("{} logical cores", info.logicalCores));
    }
    if (info.memoryBytes != 0) {
        constexpr u64 kGibibyte = u64{1} << 30;
        parts.push_back(std::format("{} GB RAM", (info.memoryBytes + kGibibyte / 2) / kGibibyte));
    }
    std::string line;
    for (const std::string& part : parts) {
        line += (line.empty() ? "" : ", ") + part;
    }
    return line;
}

} // namespace teserra::platform
