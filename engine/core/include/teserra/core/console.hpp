#pragma once

// The console (docs/architecture/overview.md): commands and variables that a player or a developer types as
// text lines, parsed into typed calls. It has no window and no global state; the debug UI shows it.
//
//     Console console;
//     console.addCommand("give", "give gold to the player", [&](i32 amount) { player.gold += amount; });
//     console.addVariable("render.lighting", "turns the 2D lights on and off", lightingOn);
//     console.addVariable("time.scale", "game speed", timeScale, 0.0F, 4.0F);
//
//     console.execute("give 50");             // gold += 50
//     console.execute("time.scale 0.5");      // a variable by its name and a value
//     console.execute("render.lighting");     // prints "render.lighting = true"

#include <teserra/core/assert.hpp>
#include <teserra/core/types.hpp>

#include <charconv>
#include <format>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace teserra {

/// What running a line did.
struct ConsoleResult {
    /// False when the line was refused: an unknown name, wrong arguments, a cheat while cheats are off.
    bool ok = true;
    /// What to show: the command's output, or the reason it was refused.
    std::string output;
};

/// How a command or variable may be used.
struct ConsoleFlags {
    /// A variable that can be read but not set.
    bool readOnly = false;
    /// Refused unless Console::setCheatsEnabled(true).
    bool cheat = false;
    /// A variable that the game saves and restores (the console does not do it itself).
    bool saved = false;
};

namespace detail {

/// How a command argument is parsed from a word of the line.
[[nodiscard]] bool parseConsoleArgument(std::string_view text, i32& value);
[[nodiscard]] bool parseConsoleArgument(std::string_view text, u32& value);
[[nodiscard]] bool parseConsoleArgument(std::string_view text, f32& value);
[[nodiscard]] bool parseConsoleArgument(std::string_view text, bool& value);
[[nodiscard]] bool parseConsoleArgument(std::string_view text, std::string& value);
[[nodiscard]] bool parseConsoleArgument(std::string_view text, std::string_view& value);

template <class T>
constexpr std::string_view consoleTypeName() {
    if constexpr (std::is_same_v<T, bool>) {
        return "<bool>";
    } else if constexpr (std::is_same_v<T, f32>) {
        return "<float>";
    } else if constexpr (std::is_same_v<T, i32> || std::is_same_v<T, u32>) {
        return "<int>";
    } else {
        return "<text>";
    }
}

// The parameter types of a callable's operator(), for const and non-const lambdas alike.
template <class Signature>
struct ConsoleCallable;
template <class R, class C, class... Args>
struct ConsoleCallable<R (C::*)(Args...) const> {
    using Return = R;
    using Arguments = std::tuple<std::decay_t<Args>...>;
};
template <class R, class C, class... Args>
struct ConsoleCallable<R (C::*)(Args...)> {
    using Return = R;
    using Arguments = std::tuple<std::decay_t<Args>...>;
};

template <class Tuple>
struct ConsoleUsage;
template <class... Ts>
struct ConsoleUsage<std::tuple<Ts...>> {
    static std::string text(std::string_view name) {
        std::string usage = std::format("usage: {}", name);
        ((usage += ' ', usage += consoleTypeName<Ts>()), ...);
        return usage;
    }
};

} // namespace detail

/// A registry of commands and variables, and the parser that runs lines on it. Names have no spaces, are
/// case sensitive, and are unique (asserted). Not thread safe. Variables stay the game's own objects, which
/// must outlive the console. Neither copyable nor movable: the built-in commands refer to it.
class Console {
public:
    /// What a command runs: the words after its name, and its result.
    using Handler = std::function<ConsoleResult(std::span<const std::string> arguments)>;

    Console();
    Console(const Console&) = delete;
    Console& operator=(const Console&) = delete;
    Console(Console&&) = delete;
    Console& operator=(Console&&) = delete;

    /// Adds a command. `function` is a callable whose parameters are `i32`, `u32`, `f32`, `bool`,
    /// `std::string` or `std::string_view`; the words after the name are parsed to them, and a wrong count
    /// or a word that does not parse prints `usage: name <int> <text>` and calls nothing. It returns void,
    /// std::string (the output) or ConsoleResult.
    template <class F>
    void addCommand(std::string name, std::string help, F function, ConsoleFlags flags = {}) {
        using Traits = detail::ConsoleCallable<decltype(&F::operator())>;
        using Arguments = typename Traits::Arguments;
        std::string usage = detail::ConsoleUsage<Arguments>::text(name);
        addHandler(std::move(name), std::move(help), usage, flags,
                   [function = std::move(function),
                    usage](std::span<const std::string> words) mutable -> ConsoleResult {
                       constexpr usize kCount = std::tuple_size_v<Arguments>;
                       if (words.size() != kCount) {
                           return {.ok = false, .output = usage};
                       }
                       Arguments values;
                       if (!parseAll(words, values, std::make_index_sequence<kCount>{})) {
                           return {.ok = false, .output = usage};
                       }
                       return run<typename Traits::Return>(function, std::move(values));
                   });
    }

    /// Adds a variable bound to `value`. Reading prints it; setting parses the word as its type. A number
    /// with a range is clamped to it.
    void addVariable(std::string name, std::string help, bool& value, ConsoleFlags flags = {});
    /// Adds a variable bound to a text; setting it takes the word as it is.
    void addVariable(std::string name, std::string help, std::string& value, ConsoleFlags flags = {});
    /// Adds a variable bound to a whole number, kept from `min` to `max`.
    void addVariable(std::string name, std::string help, i32& value, i32 min, i32 max,
                     ConsoleFlags flags = {});
    /// Adds a variable bound to a number, kept from `min` to `max`.
    void addVariable(std::string name, std::string help, f32& value, f32 min, f32 max,
                     ConsoleFlags flags = {});

    /// Runs one line: a command and its words, a variable and its value, or `#` and `//` comments and empty
    /// lines (which do nothing). Words are split at spaces; double quotes keep spaces inside a word, and
    /// `\"` and `\\` stand for a quote and a backslash inside them.
    ConsoleResult execute(std::string_view line);
    /// Runs every line of `text`, such as a config file. It goes on after a line that fails; the result is
    /// not ok if any did, and the output has each line's output, the failures with their line number.
    ConsoleResult executeScript(std::string_view text);

    /// The names that start with `prefix`, sorted. Cheats are listed only while they are enabled.
    [[nodiscard]] std::vector<std::string> complete(std::string_view prefix) const;
    /// Gives the values that argument `index` (from 0, after the name) of the command `name` completes to,
    /// for Tab: a player types `spawn gob` and gets `goblin`. A variable needs none for a boolean (true,
    /// false, on, off).
    void setArgumentValues(std::string_view name, usize index, std::vector<std::string> values);
    /// What the word being typed completes to: `words` are the line's words so far (the name first), the last
    /// being the partial one (empty when the line ends with a space). The names for `help`, `get` and the
    /// first argument of `set`; the values of a boolean variable for the second of `set` and the first of the
    /// variable itself; and whatever setArgumentValues() gave. Sorted; cheats only while they are enabled.
    [[nodiscard]] std::vector<std::string> completeArguments(std::span<const std::string> words) const;
    /// The longest text all of `names` start with: what Tab completes to.
    [[nodiscard]] static std::string commonPrefix(std::span<const std::string> names);

    /// Whether commands and variables flagged as cheats run. Off by default.
    void setCheatsEnabled(bool enabled) noexcept { m_cheats = enabled; }
    /// Whether cheats run now.
    [[nodiscard]] bool cheatsEnabled() const noexcept { return m_cheats; }

    /// Whether a command or a variable has this name.
    [[nodiscard]] bool has(std::string_view name) const;
    /// How many commands and variables there are, the built-in ones included.
    [[nodiscard]] usize size() const noexcept { return m_entries.size(); }
    /// The help text of a command or variable, or empty.
    [[nodiscard]] std::string_view help(std::string_view name) const;
    /// The current value of a variable as text, or nothing for a name that is not a variable.
    [[nodiscard]] std::string valueOf(std::string_view name) const;
    /// The variables flagged `{.saved = true}` as the lines of a script, `name "value"`, sorted by name,
    /// which executeScript() reads back: what a game writes to a file to keep a player's choices. Cheats are
    /// left out as they cannot be run while cheats are off.
    [[nodiscard]] std::string savedVariablesScript() const;
    /// The names of every command and variable that has no help text, for a test that keeps the console
    /// documented.
    [[nodiscard]] std::vector<std::string> undocumented() const;

private:
    struct Command {
        Handler handler;
        std::string usage;
    };
    struct Variable {
        std::variant<bool*, std::string*, i32*, f32*> value;
        f32 min = 0.0F;
        f32 max = 0.0F;
    };
    struct Entry {
        std::string help;
        ConsoleFlags flags;
        std::variant<Command, Variable> what;
        // The values each argument completes to, by the index of the argument.
        std::vector<std::vector<std::string>> argumentValues{};
    };

    template <class Tuple, usize... I>
    static bool parseAll(std::span<const std::string> words, Tuple& values, std::index_sequence<I...>) {
        static_cast<void>(words); // unused for a command without parameters
        static_cast<void>(values);
        return (detail::parseConsoleArgument(words[I], std::get<I>(values)) && ...);
    }

    template <class R, class F, class Tuple>
    static ConsoleResult run(F& function, Tuple&& values) {
        if constexpr (std::is_void_v<R>) {
            std::apply(function, std::forward<Tuple>(values));
            return {};
        } else if constexpr (std::is_same_v<R, ConsoleResult>) {
            return std::apply(function, std::forward<Tuple>(values));
        } else {
            return {.ok = true, .output = std::string(std::apply(function, std::forward<Tuple>(values)))};
        }
    }

    void addHandler(std::string name, std::string help, std::string usage, ConsoleFlags flags,
                    Handler handler);
    void addEntry(std::string name, Entry entry);
    [[nodiscard]] ConsoleResult invoke(const std::string& name, std::span<const std::string> arguments);
    [[nodiscard]] bool isVariable(std::string_view name) const;
    [[nodiscard]] ConsoleResult runVariable(const std::string& name, const Entry& entry,
                                            const Variable& variable,
                                            std::span<const std::string> words) const;
    [[nodiscard]] static std::string formatValue(const Variable& variable);

    std::map<std::string, Entry, std::less<>> m_entries;
    bool m_cheats = false;
};

} // namespace teserra
