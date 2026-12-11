#include "crash_report.hpp"

#include <array>
#include <system_error>

namespace teserra::platform::detail {

namespace {

struct CivilDate {
    i64 year;
    u32 month;
    u32 day;
};

// Days since 1970-01-01 to a proleptic Gregorian date (Howard Hinnant's civil_from_days).
CivilDate civilFromDays(i64 days) noexcept {
    days += 719468;
    const i64 era = (days >= 0 ? days : days - 146096) / 146097;
    const auto dayOfEra = static_cast<u32>(days - era * 146097);
    const u32 yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
    const u32 dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const u32 monthIndex = (5 * dayOfYear + 2) / 153; // March = 0
    const u32 day = dayOfYear - (153 * monthIndex + 2) / 5 + 1;
    const u32 month = monthIndex < 10 ? monthIndex + 3 : monthIndex - 9;
    return {
        .year = static_cast<i64>(yearOfEra) + era * 400 + (month <= 2 ? 1 : 0), .month = month, .day = day};
}

// Appends text to a fixed buffer; `failed` once something did not fit.
class Writer {
public:
    explicit Writer(std::span<char> out) noexcept
        : m_out(out) {}

    void text(std::string_view text) noexcept {
        for (const char c : text) {
            put(c);
        }
    }

    // `value` in decimal, padded with zeros to `width` digits.
    void number(u64 value, u32 width) noexcept {
        std::array<char, 20> digits{};
        u32 count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0);
        for (; count < width; ++count) {
            digits[count] = '0';
        }
        while (count > 0) {
            put(digits[--count]);
        }
    }

    // The length written, with the terminator added, or 0 if it did not fit.
    usize finish() noexcept {
        if (m_failed || m_length >= m_out.size()) {
            if (!m_out.empty()) {
                m_out[0] = '\0';
            }
            return 0;
        }
        m_out[m_length] = '\0';
        return m_length;
    }

private:
    void put(char c) noexcept {
        if (m_length + 1 >= m_out.size()) { // keep room for the terminator
            m_failed = true;
            return;
        }
        m_out[m_length++] = c;
    }

    std::span<char> m_out;
    usize m_length = 0;
    bool m_failed = false;
};

} // namespace

usize crashReportName(std::span<char> out, i64 unixSeconds, u32 processId,
                      std::string_view extension) noexcept {
    constexpr i64 kSecondsPerDay = 86400;
    const i64 days = unixSeconds >= 0 ? unixSeconds / kSecondsPerDay : (unixSeconds + 1) / kSecondsPerDay - 1;
    const auto secondOfDay = static_cast<u64>(unixSeconds - days * kSecondsPerDay);
    const CivilDate date = civilFromDays(days);

    Writer writer(out);
    writer.text("crash-");
    writer.number(static_cast<u64>(date.year), 4);
    writer.number(date.month, 2);
    writer.number(date.day, 2);
    writer.text("-");
    writer.number(secondOfDay / 3600, 2);
    writer.number(secondOfDay / 60 % 60, 2);
    writer.number(secondOfDay % 60, 2);
    writer.text("-");
    writer.number(processId, 1);
    writer.text(".");
    writer.text(extension);
    return writer.finish();
}

Result<std::filesystem::path> prepareCrashDirectory(const std::filesystem::path& directory) {
    if (directory.empty()) {
        return fail(ErrorCode::InvalidArgument, Module::Platform, "The crash report directory is empty");
    }
    std::error_code error;
    std::filesystem::path absolute = std::filesystem::absolute(directory, error);
    if (!error) {
        std::filesystem::create_directories(absolute, error);
    }
    if (error) {
        return fail(ErrorCode::IoFailure, Module::Platform,
                    "Cannot create the crash report directory '{}': {}", directory.generic_string(),
                    error.message());
    }
    return absolute;
}

} // namespace teserra::platform::detail
