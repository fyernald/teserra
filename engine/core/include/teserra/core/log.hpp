#pragma once

// Logging facade (ADR-0011). Engine and game code log through the TESERRA_LOG_* macros:
//
//   TESERRA_LOG_INFO(teserra::LogCategory::Renderer, "Created swapchain {}x{}", width, height);
//
// Format strings are std::format strings checked at compile time. Calls below the compile-time floor
// TESERRA_LOG_LEVEL_MIN generate no code and do not evaluate their arguments; the rest are filtered by
// a runtime level per category before any formatting happens. spdlog is a private dependency of
// teserra_core: no spdlog or fmt header is reachable from here.

#include <teserra/core/config.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <filesystem>
#include <format>
#include <functional>
#include <source_location>
#include <string_view>

// Level values for TESERRA_LOG_LEVEL_MIN, usable in #if. They match teserra::LogLevel.
/// The number of LogLevel::Trace, for TESERRA_LOG_LEVEL_MIN.
#define TESERRA_LOG_LEVEL_TRACE 0
/// The number of LogLevel::Debug, for TESERRA_LOG_LEVEL_MIN.
#define TESERRA_LOG_LEVEL_DEBUG 1
/// The number of LogLevel::Info, for TESERRA_LOG_LEVEL_MIN.
#define TESERRA_LOG_LEVEL_INFO 2
/// The number of LogLevel::Warn, for TESERRA_LOG_LEVEL_MIN.
#define TESERRA_LOG_LEVEL_WARN 3
/// The number of LogLevel::Error, for TESERRA_LOG_LEVEL_MIN.
#define TESERRA_LOG_LEVEL_ERROR 4
/// The number of LogLevel::Critical, for TESERRA_LOG_LEVEL_MIN.
#define TESERRA_LOG_LEVEL_CRITICAL 5
/// A level above every message: TESERRA_LOG_LEVEL_MIN set to it removes every call.
#define TESERRA_LOG_LEVEL_OFF 6

// Compile-time floor: calls below it are removed entirely. Defaults to Trace in Debug builds and Info
// otherwise. Override it per target with a compile definition, e.g. TESERRA_LOG_LEVEL_MIN=3 (Warn); it
// only affects the translation units compiled with it.
#if !defined(TESERRA_LOG_LEVEL_MIN)
#if TESERRA_DEBUG_BUILD
/// The compile-time floor of the log: calls below it are removed. Trace in Debug builds.
#define TESERRA_LOG_LEVEL_MIN TESERRA_LOG_LEVEL_TRACE
#else
/// The compile-time floor of the log: calls below it are removed. Info in builds that are not Debug.
#define TESERRA_LOG_LEVEL_MIN TESERRA_LOG_LEVEL_INFO
#endif
#endif

namespace teserra {

/// Severity of a log message, from most to least verbose. Off is only valid as a filter level.
enum class LogLevel : u8 {
    Trace = TESERRA_LOG_LEVEL_TRACE,       ///< Per-frame detail; compiled out in Release.
    Debug = TESERRA_LOG_LEVEL_DEBUG,       ///< Diagnostics useful during development.
    Info = TESERRA_LOG_LEVEL_INFO,         ///< Lifecycle events (device created, scene loaded).
    Warn = TESERRA_LOG_LEVEL_WARN,         ///< Recoverable surprises.
    Error = TESERRA_LOG_LEVEL_ERROR,       ///< Handled failures.
    Critical = TESERRA_LOG_LEVEL_CRITICAL, ///< Just before TESERRA_FATAL.
    Off = TESERRA_LOG_LEVEL_OFF,           ///< Filter level that disables a category.
};

/// Subsystem a message belongs to. The enumerators are the engine's categories; games add their own
/// with log::registerCategory(), which returns further values of this type.
enum class LogCategory : u8 {
    Core,
    Platform,
    Rhi,
    Renderer,
    Assets,
    Ecs,
    Scene,
    Audio,
    App,
    Game,
};

namespace log {

/// Maximum number of categories, engine categories included.
inline constexpr usize kMaxCategories = 64;

/// Maximum length of a registered category name, in bytes.
inline constexpr usize kMaxCategoryNameLength = 32;

/// Returns the category called `name`, registering it on first use. Registering an existing name
/// (including an engine category such as "Renderer") returns the same category. An empty or too long
/// name, or a new name once kMaxCategories are registered, returns LogCategory::Game and logs a
/// warning. Thread-safe.
[[nodiscard]] LogCategory registerCategory(std::string_view name);

/// Name of a category ("Renderer", or the name it was registered with). Unregistered values return
/// "Unknown". The view stays valid for the lifetime of the program. Thread-safe.
[[nodiscard]] std::string_view categoryName(LogCategory category) noexcept;

/// Runtime level of a category: messages below it are dropped before they are formatted. Defaults
/// to Debug in Debug builds and Info otherwise. It cannot bring back calls removed by
/// TESERRA_LOG_LEVEL_MIN. Thread-safe.
void setLevel(LogCategory category, LogLevel level) noexcept;

/// Sets the runtime level of every category, including ones registered later. Thread-safe.
void setLevel(LogLevel level) noexcept;

/// Current runtime level of a category. Thread-safe.
[[nodiscard]] LogLevel level(LogCategory category) noexcept;

/// True when a message of `messageLevel` in `category` passes the runtime level. The TESERRA_LOG_*
/// macros check this before formatting. Thread-safe.
[[nodiscard]] bool isEnabled(LogCategory category, LogLevel messageLevel) noexcept;

/// Output configuration. Until configure() is called, messages go to the console only.
struct LogConfig {
    /// Colored output on stdout.
    bool console = true;
    /// Rotating log file; empty for none. Missing directories are created.
    std::filesystem::path filePath{};
    /// Size at which the file is rotated (renamed to `<name>.1.<ext>`) and a new one is started.
    usize maxFileSize = usize{5} * 1024 * 1024;
    /// Number of rotated files kept next to the current one.
    usize maxFiles = 3;
};

/// Replaces the console and file outputs. Callback sinks are not affected. Fails with
/// ErrorCode::IoFailure if the log file cannot be opened; the other outputs are still set up. The
/// failure is not logged here: the caller logs it once, where it is handled (ADR-0016).
/// Thread-safe, but meant to be called once at startup.
[[nodiscard]] Result<void> configure(const LogConfig& config);

/// True once configure() has been called, even if it failed to open the file. engine::App sets up the
/// log only while this is false, so a game (or a test runner) that configures it first keeps its outputs.
/// Thread-safe.
[[nodiscard]] bool isConfigured() noexcept;

/// Writes buffered output (the log file) to disk. Thread-safe.
void flush();

/// A message as delivered to a CallbackSink. The views are only valid during the callback.
struct LogRecord {
    /// The severity.
    LogLevel level;
    /// The category it was logged under.
    LogCategory category;
    /// The name of the category.
    std::string_view categoryName;
    /// The formatted text.
    std::string_view message;
    /// Where the logging macro was used.
    std::source_location location;
};

/// Receives every message that passes the filters while it is alive, e.g. for tests or an in-game
/// console. Callbacks run on the logging thread with the log lock held: they must not log, and must
/// not create or destroy sinks (messages logged from a callback are dropped). Move-only.
class CallbackSink {
public:
    /// Receives every record the sink is given.
    using Callback = std::function<void(const LogRecord&)>;

    /// Starts delivering messages to `callback`, which must not be empty (asserted).
    explicit CallbackSink(Callback callback);
    ~CallbackSink();

    CallbackSink(const CallbackSink&) = delete;
    CallbackSink& operator=(const CallbackSink&) = delete;
    /// Takes over the delivery of `other`, which stops receiving messages.
    CallbackSink(CallbackSink&& other) noexcept;
    /// Stops delivering to this sink's callback and takes over the delivery of `other`, which stops.
    CallbackSink& operator=(CallbackSink&& other) noexcept;

private:
    void release() noexcept;

    u32 m_id = 0; // 0 when moved from
};

namespace detail {

/// Formats a message and sends it to every output. Called by the macros after the level checks.
void vwrite(LogLevel level, LogCategory category, std::source_location location, std::string_view format,
            std::format_args args);

template <typename... Args>
void write(LogLevel level, LogCategory category, std::source_location location,
           std::format_string<Args...> format, Args&&... args) {
    // The arguments are type-erased here so that formatting itself is not a template: one function
    // in log.cpp serves every call site.
    vwrite(level, category, location, format.get(), std::make_format_args(args...));
}

/// Checks a removed call's format string against its arguments at compile time and does nothing else.
template <typename... Args>
constexpr void checkFormat(std::format_string<Args...> /*format*/, Args&&... /*args*/) noexcept {
}

} // namespace detail

} // namespace log

} // namespace teserra

// Shared implementation of the level macros. `levelValue` is the TESERRA_LOG_LEVEL_* number, compared
// with `if constexpr` to remove calls below TESERRA_LOG_LEVEL_MIN. A removed call still has its format
// string checked, in the branch that is taken: GCC does not evaluate the consteval std::format_string
// check in a discarded statement, as MSVC and Clang do. Nor in a lambda: since P2564 its call operator
// becomes consteval instead of failing. The check sits behind a plain `if (false)`, so it is compiled in
// the caller's own function, but the arguments are never evaluated and the optimizer removes it.
/// Shared implementation of the TESERRA_LOG_* macros; not for use outside them.
#define TESERRA_DETAIL_LOG_AT(levelValue, logLevel, category, ...)                                           \
    do {                                                                                                     \
        if constexpr ((levelValue) >= TESERRA_LOG_LEVEL_MIN) {                                               \
            const ::teserra::LogCategory teserraLogCategory = (category);                                    \
            if (::teserra::log::isEnabled(teserraLogCategory, (logLevel))) {                                 \
                ::teserra::log::detail::write((logLevel), teserraLogCategory,                                \
                                              ::std::source_location::current(), __VA_ARGS__);               \
            }                                                                                                \
        } else if (false) {                                                                                  \
            ::teserra::log::detail::checkFormat(__VA_ARGS__);                                                \
        }                                                                                                    \
    } while (false)

/// TESERRA_LOG_<LEVEL>(category, format, args...): logs a std::format message in `category`.
#define TESERRA_LOG_TRACE(category, ...)                                                                     \
    TESERRA_DETAIL_LOG_AT(TESERRA_LOG_LEVEL_TRACE, ::teserra::LogLevel::Trace, category, __VA_ARGS__)
/// Logs a message at the Debug level; see TESERRA_LOG_TRACE.
#define TESERRA_LOG_DEBUG(category, ...)                                                                     \
    TESERRA_DETAIL_LOG_AT(TESERRA_LOG_LEVEL_DEBUG, ::teserra::LogLevel::Debug, category, __VA_ARGS__)
/// Logs a message at the Info level; see TESERRA_LOG_TRACE.
#define TESERRA_LOG_INFO(category, ...)                                                                      \
    TESERRA_DETAIL_LOG_AT(TESERRA_LOG_LEVEL_INFO, ::teserra::LogLevel::Info, category, __VA_ARGS__)
/// Logs a message at the Warn level; see TESERRA_LOG_TRACE.
#define TESERRA_LOG_WARN(category, ...)                                                                      \
    TESERRA_DETAIL_LOG_AT(TESERRA_LOG_LEVEL_WARN, ::teserra::LogLevel::Warn, category, __VA_ARGS__)
/// Logs a message at the Error level; see TESERRA_LOG_TRACE.
#define TESERRA_LOG_ERROR(category, ...)                                                                     \
    TESERRA_DETAIL_LOG_AT(TESERRA_LOG_LEVEL_ERROR, ::teserra::LogLevel::Error, category, __VA_ARGS__)
/// Logs a message at the Critical level; see TESERRA_LOG_TRACE.
#define TESERRA_LOG_CRITICAL(category, ...)                                                                  \
    TESERRA_DETAIL_LOG_AT(TESERRA_LOG_LEVEL_CRITICAL, ::teserra::LogLevel::Critical, category, __VA_ARGS__)
